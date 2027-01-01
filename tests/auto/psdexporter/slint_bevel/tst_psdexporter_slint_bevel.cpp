// Copyright (C) 2027 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The Slint exporter draws the part of a smooth inner bevel, emboss or pillow
// emboss that lies on an opaque rectangular image layer with four linear
// gradients, and writes no image for it. The corners and the outer half are
// reported, and what has no such form stays reported as a whole.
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

#include <functional>

using namespace Qt::StringLiterals;
namespace PF = PolicyFixtures;
namespace PD = PolicyFixtures::detail;

class tst_PsdExporterSlintBevel : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void zoo_data();
    void zoo();
    void strips();
    void reports_data();
    void reports();
};

namespace {

const QString effect = u"bevel and emboss effect"_s;
const QString corners = u"bevel and emboss effect corners"_s;
const QString outerHalf = u"bevel and emboss effect outer half"_s;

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

// The descriptor of the psd-zoo files (light at 90 and 30 degrees)
struct Bevel {
    bool enabled = true;
    QByteArray style = "InrB";
    QByteArray technique = "SfBL";
    QByteArray direction = "In  ";
    QByteArray highlightMode = "Scrn";
    QColor highlight = Qt::white;
    QByteArray shadowMode = "Mltp";
    QColor shadow = Qt::black;
    bool globalLight = false;
    double angle = 90;
    double altitude = 30;
    double depth = 100;
    double size = 5;
    double soften = 0;
    double glossMiddle = 128;
    bool useContour = false;
    bool useTexture = false;
};

QVariant bevelEffect(const Bevel &b)
{
    return PD::var(PD::descriptor("ebbl", {
        { "enab", b.enabled },
        { "hglM", PD::enumValue("BlnM", b.highlightMode) },
        { "hglC", PD::rgb(b.highlight) },
        { "hglO", PD::unitFloat("#Prc", 75.0) },
        { "sdwM", PD::enumValue("BlnM", b.shadowMode) },
        { "sdwC", PD::rgb(b.shadow) },
        { "sdwO", PD::unitFloat("#Prc", 75.0) },
        { "bvlT", PD::enumValue("bvlT", b.technique) },
        { "bvlS", PD::enumValue("BESl", b.style) },
        { "uglg", b.globalLight },
        { "lagl", PD::unitFloat("#Ang", b.angle) },
        { "Lald", PD::unitFloat("#Ang", b.altitude) },
        { "srgR", PD::unitFloat("#Prc", b.depth) },
        { "blur", PD::unitFloat("#Pxl", b.size) },
        { "bvlD", PD::enumValue("BESs", b.direction) },
        { "TrnS", contour(b.glossMiddle) },
        { "antialiasGloss", false },
        { "Sftn", PD::unitFloat("#Pxl", b.soften) },
        { "useShape", b.useContour },
        { "useTexture", b.useTexture },
    }));
}

PD::Layer imageLayer(const PD::Items &fx)
{
    return PD::makeLayer("Subject", PF::FeatureRect, QColor(200, 40, 80),
                         { { "lyid", PD::layerId(PF::FeatureLayerId) }, { "lfx2", PD::effects(fx) } });
}

PD::Layer bevelLayer(const Bevel &bevel)
{
    return imageLayer({ { "ebbl", bevelEffect(bevel) } });
}

QVariant stroke(const QByteArray &position)
{
    auto descriptor = PD::stroke(Qt::red, 4).value<QPsdDescriptor>();
    auto data = descriptor.data();
    data.insert("Styl", PD::enumValue("FStl", position));
    descriptor.setData(data);
    return PD::var(descriptor);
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

const QStringList onlyLayerImages { u"images/policy_pixel.png"_s, u"images/subject.png"_s };

// The mean difference of the colour channels of two opaque images
double meanChannelDiff(const QImage &truth, const QImage &render)
{
    const QImage a = truth.convertToFormat(QImage::Format_RGB32);
    const QImage b = render.convertToFormat(QImage::Format_RGB32);
    qint64 sum = 0;
    for (int y = 0; y < a.height(); ++y) {
        const auto *p = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const auto *q = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        for (int x = 0; x < a.width(); ++x) {
            sum += qAbs(qRed(p[x]) - qRed(q[x])) + qAbs(qGreen(p[x]) - qGreen(q[x]))
                + qAbs(qBlue(p[x]) - qBlue(q[x]));
        }
    }
    return double(sum) / (3.0 * a.width() * a.height());
}

} // namespace

void tst_PsdExporterSlintBevel::initTestCase()
{
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
}

void tst_PsdExporterSlintBevel::zoo_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QRect>("rect");       // of the layer
    QTest::addColumn<int>("strip");        // pixels; 0: nothing is drawn
    QTest::addColumn<double>("floor");     // of the similarity score
    QTest::addColumn<double>("meanDiff");  // of the whole canvas
    QTest::addColumn<int>("maxDiff");      // outside of the corner cells
    QTest::addColumn<QStringList>("attributes");

