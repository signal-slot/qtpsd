// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "reactnativereport.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QFontDatabase>
#include <QtGui/QRawFont>
#include <QtGui/QTransform>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdGui/qpsdtextwarp.h>
#include <QtTest/QtTest>

#include <cmath>

using namespace Qt::StringLiterals;

// Scored suite of the React Native exporter's glyph-by-glyph text warp
// (outputWarpedText in src/plugins/psdexporter/reactnative/reactnative.cpp)
// over every file of psd-zoo text_warp/.
//
// A warp QPsdTextWarp implements is drawn as one react-native-svg <Text> per
// character, each with an affine `transform`: the centre of the glyph's cell
// goes where QPsdTextWarp::map() puts it, and the matrix is the derivative of
// the warp across the cell. The text stays live text in the layer's font: no
// outlines (<Path>), no images. The curvature inside a glyph is what an affine
// transform cannot do; it is reported as "text warp glyph shape". A warp
// QPsdTextWarp does not implement (text_warp/vdistort.psd: a vertical
// distortion) keeps the flat native <Text> and the "text warp" report.
//
//  - placement() needs no toolchain: the export has one <SvgText> per
//    character of the layer, in order, nothing else that draws, and the right
//    report; and the matrices follow QPsdTextWarp: the origin of every glyph
//    lies on the warped baseline, and its vertical scale is the warp's there.
//  - scripts() needs no toolchain either: one <Text> per character is only
//    the same text where the characters are laid out left to right, each
//    shaped alone. A copy of text_warp/arc.psd with its string replaced by
//    right-to-left text, by a script that joins or reorders, or by text with
//    a directional control keeps the flat <Text>, which the renderer orders
//    and shapes as a whole, and the "text warp" report.
//  - render() exports, renders with scripts/reactnative2png.sh and scores
//    against the file's Photoshop Image Data (the only ground truth) with the
//    metric of tst_psdexporter_similarity. It QSKIPs without the capture
//    toolchain (tools/reactnative_capture, found via
//    $CONNECTED_DEPS_DIR/reactnative_capture) or without Roboto (the font of
//    the files). QTPSD_REACTNATIVE_REPORT=1 prints the scores and the mean
//    absolute errors instead of asserting.
class tst_ReactNativeTextWarpGlyphs : public QObject
{
    Q_OBJECT
private slots:
    void placement_data() { addRows(); }
    void placement();
    void scripts_data();
    void scripts();
    void render_data() { addRows(); }
    void render();

private:
    static void addRows();
};

void tst_ReactNativeTextWarpGlyphs::addRows()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<bool>("glyphs");
    QTest::addColumn<double>("floorScore");
    QTest::addColumn<double>("maxError");

    // floorScore: the score measured with this exporter (Chromium's text
    // rasterization on a host with fonts-roboto) minus 1.5 points.
    // maxError: the plain mean absolute error against the Image Data (0..255
    // per channel, both images over white) plus about a third; the metric's
    // 3x3 search can reward misplaced small text, this cannot.
    // In the comments: score and error measured, and those of the drawing
    // before (text on the baseline curve or flat text).
    const auto row = [](const char *name, const char *layer, bool glyphs, double floorScore, double maxError) {
        QTest::newRow(name) << u"text_warp/%1.psd"_s.arg(QLatin1StringView(name)) << QString::fromLatin1(layer)
                            << glyphs << floorScore << maxError;
    };
    row("arc", "WarpArc", true, 97.1, 0.9);         // 98.65, 0.66 (97.57, 1.49)
    row("negative", "NEGATIVE", true, 97.3, 2.9);   // 98.82, 2.13 (98.62, 2.45)
    row("hdistort", "DISTORT", true, 97.1, 2.0);    // 98.67, 1.50 (87.64, 3.68)
    row("arclower", "ARCLOWER", true, 96.7, 3.2);   // 98.29, 2.33 (73.57, 12.66)
    row("arcupper", "ARCUPPER", true, 97.5, 1.8);   // 99.07, 1.29 (71.04, 11.98)
    row("rise", "RISE", true, 97.6, 0.6);           // 99.18, 0.39 (93.15, 2.13)
    row("flag", "WarpFlag", true, 96.1, 0.8);       // 97.68, 0.54 (93.56, 1.29)
    row("wave", "WarpWave", true, 96.5, 1.2);       // 98.09, 0.84 (92.76, 2.32)
    row("bulge", "BULGE", true, 95.6, 3.0);         // 97.18, 2.23 (69.09, 8.43)
    row("fish", "FISH", true, 96.0, 1.2);           // 97.52, 0.86 (85.35, 2.29)
    row("fisheye", "FISHEYE", true, 96.0, 3.0);     // 97.54, 2.19 (71.92, 8.42)
    row("inflate", "INFLATE", true, 94.9, 4.6);     // 96.41, 3.40 (64.80, 10.43)
    row("squeeze", "SQUEEZE", true, 95.8, 3.9);     // 97.39, 2.90 (71.80, 9.39)
    row("twist", "TWIST", true, 96.5, 2.5);         // 98.08, 1.82 (74.81, 5.21)
    row("shelllower", "SHELLLOWER", true, 93.2, 8.8);   // 94.72, 6.59 (63.78, 17.49)
    row("shellupper", "SHELLUPPER", true, 91.6, 10.4);  // 93.14, 7.78 (60.62, 20.82)
    // Not implemented by QPsdTextWarp: flat native <Text>, "text warp"
    row("vdistort", "VDISTORT", false, 66.5, 8.0);  // 68.05, 6.00 (unchanged)
}

