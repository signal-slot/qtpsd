// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdImageLayerItem>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QCborMap>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtCore/QtMath>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtQuick/QQuickView>
#include <QtQuick/QQuickWindow>
#include <QtTest/QtTest>

#include <cmath>
#include <tuple>

using namespace Qt::Literals::StringLiterals;

// The QtQuick export of the Satin layer effect (ChFX). It is drawn natively
// by four ShaderEffect passes of satin.frag.qsb in the layer.effect of the
// layer (no baked image): the tests check the passes and the satin
// parameters qtpsd decodes from the Photoshop-authored psd-zoo file
// effect/satin.psd, that the saved layer image is the layer's own pixels,
// that NoGPU still reports the satin, and score the render against the
// Photoshop merged composite (Image Data) decoded by qtpsd, with the metric
// of scripts/measure_exporter_similarity.sh (compareImages is the one of
// tst_psdexporter_similarity).
//
// The software scene graph (the offscreen platform) ignores ShaderEffect; as
// the other QtQuick score suites, the software render strips the layer
// effects, so its floor guards that the export still loads and draws the
// layer. The GL floor needs a real scene graph, e.g.
//   QT_QPA_PLATFORM=xcb xvfb-run -a tst_psdexporter_qtquick_satin
// with Mesa OpenGL, and is skipped on the software backend. Floors are the
// scores measured under xvfb-run with Mesa llvmpipe (software: offscreen)
// minus 1.5 points. Before the shader, QtQuick left satin out: 12.86.
static constexpr double SoftwareMinimum = 11.3;
static constexpr double GlMinimum = 98.4;

static double compareImages(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull())
        return 0.0;

    QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    QImage b = img2.convertToFormat(QImage::Format_ARGB32);
    if (a.isNull() || b.isNull())
        return 0.0;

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
            if (cmax == rf)
                h = 60.0 * fmod((gf - bf) / diff, 6.0);
            else if (cmax == gf)
                h = 60.0 * ((bf - rf) / diff + 2.0);
            else
                h = 60.0 * ((rf - gf) / diff + 4.0);
        }
        if (h < 0.0)
            h += 360.0;
        const double s = cmax > 0.0 ? (diff / cmax) : 0.0;
        return {h, s, cmax};
    };

    auto pixelDist = [&](QRgb p1, QRgb p2) -> double {
        const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
        const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));
        const auto [h1, s1, v1] = rgbToHsv(cr1, cg1, cb1);
        const auto [h2, s2, v2] = rgbToHsv(cr2, cg2, cb2);
        double hDiff = qAbs(h1 - h2);
        if (hDiff > 180.0)
            hDiff = 360.0 - hDiff;
        hDiff /= 180.0;
        const double sDiff = qAbs(s1 - s2);
        const double vDiff = qAbs(v1 - v2);
        return qMax(hDiff * 0.3 + sDiff * 0.3 + vDiff * 0.4, vDiff);
    };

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
        for (int x = 0; x < w; ++x) {
            const QRgb p1 = linesA[y][x];
            const QRgb p2 = linesB[y][x];
            const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
            const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));
            if (cr1 >= 250 && cg1 >= 250 && cb1 >= 250 && cr2 >= 250 && cg2 >= 250 && cb2 >= 250)
                continue;
            ++pixelsWithContent;
            double d = pixelDist(p1, p2);
            if (d > rampStart) {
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
    if (pixelsWithContent == 0)
        return 100.0;
    return 100.0 * (1.0 - totalDiff / static_cast<double>(pixelsWithContent));
}

namespace {

// The satin of a layer as qtpsd decodes it from the file
// (QPsdAbstractLayerItem::satin()), and the layer's own pixels
struct Satin {
    QString layerName;
    QCborMap params;
    QImage layerImage;
};

void collectSatins(const QPsdExporterTreeItemModel &model, const QModelIndex &parent, QList<Satin> *out)
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const QPsdAbstractLayerItem *item = model.layerItem(index);
        if (item && !item->satin().isEmpty())
            out->append({ item->name(), item->satin(), item->image() });
        collectSatins(model, index, out);
    }
}

