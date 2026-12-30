// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The Slint exporter draws the drop shadow, outer glow, inner shadow and
// edge inner glow of an image layer whose pixels are an opaque rectangle with
// drop-shadow-* and inner-shadow-* of Rectangles, and no longer reports them.
// Other alpha shapes, and blend modes with no Normal form, stay reported.
//
// zoo() compares FemtoVG renders with the Photoshop-merged Image Data of
// psd-zoo files. The other tests use PsdWriter fixtures, whose merged image is
// a placeholder: they check elements and reports only.

#include "policyfixtures.h"
#include "renderdiff.h"
#include "slintcapture.h"

#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;
namespace PF = PolicyFixtures;
namespace PD = PolicyFixtures::detail;

class tst_PsdExporterSlintImageShadows : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void zoo_data();
    void zoo();
    void properties();
    void alphaShape_data();
    void alphaShape();
    void screenGlow_data();
    void screenGlow();
    void innerStroke();
    void exportedId_data();
    void exportedId();
    void componentSource_data();
    void componentSource();
};

namespace {

QVariant contour(double middle = 128)
{
    const auto point = [](double h, double v) {
        return PD::var(PD::descriptor("CrPt", { { "Hrzn", h }, { "Vrtc", v } }));
    };
    return PD::var(PD::descriptor("ShpC", {
        { "Nm  ", u"Contour"_s },
        { "Crv ", QVariantList { point(0, 0), point(128, middle), point(255, 255) } },
    }));
}

// A drop shadow (DrSh) or inner shadow (IrSh): Multiply, size 10, distance 10
// with the light from above
QVariant shadow(const QByteArray &key, const QColor &color = Qt::black, double choke = 0, double noise = 0,
                double contourMiddle = 128)
{
    return PD::var(PD::descriptor(key, {
        { "enab", true },
        { "Md  ", PD::enumValue("BlnM", "Mltp") },
        { "Clr ", PD::rgb(color) },
        { "Opct", PD::unitFloat("#Prc", 50.0) },
        { "uglg", false },
        { "lagl", PD::unitFloat("#Ang", 90.0) },
        { "Dstn", PD::unitFloat("#Pxl", 10.0) },
        { "Ckmt", PD::unitFloat("#Pxl", choke) },
        { "blur", PD::unitFloat("#Pxl", 10.0) },
        { "Nose", PD::unitFloat("#Prc", noise) },
        { "TrnS", contour(contourMiddle) },
        { "layerConceals", true },
    }));
}

// A white Screen glow of size 10
QVariant glow(const QByteArray &key, double range = 100, const QByteArray &source = "SrcE",
              const QColor &color = Qt::white)
{
    return PD::var(PD::descriptor(key, {
        { "enab", true },
        { "Md  ", PD::enumValue("BlnM", "Scrn") },
        { "Clr ", PD::rgb(color) },
        { "Opct", PD::unitFloat("#Prc", 50.0) },
        { "GlwT", PD::enumValue("BETE", "SfBL") },
        { "Ckmt", PD::unitFloat("#Pxl", 0.0) },
        { "blur", PD::unitFloat("#Pxl", 10.0) },
        { "Nose", PD::unitFloat("#Prc", 0.0) },
        { "ShdN", PD::unitFloat("#Prc", 0.0) },
        { "TrnS", contour() },
        { "Inpr", PD::unitFloat("#Prc", range) },
        { "glwS", PD::enumValue("IGSr", source) },
    }));
}

PD::Items allEffects()
{
    return { { "DrSh", shadow("DrSh") }, { "OrGl", glow("OrGl") }, { "IrSh", shadow("IrSh") }, { "IrGl", glow("IrGl") } };
}

PD::Layer imageLayer(const PD::Items &fx)
{
    return PD::makeLayer("Subject", PF::FeatureRect, QColor(200, 40, 40),
                         { { "lyid", PD::layerId(PF::FeatureLayerId) }, { "lfx2", PD::effects(fx) } });
}

struct Exported {
    QString slint;
    QStringList reports; // attributes of the layer "Subject"
};

bool exportLayers(const QList<PD::Layer> &layers, Exported *out)
{
    QTemporaryDir dir;
    const QString psd = PD::write(dir.path(), u"fixture.psd"_s, layers, PD::mergedImage(), nullptr);
    const auto result = SlintCapture::exportSlint(psd, dir.filePath(u"export"_s));
    QFile file(dir.filePath(u"export/MainWindow.slint"_s));
    if (!result.ok || !file.open(QIODevice::ReadOnly))
        return false;
    out->slint = QString::fromUtf8(file.readAll());
    for (const auto &u : result.report) {
        if (u.layerName == "Subject"_L1)
            out->reports.append(u.attribute);
    }
    out->reports.sort();
    return true;
}

// The value of a property of the first element that has it
QString value(const QString &slint, const QString &property)
{
    const QRegularExpression re(u"(?<![\\w-])%1: ([^;]+);"_s.arg(property));
    return re.match(slint).captured(1);
}

const QStringList allNames { u"drop shadow effect"_s, u"inner glow effect"_s,
                             u"inner shadow effect"_s, u"outer glow effect"_s };

} // namespace