static QString readComponents(const QString &exportDir)
{
    QString all;
    QDirIterator it(exportDir + u"/components"_s, { u"*.tsx"_s }, QDir::Files);
    while (it.hasNext()) {
        QFile f(it.next());
        if (f.open(QIODevice::ReadOnly | QIODevice::Text))
            all += QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    }
    return all;
}

static const QPsdTextLayerItem *findText(const QPsdExporterTreeItemModel &model, const QString &name, const QModelIndex &parent = {})
{
    for (int r = 0; r < model.rowCount(parent); ++r) {
        const QModelIndex index = model.index(r, 0, parent);
        const auto *item = model.layerItem(index);
        if (item && item->type() == QPsdAbstractLayerItem::Text && item->name() == name)
            return static_cast<const QPsdTextLayerItem *>(item);
        if (const auto *found = findText(model, name, index))
            return found;
    }
    return nullptr;
}

void tst_ReactNativeTextWarpGlyphs::placement()
{
    QFETCH(QString, file);
    QFETCH(QString, layer);
    QFETCH(bool, glyphs);
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR) + u'/' + file))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(QStringLiteral(PSD_ZOO_DIR) + u'/' + file);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QTemporaryDir out;
    QVERIFY(out.isValid());
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    QVERIFY(plugin->exportTo(&model, out.path(), config));

    const auto *text = findText(model, layer);
    QVERIFY2(text, "no text layer of that name");
    QVERIFY(text->isWarped());
    const QPsdTextWarp warp = text->textWarp();
    QCOMPARE(warp.isSupported(), glyphs);

    // The warp is reported under exactly one of the two names
    const QString reported = ReactNativeReport::reported(plugin);
    QCOMPARE(ReactNativeReport::reportFile(out.path()), reported);
    const QStringList lines = reported.split(u'\n');
    QCOMPARE(lines.contains(u"layer '%1': text warp glyph shape"_s.arg(layer)), glyphs);
    QCOMPARE(lines.contains(u"layer '%1': text warp"_s.arg(layer)), !glyphs);

    // Nothing is rasterized: no composite raster, no image of the text
    QCOMPARE(ReactNativeReport::compositeRasters(out.path()), QStringList());
    QDirIterator images(out.filePath(u"assets/images"_s), QDir::Files);
    while (images.hasNext()) {
        const QString name = QFileInfo(images.next()).fileName();
        QVERIFY2(!name.contains(layer, Qt::CaseInsensitive), qPrintable(u"raster written: "_s + name));
    }

    const QString tsx = readComponents(out.path());
    QVERIFY2(!tsx.isEmpty(), "no components/*.tsx written");
    // No outlines and no SVG image, with either drawing
    QVERIFY2(!tsx.contains(u"<Path"_s) && !tsx.contains(u"SvgImage"_s) && !tsx.contains(u"TextPath"_s),
             "the text is not plain text elements");
    if (!glyphs) {
        QVERIFY2(tsx.contains(u"<Text style="_s), "no native <Text>");
        QVERIFY(!tsx.contains(u"SvgText"_s));
        return;
    }
    QVERIFY(tsx.contains(u"Text as SvgText"_s));
    QVERIFY2(!tsx.contains(u"<Text "_s), "a flat <Text> next to the glyphs");

    // The Svg of the glyphs and its position in the document
    static const QRegularExpression svgRe(u"<Svg width=\\{(\\d+)\\} height=\\{(\\d+)\\} style=\\{styles\\.(\\w+)\\}>"_s);
    const auto svg = svgRe.match(tsx);
    QVERIFY2(svg.hasMatch(), "no Svg");
    const QRegularExpression styleRe(u"\\b%1: \\{[^}]*\\bleft: (-?\\d+),[^}]*\\btop: (-?\\d+),"_s.arg(svg.captured(3)));
    const auto style = styleRe.match(tsx);
    QVERIFY2(style.hasMatch(), "no position of the Svg");
    const QPointF svgOrigin(style.captured(1).toDouble(), style.captured(2).toDouble());

    // One <SvgText> per character, in order, each with its own matrix and
    // the font of the layer
    QString expected;
    for (const auto &run : text->runs())
        expected += run.fontCaps == 2 ? run.text.toUpper() : run.text;
    expected.remove(QRegularExpression(u"\\s"_s));
    const QString family = text->runs().first().font.family();
    static const QRegularExpression glyphRe(
        u"<SvgText transform=\"matrix\\(([-0-9.]+) ([-0-9.]+) ([-0-9.]+) ([-0-9.]+) ([-0-9.]+) ([-0-9.]+)\\)\" fontFamily=\"([^\"]+)\" fontSize=\\{([0-9.]+)\\}[^>]*>\\{'([^']+)'\\}</SvgText>"_s);
    QCOMPARE(tsx.count(u"<SvgText"_s), expected.size());
    QString drawn;
    QList<QTransform> matrices;
    auto it = glyphRe.globalMatch(tsx);
    while (it.hasNext()) {
        const auto m = it.next();
        matrices.append(QTransform(m.captured(1).toDouble(), m.captured(2).toDouble(), m.captured(3).toDouble(),
                                   m.captured(4).toDouble(), m.captured(5).toDouble(), m.captured(6).toDouble()));
        QCOMPARE(m.captured(7), family);
        QVERIFY(m.captured(8).toDouble() > 0);
        drawn += m.captured(9);
    }
    QCOMPARE(drawn, expected);

    // The matrices follow QPsdTextWarp. The baseline of the unwarped text is
    // y = 0 of text space; its image under the warp, sampled:
    const QRectF box = warp.box();
    const QTransform toDocument = text->transform();
    const auto warped = [&](const QPointF &p) { return toDocument.map(warp.map(p)); };
    constexpr int samples = 2000;
    const qreal fontSize = text->runs().first().font.pointSizeF();
    // How far the origin of a glyph may be off the baseline grows with the
    // width of its cell. Text faces (Roboto, DejaVu Sans) stay below 0.15 em.
    // On a host without any font (offscreen Windows) Qt has only its box
    // engine, which has no font tables and whose every glyph is a full em
    // wide: up to 0.263 em (text_warp/shellupper.psd).
    const bool boxEngine = QRawFont::fromFont(text->runs().first().font).fontTable("name").isEmpty();
    // Without the layer's font the cells are not those of its letters either
    // (a substitute's, or a nominal advance of half the size), and the fit of
    // a strongly bent one (Shell) may lie further off its baseline.
    const bool layerFont = QFontDatabase::hasFamily(family);
    const qreal tolerance = fontSize * (boxEngine || !layerFont ? 0.3 : 0.2);
    qreal previousX = box.left() - 1;
    bool differ = false;
    for (qsizetype i = 0; i < matrices.size(); ++i) {
        const QTransform &m = matrices.at(i);
        // Orientation kept, nothing collapsed
        QVERIFY2(m.determinant() > 0.01, qPrintable(u"glyph %1: degenerate matrix"_s.arg(i)));
        // The origin of the glyph lies on the image of the baseline (an
        // affine map of the cell cannot be exact where the warp curves)
        const QPointF origin = m.map(QPointF(0, 0)) + svgOrigin;
        qreal best = 1e9;
        qreal bestX = 0;
        for (int k = 0; k <= samples; ++k) {
            const qreal x = box.left() + box.width() * k / samples;
            const qreal d = QLineF(origin, warped(QPointF(x, 0))).length();
            if (d < best) {
                best = d;
                bestX = x;
            }
        }
        QVERIFY2(best < tolerance, qPrintable(u"glyph %1 is %2 px off the warped baseline"_s.arg(i).arg(best)));
        // ... in reading order
        QVERIFY2(bestX > previousX, qPrintable(u"glyph %1 is not after glyph %2 on the baseline"_s.arg(i).arg(i - 1)));
        previousX = bestX;
        differ = differ || qAbs(m.m11() - matrices.first().m11()) > 0.001 || qAbs(m.m12() - matrices.first().m12()) > 0.001
            || qAbs(m.m21() - matrices.first().m21()) > 0.001 || qAbs(m.m22() - matrices.first().m22()) > 0.001
            || qAbs(m.dy() - matrices.first().dy()) > 0.01;
    }
    // A warp does not treat every glyph alike
    QVERIFY2(differ, "every glyph has the same transform");
}

