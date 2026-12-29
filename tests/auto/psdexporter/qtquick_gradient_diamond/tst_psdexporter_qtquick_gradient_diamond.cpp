// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "policyfixtures.h"

#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>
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

using namespace Qt::Literals::StringLiterals;

// QtQuick draws Photoshop diamond gradient fills (GdFl Type Dmnd) natively:
// a ShaderEffect running diamond.frag.qsb computes the diamond parameter per
// pixel and samples the gradient's ramp from a 1-D LUT image
// (QPsdQmlExporterPlugin::diamondFillEffect). Before, the fill was left out
// and reported. This suite checks on the Photoshop-authored psd-zoo files
// fill/gradient_diamond.psd and fill/gradient_interp_perceptual_diamond.psd
// that
//   - Photoshop's merged Image Data is the diamond qtpsd decodes (the first
//     stop at the centre, the last one at the extent),
//   - the exported QML carries the ShaderEffect with the decoded geometry,
//     and the LUT image is the decoded ramp (nothing of the layer baked),
//   - the fill is no longer reported as left out, and still is in NoGPU and
//     Qt for MCUs,
//   - the render scores against the Photoshop composite at or above a floor,
// and on the PsdWriter fixture of a rectangle vector shape (structure only,
// no Photoshop rendering) that the fill is a fill-only Shape of the path
// under the layer's items with the shader as its layer.effect.
//
// The software scene graph (the offscreen platform) runs no ShaderEffect:
// the fill is missing there, as before the shader, and the software floors
// guard that. The GL floors need a real scene graph, e.g.
//   QT_QPA_PLATFORM=xcb xvfb-run -a tst_psdexporter_qtquick_gradient_diamond
// with Mesa OpenGL. Floors are the scores measured when this suite was
// written minus 1.5. scripts/measure_exporter_similarity.sh --exporters
// qtquick (Xvfb + Mesa): gradient_diamond 0.00 -> 100.00,
// gradient_interp_perceptual_diamond 0.28 -> 100.00.
struct Row {
    const char *name;
    double softwareMinimum;
    double glMinimum;
};

static const Row rows[] = {
    {"gradient_diamond", 0.0, 98.5},
    {"gradient_interp_perceptual_diamond", 0.0, 98.5},
};

// The metric of scripts/measure_exporter_similarity.sh (compareImages of
// tst_psdexporter_similarity)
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

// The diamond gradient fill as qtpsd decodes it from the file
struct Diamond {
    QString layerName;
    QRect rect;
    QPsdShapeLayerItem::FillGradient fill;
};

bool findDiamond(const QPsdGuiLayerTreeItemModel &model, const QModelIndex &parent, QList<Diamond> *found)
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model.layerItem(index));
        if (shape && shape->fillGradient().type == "Dmnd")
            found->append({ shape->name(), shape->rect(), shape->fillGradient() });
        findDiamond(model, index, found);
    }
    return found->size() == 1;
}

struct Export {
    QString dir;
    QString qml;
    QList<QPsdExporterPlugin::UnsupportedAttribute> unsupported;
    bool ok = false;
};

// effectMode: QPsdQmlExporterPlugin::EffectMode (NoGPU 0, Qt5Effects 1,
// EffectMaker 2, the default); < 0 keeps the exporter's own (Qt for MCUs)
Export exportWith(const QByteArray &key, const QString &psd, const QString &dir, int effectMode = 2)
{
    Export result;
    result.dir = dir;
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    auto *exporter = QPsdExporterPlugin::plugin(key);
    if (!exporter)
        return result;
    if (effectMode >= 0 && !exporter->setProperty("effectMode", effectMode))
        return result;
    QDir().mkpath(dir);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    result.ok = exporter->exportTo(&model, dir, config);
    result.unsupported = exporter->unsupportedAttributes();
    if (effectMode >= 0)
        exporter->setProperty("effectMode", 2);
    // Text mode: CRLF on Windows
    QFile file(dir + "/MainWindow.ui.qml");
    if (file.open(QIODevice::ReadOnly | QIODevice::Text))
        result.qml = QString::fromUtf8(file.readAll());
    return result;
}