void tst_PsdExporterSlintImageShadows::initTestCase()
{
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
}

void tst_PsdExporterSlintImageShadows::zoo_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");   // of the similarity score
    QTest::addColumn<int>("maxDiff");    // of any colour channel, 255: not checked
    QTest::addColumn<QStringList>("reports");

    const QStringList none;
    // Comments: the score before the shadows were drawn, then the measured
    // score and channel difference (slint-viewer 1.19.1, FemtoVG). What is left
    // of the difference: the Screen glow over the drop shadow in combined_3,
    // the 12 pixels at the rounded corners of the stroke in multiple_effects,
    // the centre glow in inner_glow_center. Where the layer covers the canvas or the glow is
    // Screen on white, Photoshop shows no effect and neither may the export.
    QTest::newRow("drop_shadow") << u"drop_shadow.psd"_s << 99.50 << 12 << none; // 94.76 -> 100.00, 7
    QTest::newRow("drop_shadow_knockout") << u"drop_shadow_knockout.psd"_s << 99.50 << 8 << none; // 91.62 -> 100.00, 3
    QTest::newRow("drop_shadow_spread") << u"drop_shadow_spread.psd"_s << 99.50 << 2 << none; // 100.00 -> 100.00, 0
    QTest::newRow("drop_shadow_noise") << u"drop_shadow_noise.psd"_s << 99.50 << 2 << QStringList { u"Noise: drop shadow effect noise"_s }; // 100.00 -> 100.00, 0
    QTest::newRow("global_light") << u"global_light.psd"_s << 99.50 << 2 << none; // 100.00 -> 100.00, 0
    QTest::newRow("scaled") << u"scaled.psd"_s << 99.50 << 12 << none; // 94.76 -> 100.00, 7
    QTest::newRow("multiple_effects") << u"multiple_effects.psd"_s << 99.50 << 255 << none; // 21.62 -> 100.00 (97.00 without the drop shadow), 211
    QTest::newRow("combined_3") << u"combined_3.psd"_s << 97.13 << 255 << QStringList { u"Multi Effects: outer glow effect"_s }; // 94.11 -> 97.63, 45
    QTest::newRow("multiple_styled_layers") << u"multiple_styled_layers.psd"_s << 99.50 << 9 << none; // 96.87 -> 100.00, 4
    QTest::newRow("inner_shadow") << u"inner_shadow.psd"_s << 99.50 << 10 << none; // 94.73 -> 100.00, 5
    QTest::newRow("inner_glow") << u"inner_glow.psd"_s << 99.50 << 36 << none; // 93.40 -> 100.00, 31
    QTest::newRow("inner_glow_center") << u"inner_glow_center.psd"_s << 14.80 << 255 << QStringList { u"Inner Glow Center: inner glow effect"_s }; // 15.30 -> 15.30, 164
    QTest::newRow("outer_glow") << u"outer_glow.psd"_s << 99.50 << 2 << none; // 100.00 -> 100.00, 0
    QTest::newRow("outer_glow_spread") << u"outer_glow_spread.psd"_s << 99.50 << 2 << none; // 100.00 -> 100.00, 0
}

