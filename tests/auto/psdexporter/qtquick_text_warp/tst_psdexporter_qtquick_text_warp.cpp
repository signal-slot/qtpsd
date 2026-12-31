// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdGui/QPsdTextWarp>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QHash>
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

// The QtQuick export of Photoshop's Warp Text, over the 17 Photoshop-authored
// psd-zoo files text_warp/*.psd. A warp that QPsdTextWarp has the geometry
// of is drawn at runtime: the layer stays a live Text and a ShaderEffect,
// the layer.effect of that Text, bends its layer texture on a GridMesh in
// the vertex stage (textwarp.vert.qsb). The tests check, per file,
//  - that the Text is exported with that effect, that the effect carries the
//    geometry qtpsd decodes from the file (horizontal distortion and the 16
//    control points of QPsdTextWarp), that no image is written for the text
//    and that no 'text warp' is reported;
//  - that a warp without geometry (vertical distortion) stays a flat Text
//    and is reported with QPsdTextWarp::unsupportedReason();
//  - that NoGPU, which runs no shader, keeps the flat Text and reports
//    'text warp';
//  - the render against the Photoshop merged composite (Image Data) decoded
//    by qtpsd, with the metric of scripts/measure_exporter_similarity.sh
//    (compareImages is the one of tst_psdexporter_similarity).
//
// The software scene graph (the offscreen platform) runs no ShaderEffect:
// the exported layer.enabled is off there and the text shows flat, so the
// scored test needs a real scene graph, e.g.
//   QT_QPA_PLATFORM=xcb xvfb-run -a tst_psdexporter_qtquick_text_warp
// with Mesa OpenGL, and is skipped on the software backend. The floors are
// the scores measured that way (Mesa llvmpipe) minus 1.5 points; 'before' is
// the score of the flat Text the exporter wrote before the shader.
struct Floor {
    double before;
    double minimum;
};
static const QHash<QString, Floor> &floors()
{
    static const QHash<QString, Floor> table {
        { u"arc"_s, { 66.22, 97.80 } },
        { u"arclower"_s, { 64.52, 97.31 } },
        { u"arcupper"_s, { 60.58, 97.11 } },
        { u"bulge"_s, { 69.41, 97.45 } },
        { u"fish"_s, { 83.78, 95.96 } },
        { u"fisheye"_s, { 71.89, 97.07 } },
        { u"flag"_s, { 77.54, 97.10 } },
        { u"hdistort"_s, { 64.11, 98.12 } },
        { u"inflate"_s, { 65.60, 96.71 } },
        { u"negative"_s, { 49.06, 97.66 } },
        { u"rise"_s, { 59.37, 96.05 } },
        { u"shelllower"_s, { 64.01, 97.82 } },
        { u"shellupper"_s, { 60.81, 97.23 } },
        { u"squeeze"_s, { 72.84, 96.55 } },
        { u"twist"_s, { 75.71, 97.41 } },
        { u"vdistort"_s, { 67.44, 65.94 } },
        { u"wave"_s, { 91.72, 95.83 } },
    };
    return table;
}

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

struct WarpedText {
    QString layerName;
    QPsdTextWarp warp;
    QTransform transform;
};

void collectTexts(const QPsdExporterTreeItemModel &model, const QModelIndex &parent, QList<WarpedText> *out)
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        if (const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(index)))
            out->append({ text->name(), text->textWarp(), text->transform() });
        collectTexts(model, index, out);
    }
}

// The text layers of the file as qtpsd decodes them
QList<WarpedText> decodeTexts(const QString &psd)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QList<WarpedText> result;
    collectTexts(model, {}, &result);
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

// The attributes reported for the layer that begin with "text warp"
QStringList warpReports(const QList<QPsdExporterPlugin::UnsupportedAttribute> &list, const QString &layerName)
{
    QStringList result;
    for (const auto &a : list) {
        if (a.layerName == layerName && a.attribute.startsWith(u"text warp"_s))
            result.append(a.attribute);
    }
    return result;
}