bool reported(const Export &e, const QString &layer, const QString &attribute)
{
    for (const auto &u : e.unsupported) {
        if (u.layerName == layer && u.attribute == attribute)
            return true;
    }
    return false;
}

int channelDistance(QRgb a, QRgb b)
{
    return qMax(qMax(qAbs(qRed(a) - qRed(b)), qAbs(qGreen(a) - qGreen(b))), qAbs(qBlue(a) - qBlue(b)));
}

// The value of the "property <type> <name>: <value>" lines in the QML
QStringList propertyValues(const QString &qml, const QString &type, const QString &name)
{
    QStringList values;
    const QRegularExpression re(u"property %1 %2: ([^\\n]+)\\n"_s.arg(type, name));
    for (auto it = re.globalMatch(qml); it.hasNext();)
        values.append(it.next().captured(1));
    return values;
}

bool fuzzyEqual(const QString &value, double expected)
{
    bool ok = false;
    const double v = value.toDouble(&ok);
    return ok && qAbs(v - expected) < 1e-6;
}

QImage photoshopComposite(const QString &psd)
{
    QPsdParser parser;
    parser.load(psd);
    return QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                      parser.colorModeData(), parser.iccProfile())
        .convertToFormat(QImage::Format_ARGB32);
}

// The window of the QML, drawn over white; null when it cannot be shown.
// *loaded tells whether the QML loaded (it does not depend on the platform).
QImage render(const QString &qmlPath, const QSize &size, bool *loaded)
{
    QQuickView view;
    view.setSource(QUrl::fromLocalFile(qmlPath));
    *loaded = view.status() == QQuickView::Ready;
    if (!*loaded)
        return {};
    view.setColor(Qt::white);
    view.resize(size);
    view.show();
    if (!QTest::qWaitForWindowExposed(&view))
        return {};
    const QImage grabbed = view.grabWindow();
    if (grabbed.isNull())
        return {};
    QImage rendered(size, QImage::Format_ARGB32);
    rendered.fill(Qt::white);
    QPainter p(&rendered);
    p.drawImage(0, 0, grabbed);
    return rendered;
}

} // namespace

class tst_QtQuickGradientDiamond : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void nativeFill_data();
    void nativeFill();
    void noShaderModesReport_data();
    void noShaderModesReport();
    void vectorShapeFill();
    void similarity_data();
    void similarity();

private:
    QString m_zoo;
    QTemporaryDir m_out;
    bool m_software = false;
};

void tst_QtQuickGradientDiamond::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR "/fill");
    if (!QFileInfo::exists(m_zoo + "/gradient_diamond.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
    QVERIFY(QPsdExporterPlugin::keys().contains("QtForMCU"));
    QVERIFY(m_out.isValid());

    // The platform plugin picks the software backend when it has no GL, but
    // only once a window exists, so create one before asking.
    { QQuickWindow probe; }
    m_software = QQuickWindow::sceneGraphBackend() == "software"_L1
        || qEnvironmentVariable("QT_QUICK_BACKEND") == "software"_L1;
}

void tst_QtQuickGradientDiamond::nativeFill_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<int>("effectMode");
    for (const Row &row : rows) {
        QTest::addRow("%s, EffectMaker", row.name) << QString::fromLatin1(row.name) << 2;
        QTest::addRow("%s, Qt5Effects", row.name) << QString::fromLatin1(row.name) << 1;
    }
}