void tst_PsdExporterSlintImageShadows::zoo()
{
    QFETCH(QString, file);
    QFETCH(double, floor);
    QFETCH(int, maxDiff);
    QFETCH(QStringList, reports);

    const QString psd = QStringLiteral(PSD_ZOO_DIR) + u"/effect/"_s + file;
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");
    const QString root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    auto s = SlintCapture::exportScore(psd, dir.path());
    QVERIFY2(s.exported, qPrintable(s.log));
    QCOMPARE(s.report, reports);
    const QStringList unallowed = SlintCapture::unallowedImages(psd, s.exportInfo.images);
    QVERIFY2(unallowed.isEmpty(), qPrintable(unallowed.join(u", "_s)));

    const QString reason = SlintCapture::skipReason(root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));
    const QImage truth = SlintCapture::decodeImageData(psd);
    SlintCapture::renderScore(&s, truth, dir.path(), root);
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    const int diff = RenderDiff::maxChannelDiff(truth, QImage(dir.filePath(u"render.png"_s)), false);
    if (qEnvironmentVariableIsSet("QTPSD_SLINT_REPORT")) {
        fprintf(stderr, "SCORE\t%s\t%.2f\t%d\n", qPrintable(file), s.score, diff);
        return;
    }
    QVERIFY2(s.score >= floor, qPrintable(u"score %1 < floor %2"_s.arg(s.score).arg(floor)));
    QVERIFY2(diff <= maxDiff, qPrintable(u"channel difference %1 > %2"_s.arg(diff).arg(maxDiff)));
}

// Size, spread, range and offset as Slint properties
void tst_PsdExporterSlintImageShadows::properties()
{
    Exported e;
    QVERIFY(exportLayers({ PD::pixelLayer(), imageLayer({ { "DrSh", shadow("DrSh", Qt::black, 50) },
                                                          { "IrGl", glow("IrGl", 25) } }) }, &e));
    QCOMPARE(e.reports, QStringList());
    QCOMPARE(value(e.slint, u"drop-shadow-color"_s), u"#00000080"_s);
    QCOMPARE(value(e.slint, u"drop-shadow-offset-x"_s), u"0px"_s);
    QCOMPARE(value(e.slint, u"drop-shadow-offset-y"_s), u"10px"_s);
    // Half of the size spreads, the other half blurs: 0.852 * 5
    QCOMPARE(value(e.slint, u"drop-shadow-spread"_s), u"5px"_s);
    QCOMPARE(value(e.slint, u"drop-shadow-blur"_s), u"4.26px"_s);
    // 10 * (1 - sqrt(0.25)), 0.852 * 10 * 0.25^0.65
    QCOMPARE(value(e.slint, u"inner-shadow-color"_s), u"#ffffff80"_s);
    QCOMPARE(value(e.slint, u"inner-shadow-spread"_s), u"5px"_s);
    QCOMPARE(value(e.slint, u"inner-shadow-blur"_s), u"3.46px"_s);
    // Behind the image and on top of it
    const auto image = e.slint.lastIndexOf("Image {"_L1);
    QVERIFY(e.slint.indexOf("drop-shadow-color"_L1) < image);
    QVERIFY(e.slint.indexOf("inner-shadow-color"_L1) > image);

    // What a box shadow lacks is reported, the shadow stays
    QVERIFY(exportLayers({ PD::pixelLayer(), imageLayer({ { "DrSh", shadow("DrSh", Qt::black, 0, 50) },
                                                          { "IrSh", shadow("IrSh", Qt::black, 0, 0, 200) } }) }, &e));
    QCOMPARE(e.reports, QStringList({ u"drop shadow effect noise"_s, u"inner shadow effect contour"_s }));
    QVERIFY(e.slint.contains("drop-shadow-color"_L1));
    QVERIFY(e.slint.contains("inner-shadow-color"_L1));
}

void tst_PsdExporterSlintImageShadows::alphaShape_data()
{
    QTest::addColumn<int>("alpha"); // of one pixel in the top-left corner
    QTest::addColumn<bool>("clipped");
    QTest::addColumn<bool>("drawn");
    QTest::newRow("opaque") << 255 << false << true;
    QTest::newRow("hole") << 0 << false << false;
    QTest::newRow("translucent") << 254 << false << false;
    QTest::newRow("clipped") << 255 << true << false;
}

// Only pixels that are an opaque rectangle have a box shadow
void tst_PsdExporterSlintImageShadows::alphaShape()
{
    QFETCH(int, alpha);
    QFETCH(bool, clipped);
    QFETCH(bool, drawn);

    auto layer = imageLayer(allEffects());
    QByteArray plane(qsizetype(PF::FeatureRect.width()) * PF::FeatureRect.height(), char(255));
    plane[0] = char(alpha);
    layer.channels.setChannelData(QPsdChannelInfo::TransparencyMask, plane);
    if (clipped)
        layer.record.setClipping(QPsdLayerRecord::NonBase);

    Exported e;
    QVERIFY(exportLayers({ PD::pixelLayer(), layer }, &e));
    e.reports.removeAll(u"clipping mask"_s);
    QCOMPARE(e.reports, drawn ? QStringList() : allNames);
    QCOMPARE(e.slint.count("drop-shadow-color"_L1), drawn ? 2 : 0);
    QCOMPARE(e.slint.count("inner-shadow-color"_L1), drawn ? 2 : 0);
    QVERIFY(e.slint.contains("images/subject.png"_L1));
}

