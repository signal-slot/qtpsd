// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdSectionDividerSetting>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtQuick/QQuickView>
#include <QtQuick/QQuickWindow>
#include <QtTest/QtTest>

#include <cmath>
#include <tuple>

using namespace Qt::StringLiterals;

// Blend modes on groups and layers inside groups in the QtQuick export, on
// the Photoshop-authored psd-zoo group/ files that carry one:
//
// - blendFiles: the rows below are exactly the group/*.psd files in which
//   qtpsd decodes a group (section divider) or a layer with a blend mode
//   other than Normal / Pass Through, so a new file is not left unguarded.
// - nestedGroupsBlend: group/nested_groups_blend.psd, as decoded by qtpsd,
//   is a Screen group "Outer" holding a Multiply group "Inner" holding the
//   Normal layer "Content", above the Normal layers "Base" and
//   "Background". Photoshop composites a non-pass-through group in
//   isolation and then blends the result onto what lies below it, so the
//   outermost blend must be Screen, with Base and Background as its
//   backdrop and Content as its source. Nothing may be baked into an image:
//   the export writes only the three layer rasters.
// - exportStructure: every decoded blend mode reaches the exported blend
//   ShaderEffect (blend.frag.qsb), and no group or screen is rasterized.
// - score: the export is rendered in-process and compared with the
//   Photoshop-merged Image Data of the file, decoded by qtpsd, with the
//   metric of scripts/measure_exporter_similarity.sh (compareImages is the
//   one of tst_psdexporter_similarity).
//
// Root cause of the low nested_groups_blend score (about 41) seen by
// tst_psdexporter_qtquick_group_guard: the export is right, the renderer is
// not. The software scene graph backend (picked by the offscreen platform
// on a machine without GL) does not run ShaderEffect, so every blended
// element renders blank and only Base and Background remain. With an RHI
// backend (xvfb-run, QT_QPA_PLATFORM=xcb, Mesa OpenGL, which is also what
// scripts/measure_exporter_similarity.sh captures with) the same QML matches
// Photoshop's composite exactly. Qt Quick has no blend mode primitive other
// than a shader, so there is nothing native to fall back to on the software
// backend.
//
// Floors: the score measured on each backend minus 1.5 points. glMinimum was
// measured with xvfb-run -a env QT_QPA_PLATFORM=xcb (Mesa llvmpipe),
// softwareMinimum with QT_QPA_PLATFORM=offscreen (software scene graph,
// MultiEffect and layer.enabled stripped as in the other QtQuick guards).
// Set QTPSD_GROUP_BLEND_REPORT=1 to print "SCORE <file> <score>" without
// asserting.
class tst_QtQuickGroupBlend : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void blendFiles();
    void nestedGroupsBlend();
    void exportStructure_data();
    void exportStructure();
    void score_data();
    void score();

private:
    struct Blended {
        QString name;
        QPsdBlend::Mode mode;
        bool folder;
        QString parent;
    };
    QList<Blended> blendedLayers(const QString &file) const;
    QString exportPsd(const QString &file, QTemporaryDir &out) const;
    static QString readQml(const QString &dir);
    static QString block(const QString &qml, const QString &id);
    static int shaderBlendMode(QPsdBlend::Mode mode);
    static double compareImages(const QImage &img1, const QImage &img2);
    static QImage decodeImageData(const QString &psd);
    QImage render(const QString &dir, const QSize &size) const;

    QString m_zoo;
    bool m_software = false;
    bool m_report = false;
};

struct Row {
    const char *file;
    double glMinimum;       // xcb + Mesa OpenGL (RHI scene graph)
    double softwareMinimum; // offscreen software scene graph; 0 = smoke only
};

// Measured: 100.00 on every row with RHI (three identical runs); with the
// software scene graph 0.00 for blend_mode, blend_multiply and passthrough
// (their blended content renders blank, so those rows are smoke only there)
// and 41.01 for nested_groups_blend (Base and Background only).
static const Row rows[] = {
    {"group/blend_mode.psd", 98.5, 0},
    {"group/blend_multiply.psd", 98.5, 0},
    {"group/nested_groups_blend.psd", 98.5, 39.5},
    {"group/passthrough.psd", 98.5, 0},
};

