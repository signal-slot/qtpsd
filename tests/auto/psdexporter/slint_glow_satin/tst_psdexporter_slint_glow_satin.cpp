// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The Slint exporter draws the centre inner glow and the satin of an opaque
// rectangular image layer with box shadows and linear gradients, and writes no
// image for them. What has no such form stays reported.
//
// zoo() compares FemtoVG renders with the Photoshop-merged Image Data of
// psd-zoo files. The other tests use PsdWriter fixtures, whose merged image is
// a placeholder: they check elements and reports only.

#include "policyfixtures.h"
#include "renderdiff.h"
#include "slintcapture.h"

#include <QtCore/QTemporaryDir>
#include <QtGui/QPainter>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;
namespace PF = PolicyFixtures;
namespace PD = PolicyFixtures::detail;

class tst_PsdExporterSlintGlowSatin : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void zoo_data();
    void zoo();
    void glow_data();
    void glow();
    void satin_data();
    void satin();
    void innerStroke();
};

namespace {

QVariant contour(double middle)
{
    const auto point = [](double h, double v) {
        return PD::var(PD::descriptor("CrPt", { { "Hrzn", h }, { "Vrtc", v } }));
    };
    return PD::var(PD::descriptor("ShpC", {
        { "Nm  ", u"Contour"_s },
        { "Crv ", QVariantList { point(0, 0), point(128, middle), point(255, 255) } },
    }));
}

struct Glow {
    QByteArray source = "SrcC";
    QByteArray mode = "Scrn";
    QColor color = Qt::white;
    double choke = 0;
    double noise = 0;
    double range = 100;
    double contourMiddle = 128;
    QByteArray technique = "SfBL";
};

// Sets members by name: designated initializers need C++20, which MSVC enforces
template <typename T, typename Set>
T with(const Set &set)
{
    T value;
    set(value);
    return value;
}

QVariant innerGlow(const Glow &g)
{
    return PD::var(PD::descriptor("IrGl", {
        { "enab", true },
        { "Md  ", PD::enumValue("BlnM", g.mode) },
        { "Clr ", PD::rgb(g.color) },
        { "Opct", PD::unitFloat("#Prc", 50.0) },
        { "GlwT", PD::enumValue("BETE", g.technique) },
        { "Ckmt", PD::unitFloat("#Pxl", g.choke) },
        { "blur", PD::unitFloat("#Pxl", 20.0) },
        { "Nose", PD::unitFloat("#Prc", g.noise) },
        { "ShdN", PD::unitFloat("#Prc", 0.0) },
        { "TrnS", contour(g.contourMiddle) },
        { "Inpr", PD::unitFloat("#Prc", g.range) },
        { "glwS", PD::enumValue("IGSr", g.source) },
    }));
}

struct Satin {
    QByteArray mode = "Mltp";
    double size = 10;
    double angle = 0;
    double distance = 10;
    bool invert = true;
    double contourMiddle = 128;
};

QVariant satinEffect(const Satin &s)
{
    return PD::var(PD::descriptor("ChFX", {
        { "enab", true },
        { "Md  ", PD::enumValue("BlnM", s.mode) },
        { "Clr ", PD::rgb(Qt::black) },
        { "AntA", true },
        { "Invr", s.invert },
        { "Opct", PD::unitFloat("#Prc", 50.0) },
        { "lagl", PD::unitFloat("#Ang", s.angle) },
        { "Dstn", PD::unitFloat("#Pxl", s.distance) },
        { "blur", PD::unitFloat("#Pxl", s.size) },
        { "MpgS", contour(s.contourMiddle) },
    }));
}

enum class Pixels { Uniform, TwoColors, Hole };

PD::Layer imageLayer(const PD::Items &fx, Pixels pixels = Pixels::Uniform)
{
    auto layer = PD::makeLayer("Subject", PF::FeatureRect, QColor(200, 40, 80),
                               { { "lyid", PD::layerId(PF::FeatureLayerId) }, { "lfx2", PD::effects(fx) } });
    const qsizetype count = qsizetype(PF::FeatureRect.width()) * PF::FeatureRect.height();
    if (pixels == Pixels::TwoColors) {
        QByteArray red(count, char(200));
        red[0] = char(100);
        layer.channels.setChannelData(QPsdChannelInfo::Red, red);
    } else if (pixels == Pixels::Hole) {
        QByteArray alpha(count, char(255));
        alpha[0] = 0;
        layer.channels.setChannelData(QPsdChannelInfo::TransparencyMask, alpha);
    }
    return layer;
}

struct Exported {
    QString slint;
    QStringList reports; // attributes of the layer "Subject"
    QStringList images;
    QString error;       // of the export or of slint-viewer --check
};

Exported exportLayer(const PD::Layer &layer)
{
    Exported out;
    QTemporaryDir dir;
    const QString psd = PD::write(dir.path(), u"fixture.psd"_s, { PD::pixelLayer(), layer }, PD::mergedImage(), nullptr);
    const auto result = SlintCapture::exportSlint(psd, dir.filePath(u"export"_s));
    QFile file(dir.filePath(u"export/MainWindow.slint"_s));
    if (!result.ok || !file.open(QIODevice::ReadOnly)) {
        out.error = u"export failed: "_s + result.error;
        return out;
    }
    out.slint = QString::fromUtf8(file.readAll());
    out.images = result.images;
    for (const auto &u : result.report) {
        if (u.layerName == "Subject"_L1)
            out.reports.append(u.attribute);
    }
    out.reports.sort();
    if (const QString viewer = SlintCapture::viewerPath(); !viewer.isEmpty()) {
        QProcess check;
        check.start(viewer, { u"--check"_s, file.fileName() });
        if (!check.waitForFinished() || check.exitCode() != 0)
            out.error = QString::fromUtf8(check.readAllStandardError());
    }
    return out;
}

// The value of a property of the first element that has it
QString value(const QString &slint, const QString &property)
{
    const QRegularExpression re(u"(?<![\\w-])%1: ([^;]+);"_s.arg(property));
    return re.match(slint).captured(1);
}

const QStringList onlyLayerImages { u"images/policy_pixel.png"_s, u"images/subject.png"_s };

} // namespace