// The text of text_warp/arc.psd, stored as UTF-16BE in the type tool data
static const QString arcText = u"Warped Arc"_s;

static QByteArray utf16be(const QString &text)
{
    QByteArray bytes;
    for (const QChar c : text) {
        bytes.append(char(c.unicode() >> 8));
        bytes.append(char(c.unicode() & 0xff));
    }
    return bytes;
}

void tst_ReactNativeTextWarpGlyphs::scripts_data()
{
    QTest::addColumn<QString>("string");
    QTest::addColumn<bool>("glyphs");

    // As long as the original (10 UTF-16 units), so that the file's
    // structure is untouched
    // Safe to split: laid out left to right, every character shaped alone
    QTest::newRow("latin") << u"Curved Arc"_s << true;
    QTest::newRow("cyrillic") << u"Привет мир"_s << true;
    QTest::newRow("greek") << u"Γειά σου !"_s << true;
    QTest::newRow("kana-han") << u"ワープ文字のテスト"_s + u"!"_s << true;
    QTest::newRow("hangul") << u"안녕하세요 반갑다!"_s << true;
    // Right to left: per-character placement would mirror the line
    QTest::newRow("hebrew") << u"שלום עולם!"_s << false;
    // Right to left and joining
    QTest::newRow("arabic") << u"مرحبا بكم!"_s << false;
    QTest::newRow("syriac") << u"ܫܠܡܐ ܥܠܡܐ!"_s << false;
    // Left to right, but shaped with conjuncts and reordering
    QTest::newRow("devanagari") << u"नमस्ते दोस"_s << false;
    QTest::newRow("thai") << u"สวัสดีครับ"_s << false;
    // Directional controls and marks in otherwise Latin text
    QTest::newRow("rlo") << u"Warped\u202EArc"_s << false;
    QTest::newRow("rlm") << u"Warped\u200FArc"_s << false;
    QTest::newRow("isolate") << u"Wa\u2067rp\u2069 Arc"_s << false;
    // One right-to-left word is enough
    QTest::newRow("mixed") << u"Warp שלום!"_s << false;
}