// The numbers of "property vector4d <name>: Qt.vector4d(a, b, c, d)"
QList<double> vector4d(const QString &qml, const QString &name, bool *ok)
{
    const QRegularExpression re(u"property vector4d %1: Qt\\.vector4d\\(([^)]*)\\)"_s.arg(name));
    const auto match = re.match(qml);
    QList<double> values;
    if (match.hasMatch()) {
        for (const QString &part : match.captured(1).split(u','))
            values.append(part.trimmed().toDouble());
    }
    *ok = values.size() == 4;
    return values;
}

// The images the export wrote, relative to dir
QStringList exportedImages(const QString &dir)
{
    return QDir(dir + "/images").entryList(QDir::Files, QDir::Name);
}

} // namespace

class tst_QtQuickTextWarp : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void warpEffect_data() { files(); }
    void warpEffect();
    void noGpuReportsWarp_data() { files(); }
    void noGpuReportsWarp();
    void similarity_data() { files(); }
    void similarity();

private:
    void files();
    bool m_software = false;
};

void tst_QtQuickTextWarp::files()
{
    QTest::addColumn<QString>("psd");
    const QDir dir(QStringLiteral(PSD_ZOO_DIR "/text_warp"));
    const QStringList names = dir.entryList({ u"*.psd"_s }, QDir::Files, QDir::Name);
    for (const QString &name : names)
        QTest::newRow(qPrintable(QFileInfo(name).completeBaseName())) << dir.filePath(name);
}

void tst_QtQuickTextWarp::initTestCase()
{
    const QDir dir(QStringLiteral(PSD_ZOO_DIR "/text_warp"));
    if (!dir.exists(u"arc.psd"_s))
        QSKIP("psd-zoo submodule is not checked out");
    // Every file of the directory is scored, and nothing else is
    QCOMPARE(dir.entryList({ u"*.psd"_s }, QDir::Files).size(), 17);
    QCOMPARE(floors().size(), 17);
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));

    // The platform plugin picks the software backend when it has no GL, but
    // only once a window exists, so create one before asking.
    { QQuickWindow probe; }
    m_software = QQuickWindow::sceneGraphBackend() == "software"_L1
        || qEnvironmentVariable("QT_QUICK_BACKEND") == "software"_L1;
}