void tst_PsdExporterSlintGlowSatin::initTestCase()
{
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
}

void tst_PsdExporterSlintGlowSatin::zoo_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");   // of the similarity score
    QTest::addColumn<int>("maxDiff");    // of any colour channel, outside of corner
    QTest::addColumn<QSize>("corner");   // approximate cells in the corners of the canvas
    QTest::addColumn<int>("cornerDiff"); // the same within them
    QTest::addColumn<QStringList>("reports");

    QTest::newRow("inner_glow_center") << u"effect/inner_glow_center.psd"_s << 99.50 << 8 << QSize() << 8 << QStringList();
    // strips of 10 + 14 and 4 + 14 pixels
    QTest::newRow("satin") << u"effect/satin.psd"_s << 99.50 << 4 << QSize(24, 18) << 30 << QStringList { u"Satin: satin effect corners"_s };
    QTest::newRow("blend_interior_effects") << u"blend_mode/blend_interior_effects.psd"_s << 99.50 << 5 << QSize() << 5 << QStringList();
}

void tst_PsdExporterSlintGlowSatin::zoo()
{
    QFETCH(QString, file);
    QFETCH(double, floor);
    QFETCH(int, maxDiff);
    QFETCH(QSize, corner);
    QFETCH(int, cornerDiff);
    QFETCH(QStringList, reports);

    const QString psd = QStringLiteral(PSD_ZOO_DIR) + u'/' + file;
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

    const QImage render(dir.filePath(u"render.png"_s));
    QCOMPARE(render.size(), truth.size());
    const int whole = RenderDiff::maxChannelDiff(truth, render, false);
    QImage a = truth.convertToFormat(QImage::Format_RGB32);
    QImage b = render.convertToFormat(QImage::Format_RGB32);
    for (QImage *image : { &a, &b }) {
        QPainter painter(image);
        for (const int x : { 0, image->width() - corner.width() }) {
            for (const int y : { 0, image->height() - corner.height() })
                painter.fillRect(QRect(QPoint(x, y), corner), Qt::black);
        }
    }
    const int diff = RenderDiff::maxChannelDiff(a, b, false);
    if (qEnvironmentVariableIsSet("QTPSD_SLINT_REPORT")) {
        fprintf(stderr, "SCORE\t%s\t%.2f\tmax %d\twith corners %d\n", qPrintable(file), s.score, diff, whole);
        return;
    }
    QVERIFY2(s.score >= floor, qPrintable(u"score %1 < floor %2"_s.arg(s.score).arg(floor)));
    QVERIFY2(diff <= maxDiff, qPrintable(u"channel difference %1 > %2"_s.arg(diff).arg(maxDiff)));
    QVERIFY2(whole <= cornerDiff, qPrintable(u"channel difference with corners %1 > %2"_s.arg(whole).arg(cornerDiff)));
}