void tst_QtQuickGroupBlend::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/group/nested_groups_blend.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
    m_report = qEnvironmentVariableIsSet("QTPSD_GROUP_BLEND_REPORT");

    // The platform plugin picks the software backend when it has no GL, but
    // only once a window exists, so create one before asking.
    { QQuickWindow probe; }
    m_software = QQuickWindow::sceneGraphBackend() == "software"_L1
        || qEnvironmentVariable("QT_QUICK_BACKEND") == "software"_L1;
}

QList<tst_QtQuickGroupBlend::Blended> tst_QtQuickGroupBlend::blendedLayers(const QString &file) const
{
    QList<Blended> result;
    QPsdGuiLayerTreeItemModel model;
    model.load(m_zoo + "/" + file);
    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int r = 0; r < model.rowCount(parent); ++r) {
            const QModelIndex index = model.index(r, 0, parent);
            const auto *item = model.layerItem(index);
            if (!item)
                continue;
            const bool folder = item->type() == QPsdAbstractLayerItem::Folder;
            QPsdBlend::Mode mode = item->record().blendMode();
            if (folder) {
                // Photoshop keeps a group's blend mode in its section divider
                const auto ali = item->record().additionalLayerInformation();
                for (const QByteArray &key : {"lsct"_ba, "lsdk"_ba}) {
                    if (ali.contains(key)) {
                        mode = ali.value(key).value<QPsdSectionDividerSetting>().key();
                        break;
                    }
                }
            }
            if (mode != QPsdBlend::Normal && mode != QPsdBlend::PassThrough
                && mode != QPsdBlend::Invalid) {
                const auto *up = parent.isValid() ? model.layerItem(parent) : nullptr;
                result.append({item->name(), mode, folder, up ? up->name() : QString()});
            }
            if (folder)
                walk(index);
        }
    };
    walk({});
    return result;
}

QString tst_QtQuickGroupBlend::exportPsd(const QString &file, QTemporaryDir &out) const
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/" + file);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    if (!exporter)
        return {};
    const QString to = out.filePath(QString(file).replace('/'_L1, '_'_L1));
    QDir().mkpath(to);
    exporter->exportTo(&model, to, config);
    return to;
}

QString tst_QtQuickGroupBlend::readQml(const QString &dir)
{
    QFile file(dir + "/MainWindow.ui.qml"_L1);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
}

// The body of the element whose id is id, from its opening to its closing brace
QString tst_QtQuickGroupBlend::block(const QString &qml, const QString &id)
{
    const qsizetype at = qml.indexOf("id: "_L1 + id + u'\n');
    if (at < 0)
        return {};
    const qsizetype open = qml.lastIndexOf(u'{', at);
    if (open < 0)
        return {};
    int depth = 0;
    for (qsizetype i = open; i < qml.size(); ++i) {
        if (qml.at(i) == u'{')
            ++depth;
        else if (qml.at(i) == u'}' && --depth == 0)
            return qml.mid(open, i - open + 1);
    }
    return {};
}

// The blendMode uniform of blend.frag for a Photoshop blend mode
int tst_QtQuickGroupBlend::shaderBlendMode(QPsdBlend::Mode mode)
{
    switch (mode) {
    case QPsdBlend::Multiply:     return 0;
    case QPsdBlend::Screen:       return 1;
    case QPsdBlend::Overlay:      return 2;
    case QPsdBlend::Darken:       return 3;
    case QPsdBlend::Lighten:      return 4;
    case QPsdBlend::ColorDodge:   return 5;
    case QPsdBlend::ColorBurn:    return 6;
    case QPsdBlend::HardLight:    return 7;
    case QPsdBlend::SoftLight:    return 8;
    case QPsdBlend::Difference:   return 9;
    case QPsdBlend::Exclusion:    return 10;
    case QPsdBlend::LinearBurn:   return 11;
    case QPsdBlend::LinearDodge:  return 12;
    case QPsdBlend::VividLight:   return 13;
    case QPsdBlend::LinearLight:  return 14;
    case QPsdBlend::PinLight:     return 15;
    case QPsdBlend::HardMix:      return 16;
    case QPsdBlend::Subtract:     return 17;
    case QPsdBlend::Divide:       return 18;
    case QPsdBlend::DarkerColor:  return 19;
    case QPsdBlend::LighterColor: return 20;
    case QPsdBlend::Hue:          return 21;
    case QPsdBlend::Saturation:   return 22;
    case QPsdBlend::Color:        return 23;
    case QPsdBlend::Luminosity:   return 24;
    default:                      return -1;
    }
}