// A supported warp is a live Text bent by the shader, without an image and
// without a report; an unsupported one is a flat Text and its reason is
// reported
void tst_QtQuickTextWarp::warpEffect()
{
    QFETCH(QString, psd);
    const QList<WarpedText> texts = decodeTexts(psd);
    QCOMPARE(texts.size(), 1);
    const WarpedText &text = texts.first();
    // Photoshop stored a warp in every one of these files
    QVERIFY(!text.warp.isNull());

    // What the same document writes when it runs no shader (NoGPU): the
    // images of the layers that are images
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString flatDir = out.filePath(u"flat"_s);
    QVERIFY(exportQtQuick(psd, flatDir, nullptr, 0 /* NoGPU */));

    const QString dir = out.filePath(u"warp"_s);
    QList<QPsdExporterPlugin::UnsupportedAttribute> unsupported;
    QVERIFY(exportQtQuick(psd, dir, &unsupported));
    const QString qml = readFile(dir + "/MainWindow.ui.qml");
    QVERIFY(!qml.isEmpty());

    // The text stays one live Text with its string
    QCOMPARE(qml.count(QRegularExpression(u"\\bText \\{"_s)), 1);
    QVERIFY(qml.contains(QRegularExpression(u"\\n\\s*text: \"[^\"]+\"\\n"_s)));

    // No image of the text: the export writes the same images, pixel for
    // pixel, as the export that leaves the warp out, none named after the
    // text layer and no merged or baked one
    const QStringList images = exportedImages(dir);
    QCOMPARE(images, exportedImages(flatDir));
    for (const QString &name : images) {
        QVERIFY2(!name.contains(u"baked"_s) && !name.startsWith(u"merged"_s), qPrintable(name));
        QVERIFY2(!name.contains(text.layerName.toLower().replace(u' ', u'_')), qPrintable(name));
        QCOMPARE(QImage(dir + "/images/" + name), QImage(flatDir + "/images/" + name));
    }
    QCOMPARE(qml.count(QRegularExpression(u"\\bImage \\{"_s)), images.size());

    if (!text.warp.isSupported()) {
        // Left out and reported with the reason the geometry class gives
        QVERIFY(!text.warp.unsupportedReason().isEmpty());
        QCOMPARE(warpReports(unsupported, text.layerName), QStringList { text.warp.unsupportedReason() });
        QVERIFY(!qml.contains(u"textwarp"_s));
        QVERIFY(!qml.contains(u"ShaderEffect"_s));
        QVERIFY(!QFileInfo::exists(dir + "/textwarp.vert.qsb"));
        QVERIFY(!QFileInfo::exists(dir + "/textwarp.frag.qsb"));
        return;
    }

    // Drawn, so not reported
    QCOMPARE(warpReports(unsupported, text.layerName), QStringList {});

    // The Text carries the effect: a ShaderEffect on a GridMesh with the
    // two stages, shipped with the export, fed by a layer large enough for
    // the bent glyphs and switched off on the software scene graph
    const QRegularExpression textWithEffect(
        u"\\bText \\{\\n(?:(?!\\n    \\}\\n)[\\s\\S])*?\\n\\s*layer\\.effect: ShaderEffect \\{\\n([\\s\\S]*?)\\n        \\}\\n"_s);
    const auto match = textWithEffect.match(qml);
    QVERIFY2(match.hasMatch(), qPrintable(qml));
    const QString effect = match.captured(1);
    QVERIFY(effect.contains(u"vertexShader: \"textwarp.vert.qsb\""_s));
    QVERIFY(effect.contains(u"fragmentShader: \"textwarp.frag.qsb\""_s));
    QVERIFY(effect.contains(QRegularExpression(u"mesh: GridMesh \\{\\n\\s*resolution: Qt\\.size\\(\\d+, \\d+\\)"_s)));
    QCOMPARE(qml.count(u"ShaderEffect {"_s), 1);
    QVERIFY(qml.contains(u"layer.enabled: GraphicsInfo.api !== GraphicsInfo.Software"_s));
    QVERIFY(QFileInfo(dir + "/textwarp.vert.qsb").size() > 0);
    QVERIFY(QFileInfo(dir + "/textwarp.frag.qsb").size() > 0);

    // The geometry is the one qtpsd decodes from the file: the horizontal
    // distortion, and the 16 control points of QPsdTextWarp moved into the
    // Text (a translation: these texts are neither rotated nor scaled)
    const QRegularExpression distortion(u"property real hDistortion: ([-0-9.e]+)"_s);
    const auto distortionMatch = distortion.match(effect);
    QVERIFY(distortionMatch.hasMatch());
    QCOMPARE(distortionMatch.captured(1).toDouble(), text.warp.horizontalDistortion() / 100.0);

    const QList<QPointF> expected = text.warp.controlPoints();
    QCOMPARE(expected.size(), 16);
    QList<QPointF> points;
    for (int j = 0; j < 4; ++j) {
        for (const QString &half : { u"ab"_s, u"cd"_s }) {
            bool ok = false;
            const QList<double> v = vector4d(effect, u"row%1%2"_s.arg(j).arg(half), &ok);
            QVERIFY(ok);
            points << QPointF(v.at(0), v.at(1)) << QPointF(v.at(2), v.at(3));
        }
    }
    const QPointF offset = points.first() - text.transform.map(expected.first());
    for (int i = 0; i < 16; ++i) {
        const QPointF want = text.transform.map(expected.at(i)) + offset;
        QVERIFY2(qAbs(points.at(i).x() - want.x()) <= 0.002 && qAbs(points.at(i).y() - want.y()) <= 0.002,
                 qPrintable(u"control point %1: %2,%3 instead of %4,%5"_s.arg(i)
                     .arg(points.at(i).x()).arg(points.at(i).y()).arg(want.x()).arg(want.y())));
    }

    // The box the patch maps has the size of the text box of the file, and
    // the layer texture (layer.sourceRect, repeated for the shader) holds
    // both the unwarped box and every control point of the warped one
    bool ok = false;
    const QList<double> box = vector4d(effect, u"box"_s, &ok);
    QVERIFY(ok);
    const QRectF fileBox = text.transform.mapRect(text.warp.box());
    QVERIFY(qAbs(box.at(2) - fileBox.width()) <= 0.002);
    QVERIFY(qAbs(box.at(3) - fileBox.height()) <= 0.002);
    const QList<double> source = vector4d(effect, u"sourceRect"_s, &ok);
    QVERIFY(ok);
    const QRectF sourceRect(source.at(0), source.at(1), source.at(2), source.at(3));
    QVERIFY(qml.contains(u"layer.sourceRect: Qt.rect(%1, %2, %3, %4)"_s
        .arg(source.at(0)).arg(source.at(1)).arg(source.at(2)).arg(source.at(3))));
    QVERIFY(sourceRect.contains(QRectF(box.at(0), box.at(1), box.at(2), box.at(3))));
    for (const QPointF &corner : { points.at(0), points.at(3), points.at(12), points.at(15) })
        QVERIFY2(sourceRect.contains(corner), qPrintable(u"%1,%2"_s.arg(corner.x()).arg(corner.y())));
}