void tst_PsdExporterSlintGlowSatin::glow_data()
{
    QTest::addColumn<Glow>("glow");
    QTest::addColumn<Pixels>("pixels");
    QTest::addColumn<QString>("color"); // of the shadow; empty: not drawn
    QTest::addColumn<QStringList>("reports");

    const QStringList none;
    const QStringList whole { u"inner glow effect"_s };
    const auto uniform = Pixels::Uniform;
    QTest::newRow("white Screen") << Glow {} << uniform << u"#ffffff80"_s << none;
    QTest::newRow("white Screen, two colours") << Glow {} << Pixels::TwoColors << u"#ffffff80"_s << none;
    QTest::newRow("Normal, two colours") << with<Glow>([](auto &g) { g.mode = "Nrml"; g.color = Qt::yellow; }) << Pixels::TwoColors << u"#ffff0080"_s << none;
    // Screen and Multiply of (255, 255, 0) and Darken of (100, 100, 100) with (200, 40, 80)
    QTest::newRow("yellow Screen") << with<Glow>([](auto &g) { g.color = Qt::yellow; }) << uniform << u"#ffff5080"_s << none;
    QTest::newRow("yellow Multiply") << with<Glow>([](auto &g) { g.mode = "Mltp"; g.color = Qt::yellow; }) << uniform << u"#c8280080"_s << none;
    QTest::newRow("grey Darken") << with<Glow>([](auto &g) { g.mode = "Drkn"; g.color = QColor(100, 100, 100); }) << uniform << u"#64285080"_s << none;
    // Without a form
    QTest::newRow("yellow Screen, two colours") << with<Glow>([](auto &g) { g.color = Qt::yellow; }) << Pixels::TwoColors << QString() << whole;
    QTest::newRow("Hue") << with<Glow>([](auto &g) { g.mode = "H   "; g.color = Qt::yellow; }) << uniform << QString() << whole;
    QTest::newRow("hole") << Glow {} << Pixels::Hole << QString() << whole;
    QTest::newRow("choke") << with<Glow>([](auto &g) { g.choke = 20; }) << uniform << QString() << whole;
    QTest::newRow("noise") << with<Glow>([](auto &g) { g.noise = 20; }) << uniform << QString() << whole;
    QTest::newRow("range") << with<Glow>([](auto &g) { g.range = 50; }) << uniform << QString() << whole;
    QTest::newRow("contour") << with<Glow>([](auto &g) { g.contourMiddle = 200; }) << uniform << QString() << whole;
    QTest::newRow("Precise") << with<Glow>([](auto &g) { g.technique = "PrBL"; }) << uniform << QString() << whole;
    // The glow from the edge has the same conditions; choke, range and noise
    // are approximate or left out, and reported
    QTest::newRow("edge") << with<Glow>([](auto &g) { g.source = "SrcE"; }) << uniform << u"#ffffff80"_s << none;
    QTest::newRow("edge, grey Darken") << with<Glow>([](auto &g) { g.source = "SrcE"; g.mode = "Drkn"; g.color = QColor(100, 100, 100); }) << uniform << u"#64285080"_s << none;
    QTest::newRow("edge, yellow Screen, two colours") << with<Glow>([](auto &g) { g.source = "SrcE"; g.color = Qt::yellow; }) << Pixels::TwoColors << QString() << whole;
    QTest::newRow("edge, choke, noise and range") << with<Glow>([](auto &g) { g.source = "SrcE"; g.choke = 20; g.noise = 20; g.range = 50; }) << uniform << u"#ffffff80"_s
        << QStringList { u"inner glow effect choke"_s, u"inner glow effect noise"_s, u"inner glow effect range"_s };
}

void tst_PsdExporterSlintGlowSatin::glow()
{
    QFETCH(Glow, glow);
    QFETCH(Pixels, pixels);
    QFETCH(QString, color);
    QFETCH(QStringList, reports);

    const Exported e = exportLayer(imageLayer({ { "IrGl", innerGlow(glow) } }, pixels));
    QVERIFY2(e.error.isEmpty(), qPrintable(e.error));
    QCOMPARE(e.reports, reports);
    QCOMPARE(e.images, onlyLayerImages);
    const bool center = glow.source == "SrcC";
    QCOMPARE(value(e.slint, u"drop-shadow-color"_s), center ? color : QString());
    QCOMPARE(value(e.slint, u"inner-shadow-color"_s), center ? QString() : color);
    if (!color.isEmpty() && reports.isEmpty()) {
        // 0.8165 * 20, over the image
        const QString blur = center ? u"drop-shadow-blur"_s : u"inner-shadow-blur"_s;
        QCOMPARE(value(e.slint, blur), u"16.33px"_s);
        QVERIFY(e.slint.indexOf(blur) > e.slint.lastIndexOf("Image {"_L1));
    }
}