QList<Satin> decodeSatins(const QString &psd)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QList<Satin> result;
    collectSatins(model, {}, &result);
    return result;
}

// Exports the psd-zoo file with the QtQuick exporter into dir, in the given
// effect mode (the plugin's EffectMode enum value; -1 keeps the default)
bool exportQtQuick(const QString &psd, const QString &dir,
                   QList<QPsdExporterPlugin::UnsupportedAttribute> *unsupported = nullptr,
                   int effectMode = -1)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    if (!exporter)
        return false;
    const QVariant previousMode = exporter->property("effectMode");
    if (effectMode >= 0)
        exporter->setProperty("effectMode", effectMode);
    QDir().mkpath(dir);
    const bool ok = exporter->exportTo(&model, dir, config);
    if (unsupported)
        *unsupported = exporter->unsupportedAttributes();
    if (effectMode >= 0)
        exporter->setProperty("effectMode", previousMode);
    return ok;
}

QString readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
}

// The value of "property <type> <name>: <value>" in every satin pass
QStringList passValues(const QString &qml, const QString &type, const QString &name)
{
    QStringList values;
    const QRegularExpression re(u"property %1 %2: ([^\\n]+)\\n"_s.arg(type, name));
    for (auto it = re.globalMatch(qml); it.hasNext();)
        values.append(it.next().captured(1).trimmed());
    return values;
}

bool hasAttribute(const QList<QPsdExporterPlugin::UnsupportedAttribute> &list, const QString &attribute)
{
    return std::any_of(list.cbegin(), list.cend(), [&](const auto &a) { return a.attribute == attribute; });
}

} // namespace

class tst_QtQuickSatin : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void shaderExport();
    void noGpuReportsSatin();
    void similarity();

private:
    QString m_psd;
    bool m_software = false;
};

void tst_QtQuickSatin::initTestCase()
{
    m_psd = QStringLiteral(PSD_ZOO_DIR "/effect/satin.psd");
    if (!QFileInfo::exists(m_psd))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));

    // The platform plugin picks the software backend when it has no GL, but
    // only once a window exists, so create one before asking.
    { QQuickWindow probe; }
    m_software = QQuickWindow::sceneGraphBackend() == "software"_L1
        || qEnvironmentVariable("QT_QUICK_BACKEND") == "software"_L1;
}