void tst_QtQuickGradientDiamond::nativeFill()
{
    QFETCH(QString, name);
    QFETCH(int, effectMode);
    const QString psd = m_zoo + "/" + name + ".psd";

    // The diamond as qtpsd decodes it from the Photoshop-authored file: a
    // fill layer without a path
    QPsdGuiLayerTreeItemModel guiModel;
    guiModel.load(psd);
    QList<Diamond> diamonds;
    QVERIFY2(findDiamond(guiModel, {}, &diamonds), qPrintable(u"%1 diamond layers"_s.arg(diamonds.size())));
    const Diamond d = diamonds.first();
    QVERIFY(d.fill.lut.size() >= 2);
    QVERIFY(d.fill.extent > 0);
    qInfo().noquote() << name << "layer" << d.layerName << "rect" << d.rect << "center" << d.fill.center
                      << "angle" << d.fill.angle << "extent" << d.fill.extent;

    // Photoshop's merged composite is that diamond: the first stop's colour
    // at the centre (sampled at the integer pixel coordinate), the last one
    // at the extent along the rotated axes (the files are opaque)
    const QImage truth = photoshopComposite(psd);
    QVERIFY(!truth.isNull());
    const QPoint centre = (d.rect.topLeft() + d.fill.center).toPoint();
    QVERIFY2(channelDistance(truth.pixel(centre), d.fill.lut.first()) <= 3,
             qPrintable(u"Photoshop %1 vs first stop %2"_s.arg(QColor(truth.pixel(centre)).name(),
                                                               QColor(d.fill.lut.first()).name())));
    const double a = qDegreesToRadians(d.fill.angle);
    const QPoint edge = centre + QPointF(std::cos(a) * (d.fill.extent - 1), -std::sin(a) * (d.fill.extent - 1)).toPoint();
    if (QRect(QPoint(0, 0), truth.size()).contains(edge)) {
        QVERIFY2(channelDistance(truth.pixel(edge), d.fill.lut.last()) <= 8,
                 qPrintable(u"Photoshop %1 vs last stop %2"_s.arg(QColor(truth.pixel(edge)).name(),
                                                                  QColor(d.fill.lut.last()).name())));
    }

    const Export e = exportWith("QtQuick", psd, m_out.filePath(u"%1_%2"_s.arg(name).arg(effectMode)), effectMode);
    QVERIFY(e.ok);
    QVERIFY(!e.qml.isEmpty());

    // The ShaderEffect fills the layer with the decoded geometry
    QCOMPARE(e.qml.count(u"fragmentShader: \"diamond.frag.qsb\""_s), 1);
    const auto single = [&](const char *type, const char *property) {
        const QStringList values = propertyValues(e.qml, QString::fromLatin1(type), QString::fromLatin1(property));
        return values.size() == 1 ? values.first() : QString();
    };
    QVERIFY(fuzzyEqual(single("real", "centerX"), d.fill.center.x()));
    QVERIFY(fuzzyEqual(single("real", "centerY"), d.fill.center.y()));
    QVERIFY(fuzzyEqual(single("real", "extent"), d.fill.extent));
    QVERIFY(fuzzyEqual(single("real", "cosA"), std::cos(a)));
    QVERIFY(fuzzyEqual(single("real", "sinA"), std::sin(a)));
    QVERIFY(fuzzyEqual(single("real", "docW"), d.rect.width()));
    QVERIFY(fuzzyEqual(single("real", "docH"), d.rect.height()));
    QVERIFY(fuzzyEqual(single("real", "coverage"), 0.0));
    QVERIFY(fuzzyEqual(single("real", "lutSize"), d.fill.lut.size()));
    static const QRegularExpression effectRe(
        u"Item \\{[^{}]*height: (\\d+)\\n[^{}]*width: (\\d+)\\n[^{}]*x: (-?\\d+)\\n[^{}]*y: (-?\\d+)\\n"
        "\\s*ShaderEffect \\{\\n\\s*anchors\\.fill: parent\\n"_s);
    const auto m = effectRe.match(e.qml);
    QVERIFY2(m.hasMatch(), qPrintable(e.qml));
    QCOMPARE(QRect(m.captured(3).toInt(), m.captured(4).toInt(), m.captured(2).toInt(), m.captured(1).toInt()),
             d.rect);

    // The LUT image is the decoded ramp (colour and opacity stops), one
    // texel per entry, sampled without filtering; nothing else is generated
    // for the fill
    static const QRegularExpression lutRe(u"id: (_diamond_\\d+_lut)\\n[^{}]*smooth: false\\n[^{}]*source: \"images/([^\"]+)\"\\n[^{}]*visible: false\\n"_s);
    const auto lm = lutRe.match(e.qml);
    QVERIFY2(lm.hasMatch(), qPrintable(e.qml));
    QCOMPARE(single("var", "lut"), lm.captured(1));
    const QImage lut = QImage(e.dir + "/images/" + lm.captured(2)).convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(lut.size(), QSize(int(d.fill.lut.size()), 1));
    for (int i = 0; i < lut.width(); ++i)
        QCOMPARE(lut.pixel(i, 0), d.fill.lut.at(i));
    const QStringList images = QDir(e.dir + "/images").entryList(QDir::Files);
    for (const QString &file : images) {
        QVERIFY2(file == lm.captured(2) || file == "background.png"_L1, qPrintable(file));
    }

    // The shader is shipped with the export
    const QFileInfo shader(e.dir + "/diamond.frag.qsb");
    QVERIFY(shader.exists());
    QVERIFY(shader.size() > 1000);

    // Drawn, so not reported
    for (const auto &u : e.unsupported)
        QVERIFY2(!u.attribute.contains("diamond"_L1) && !u.attribute.contains("gradient fill"_L1),
                 qPrintable(u.layerName + ": "_L1 + u.attribute));
}