void tst_QtQuickGroupBlend::blendFiles()
{
    QStringList decoded;
    const QStringList files = QDir(m_zoo + "/group"_L1).entryList({"*.psd"_L1}, QDir::Files, QDir::Name);
    for (const QString &f : files) {
        if (!blendedLayers("group/"_L1 + f).isEmpty())
            decoded.append("group/"_L1 + f);
    }
    QStringList guarded;
    for (const Row &r : rows)
        guarded.append(QString::fromLatin1(r.file));
    QCOMPARE(guarded, decoded);
}

void tst_QtQuickGroupBlend::nestedGroupsBlend()
{
    const QString file = "group/nested_groups_blend.psd"_L1;

    // Photoshop facts, decoded by qtpsd
    const auto blended = blendedLayers(file);
    QCOMPARE(blended.size(), 2);
    QCOMPARE(blended.at(0).name, "Outer"_L1);
    QVERIFY(blended.at(0).folder);
    QCOMPARE(blended.at(0).mode, QPsdBlend::Screen);
    QVERIFY(blended.at(0).parent.isEmpty());
    QCOMPARE(blended.at(1).name, "Inner"_L1);
    QVERIFY(blended.at(1).folder);
    QCOMPARE(blended.at(1).mode, QPsdBlend::Multiply);
    QCOMPARE(blended.at(1).parent, "Outer"_L1);

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd(file, out);
    const QString qml = readQml(dir);
    QVERIFY(!qml.isEmpty());

    // The outermost blend (the last top-level ShaderEffect) is Outer's
    // Screen, with Base and Background as backdrop and Content as source.
    static const QRegularExpression shader(
        "ShaderEffect \\{[^{}]*property int blendMode: (\\d+)[^{}]*"
        "property var background: (_blend_bg_\\d+)[^{}]*"
        "property var source: (_blend_fg_\\d+)[^{}]*\\}"_L1);
    QList<QRegularExpressionMatch> shaders;
    for (const auto &m : shader.globalMatch(qml))
        shaders.append(m);
    QVERIFY(!shaders.isEmpty());
    const auto outer = shaders.last();
    QCOMPARE(outer.captured(1).toInt(), shaderBlendMode(QPsdBlend::Screen));
    const QString backdrop = block(qml, outer.captured(2));
    QVERIFY2(backdrop.contains("images/background.png"_L1), qPrintable(backdrop));
    QVERIFY2(backdrop.contains("images/base.png"_L1), qPrintable(backdrop));
    QVERIFY(!backdrop.contains("images/content.png"_L1));
    const QString source = block(qml, outer.captured(3));
    QVERIFY2(source.contains("images/content.png"_L1), qPrintable(source));
    QVERIFY(!source.contains("images/base.png"_L1));
    // Inner's Multiply is applied inside Outer's isolated source
    bool innerMultiply = false;
    for (const auto &m : std::as_const(shaders)) {
        if (m.captured(1).toInt() == shaderBlendMode(QPsdBlend::Multiply)
            && source.contains(m.captured(0)))
            innerMultiply = true;
    }
    QVERIFY(innerMultiply);

    // Only the three layer rasters are written: no group or screen bake
    QStringList images = QDir(dir + "/images"_L1).entryList(QDir::Files, QDir::Name);
    QCOMPARE(images, QStringList({"background.png"_L1, "base.png"_L1, "content.png"_L1}));
}

void tst_QtQuickGroupBlend::exportStructure_data()
{
    QTest::addColumn<QString>("file");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file);
}

void tst_QtQuickGroupBlend::exportStructure()
{
    QFETCH(QString, file);
    const auto blended = blendedLayers(file);
    QVERIFY(!blended.isEmpty());

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd(file, out);
    const QString qml = readQml(dir);
    QVERIFY(!qml.isEmpty());
    QVERIFY(QFileInfo::exists(dir + "/blend.frag.qsb"_L1));

    QSet<int> exported;
    static const QRegularExpression mode("property int blendMode: (-?\\d+)"_L1);
    for (const auto &m : mode.globalMatch(qml))
        exported.insert(m.captured(1).toInt());
    QSet<int> expected;
    for (const auto &b : blended) {
        const int m = shaderBlendMode(b.mode);
        QVERIFY2(m >= 0, qPrintable(b.name));
        expected.insert(m);
    }
    QCOMPARE(exported, expected);

    // No rasterized group or screen
    const QStringList images = QDir(dir + "/images"_L1).entryList(QDir::Files);
    for (const QString &image : images) {
        QVERIFY2(!image.contains("baked"_L1) && image != "merged.png"_L1, qPrintable(image));
    }
}