// The QML runs the four satin passes with the parameters decoded from the
// file, and the layer image is not baked
void tst_QtQuickSatin::shaderExport()
{
    const QList<Satin> satins = decodeSatins(m_psd);
    QCOMPARE(satins.size(), 1);
    const Satin &satin = satins.first();
    // The values Photoshop stored in effect/satin.psd
    const double angle = satin.params.value("angle"_L1).toDouble();
    const double distance = satin.params.value("distance"_L1).toDouble();
    const double size = satin.params.value("size"_L1).toDouble();
    const double opacity = satin.params.value("opacity"_L1).toDouble();
    const bool invert = satin.params.value("invert"_L1).toBool();
    QCOMPARE(satin.params.value("mode"_L1).toString(), u"Mltp"_s);
    QCOMPARE(angle, 19.0);
    QCOMPARE(distance, 11.0);
    QCOMPARE(size, 14.0);
    QCOMPARE(opacity, 0.5);
    QVERIFY(invert);

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = out.filePath(u"satin"_s);
    QList<QPsdExporterPlugin::UnsupportedAttribute> unsupported;
    QVERIFY(exportQtQuick(m_psd, dir, &unsupported));
    const QString qml = readFile(dir + "/MainWindow.ui.qml");
    QVERIFY(!qml.isEmpty());

    // The shader is shipped with the export and the layer's layer.effect
    // holds the four passes
    QVERIFY(QFileInfo::exists(dir + "/satin.frag.qsb"));
    QCOMPARE(qml.count(u"fragmentShader: \"satin.frag.qsb\""_s), 4);
    QVERIFY(qml.contains(QRegularExpression(u"layer\\.effect: Item \\{\\n\\s*id: _satin_0\\n"_s)));
    QCOMPARE(passValues(qml, u"int"_s, u"satinPass"_s), (QStringList { u"0"_s, u"1"_s, u"2"_s, u"3"_s }));

    // The parameters of every pass
    const int radius = qMax(1, qRound(size / 2.0));
    const int dx = qRound(qCos(qDegreesToRadians(angle)) * distance);
    const int dy = -qRound(qSin(qDegreesToRadians(angle)) * distance);
    for (const QString &v : passValues(qml, u"int"_s, u"radius"_s))
        QCOMPARE(v.toInt(), radius);
    for (const QString &v : passValues(qml, u"int"_s, u"blendMode"_s))
        QCOMPARE(v.toInt(), 0); // Multiply in satin.frag / blend.frag
    for (const QString &v : passValues(qml, u"real"_s, u"invert"_s))
        QCOMPARE(v.toDouble(), invert ? 1.0 : 0.0);
    for (const QString &v : passValues(qml, u"real"_s, u"satinOpacity"_s))
        QCOMPARE(v.toDouble(), opacity);
    for (const QString &v : passValues(qml, u"color"_s, u"satinColor"_s))
        QCOMPARE(v, u"\"%1\""_s.arg(QColor(satin.params.value("color"_L1).toString()).name()));
    const QStringList offsets = passValues(qml, u"vector2d"_s, u"offset"_s);
    QCOMPARE(offsets.size(), 4);
    for (const QString &v : offsets)
        QCOMPARE(v, u"Qt.vector2d(%1 * 1 / width, %2 * 1 / height)"_s.arg(dx).arg(dy));
    QCOMPARE(passValues(qml, u"real"_s, u"satinAngle"_s), QStringList { QString::number(angle) });
    QCOMPARE(passValues(qml, u"real"_s, u"satinDistance"_s), QStringList { QString::number(distance) });
    QCOMPARE(passValues(qml, u"real"_s, u"satinSize"_s), QStringList { QString::number(size) });
    // The intermediate passes render into float textures
    QCOMPARE(qml.count(u"format: ShaderEffectSource.RGBA16F"_s), 3);

    // Drawn, so not reported; the default (linear) contour has nothing to report
    QVERIFY(!hasAttribute(unsupported, u"satin effect"_s));
    QVERIFY(!hasAttribute(unsupported, u"satin contour"_s));

    // No baked image: the satin layer's image is its own pixels, unchanged
    const QImage own = satin.layerImage.convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!own.isNull());
    const QStringList images = QDir(dir + "/images").entryList(QDir::Files);
    int matches = 0;
    for (const QString &name : images) {
        const QImage saved = QImage(dir + "/images/" + name).convertToFormat(QImage::Format_ARGB32);
        QVERIFY2(!saved.isNull(), qPrintable(name));
        if (saved.size() == own.size() && name.contains(satin.layerName, Qt::CaseInsensitive)) {
            QCOMPARE(saved, own);
            ++matches;
        }
    }
    QVERIFY2(matches == 1, qPrintable(images.join(u", "_s)));
    QVERIFY(!QFileInfo::exists(dir + "/images/merged.png"));
}