void tst_ReactNativeTextWarpGlyphs::scripts()
{
    QFETCH(QString, string);
    QFETCH(bool, glyphs);
    QCOMPARE(string.size(), arcText.size());
    QFile source(QStringLiteral(PSD_ZOO_DIR) + u"/text_warp/arc.psd"_s);
    if (!source.open(QIODevice::ReadOnly))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QByteArray bytes = source.readAll();
    QVERIFY2(bytes.contains(utf16be(arcText)), "the text of arc.psd is not where it was");
    bytes.replace(utf16be(arcText), utf16be(string));
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(u"patched.psd"_s);
    {
        QFile patched(path);
        QVERIFY(patched.open(QIODevice::WriteOnly));
        QCOMPARE(patched.write(bytes), bytes.size());
    }

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(path);
    const auto *text = findText(model, u"WarpArc"_s);
    QVERIFY2(text, "no text layer WarpArc");
    QVERIFY(text->isWarped());
    QVERIFY(text->textWarp().isSupported());
    QString layerText;
    for (const auto &run : text->runs())
        layerText += run.text;
    QCOMPARE(layerText.trimmed(), string);

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const QString out = dir.filePath(u"out"_s);
    QVERIFY(QDir().mkpath(out));
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    QVERIFY(plugin->exportTo(&model, out, config));

    const QStringList lines = ReactNativeReport::reported(plugin).split(u'\n');
    QCOMPARE(lines.contains(u"layer 'WarpArc': text warp glyph shape"_s), glyphs);
    QCOMPARE(lines.contains(u"layer 'WarpArc': text warp"_s), !glyphs);

    const QString tsx = readComponents(out);
    QVERIFY2(!tsx.isEmpty(), "no components/*.tsx written");
    QVERIFY2(!tsx.contains(u"<Path"_s) && !tsx.contains(u"SvgImage"_s) && !tsx.contains(u"TextPath"_s),
             "the text is not plain text elements");
    if (glyphs) {
        QString characters = string;
        characters.remove(u' ');
        QCOMPARE(tsx.count(u"<SvgText"_s), characters.size());
        QVERIFY2(!tsx.contains(u"<Text "_s), "a flat <Text> next to the glyphs");
        return;
    }
    // The whole string in one native <Text>, in storage order: the renderer
    // orders and shapes it
    QVERIFY2(!tsx.contains(u"SvgText"_s), "the text is split into characters");
    QCOMPARE(tsx.count(u"<Text "_s), 1);
    QVERIFY2(tsx.contains(string), "the string is not written whole");
}