void tst_QtQuickGroupBlend::score_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("glMinimum");
    QTest::addColumn<double>("softwareMinimum");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.glMinimum << r.softwareMinimum;
}

void tst_QtQuickGroupBlend::score()
{
    QFETCH(QString, file);
    QFETCH(double, glMinimum);
    QFETCH(double, softwareMinimum);

    const QString psd = m_zoo + "/" + file;
    const QImage truth = decodeImageData(psd);
    QVERIFY(!truth.isNull());

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd(file, out);
    QVERIFY(!dir.isEmpty());
    const QImage rendered = render(dir, truth.size());
    if (rendered.isNull())
        QSKIP("Cannot render QML in this environment");
    if (qEnvironmentVariableIsSet("QTPSD_TEST_DUMP"))
        rendered.save(qEnvironmentVariable("QTPSD_TEST_DUMP") + "/"_L1
                      + QString(file).replace('/'_L1, '_'_L1).replace(".psd"_L1, ".png"_L1));

    const double s = compareImages(truth, rendered);
    qInfo().noquote() << "SCORE" << file << QString::number(s, 'f', 2)
                      << (m_software ? "software" : "rhi");
    if (m_report)
        return;
    const double minimum = m_software ? softwareMinimum : glMinimum;
    QVERIFY2(s >= minimum, qPrintable(u"%1 %2 < %3 (%4 scene graph)"_s.arg(file).arg(s, 0, 'f', 2)
                                          .arg(minimum).arg(m_software ? "software"_L1 : "RHI"_L1)));
}

QImage tst_QtQuickGroupBlend::decodeImageData(const QString &psd)
{
    QPsdParser parser;
    parser.load(psd);
    const auto header = parser.fileHeader();
    const auto imageData = parser.imageData();
    QImage image;
    if (imageData.width() > 0 && imageData.height() > 0) {
        image = QtPsdGui::imageDataToImage(imageData, header, parser.colorModeData(), parser.iccProfile());
        if (!parser.layerAndMaskInformation().hasMergedAlpha())
            image = image.convertToFormat(QImage::Format_RGB32);
    }
    return image;
}

QImage tst_QtQuickGroupBlend::render(const QString &dir, const QSize &size) const
{
    const QString qmlPath = dir + "/MainWindow.ui.qml"_L1;
    if (!QFileInfo::exists(qmlPath))
        return {};

    // The software scene graph backend cannot run MultiEffect; it drops the
    // layer it is attached to. Render without the effects there, as the
    // other QtQuick guards do (ShaderEffect is ignored there anyway).
    if (m_software) {
        QFile file(qmlPath);
        if (!file.open(QIODevice::ReadWrite))
            return {};
        QString qml = QString::fromUtf8(file.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
        qml.remove(QRegularExpression("layer\\.effect: MultiEffect \\{[^}]*\\}"_L1));
        qml.remove(QRegularExpression("layer\\.enabled: true"_L1));
        file.resize(0);
        file.seek(0);
        file.write(qml.toUtf8());
    }

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(qmlPath));
    if (view.status() != QQuickView::Ready)
        return {};
    view.setColor(Qt::white);
    view.resize(size);
    view.show();
    if (!QTest::qWaitFor([&] { return view.isExposed(); }, 5000))
        return {};
    const QImage grabbed = view.grabWindow();
    if (grabbed.isNull())
        return {};
    QImage rendered(size, QImage::Format_ARGB32);
    rendered.fill(Qt::transparent);
    QPainter p(&rendered);
    p.drawImage(0, 0, grabbed);
    return rendered;
}