void tst_PsdExporterSlintImageShadows::screenGlow_data()
{
    QTest::addColumn<QByteArray>("key");
    QTest::addColumn<QByteArray>("source");
    QTest::addColumn<bool>("uniform");
    QTest::addColumn<QString>("color"); // empty: reported
    // Screen of yellow over rgb(90, 160, 230) and over rgb(200, 40, 40)
    QTest::newRow("outer") << "OrGl"_ba << "SrcE"_ba << true << u"#ffffe680"_s;
    QTest::newRow("outer, two colours below") << "OrGl"_ba << "SrcE"_ba << false << QString();
    QTest::newRow("inner") << "IrGl"_ba << "SrcE"_ba << true << u"#ffff2880"_s;
    QTest::newRow("inner, centre source") << "IrGl"_ba << "SrcC"_ba << true << QString();
}

// Slint has no Screen: a glow that is not white needs one known colour below
void tst_PsdExporterSlintImageShadows::screenGlow()
{
    QFETCH(QByteArray, key);
    QFETCH(QByteArray, source);
    QFETCH(bool, uniform);
    QFETCH(QString, color);

    auto background = PD::pixelLayer();
    if (!uniform) {
        QByteArray red(qsizetype(PF::CanvasWidth) * PF::CanvasHeight, char(90));
        red[45 * PF::CanvasWidth + 45] = char(91); // within the glow
        background.channels.setChannelData(QPsdChannelInfo::Red, red);
    }
    Exported e;
    QVERIFY(exportLayers({ background, imageLayer({ { key, glow(key, 100, source, Qt::yellow) } }) }, &e));
    const bool inner = key == "IrGl";
    QCOMPARE(value(e.slint, inner ? u"inner-shadow-color"_s : u"drop-shadow-color"_s), color);
    QCOMPARE(e.reports, color.isEmpty()
                            ? QStringList { inner ? u"inner glow effect"_s : u"outer glow effect"_s }
                            : QStringList());
}

// The exporter shows the image inside an inner stroke: the inner shadow still
// starts at the edge of the layer, below the stroke
void tst_PsdExporterSlintImageShadows::innerStroke()
{
    auto stroke = PD::stroke(Qt::red, 4).value<QPsdDescriptor>();
    auto data = stroke.data();
    data.insert("Styl", PD::enumValue("FStl", "InsF"));
    stroke.setData(data);
    Exported e;
    QVERIFY(exportLayers({ PD::pixelLayer(), imageLayer({ { "IrSh", shadow("IrSh") }, { "FrFX", PD::var(stroke) } }) }, &e));
    QCOMPARE(e.reports, QStringList());
    QCOMPARE(value(e.slint, u"border-width"_s), u"4px"_s);
    QCOMPARE(value(e.slint, u"inner-shadow-spread"_s), u"-4px"_s);
    const QString onTop = e.slint.mid(e.slint.lastIndexOf("Rectangle {"_L1));
    QCOMPARE(value(onTop, u"x"_s), u"4px"_s);
    QCOMPARE(value(onTop, u"width"_s), u"parent.width - 8px"_s);
}

void tst_PsdExporterSlintImageShadows::exportedId_data()
{
    QTest::addColumn<bool>("overlaid");
    QTest::newRow("shadow") << false;
    // A translucent overlay is a second Image inside the layer's own
    QTest::newRow("shadow and colour overlay") << true;
}