    const QRect canvas(0, 0, 200, 200);
    const QStringList inner { corners };
    const QStringList half { corners, outerHalf };
    const QStringList whole { effect };
    // The descriptors of chisel_hard, chisel_soft and texture hold a smooth
    // inner bevel without a texture, whatever the files are called
    QTest::newRow("chisel_hard") << u"bevel/chisel_hard.psd"_s << u"ChiselHard"_s << canvas << 5 << 99.50 << 0.06 << 3 << inner;
    QTest::newRow("chisel_soft") << u"bevel/chisel_soft.psd"_s << u"ChiselSoft"_s << canvas << 5 << 99.50 << 0.06 << 3 << inner;
    QTest::newRow("texture") << u"bevel/texture.psd"_s << u"BevelTexture"_s << canvas << 5 << 99.50 << 0.06 << 3 << inner;
    QTest::newRow("emboss") << u"bevel/emboss.psd"_s << u"Bevel Layer"_s << QRect(50, 50, 200, 100) << 5 << 99.50 << 0.06 << 3 << inner;
    QTest::newRow("emboss_style") << u"bevel/emboss_style.psd"_s << u"Emboss"_s << canvas << 4 << 99.50 << 0.06 << 3 << half;
    QTest::newRow("pillow") << u"bevel/pillow.psd"_s << u"Pillow"_s << canvas << 3 << 99.50 << 0.06 << 3 << half;
    // All of these lie outside of the canvas
    QTest::newRow("outer") << u"bevel/outer.psd"_s << u"OuterBevel"_s << canvas << 0 << 99.50 << 0.06 << 3 << whole;
    QTest::newRow("stroke_emboss") << u"bevel/stroke_emboss.psd"_s << u"StrokeEmboss"_s << canvas << 0 << 99.50 << 0.06 << 3 << whole;
}

void tst_PsdExporterSlintBevel::zoo()
{
    QFETCH(QString, file);
    QFETCH(QString, layer);
    QFETCH(QRect, rect);
    QFETCH(int, strip);
    QFETCH(double, floor);
    QFETCH(double, meanDiff);
    QFETCH(int, maxDiff);
    QFETCH(QStringList, attributes);

    const QString psd = QStringLiteral(PSD_ZOO_DIR) + u'/' + file;
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");
    const QString root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    const bool print = qEnvironmentVariableIsSet("QTPSD_SLINT_REPORT");
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    auto s = SlintCapture::exportScore(psd, dir.path());
    QVERIFY2(s.exported, qPrintable(s.log));
    if (!print) {
        for (QString &attribute : attributes)
            attribute.prepend(layer + u": "_s);
        QCOMPARE(s.report, attributes);
    }
    const QStringList unallowed = SlintCapture::unallowedImages(psd, s.exportInfo.images);
    QVERIFY2(unallowed.isEmpty(), qPrintable(unallowed.join(u", "_s)));
    QFile source(dir.filePath(u"export/MainWindow.slint"_s));
    QVERIFY2(source.open(QIODevice::ReadOnly), qPrintable(source.fileName()));
    const auto gradients = source.readAll().count("@linear-gradient(");

    const QString reason = SlintCapture::skipReason(root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));
    const QImage truth = SlintCapture::decodeImageData(psd);
    SlintCapture::renderScore(&s, truth, dir.path(), root);
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    const QImage render(dir.filePath(u"render.png"_s));
    QCOMPARE(render.size(), truth.size());

    const double mean = meanChannelDiff(truth, render);
    QImage a = truth.convertToFormat(QImage::Format_RGB32);
    QImage b = render.convertToFormat(QImage::Format_RGB32);
    for (QImage *image : { &a, &b }) {
        QPainter painter(image);
        for (const int x : { rect.left(), rect.right() + 1 - strip }) {
            for (const int y : { rect.top(), rect.bottom() + 1 - strip })
                painter.fillRect(QRect(x, y, strip, strip), Qt::black);
        }
    }
    const int diff = RenderDiff::maxChannelDiff(a, b, false);
    if (print) {
        fprintf(stderr, "SCORE\t%s\t%.2f\tmean %.4f\tmax %d\twith corners %d\n", qPrintable(file), s.score, mean, diff,
                RenderDiff::maxChannelDiff(truth, render, false));
        return;
    }
    QCOMPARE(gradients, strip > 0 ? 4 : 0);
    QVERIFY2(s.score >= floor, qPrintable(u"score %1 < floor %2"_s.arg(s.score).arg(floor)));
    QVERIFY2(mean <= meanDiff, qPrintable(u"mean difference %1 > %2"_s.arg(mean).arg(meanDiff)));
    QVERIFY2(diff <= maxDiff, qPrintable(u"channel difference %1 > %2"_s.arg(diff).arg(maxDiff)));
}