void tst_PsdExporterSlintGlowSatin::satin_data()
{
    QTest::addColumn<Satin>("satin");
    QTest::addColumn<Pixels>("pixels");
    QTest::addColumn<QString>("middle"); // colour of the middle; empty: not drawn
    QTest::addColumn<int>("gradients");
    QTest::addColumn<int>("casters");
    QTest::addColumn<QStringList>("reports");

    const QStringList whole { u"satin effect"_s };
    const QStringList corners { u"satin effect corners"_s };
    const auto uniform = Pixels::Uniform;
    // Half of (200, 40, 80) in the middle, all of it where the strength is 1
    QTest::newRow("horizontal") << Satin {} << uniform << u"#641428"_s << 2 << 8 << corners;
    QTest::newRow("vertical") << with<Satin>([](auto &s) { s.angle = 90; }) << uniform << u"#641428"_s << 2 << 8 << corners;
    // Two of the corners are split into quarters
    QTest::newRow("diagonal") << with<Satin>([](auto &s) { s.angle = 45; }) << uniform << u"#641428"_s << 4 << 20 << corners;
    QTest::newRow("not inverted") << with<Satin>([](auto &s) { s.invert = false; }) << uniform << u"#c82850"_s << 2 << 8 << corners;
    QTest::newRow("no distance") << with<Satin>([](auto &s) { s.distance = 0; }) << uniform << u"#641428"_s << 0 << 0 << QStringList();
    QTest::newRow("two strips wide") << with<Satin>([](auto &s) { s.size = 40; }) << uniform << u"#641428"_s << 2 << 8 << corners;
    // Without a form
    QTest::newRow("too small") << with<Satin>([](auto &s) { s.size = 41; }) << uniform << QString() << 0 << 0 << whole;
    QTest::newRow("two colours") << Satin {} << Pixels::TwoColors << QString() << 0 << 0 << whole;
    QTest::newRow("hole") << Satin {} << Pixels::Hole << QString() << 0 << 0 << whole;
    QTest::newRow("contour") << with<Satin>([](auto &s) { s.contourMiddle = 200; }) << uniform << QString() << 0 << 0 << whole;
    QTest::newRow("Hue") << with<Satin>([](auto &s) { s.mode = "H   "; }) << uniform << QString() << 0 << 0 << whole;
}

void tst_PsdExporterSlintGlowSatin::satin()
{
    QFETCH(Satin, satin);
    QFETCH(Pixels, pixels);
    QFETCH(QString, middle);
    QFETCH(int, gradients);
    QFETCH(int, casters);
    QFETCH(QStringList, reports);

    const Exported e = exportLayer(imageLayer({ { "ChFX", satinEffect(satin) } }, pixels));
    QVERIFY2(e.error.isEmpty(), qPrintable(e.error));
    QCOMPARE(e.reports, reports);
    QCOMPARE(e.images, onlyLayerImages);
    QCOMPARE(e.slint.count("@linear-gradient("_L1), gradients);
    QCOMPARE(e.slint.count("drop-shadow-color"_L1), casters);
    const QString over = e.slint.mid(e.slint.lastIndexOf("Image {"_L1));
    QCOMPARE(value(over, u"background"_s), middle);
}

// The exporter shows the image inside an inner stroke. The effects still start
// at the edge of the layer and are clipped to the visible part, the glow on top
void tst_PsdExporterSlintGlowSatin::innerStroke()
{
    auto stroke = PD::stroke(Qt::red, 4).value<QPsdDescriptor>();
    auto data = stroke.data();
    data.insert("Styl", PD::enumValue("FStl", "InsF"));
    stroke.setData(data);
    const Exported e = exportLayer(imageLayer({ { "IrGl", innerGlow({}) }, { "ChFX", satinEffect({}) },
                                                { "FrFX", PD::var(stroke) } }));
    QVERIFY2(e.error.isEmpty(), qPrintable(e.error));
    QCOMPARE(e.reports, QStringList { u"satin effect corners"_s });
    const QString over = e.slint.mid(e.slint.lastIndexOf("Image {"_L1));
    QCOMPARE(over.count("width: parent.width - 8px;"_L1), 2);
    QCOMPARE(over.count("width: parent.width + 8px;"_L1), 2);
    QVERIFY(over.indexOf("#ffffff80"_L1) > over.lastIndexOf("@linear-gradient("_L1));
}

QTEST_MAIN(tst_PsdExporterSlintGlowSatin)
#include "tst_psdexporter_slint_glow_satin.moc"