// An id from an export hint names the whole layer, and its exported size
// resizes the image and its shadow
void tst_PsdExporterSlintImageShadows::exportedId()
{
    QFETCH(bool, overlaid);
    PD::Items fx { { "DrSh", shadow("DrSh") } };
    if (overlaid) {
        fx.append({ "SoFi", PD::var(PD::descriptor("SoFi", {
            { "enab", true },
            { "Md  ", PD::enumValue("BlnM", "Nrml") },
            { "Opct", PD::unitFloat("#Prc", 50.0) },
            { "Clr ", PD::rgb(Qt::green) },
        })) });
    }
    QTemporaryDir dir;
    const QString psd = PD::write(dir.path(), u"fixture.psd"_s,
                                  { PD::pixelLayer(), imageLayer(fx) },
                                  PD::mergedImage(), nullptr);
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(psd);
    const QModelIndex index = model.index(0, 0, {});
    QCOMPARE(model.layerName(index), u"Subject"_s);
    auto hint = model.layerHint(index);
    hint.id = u"subject"_s;
    hint.properties = { u"visible"_s, u"size"_s };
    model.setLayerHint(index, hint);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(QPsdExporterPlugin::plugin("Slint")->exportTo(&model, dir.filePath(u"export"_s), config));
    QFile file(dir.filePath(u"export/MainWindow.slint"_s));
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString slint = QString::fromUtf8(file.readAll());
    QCOMPARE(slint.count("subject := "_L1), 1);
    const QString layer = slint.mid(slint.indexOf("subject := Rectangle {"_L1));
    QCOMPARE(value(layer, u"width"_s), u"root.subject-width"_s);
    QCOMPARE(layer.count(" width: parent.width;"_L1), overlaid ? 3 : 2);
    QCOMPARE(layer.count("colorize:"_L1), overlaid ? 1 : 0);
    const QString viewer = SlintCapture::viewerPath();
    if (viewer.isEmpty())
        QSKIP("slint-viewer not found: syntax not checked");
    QProcess check;
    check.start(viewer, { u"--check"_s, file.fileName() });
    QVERIFY(check.waitForFinished());
    QVERIFY2(check.exitCode() == 0, qPrintable(QString::fromUtf8(check.readAllStandardError())));
}

void tst_PsdExporterSlintImageShadows::componentSource_data()
{
    QTest::addColumn<bool>("shadowed");
    QTest::addColumn<bool>("stroked");
    QTest::newRow("plain") << false << false;
    QTest::newRow("shadow") << true << false;
    QTest::newRow("stroke") << false << true;
    QTest::newRow("shadow and stroke") << true << true;
}

// A Component with another base than a container or button exports the source
// of its image, which the shadows and the stroke put inside Rectangles
void tst_PsdExporterSlintImageShadows::componentSource()
{
    QFETCH(bool, shadowed);
    QFETCH(bool, stroked);

    PD::Items fx;
    if (shadowed)
        fx = allEffects();
    if (stroked)
        fx.append({ "FrFX", PD::stroke(Qt::red, 4) });
    QTemporaryDir dir;
    const QString psd = PD::write(dir.path(), u"fixture.psd"_s, { PD::pixelLayer(), imageLayer(fx) },
                                  PD::mergedImage(), nullptr);
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(psd);
    const QModelIndex index = model.index(0, 0, {});
    QCOMPARE(model.layerName(index), u"Subject"_s);
    auto hint = model.layerHint(index);
    hint.type = QPsdExporterTreeItemModel::ExportHint::Component;
    hint.baseElement = QPsdExporterTreeItemModel::ExportHint::TouchArea;
    hint.componentName = u"Card"_s;
    hint.id = u"card"_s;
    model.setLayerHint(index, hint);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(QPsdExporterPlugin::plugin("Slint")->exportTo(&model, dir.filePath(u"export"_s), config));

    QFile card(dir.filePath(u"export/Card.slint"_s));
    QVERIFY(card.open(QIODevice::ReadOnly));
    const QString component = QString::fromUtf8(card.readAll());
    QCOMPARE(component.contains("drop-shadow-color"_L1), shadowed);
    QCOMPARE(component.contains("border-width"_L1), stroked);
    QFile file(dir.filePath(u"export/MainWindow.slint"_s));
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString slint = QString::fromUtf8(file.readAll());
    QVERIFY2(slint.contains("in-out property<image> card-source: @image-url(\"images/subject.png\");"_L1),
             qPrintable(slint));
    const QString viewer = SlintCapture::viewerPath();
    if (viewer.isEmpty())
        QSKIP("slint-viewer not found: syntax not checked");
    QProcess check;
    check.start(viewer, { u"--check"_s, file.fileName() });
    QVERIFY(check.waitForFinished());
    QVERIFY2(check.exitCode() == 0, qPrintable(QString::fromUtf8(check.readAllStandardError())));
}

QTEST_MAIN(tst_PsdExporterSlintImageShadows)
#include "tst_psdexporter_slint_image_shadows.moc"