// The outermost pixel has the slope 0.9 (size 5). At the bottom the light does
// not reach it: all of the shadow, 75%. At the left the light n is
// 0.5 / sqrt(1.81) = 0.372 instead of 0.5: 75% * 0.257 = 19.3%. At the top n is
// 0.951, the highlight 75% * 0.902 = 67.6%
void tst_PsdExporterSlintBevel::strips()
{
    const Exported e = exportLayer(bevelLayer({}));
    QVERIFY2(e.error.isEmpty(), qPrintable(e.error));
    QCOMPARE(e.images, onlyLayerImages);
    // The Rectangles on top of the layer's Image
    const QString over = e.slint.mid(e.slint.indexOf("Rectangle {"_L1, e.slint.lastIndexOf("Image {"_L1)));
    QCOMPARE(over.count("@linear-gradient("_L1), 4);
    QVERIFY2(over.contains("@linear-gradient(180.000deg, #ffffffac 10%,"_L1)
                 || over.contains("@linear-gradient(180.000deg, #ffffffad 10%,"_L1), qPrintable(over));
    QVERIFY2(over.contains(", #000000bf 90%)"_L1), qPrintable(over));
    QVERIFY2(over.contains("@linear-gradient(90.000deg, #00000031 10%,"_L1), qPrintable(over));
    QVERIFY2(over.contains(", #00000031 90%)"_L1), qPrintable(over));
    // Top and bottom take the corners, left and right fit between them
    QCOMPARE(over.count("width: parent.width;"_L1), 2);
    QCOMPARE(over.count("height: parent.height - 10px;"_L1), 2);
    QCOMPARE(over.count("width: 5px;"_L1), 2);
    QCOMPARE(over.count("height: 5px;"_L1), 2);
    QCOMPARE(over.count("y: parent.height - 5px;"_L1), 1);
    QCOMPARE(over.count("x: parent.width - 5px;"_L1), 1);
}