// NoGPU (and Qt for MCUs) run no shaders: the satin is left out and reported
void tst_QtQuickSatin::noGpuReportsSatin()
{
    const QList<Satin> satins = decodeSatins(m_psd);
    QCOMPARE(satins.size(), 1);
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = out.filePath(u"satin_nogpu"_s);
    QList<QPsdExporterPlugin::UnsupportedAttribute> unsupported;
    QVERIFY(exportQtQuick(m_psd, dir, &unsupported, 0 /* NoGPU */));
    const QString qml = readFile(dir + "/MainWindow.ui.qml");
    QVERIFY(!qml.isEmpty());
    QVERIFY(!qml.contains(u"satin.frag.qsb"_s));
    QVERIFY(!QFileInfo::exists(dir + "/satin.frag.qsb"));
    const QPsdExporterPlugin::UnsupportedAttribute expected { satins.first().layerName, u"satin effect"_s };
    QVERIFY2(unsupported.contains(expected), qPrintable(u"%1 attribute(s) reported"_s.arg(unsupported.size())));
}

void tst_QtQuickSatin::similarity()
{
    const double minimum = m_software ? SoftwareMinimum : GlMinimum;

    // Photoshop's merged composite, decoded by qtpsd
    QPsdParser parser;
    parser.load(m_psd);
    const auto imageData = parser.imageData();
    QVERIFY(imageData.width() > 0 && imageData.height() > 0);
    const QImage truth = QtPsdGui::imageDataToImage(imageData, parser.fileHeader(),
                                                    parser.colorModeData(), parser.iccProfile());
    QVERIFY(!truth.isNull());

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = out.filePath(u"satin"_s);
    QVERIFY(exportQtQuick(m_psd, dir));
    const QString qmlPath = dir + "/MainWindow.ui.qml";

    // The software scene graph cannot run ShaderEffect or MultiEffect; it
    // drops the layer they are attached to. Render without the effects
    // there, as the other QtQuick score suites do.
    if (m_software) {
        QFile file(qmlPath);
        QVERIFY(file.open(QIODevice::ReadWrite));
        QString qml = QString::fromUtf8(file.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
        qml.remove(QRegularExpression("layer\\.enabled: true"));
        file.resize(0);
        file.seek(0);
        file.write(qml.toUtf8());
    }

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(qmlPath));
    if (view.status() != QQuickView::Ready)
        QSKIP("QML cannot be loaded in this environment");
    view.setColor(Qt::white);
    view.resize(truth.size());
    view.show();
    QTRY_VERIFY(view.isExposed());
    const QImage grabbed = view.grabWindow();
    if (grabbed.isNull())
        QSKIP("Cannot grab the QML window in this environment");
    QImage rendered(truth.size(), QImage::Format_ARGB32);
    rendered.fill(Qt::white);
    {
        QPainter p(&rendered);
        p.drawImage(0, 0, grabbed);
    }
    if (qEnvironmentVariableIsSet("QTPSD_TEST_DUMP"))
        rendered.save(qEnvironmentVariable("QTPSD_TEST_DUMP") + "/satin.png");

    const double score = compareImages(truth, rendered);
    qInfo().noquote() << "SCORE" << (m_software ? "software" : "gl") << "satin" << QString::number(score, 'f', 2);
    QVERIFY2(score >= minimum,
             qPrintable(u"satin: %1%% is below the floor %2%%"_s.arg(score, 0, 'f', 2).arg(minimum, 0, 'f', 2)));

    if (!m_software) {
        // The centre of the layer, far from its edges, is darkened by the
        // inverted satin as in Photoshop's composite
        const QPoint centre(truth.width() / 2, truth.height() / 2);
        const QRgb want = truth.pixel(centre);
        const QRgb got = rendered.pixel(centre);
        QVERIFY2(qAbs(qRed(want) - qRed(got)) <= 3 && qAbs(qGreen(want) - qGreen(got)) <= 3
                     && qAbs(qBlue(want) - qBlue(got)) <= 3,
                 qPrintable(u"centre %1 vs Photoshop %2"_s.arg(QColor(got).name(), QColor(want).name())));
    }
}

QTEST_MAIN(tst_QtQuickSatin)
#include "tst_psdexporter_qtquick_satin.moc"