void tst_QtQuickGradientDiamond::noShaderModesReport_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<QByteArray>("key");
    QTest::addColumn<int>("effectMode");
    for (const Row &row : rows) {
        QTest::addRow("%s, QtQuick NoGPU", row.name) << QString::fromLatin1(row.name) << "QtQuick"_ba << 0;
        QTest::addRow("%s, QtForMCU", row.name) << QString::fromLatin1(row.name) << "QtForMCU"_ba << -1;
    }
}

// Without ShaderEffect the fill stays left out and reported
void tst_QtQuickGradientDiamond::noShaderModesReport()
{
    QFETCH(QString, name);
    QFETCH(QByteArray, key);
    QFETCH(int, effectMode);
    const QString psd = m_zoo + "/" + name + ".psd";
    QPsdGuiLayerTreeItemModel guiModel;
    guiModel.load(psd);
    QList<Diamond> diamonds;
    QVERIFY(findDiamond(guiModel, {}, &diamonds));

    // after an export that drew one, so the shader flag is reset
    QVERIFY(exportWith("QtQuick", psd, m_out.filePath(u"before_%1_%2"_s.arg(name, QString::fromLatin1(key)))).ok);
    const Export e = exportWith(key, psd, m_out.filePath(u"%1_%2_noshader"_s.arg(name, QString::fromLatin1(key))), effectMode);
    QVERIFY(e.ok);
    QVERIFY(!e.qml.contains(u"diamond.frag.qsb"_s));
    QVERIFY(!QFileInfo::exists(e.dir + "/diamond.frag.qsb"));
    QVERIFY2(reported(e, diamonds.first().layerName, u"diamond gradient fill"_s), qPrintable(name));
}