// NoGPU (and Qt for MCUs) run no shader: the warp is left out and reported
void tst_QtQuickTextWarp::noGpuReportsWarp()
{
    QFETCH(QString, psd);
    const QList<WarpedText> texts = decodeTexts(psd);
    QCOMPARE(texts.size(), 1);
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = out.filePath(u"nogpu"_s);
    QList<QPsdExporterPlugin::UnsupportedAttribute> unsupported;
    QVERIFY(exportQtQuick(psd, dir, &unsupported, 0 /* NoGPU */));
    const QString qml = readFile(dir + "/MainWindow.ui.qml");
    QVERIFY(!qml.isEmpty());
    QCOMPARE(qml.count(QRegularExpression(u"\\bText \\{"_s)), 1);
    QVERIFY(!qml.contains(u"textwarp"_s));
    QVERIFY(!qml.contains(u"ShaderEffect"_s));
    QVERIFY(!QFileInfo::exists(dir + "/textwarp.vert.qsb"));
    QVERIFY(!QFileInfo::exists(dir + "/textwarp.frag.qsb"));
    QCOMPARE(warpReports(unsupported, texts.first().layerName), QStringList { u"text warp"_s });
}

void tst_QtQuickTextWarp::similarity()
{
    QFETCH(QString, psd);
    if (m_software)
        QSKIP("The software scene graph runs no ShaderEffect; run with QT_QPA_PLATFORM=xcb under xvfb-run");
    const QString name = QFileInfo(psd).completeBaseName();
    QVERIFY(floors().contains(name));
    const Floor floor = floors().value(name);

    // Photoshop's merged composite, decoded by qtpsd
    QPsdParser parser;
    parser.load(psd);
    const auto imageData = parser.imageData();
    QVERIFY(imageData.width() > 0 && imageData.height() > 0);
    const QImage truth = QtPsdGui::imageDataToImage(imageData, parser.fileHeader(),
                                                    parser.colorModeData(), parser.iccProfile());
    QVERIFY(!truth.isNull());

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = out.filePath(name);
    QVERIFY(exportQtQuick(psd, dir));

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(dir + "/MainWindow.ui.qml"));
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
        rendered.save(qEnvironmentVariable("QTPSD_TEST_DUMP") + u"/"_s + name + u".png"_s);

    const double score = compareImages(truth, rendered);
    qInfo().noquote() << "SCORE gl" << name << QString::number(score, 'f', 2);
    QVERIFY2(score >= floor.minimum,
             qPrintable(u"%1: %2%% is below the floor %3%%"_s.arg(name).arg(score, 0, 'f', 2).arg(floor.minimum, 0, 'f', 2)));
    // Never below the flat Text of before the shader (0.05: the tolerance
    // of the measuring script's --compare)
    QVERIFY2(score >= floor.before - 0.05,
             qPrintable(u"%1: %2%% is below the flat text's %3%%"_s.arg(name).arg(score, 0, 'f', 2).arg(floor.before, 0, 'f', 2)));
}

QTEST_MAIN(tst_QtQuickTextWarp)
#include "tst_psdexporter_qtquick_text_warp.moc"