// Plain mean absolute error of two images of the same size, over white
static double meanAbsoluteError(const QImage &a, const QImage &b)
{
    const auto flatten = [](const QImage &image) {
        QImage flat(image.size(), QImage::Format_RGB32);
        flat.fill(Qt::white);
        QPainter painter(&flat);
        painter.drawImage(0, 0, image);
        return flat;
    };
    const QImage fa = flatten(a);
    const QImage fb = flatten(b);
    double sum = 0;
    for (int y = 0; y < fa.height(); ++y) {
        const QRgb *la = reinterpret_cast<const QRgb *>(fa.constScanLine(y));
        const QRgb *lb = reinterpret_cast<const QRgb *>(fb.constScanLine(y));
        for (int x = 0; x < fa.width(); ++x) {
            sum += std::abs(qRed(la[x]) - qRed(lb[x])) + std::abs(qGreen(la[x]) - qGreen(lb[x]))
                + std::abs(qBlue(la[x]) - qBlue(lb[x]));
        }
    }
    return sum / (3.0 * fa.width() * fa.height());
}

void tst_ReactNativeTextWarpGlyphs::render()
{
    QFETCH(QString, file);
    QFETCH(double, floorScore);
    QFETCH(double, maxError);
    QString reason;
    if (!ReactNativeCapture::toolchainAvailable(&reason))
        QSKIP(qPrintable(reason));
    if (!QFontDatabase::hasFamily(u"Roboto"_s))
        QSKIP("Roboto is not installed; the renderer would substitute another face");

    const QImage imageData = ReactNativeCapture::decodeImageData(QStringLiteral(PSD_ZOO_DIR) + u'/' + file);
    QVERIFY2(!imageData.isNull(), "no Photoshop Image Data in the file");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString error;
    const QImage captured = ReactNativeCapture::exportAndCapture(file, out.path(), &error);
    QVERIFY2(!captured.isNull(), qPrintable(error));
    QCOMPARE(captured.size(), imageData.size());

    const double score = ReactNativeCapture::compareImages(imageData, captured);
    const double mae = meanAbsoluteError(imageData, captured);
    if (ReactNativeCapture::reportOnly()) {
        qInfo("%s: %.2f, mean absolute error %.2f", qPrintable(file), score, mae);
        return;
    }
    QVERIFY2(score >= floorScore, qPrintable(u"%1: %2% < floor %3%"_s.arg(file).arg(score, 0, 'f', 2).arg(floorScore)));
    QVERIFY2(mae <= maxError, qPrintable(u"%1: mean absolute error %2 > %3"_s.arg(file).arg(mae, 0, 'f', 2).arg(maxError)));
}

QTEST_MAIN(tst_ReactNativeTextWarpGlyphs)
#include "tst_psdexporter_reactnative_text_warp_glyphs.moc"