// A vector shape (rectangle vector mask) with a diamond gradient fill: the
// fill is a white fill-only Shape of the path under the layer's own items,
// with the diamond shader as its layer.effect keeping the path's coverage.
// The fixture is PsdWriter-made (no Photoshop rendering): structure only,
// and on a GL scene graph that the decoded geometry is drawn at the layer.
void tst_QtQuickGradientDiamond::vectorShapeFill()
{
    QTemporaryDir fixtures;
    QVERIFY(fixtures.isValid());
    QString error;
    const QString psd = PolicyFixtures::writeGradientShape(fixtures.path(), PolicyFixtures::GradientKind::Diamond, &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));
    QPsdGuiLayerTreeItemModel guiModel;
    guiModel.load(psd);
    QList<Diamond> diamonds;
    QVERIFY(findDiamond(guiModel, {}, &diamonds));
    const Diamond d = diamonds.first();

    const Export e = exportWith("QtQuick", psd, m_out.filePath(u"vector_shape"_s));
    QVERIFY(e.ok);
    QCOMPARE(e.qml.count(u"fragmentShader: \"diamond.frag.qsb\""_s), 1);
    static const QRegularExpression fillRe(
        u"Shape \\{\\n[^{}]*layer\\.enabled: true\\n[^{}]*visible: GraphicsInfo\\.api !== GraphicsInfo\\.Software\\n"
        "[^{}]*z: -1\\n\\s*ShapePath \\{\\n[^{}]*fillColor: \"white\"\\n[^{}]*strokeColor: \"transparent\"\\n"_s);
    QVERIFY2(e.qml.contains(fillRe), qPrintable(e.qml));
    QVERIFY(e.qml.contains(u"layer.effect: ShaderEffect {"_s));
    QCOMPARE(propertyValues(e.qml, u"real"_s, u"coverage"_s), QStringList({ u"1"_s }));
    QVERIFY(!reported(e, d.layerName, u"diamond gradient fill"_s));
    QVERIFY(QFileInfo::exists(e.dir + "/diamond.frag.qsb"));

    if (m_software)
        return;
    bool loaded = false;
    const QImage rendered = render(e.dir + "/MainWindow.ui.qml", photoshopComposite(psd).size(), &loaded);
    QVERIFY2(loaded, qPrintable(e.qml));
    if (rendered.isNull())
        QSKIP("Cannot render the QML window in this environment");
    // The first stop's colour at the centre and the ramp's middle half the
    // extent away from it (the decoded geometry mapped into the path's
    // Shape, which sits at the layer rect)
    const QPoint centre = (d.rect.topLeft() + d.fill.center).toPoint();
    QVERIFY2(channelDistance(rendered.pixel(centre), d.fill.lut.first()) <= 3,
             qPrintable(QColor(rendered.pixel(centre)).name()));
    const QPoint half = centre + QPoint(qRound(d.fill.extent / 2), 0);
    QVERIFY(d.rect.contains(half));
    const QRgb middle = d.fill.lut.at(qRound(0.5 * (d.fill.lut.size() - 1)));
    QVERIFY2(channelDistance(rendered.pixel(half), middle) <= 3,
             qPrintable(u"rendered %1, ramp middle %2"_s.arg(QColor(rendered.pixel(half)).name(),
                                                             QColor(middle).name())));
}

void tst_QtQuickGradientDiamond::similarity_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<double>("softwareMinimum");
    QTest::addColumn<double>("glMinimum");
    for (const Row &row : rows)
        QTest::newRow(row.name) << QString::fromLatin1(row.name) << row.softwareMinimum << row.glMinimum;
}

void tst_QtQuickGradientDiamond::similarity()
{
    QFETCH(QString, name);
    QFETCH(double, softwareMinimum);
    QFETCH(double, glMinimum);
    const double minimum = m_software ? softwareMinimum : glMinimum;

    const QString psd = m_zoo + "/" + name + ".psd";
    const QImage truth = photoshopComposite(psd);
    QVERIFY(!truth.isNull());
    const Export e = exportWith("QtQuick", psd, m_out.filePath(name + "_score"_L1));
    QVERIFY(e.ok);
    bool loaded = false;
    const QImage rendered = render(e.dir + "/MainWindow.ui.qml", truth.size(), &loaded);
    QVERIFY2(loaded, qPrintable(e.qml));
    if (rendered.isNull())
        QSKIP("Cannot render the QML window in this environment");
    if (qEnvironmentVariableIsSet("QTPSD_TEST_DUMP"))
        rendered.save(qEnvironmentVariable("QTPSD_TEST_DUMP") + "/" + name + ".png");

    const double score = compareImages(truth, rendered);
    qInfo().noquote() << "SCORE" << (m_software ? "software" : "gl") << name << QString::number(score, 'f', 2);
    QVERIFY2(score >= minimum,
             qPrintable(u"%1: %2%% is below the floor %3%%"_s.arg(name).arg(score, 0, 'f', 2).arg(minimum, 0, 'f', 2)));
}

QTEST_MAIN(tst_QtQuickGradientDiamond)
#include "tst_psdexporter_qtquick_gradient_diamond.moc"