double tst_QtQuickGroupBlend::compareImages(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull()) {
        return 0.0;
    }

    QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    QImage b = img2.convertToFormat(QImage::Format_ARGB32);
    if (a.isNull() || b.isNull()) {
        return 0.0;
    }

    auto compositeOverWhite = [](int r, int g, int b, int alpha) -> std::tuple<int, int, int> {
        const int rr = (r * alpha + 255 * (255 - alpha)) / 255;
        const int gg = (g * alpha + 255 * (255 - alpha)) / 255;
        const int bb = (b * alpha + 255 * (255 - alpha)) / 255;
        return {rr, gg, bb};
    };

    auto rgbToHsv = [](int r, int g, int b) -> std::tuple<double, double, double> {
        const double rf = r / 255.0;
        const double gf = g / 255.0;
        const double bf = b / 255.0;

        const double cmax = qMax(qMax(rf, gf), bf);
        const double cmin = qMin(qMin(rf, gf), bf);
        const double diff = cmax - cmin;

        double h = 0.0;
        if (diff > 0.0) {
            if (cmax == rf) {
                h = 60.0 * fmod((gf - bf) / diff, 6.0);
            } else if (cmax == gf) {
                h = 60.0 * ((bf - rf) / diff + 2.0);
            } else {
                h = 60.0 * ((rf - gf) / diff + 4.0);
            }
        }
        if (h < 0.0) {
            h += 360.0;
        }

        const double s = cmax > 0.0 ? (diff / cmax) : 0.0;
        const double v = cmax;
        return {h, s, v};
    };

    // Perceptual distance between two composited pixels: HSV blend, but a
    // brightness-only gap counts on its own so a blank render over a flat
    // design cannot hide behind the weighting.
    auto pixelDist = [&](QRgb p1, QRgb p2) -> double {
        const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
        const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));

        const auto [h1, s1, v1] = rgbToHsv(cr1, cg1, cb1);
        const auto [h2, s2, v2] = rgbToHsv(cr2, cg2, cb2);

        double hDiff = qAbs(h1 - h2);
        if (hDiff > 180.0) {
            hDiff = 360.0 - hDiff;
        }
        hDiff /= 180.0;

        const double sDiff = qAbs(s1 - s2);
        const double vDiff = qAbs(v1 - v2);
        return qMax(hDiff * 0.3 + sDiff * 0.3 + vDiff * 0.4, vDiff);
    };

    // Distances below rampStart are invisible (anti-aliasing and hinting
    // noise); above rampFull the pixels read as entirely different colors.
    // In between, similarity degrades linearly instead of falling off a
    // hard threshold cliff, so slight tone shifts lose points gradually.
    constexpr double rampStart = 0.08;
    constexpr double rampFull = 0.30;
    auto ramp = [](double d) -> double {
        return qBound(0.0, (d - rampStart) / (rampFull - rampStart), 1.0);
    };

    const int w = a.width();
    const int h = a.height();
    QList<const QRgb *> linesA(h), linesB(h);
    for (int y = 0; y < h; ++y) {
        linesA[y] = reinterpret_cast<const QRgb *>(a.scanLine(y));
        linesB[y] = reinterpret_cast<const QRgb *>(b.scanLine(y));
    }

    double totalDiff = 0.0;
    qint64 pixelsWithContent = 0;

    for (int y = 0; y < h; ++y) {
        const QRgb *lineA = linesA[y];
        const QRgb *lineB = linesB[y];

        for (int x = 0; x < w; ++x) {
            const QRgb p1 = lineA[x];
            const QRgb p2 = lineB[x];

            const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
            const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));

            if (cr1 >= 250 && cg1 >= 250 && cb1 >= 250 &&
                cr2 >= 250 && cg2 >= 250 && cb2 >= 250) {
                continue;
            }

            ++pixelsWithContent;

            double d = pixelDist(p1, p2);
            if (d > rampStart) {
                // Tolerate one-pixel misalignment (font hinting, rounding):
                // look for a better match in the 3x3 neighborhood, in both
                // directions so missing and extra content still count.
                for (int dy = -1; dy <= 1 && d > rampStart; ++dy) {
                    const int ny = y + dy;
                    if (ny < 0 || ny >= h)
                        continue;
                    for (int dx = -1; dx <= 1 && d > rampStart; ++dx) {
                        const int nx = x + dx;
                        if (nx < 0 || nx >= w || (dx == 0 && dy == 0))
                            continue;
                        d = qMin(d, pixelDist(p1, linesB[ny][nx]));
                        d = qMin(d, pixelDist(linesA[ny][nx], p2));
                    }
                }
            }

            totalDiff += ramp(d);
        }
    }

    if (pixelsWithContent == 0) {
        return 100.0;
    }

    return 100.0 * (1.0 - totalDiff / static_cast<double>(pixelsWithContent));
}

QTEST_MAIN(tst_QtQuickGroupBlend)
#include "tst_psdexporter_qtquick_group_blend.moc"