void tst_PsdExporterSlintBevel::reports_data()
{
    QTest::addColumn<PD::Layer>("layer");
    QTest::addColumn<int>("strip"); // 0: nothing is drawn
    QTest::addColumn<QStringList>("attributes");

    const auto row = [](const char *name, int strip, const QStringList &attributes,
                        const std::function<void(Bevel &)> &change) {
        Bevel bevel;
        change(bevel);
        QTest::newRow(name) << bevelLayer(bevel) << strip << attributes;
    };
    const QStringList inner { corners };
    const QStringList half { corners, outerHalf };
    const QStringList whole { effect };
    row("inner bevel", 5, inner, [](Bevel &) {});
    row("emboss, half a pixel rounds up", 3, half, [](Bevel &b) { b.style = "Embs"; });
    row("pillow emboss", 4, half, [](Bevel &b) { b.style = "PlEb"; b.size = 8; });
    row("one pixel", 1, inner, [](Bevel &b) { b.size = 1; });
    row("as large as the layer allows", 50, inner, [](Bevel &b) { b.size = 50; });
    row("Normal highlight and shadow", 5, inner, [](Bevel &b) { b.highlightMode = b.shadowMode = "Nrml"; });
    row("disabled", 0, {}, [](Bevel &b) { b.enabled = false; });
    // Drawn by a law that is only confirmed for the light at 90 and 30 degrees
    // and depth 100%
    row("angle", 5, { u"bevel and emboss effect angle"_s, corners }, [](Bevel &b) { b.angle = 45; });
    row("global light of 120 degrees", 5, { u"bevel and emboss effect angle"_s, corners }, [](Bevel &b) { b.globalLight = true; });
    row("altitude", 5, { u"bevel and emboss effect altitude"_s, corners }, [](Bevel &b) { b.altitude = 60; });
    row("altitude 0", 5, { u"bevel and emboss effect altitude"_s, corners }, [](Bevel &b) { b.altitude = 0; });
    row("altitude 90", 5, { u"bevel and emboss effect altitude"_s, corners }, [](Bevel &b) { b.altitude = 90; });
    row("depth", 5, { corners, u"bevel and emboss effect depth"_s }, [](Bevel &b) { b.depth = 200; });
    // Without a form
    row("outer bevel", 0, whole, [](Bevel &b) { b.style = "OtrB"; });
    row("stroke emboss", 0, whole, [](Bevel &b) { b.style = "strokeEmboss"; });
    row("chisel hard", 0, whole, [](Bevel &b) { b.technique = "PrBL"; });
    row("chisel soft", 0, whole, [](Bevel &b) { b.technique = "Slmt"; });
    row("direction Down", 0, whole, [](Bevel &b) { b.direction = "Out "; });
    row("soften", 0, whole, [](Bevel &b) { b.soften = 2; });
    row("gloss contour", 0, whole, [](Bevel &b) { b.glossMiddle = 200; });
    row("contour", 0, whole, [](Bevel &b) { b.useContour = true; });
    row("texture", 0, whole, [](Bevel &b) { b.useTexture = true; });
    row("yellow highlight", 0, whole, [](Bevel &b) { b.highlight = Qt::yellow; });
    row("blue shadow", 0, whole, [](Bevel &b) { b.shadow = Qt::blue; });
    row("Overlay highlight", 0, whole, [](Bevel &b) { b.highlightMode = "Ovrl"; });
    row("Color Burn shadow", 0, whole, [](Bevel &b) { b.shadowMode = "CBrn"; });
    row("no size", 0, whole, [](Bevel &b) { b.size = 0; });
    row("larger than half of the layer", 0, whole, [](Bevel &b) { b.size = 51; });

    auto hole = bevelLayer({});
    QByteArray alpha(qsizetype(PF::FeatureRect.width()) * PF::FeatureRect.height(), char(255));
    alpha[0] = 0;
    hole.channels.setChannelData(QPsdChannelInfo::TransparencyMask, alpha);
    QTest::newRow("hole") << hole << 0 << whole;
    QTest::newRow("outer stroke") << imageLayer({ { "ebbl", bevelEffect({}) }, { "FrFX", stroke("OutF") } }) << 5 << inner;
    QTest::newRow("inner stroke") << imageLayer({ { "ebbl", bevelEffect({}) }, { "FrFX", stroke("InsF") } }) << 0 << whole;
    QTest::newRow("centred stroke") << imageLayer({ { "ebbl", bevelEffect({}) }, { "FrFX", stroke("CtrF") } }) << 0 << whole;
}

void tst_PsdExporterSlintBevel::reports()
{
    QFETCH(PD::Layer, layer);
    QFETCH(int, strip);
    QFETCH(QStringList, attributes);

    const Exported e = exportLayer(layer);
    QVERIFY2(e.error.isEmpty(), qPrintable(e.error));
    QCOMPARE(e.reports, attributes);
    QCOMPARE(e.images, onlyLayerImages);
    const QString over = e.slint.mid(e.slint.lastIndexOf("Image {"_L1));
    // A strip of one pixel has one colour
    QCOMPARE(over.count("@linear-gradient("_L1), strip > 1 ? 4 : 0);
    QCOMPARE(over.count(u"height: parent.height - %1px;"_s.arg(2 * strip)), strip > 0 ? 2 : 0);
}

QTEST_MAIN(tst_PsdExporterSlintBevel)
#include "tst_psdexporter_slint_bevel.moc"
