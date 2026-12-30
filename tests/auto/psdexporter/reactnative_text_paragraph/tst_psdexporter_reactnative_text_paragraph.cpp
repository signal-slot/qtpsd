// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "reactnativereport.h"
#include "policyassert.h"
#include "policyfixtures.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QFontDatabase>
#include <QtPsdCore/QPsdTypeToolObjectSetting>
#include <QtTest/QtTest>

#include <cmath>

using namespace Qt::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;

// Guard of the paragraph settings of React Native box (paragraph) text,
// paragraphColumn() in src/plugins/psdexporter/reactnative/reactnative.cpp:
//  - a justified paragraph is set line by line, each line a <Text> of its
//    own with Photoshop's spacing (QPsdTextLayerItem::justifiedSpacing():
//    the word gaps widen within the word spacing limit, else the letters
//    spread), the last line stretched too for justify-all and otherwise
//    aligned by the last-line alignment;
//  - left and right indents are the paddings of the paragraph's <Text>, the
//    first-line indent the margin of a first line set on its own, the space
//    before / after a paragraph the top margin of the next one;
//  - a forced line break (Shift+Enter, U+0003 in the engine data) stays
//    inside its paragraph, as the repository's renderer has it: the line
//    after it has neither the first-line indent nor the paragraph spacing,
//    and the line it ends is never stretched;
//  - box text without any of that stays one <Text>, and so does point text
//    (its paragraph settings stay reported);
//  - the column is made of the layer's finished <Text>: its <Text>s keep
//    every text style of it, and the underline / strikethrough Rects are
//    drawn once, on the lines of the column.
// Nothing is rasterized. psd-zoo text/paragraph_indent and text/indent_lr
// hold no indent (their engine data and the Photoshop composite agree:
// every line starts at the frame's left edge), nor text/paragraph_spacing a
// paragraph spacing: for those the export stays one <Text>, no fault found.
// The generated fixtures below carry the settings psd-zoo lacks; they are
// checked for structure only (Photoshop never rendered them).
//
// render() scores each psd-zoo row against the file's Photoshop Image Data
// (the only ground truth) with the metric of tst_psdexporter_similarity and,
// for the justified files, checks that every stretch of each line lies
// within a pixel of where Photoshop has it. It QSKIPs without the capture
// toolchain (tools/reactnative_capture) or without Roboto, the psd-zoo text
// font. QTPSD_REACTNATIVE_REPORT=1 prints the scores instead of asserting.
class tst_ReactNativeTextParagraph : public QObject
{
    Q_OBJECT
private slots:
    void zooStructure_data();
    void zooStructure();
    void render_data();
    void render();
    void boxIndentsAndSpacing();
    void boxFirstLineIndentOnly();
    void boxJustifyLastRight();
    void boxLeftAlignedStaysOneText();
    void boxDecorationsFollowParagraphs();
    void boxJustifiedDecorationSpansLine();
    void boxColumnKeepsTextStyles();
    void forcedBreakStaysInParagraph_data();
    void forcedBreakStaysInParagraph();
    void forcedBreakJustifyAll_data();
    void forcedBreakJustifyAll();
    void forcedBreakJustifyLastRight();
    void forcedBreakDecorations();
    void forcedBreakAloneStaysOneText();
    void allCapsDecorationOffsets();
    void pointTextKeepsReporting();
};

namespace {

QString readComponents(const QString &exportDir)
{
    QString all;
    QDirIterator it(exportDir + u"/components"_s, { u"*.tsx"_s }, QDir::Files);
    while (it.hasNext()) {
        QFile f(it.next());
        if (f.open(QIODevice::ReadOnly | QIODevice::Text))
            all += QString::fromUtf8(f.readAll());
    }
    return all;
}

// The style block `name: { ... }` of the StyleSheet
QString styleBlock(const QString &tsx, const QString &name)
{
    const QRegularExpression re(u"\\n  "_s + name + u": \\{([^}]*)\\}"_s);
    const auto m = re.match(tsx);
    return m.hasMatch() ? m.captured(1) : QString();
}

// The style names of the <Text>s that are direct children of the first
// <View> holding <Text>s (the layer's paragraph column), in order
QStringList columnTexts(const QString &tsx)
{
    QStringList ret;
    const QStringList lines = tsx.split(u'\n');
    static const QRegularExpression viewRe(u"^(\\s*)<View style=\\{styles\\.(\\w+)\\}>$"_s);
    static const QRegularExpression textRe(u"^(\\s*)<Text style=\\{styles\\.(\\w+)\\}>"_s);
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const auto v = viewRe.match(lines.at(i));
        if (!v.hasMatch() || i + 1 >= lines.size())
            continue;
        const QString childIndent = v.captured(1) + u"  "_s;
        const auto first = textRe.match(lines.at(i + 1));
        if (!first.hasMatch() || first.captured(1) != childIndent)
            continue;
        for (qsizetype j = i + 1; j < lines.size(); ++j) {
            const QString &l = lines.at(j);
            if (l.startsWith(v.captured(1) + u"</View>"_s))
                break;
            const auto t = textRe.match(l);
            if (t.hasMatch() && t.captured(1) == childIndent)
                ret << t.captured(2);
        }
        break;
    }
    return ret;
}

struct ZooRow {
    const char *file;
    bool column;          // the layer is a column of paragraph / line <Text>s
    int minTexts;         // at least this many <Text>s in the column
    // A fragment the export must contain ("" for none). It must not depend on
    // the exporting host's fonts: the justified spacing values follow the
    // metrics of the face Qt finds (Roboto, or another face where Roboto is
    // missing, as on the macOS and Windows CI runners), so only their
    // presence is checked here; their placement is guarded by render().
    const char *expects;
    double floor;         // render floor: measured score minus 1.5
    bool aligned;         // render: line stretches within a pixel of Photoshop's
};

// Scores measured with this exporter (Chromium's text rasterization on a host
// with fonts-roboto). The justified files measured 97.50 (justify_all) and
// 97.25 (align_justify) when React Native justified them itself: word gaps
// only, the last line not stretched, glyphs up to 4 px from Photoshop's.
// Set line by line their glyphs lie within half a pixel of Photoshop's, yet
// the metric scores them 94.37 and 94.48: it forgives a glyph stem a whole
// pixel away (3x3 neighbourhood) but not one half a pixel away, where the
// anti-aliased stem is grey against Photoshop's pixel-snapped black. The
// alignment check of render() is the guard of the justification.
const ZooRow zooRows[] = {
    { "text/justify_all.psd", true, 2, "letterSpacing: ", 92.8, true },               // 94.37
    { "text/align_justify.psd", true, 2, "letterSpacing: ", 92.9, true },             // 94.48
    { "text/paragraph_box.psd", false, 0, "width: 350,", 95.4, false },               // 96.90
    { "text/paragraph_indent.psd", false, 0, "", 96.4, false },                       // 97.90
    { "text/indent_lr.psd", false, 0, "", 94.0, false },                              // 95.52
    { "text/paragraph_spacing.psd", false, 0, "", 96.1, false },                      // 97.60
    { "text/hyphenation.psd", false, 0, "", 95.3, false },                            // 96.80
    { "text/long_content.psd", false, 0, "", 94.8, false },                           // 96.30
};

// The column <Text style={styles.`name`}> up to its closing tag: on the same
// line, or on the line with the same indentation
QString columnTextElement(const QString &tsx, const QString &name)
{
    const QRegularExpression re(u"^( *)<Text style=\\{styles\\."_s + name
                                    + u"\\}>(?:[^\\n]*</Text>$|\\n.*?^\\1</Text>$)"_s,
                                QRegularExpression::MultilineOption | QRegularExpression::DotMatchesEverythingOption);
    return re.match(tsx).captured(0);
}

// The text of that <Text> as written in the TSX: the string literals {'...'}
// in it, its spans' too, put together
QString columnTextContent(const QString &tsx, const QString &name)
{
    static const QRegularExpression stringRe(u"\\{'((?:[^'\\\\]|\\\\.)*)'\\}"_s);
    QString ret;
    for (auto it = stringRe.globalMatch(columnTextElement(tsx, name)); it.hasNext();)
        ret += it.next().captured(1);
    return ret;
}

// The <Text>s of the layer's paragraph column: their style block, their text
// as written in the TSX (the spans put together) and the style blocks of
// their spans
struct ColumnText {
    QString style;
    QString text;
    QStringList spanStyles;
};

QList<ColumnText> columnContent(const QString &tsx)
{
    QList<ColumnText> ret;
    static const QRegularExpression textRe(u"<Text style=\\{styles\\.(\\w+)\\}>"_s);
    const QStringList names = columnTexts(tsx);
    for (const QString &name : names) {
        const QString element = columnTextElement(tsx, name);
        if (element.isEmpty())
            return {};
        ColumnText t;
        t.style = styleBlock(tsx, name);
        t.text = columnTextContent(tsx, name);
        auto it = textRe.globalMatch(element);
        it.next(); // the <Text> itself
        while (it.hasNext())
            t.spanStyles << styleBlock(tsx, it.next().captured(1));
        ret << t;
    }
    return ret;
}

// Whether the generated code holds the line separator the layout uses
// inside, as a character or as an escape
bool hasLineSeparator(const QString &tsx)
{
    return tsx.contains(QChar(QChar::LineSeparator)) || tsx.contains(u"\\u2028"_s) || tsx.contains(QChar(0x03));
}

// Splits the one style run of `engine` in two at character `at`; `insert` is
// written into the second one's style sheet
bool splitStyleRun(QByteArray *engine, int at, const QByteArray &insert)
{
    const qsizetype section = engine->indexOf("/StyleRun");
    const qsizetype array = section < 0 ? -1 : engine->indexOf("/RunArray", section);
    const qsizetype lengths = array < 0 ? -1 : engine->indexOf("/RunLengthArray", array);
    if (lengths < 0)
        return false;
    const qsizetype numberStart = engine->indexOf('[', lengths) + 1;
    const qsizetype numberEnd = engine->indexOf(']', numberStart);
    const int length = engine->mid(numberStart, numberEnd - numberStart).trimmed().toInt();
    if (at <= 0 || at >= length)
        return false;
    engine->replace(numberStart, numberEnd - numberStart,
                    ' ' + QByteArray::number(at) + ' ' + QByteArray::number(length - at) + ' ');
    const qsizetype itemStart = engine->indexOf('[', array) + 1;
    const qsizetype itemEnd = engine->lastIndexOf(">>", lengths) + 2;
    QByteArray item = engine->mid(itemStart, itemEnd - itemStart);
    const qsizetype style = item.indexOf("/AutoKerning");
    if (style < 0)
        return false;
    item.insert(style, insert);
    engine->insert(itemEnd, item);
    return true;
}

// The text fixture: box (paragraph) text, or point text, with `text`
// (paragraphs separated by '\r') and the paragraph properties `insert`
// written into the engine data's ParagraphSheet before its Justification
// `styleInsert`: character properties written into every style sheet
// `splitAt`: when > 0, the text is two style runs that meet at this
// character, the second one with the character properties `secondInsert` too
QString writeParagraphText(const QString &dir, const QString &text, const QByteArray &insert,
                           bool box = true, int justification = 0, const QByteArray &styleInsert = {},
                           int splitAt = 0, const QByteArray &secondInsert = {})
{
    using namespace PF::detail;
    PF::CustomTextOptions o;
    o.text = text;
    o.paragraph = box;
    o.fontSize = 14;
    o.color = Qt::black;
    const QPointF origin(20, 20);
    const QRectF bounds = box ? QRectF(0, 0, 220, 160) : QRectF(QPointF(0, -14), QPointF(220, 4));
    QVariant tysh = customTypeTool(o, origin, bounds);
    auto setting = tysh.value<QPsdTypeToolObjectSetting>();
    QPsdDescriptor textData = setting.textData();
    auto data = textData.data();
    QByteArray engine = data.value("EngineData").toByteArray();
    const qsizetype at = engine.indexOf("/Justification");
    if (at < 0)
        return {};
    engine.insert(at, insert);
    qsizetype digit = engine.indexOf("/Justification") + 14;
    while (digit < engine.size() && !std::isdigit(uchar(engine.at(digit))))
        ++digit;
    if (digit >= engine.size())
        return {};
    engine[digit] = char('0' + justification);
    if (!styleInsert.isEmpty()) {
        qsizetype style = engine.indexOf("/AutoKerning");
        if (style < 0)
            return {};
        for (; style >= 0; style = engine.indexOf("/AutoKerning", style + styleInsert.size() + 1))
            engine.insert(style, styleInsert);
    }
    if (splitAt > 0 && !splitStyleRun(&engine, splitAt, secondInsert))
        return {};
    data.insert("EngineData", engine);
    textData.setData(data);
    setting.setTextData(textData);
    const QRect rect = bounds.translated(origin).toAlignedRect();
    const PF::detail::Layer layer = makeLayer(PF::CustomTextLayerName, rect, QColor(), {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "TySh", QVariant::fromValue(setting) },
    });
    return write(dir, u"paragraph_text.psd"_s, { pixelLayer(), layer }, mergedImage(), nullptr);
}

// Exports a fixture; the generated code and the layer's reported attributes
struct FixtureExport {
    QString code;
    QStringList reported;
};

FixtureExport exportFixture(const QString &psd, QTemporaryDir *out)
{
    FixtureExport ret;
    const PA::ExportResult r = PA::exportWith(PA::ReactNative, psd, out);
    if (!r.ok) {
        qWarning("%s", qPrintable(r.error));
        return ret;
    }
    ret.code = readComponents(out->path());
    for (const auto &e : PA::readUnsupportedReport(out->path())) {
        if (e.first == QString::fromLatin1(PF::CustomTextLayerName))
            ret.reported << e.second;
    }
    // Nothing but the pixel layer's own image: the text is not rasterized
    if (r.images.size() != 1) {
        qWarning("images: %s", qPrintable(r.images.join(u", "_s)));
        ret.code.clear();
    }
    return ret;
}

// The decoration bars of the export (each an absolutely placed Svg holding a
// Rect), in order: the Svg's left and top, and its width
struct Bar {
    int left;
    int top;
    int width;
};

QList<Bar> decorationBars(const QString &tsx)
{
    QList<Bar> ret;
    static const QRegularExpression svgRe(u"<Svg width=\\{(\\d+)\\} height=\\{\\d+\\} style=\\{styles\\.(\\w+)\\}>\\s*<Rect "_s);
    static const QRegularExpression leftRe(u"\\bleft: (-?\\d+),"_s);
    static const QRegularExpression topRe(u"\\btop: (-?\\d+),"_s);
    auto it = svgRe.globalMatch(tsx);
    while (it.hasNext()) {
        const auto m = it.next();
        const QString block = styleBlock(tsx, m.captured(2));
        ret.append({ leftRe.match(block).captured(1).toInt(), topRe.match(block).captured(1).toInt(), m.captured(1).toInt() });
    }
    return ret;
}

// Rows of `image` with ink, merged into bands (one per text line)
QList<std::pair<int, int>> inkBands(const QImage &image)
{
    QList<std::pair<int, int>> bands;
    int start = -1, lastInk = -10;
    for (int y = 0; y < image.height(); ++y) {
        bool ink = false;
        for (int x = 0; x < image.width() && !ink; ++x)
            ink = qGray(image.pixel(x, y)) < 128;
        if (!ink)
            continue;
        if (y - lastInk > 3) {
            if (start >= 0)
                bands.append({ start, lastInk + 1 });
            start = y;
        }
        lastInk = y;
    }
    if (start >= 0)
        bands.append({ start, lastInk + 1 });
    return bands;
}

// Column profile (sum of darkness) of the rows [y0, y1) of `image` over white
QList<double> columnProfile(const QImage &image, int y0, int y1)
{
    const QImage img = image.convertToFormat(QImage::Format_ARGB32);
    QList<double> ret(img.width(), 0.0);
    for (int y = y0; y < y1; ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const QRgb p = img.pixel(x, y);
            const int a = qAlpha(p);
            const int g = (qGray(p) * a + 255 * (255 - a)) / 255;
            ret[x] += 255 - g;
        }
    }
    return ret;
}

// The shift (-4 .. 4 px, quarter pixels) that best lays the capture's column
// profile over Photoshop's in each 25 px window with ink in Photoshop's line
QList<double> windowShifts(const QList<double> &truth, const QList<double> &capture)
{
    QList<double> ret;
    const int w = int(truth.size());
    const auto at = [&](double x) {
        const int i = int(std::floor(x));
        const double f = x - i;
        const double a = i >= 0 && i < w ? capture.at(i) : 0;
        const double b = i + 1 >= 0 && i + 1 < w ? capture.at(i + 1) : 0;
        return a * (1 - f) + b * f;
    };
    for (int x0 = 0; x0 < w; x0 += 25) {
        double ink = 0;
        for (int x = x0; x < qMin(w, x0 + 25); ++x)
            ink += truth.at(x);
        if (ink < 255 * 20)
            continue;
        double bestErr = -1, best = 0;
        for (int q = -16; q <= 16; ++q) {
            const double s = q / 4.0;
            double err = 0;
            for (int x = x0; x < qMin(w, x0 + 25); ++x) {
                const double d = truth.at(x) - at(x + s);
                err += d * d;
            }
            if (bestErr < 0 || err < bestErr - 1e-6 || (std::abs(err - bestErr) < 1e-6 && std::abs(s) < std::abs(best))) {
                bestErr = err;
                best = s;
            }
        }
        ret.append(best);
    }
    return ret;
}

} // namespace

void tst_ReactNativeTextParagraph::zooStructure_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<bool>("column");
    QTest::addColumn<int>("minTexts");
    QTest::addColumn<QString>("expects");
    for (const ZooRow &r : zooRows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.column << r.minTexts << QString::fromLatin1(r.expects);
}

void tst_ReactNativeTextParagraph::zooStructure()
{
    QFETCH(QString, file);
    QFETCH(bool, column);
    QFETCH(int, minTexts);
    QFETCH(QString, expects);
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
    const QString reported = ReactNativeReport::reported(plugin);
    QCOMPARE(ReactNativeReport::reportFile(out.path()), reported);
    QCOMPARE(ReactNativeReport::compositeRasters(out.path()), QStringList());
    QDirIterator images(out.filePath(u"assets/images"_s), QDir::Files);
    while (images.hasNext()) {
        const QString name = QFileInfo(images.next()).fileName();
        QVERIFY2(!name.contains(u"_baked."_s) && name != u"merged.png"_s, qPrintable(name));
    }

    const QString tsx = readComponents(out.path());
    QVERIFY(!tsx.isEmpty());
    // Every paragraph setting is drawn: nothing about paragraphs is reported
    for (const char *attribute : { "justified last line", "paragraph indent", "paragraph spacing" })
        QVERIFY2(!reported.contains(QLatin1StringView(attribute)), qPrintable(reported));
    if (!expects.isEmpty())
        QVERIFY2(tsx.contains(expects), qPrintable(u"missing: "_s + expects + u"\n"_s + tsx));

    const QStringList texts = columnTexts(tsx);
    if (!column) {
        // No fault found: one <Text>, no paragraph geometry
        QVERIFY2(texts.isEmpty(), qPrintable(tsx));
        QVERIFY(!tsx.contains(u"paddingLeft"_s));
        QVERIFY(!tsx.contains(u"marginTop"_s));
        QVERIFY(!tsx.contains(u"marginLeft"_s));
        return;
    }
    QVERIFY2(texts.size() >= minTexts, qPrintable(tsx));
    // Lines set one by one: each a <Text> no wider than the box plus slack,
    // left-aligned when stretched (letterSpacing in its spans), and the
    // layer's line height on every line
    for (const QString &name : texts) {
        const QString block = styleBlock(tsx, name);
        QVERIFY2(block.contains(u"lineHeight:"_s), qPrintable(name + block));
        QVERIFY2(block.contains(u"textAlign: 'left'"_s), qPrintable(name + block + u"\n"_s + tsx));
    }
    // Justify-all: the last line is stretched too
    if (file.endsWith(u"justify_all.psd"_s) || file.endsWith(u"align_justify.psd"_s)) {
        const qsizetype lastText = tsx.lastIndexOf(u"<Text style={styles."_s + texts.last() + u'}');
        QVERIFY(lastText >= 0);
        const QString tail = tsx.mid(lastText, tsx.indexOf(u"</Text>\n        </View>"_s, lastText) - lastText);
        static const QRegularExpression spanRe(u"<Text style=\\{styles\\.(\\w+)\\}>\\{"_s);
        bool spaced = false;
        auto it = spanRe.globalMatch(tail);
        while (it.hasNext()) {
            const QString name = it.next().captured(1);
            if (styleBlock(tsx, name).contains(u"letterSpacing"_s))
                spaced = true;
        }
        QVERIFY2(spaced, qPrintable(tail));
    }
}

void tst_ReactNativeTextParagraph::render_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floorScore");
    QTest::addColumn<bool>("aligned");
    for (const ZooRow &r : zooRows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor << r.aligned;
}

void tst_ReactNativeTextParagraph::render()
{
    QFETCH(QString, file);
    QFETCH(double, floorScore);
    QFETCH(bool, aligned);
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
    QString shifts;
    double worst = 0;
    if (aligned) {
        for (const auto &[y0, y1] : inkBands(imageData)) {
            const auto s = windowShifts(columnProfile(imageData, y0, y1), columnProfile(captured, y0, y1));
            for (double v : s) {
                worst = qMax(worst, std::abs(v));
                shifts += QString::number(v) + u' ';
            }
            shifts += u"| "_s;
        }
    }
    if (ReactNativeCapture::reportOnly()) {
        qInfo("%s: %.2f %s", qPrintable(file), score, qPrintable(shifts));
        return;
    }
    QVERIFY2(score >= floorScore, qPrintable(u"%1: %2% < floor %3%"_s.arg(file).arg(score, 0, 'f', 2).arg(floorScore)));
    if (aligned)
        QVERIFY2(worst <= 1.0, qPrintable(u"glyphs off Photoshop's by up to %1 px: %2"_s.arg(worst).arg(shifts)));
}

// Left / right indents as paddings, a first-line indent as the margin of the
// first line set on its own, the paragraph spacing as the top margin of the
// second paragraph (space after the first + space before the second); none
// of it reported
void tst_ReactNativeTextParagraph::boxIndentsAndSpacing()
{
    QTemporaryDir dir;
    const QString psd = writeParagraphText(dir.path(),
        u"First paragraph that is long enough to wrap onto a second line in the box\rSecond"_s,
        "/FirstLineIndent\n12.0\n/StartIndent\n10.0\n/EndIndent\n6.0\n/SpaceBefore\n8.0\n/SpaceAfter\n4.0\n");
    QVERIFY(!psd.isEmpty());
    QTemporaryDir out;
    const FixtureExport e = exportFixture(psd, &out);
    QVERIFY2(!e.code.isEmpty(), "export failed or wrote an image of its own");
    QVERIFY2(e.reported.isEmpty(), qPrintable(e.reported.join(u", "_s)));

    const QStringList texts = columnTexts(e.code);
    // First line, rest of the first paragraph, second paragraph's first
    // line (a one-line paragraph: no rest). The second paragraph is one short
    // word so that it stays on one line in any face Qt picks on the host
    // (up to 1 em per glyph: 6 x 14 px within the 192 px of the first line)
    QVERIFY2(texts.size() == 3, qPrintable(texts.join(u", "_s) + u"\n"_s + e.code));
    const QString firstLine = styleBlock(e.code, texts.at(0));
    QVERIFY2(firstLine.contains(u"marginLeft: 22,"_s), qPrintable(firstLine));
    QVERIFY2(!firstLine.contains(u"marginTop"_s), qPrintable(firstLine));
    const QString rest = styleBlock(e.code, texts.at(1));
    QVERIFY2(rest.contains(u"paddingLeft: 10,"_s), qPrintable(rest));
    QVERIFY2(rest.contains(u"paddingRight: 6,"_s), qPrintable(rest));
    QVERIFY2(rest.contains(u"textAlign: 'left'"_s), qPrintable(rest));
    const QString second = styleBlock(e.code, texts.at(2));
    QVERIFY2(second.contains(u"marginTop: 12,"_s), qPrintable(second));
    QVERIFY2(second.contains(u"marginLeft: 22,"_s), qPrintable(second));
    // The first line holds the start of the text, the rest the remainder. Where
    // the line breaks depends on the host's fonts: without any (the Windows CI
    // job) every glyph is a 1 em box and the first line is "First" alone
    const QString head = columnTextContent(e.code, texts.at(0));
    const QString tail = columnTextContent(e.code, texts.at(1));
    QVERIFY2(head.startsWith(u"First"_s), qPrintable(head));
    QVERIFY2(!head.endsWith(u' '), qPrintable(head));
    QVERIFY2(!tail.isEmpty() && !tail.startsWith(u' '), qPrintable(tail));
    QCOMPARE(QString(head + u' ' + tail),
             u"First paragraph that is long enough to wrap onto a second line in the box"_s);
    QCOMPARE(columnTextContent(e.code, texts.at(2)), u"Second"_s);
}

// Only a first-line indent: the second paragraph is set the same way
void tst_ReactNativeTextParagraph::boxFirstLineIndentOnly()
{
    QTemporaryDir dir;
    const QString psd = writeParagraphText(dir.path(), u"Short one\rShort two"_s, "/FirstLineIndent\n16.0\n");
    QVERIFY(!psd.isEmpty());
    QTemporaryDir out;
    const FixtureExport e = exportFixture(psd, &out);
    QVERIFY2(!e.code.isEmpty(), "export failed or wrote an image of its own");
    QVERIFY2(e.reported.isEmpty(), qPrintable(e.reported.join(u", "_s)));
    const QStringList texts = columnTexts(e.code);
    QVERIFY2(texts.size() == 2, qPrintable(texts.join(u", "_s) + u"\n"_s + e.code));
    for (const QString &name : texts) {
        const QString block = styleBlock(e.code, name);
        QVERIFY2(block.contains(u"marginLeft: 16,"_s), qPrintable(block));
        QVERIFY2(!block.contains(u"paddingLeft"_s), qPrintable(block));
    }
}

// "Justify Last Right" (Justification 4): stretched lines left-aligned with
// letter or word spacing, the last line right-aligned in the box width
void tst_ReactNativeTextParagraph::boxJustifyLastRight()
{
    QTemporaryDir dir;
    const QString psd = writeParagraphText(dir.path(),
        u"Justified text with enough words to wrap over a few lines of the box, ending short"_s,
        QByteArray(), true, 4);
    QVERIFY(!psd.isEmpty());
    QTemporaryDir out;
    const FixtureExport e = exportFixture(psd, &out);
    QVERIFY2(!e.code.isEmpty(), "export failed or wrote an image of its own");
    QVERIFY2(e.reported.isEmpty(), qPrintable(e.reported.join(u", "_s)));
    const QStringList texts = columnTexts(e.code);
    QVERIFY2(texts.size() >= 2, qPrintable(e.code));
    for (qsizetype i = 0; i + 1 < texts.size(); ++i)
        QVERIFY2(styleBlock(e.code, texts.at(i)).contains(u"textAlign: 'left'"_s), qPrintable(texts.at(i) + u"\n"_s + e.code));
    const QString last = styleBlock(e.code, texts.last());
    QVERIFY2(last.contains(u"textAlign: 'right'"_s), qPrintable(last + u"\n"_s + e.code));
    // The right-aligned last line is exactly as wide as the box
    QVERIFY2(last.contains(u"width: 220,"_s), qPrintable(last + u"\n"_s + e.code));
    QVERIFY(e.code.contains(u"letterSpacing"_s));
}

// Box text without paragraph settings stays one <Text> with the box width
void tst_ReactNativeTextParagraph::boxLeftAlignedStaysOneText()
{
    QTemporaryDir dir;
    const QString psd = writeParagraphText(dir.path(), u"One\rTwo"_s, QByteArray());
    QVERIFY(!psd.isEmpty());
    QTemporaryDir out;
    const FixtureExport e = exportFixture(psd, &out);
    QVERIFY2(!e.code.isEmpty(), "export failed or wrote an image of its own");
    QVERIFY2(columnTexts(e.code).isEmpty(), qPrintable(e.code));
    QVERIFY2(e.code.contains(u"{'One\\nTwo'}"_s), qPrintable(e.code));
    QVERIFY2(e.code.contains(u"width: 220,"_s), qPrintable(e.code));
}

// The underline of box text set per paragraph is drawn once, by the Rects
// (never by textDecorationLine as well), on the lines of the column: at the
// first-line indent, at the left indent of the wrapped lines, and below the
// paragraph spacing
void tst_ReactNativeTextParagraph::boxDecorationsFollowParagraphs()
{
    QTemporaryDir dir;
    const QString psd = writeParagraphText(dir.path(),
        u"First paragraph that is long enough to wrap onto a second line in the box\rSecond"_s,
        "/FirstLineIndent\n12.0\n/StartIndent\n10.0\n/EndIndent\n6.0\n/SpaceBefore\n8.0\n/SpaceAfter\n4.0\n",
        true, 0, "/Underline true\n");
    QVERIFY(!psd.isEmpty());
    QTemporaryDir out;
    const FixtureExport e = exportFixture(psd, &out);
    QVERIFY2(!e.code.isEmpty(), "export failed or wrote an image of its own");
    QVERIFY2(e.reported.isEmpty(), qPrintable(e.reported.join(u", "_s)));
    QVERIFY2(!e.code.contains(u"textDecorationLine"_s), qPrintable(e.code));
    QCOMPARE(columnTexts(e.code).size(), 3);

    // The box is at x = 20: the first line of both paragraphs starts at
    // 20 + 10 + 12, the wrapped lines at 20 + 10. The lines are 16.8 px
    // apart (14 px, auto leading), the second paragraph 4 + 8 px further.
    const QList<Bar> bars = decorationBars(e.code);
    QVERIFY2(bars.size() >= 3, qPrintable(e.code));
    QCOMPARE(bars.first().left, 42);
    QCOMPARE(bars.last().left, 42);
    for (qsizetype i = 1; i + 1 < bars.size(); ++i)
        QCOMPARE(bars.at(i).left, 30);
    for (qsizetype i = 1; i < bars.size(); ++i) {
        const int step = bars.at(i).top - bars.at(i - 1).top;
        if (i + 1 == bars.size())
            QVERIFY2(step == 28 || step == 29, qPrintable(QString::number(step) + u'\n' + e.code));
        else
            QVERIFY2(step == 16 || step == 17, qPrintable(QString::number(step) + u'\n' + e.code));
    }
    // "Second": six glyphs of at most 1 em
    QVERIFY2(bars.last().width <= 6 * 14, qPrintable(e.code));
}

// The strikethrough of a justified paragraph spans its stretched lines from
// edge to edge of the box (220 px at x = 20), the last line its own width
void tst_ReactNativeTextParagraph::boxJustifiedDecorationSpansLine()
{
    QTemporaryDir dir;
    const QString psd = writeParagraphText(dir.path(),
        u"Justified text with enough words to wrap over a few lines of the box, ending short"_s,
        QByteArray(), true, 3, "/Strikethrough true\n");
    QVERIFY(!psd.isEmpty());
    QTemporaryDir out;
    const FixtureExport e = exportFixture(psd, &out);
    QVERIFY2(!e.code.isEmpty(), "export failed or wrote an image of its own");
    QVERIFY2(e.reported.isEmpty(), qPrintable(e.reported.join(u", "_s)));
    QVERIFY2(!e.code.contains(u"textDecorationLine"_s), qPrintable(e.code));

    const QList<Bar> bars = decorationBars(e.code);
    QVERIFY2(bars.size() >= 2, qPrintable(e.code));
    QCOMPARE(bars.size(), columnTexts(e.code).size());
    for (qsizetype i = 0; i < bars.size(); ++i) {
        QCOMPARE(bars.at(i).left, 20);
        if (i + 1 < bars.size())
            QVERIFY2(bars.at(i).width == 220 || bars.at(i).width == 221, qPrintable(e.code));
        else
            QVERIFY2(bars.at(i).width < 220, qPrintable(e.code));
    }
}

// The column is made of the finished <Text>, nothing is set anew: every
// <Text> of the column has every text style the one <Text> of the same layer
// without the paragraph setting has (here faux italic, tracking and a
// leading), and the same attributes are reported
void tst_ReactNativeTextParagraph::boxColumnKeepsTextStyles()
{
    const QByteArray style = "/FauxItalic true\n/Tracking 100\n/AutoLeading false\n/Leading 20.0\n";
    QTemporaryDir dir;
    QTemporaryDir plainDir;
    const QString psd = writeParagraphText(dir.path(), u"Short one\rShort two"_s, "/FirstLineIndent\n16.0\n", true, 0, style);
    const QString plainPsd = writeParagraphText(plainDir.path(), u"Short one\rShort two"_s, QByteArray(), true, 0, style);
    QVERIFY(!psd.isEmpty() && !plainPsd.isEmpty());
    QTemporaryDir out;
    QTemporaryDir plainOut;
    const FixtureExport e = exportFixture(psd, &out);
    const FixtureExport plain = exportFixture(plainPsd, &plainOut);
    QVERIFY2(!e.code.isEmpty() && !plain.code.isEmpty(), "export failed or wrote an image of its own");
    QCOMPARE(e.reported, plain.reported);

    static const QRegularExpression textRe(u"<Text style=\\{styles\\.(\\w+)\\}>"_s);
    QVERIFY2(columnTexts(plain.code).isEmpty(), qPrintable(plain.code));
    const auto one = textRe.match(plain.code);
    QVERIFY2(one.hasMatch(), qPrintable(plain.code));
    QStringList textStyles;
    for (const QString &line : styleBlock(plain.code, one.captured(1)).split(u'\n', Qt::SkipEmptyParts)) {
        const QString name = line.trimmed().section(u':', 0, 0);
        static const QStringList box = { u"position"_s, u"left"_s, u"top"_s, u"width"_s, u"textAlign"_s };
        if (!box.contains(name))
            textStyles << line.trimmed();
    }
    QVERIFY2(textStyles.join(u' ').contains(u"lineHeight: 20,"_s), qPrintable(textStyles.join(u' ')));
    QVERIFY2(textStyles.join(u' ').contains(u"letterSpacing: "_s), qPrintable(textStyles.join(u' ')));
    QVERIFY2(textStyles.join(u' ').contains(u"fontStyle: 'italic',"_s), qPrintable(textStyles.join(u' ')));

    const QStringList texts = columnTexts(e.code);
    QCOMPARE(texts.size(), 2);
    for (const QString &name : texts) {
        QStringList block;
        for (const QString &line : styleBlock(e.code, name).split(u'\n', Qt::SkipEmptyParts))
            block << line.trimmed();
        for (const QString &styleLine : std::as_const(textStyles))
            QVERIFY2(block.contains(styleLine), qPrintable(styleLine + u'\n' + e.code));
        // ... and nothing but the paragraph's own geometry on top of them
        for (const QString &line : std::as_const(block)) {
            const QString key = line.section(u':', 0, 0);
            const bool geometry = key == "textAlign"_L1 || key == "marginLeft"_L1 || key == "width"_L1;
            QVERIFY2(textStyles.contains(line) || geometry, qPrintable(line + u'\n' + e.code));
        }
    }
}

// A forced line break is no paragraph end: only real paragraph starts get the
// first-line indent and the paragraph spacing. Each expected <Text> is
// "<geometry>|<text>": F for a first line set on its own at the left plus
// first-line indent (10 + 30), R for text the renderer wraps between the
// indents (left 10), + for the paragraph spacing (25) above it
void tst_ReactNativeTextParagraph::forcedBreakStaysInParagraph_data()
{
    QTest::addColumn<QString>("text");
    QTest::addColumn<int>("splitAt");
    QTest::addColumn<bool>("firstIndent");
    QTest::addColumn<QStringList>("expected");

    const QStringList plain { u"F|one"_s, u"R|two"_s, u"F+|three"_s };
    QTest::newRow("break") << u"one\u0003two\rthree"_s << 0 << true << plain;
    QTest::newRow("spaces before the break") << u"one  \u0003two\rthree"_s << 0 << true << plain;
    QTest::newRow("run ends before the break") << u"one\u0003two\rthree"_s << 3 << true << plain;
    QTest::newRow("run ends after the break") << u"one\u0003two\rthree"_s << 4 << true << plain;
    QTest::newRow("two breaks") << u"one\u0003\u0003two\rthree"_s << 0 << true
                                << QStringList { u"F|one"_s, u"R|\\ntwo"_s, u"F+|three"_s };
    QTest::newRow("two breaks, run between") << u"one\u0003\u0003two\rthree"_s << 4 << true
                                             << QStringList { u"F|one"_s, u"R|\\ntwo"_s, u"F+|three"_s };
    // The empty line between the break and the paragraph end keeps its height
    QTest::newRow("break before the paragraph end") << u"one\u0003\rthree"_s << 0 << true
                                                    << QStringList { u"F|one"_s, u"R| "_s, u"F+|three"_s };
    QTest::newRow("two breaks before the paragraph end") << u"one\u0003\u0003\rthree"_s << 0 << true
                                                         << QStringList { u"F|one"_s, u"R|\\n "_s, u"F+|three"_s };
    // The exporter drops blanks before the text: the positions of the breaks
    // count them
    QTest::newRow("leading spaces") << u"   one\u0003two\rthree"_s << 0 << true << plain;
    QTest::newRow("leading paragraph") << u" \r  one\u0003two\rthree"_s << 0 << true << plain;
    QTest::newRow("leading blank run") << u"   one\u0003two\rthree"_s << 2 << true << plain;
    // The text left starts after a forced break: no paragraph start
    QTest::newRow("leading break") << u"\u0003one\rtwo"_s << 0 << true
                                   << QStringList { u"R|one"_s, u"F+|two"_s };
    QTest::newRow("leading break in a blank run") << u" \u0003 one\rtwo"_s << 2 << true
                                                  << QStringList { u"R|one"_s, u"F+|two"_s };
    // Without a first-line indent the paragraph is one <Text>
    QTest::newRow("no first-line indent") << u"one\u0003two\rthree"_s << 0 << false
                                          << QStringList { u"R|one\\ntwo"_s, u"R+|three"_s };
    QTest::newRow("no first-line indent, run ends at the break") << u"one\u0003two\rthree"_s << 3 << false
                                                                 << QStringList { u"R|one\\ntwo"_s, u"R+|three"_s };
    QTest::newRow("no first-line indent, break before the end") << u"one\u0003\rthree"_s << 0 << false
                                                                << QStringList { u"R|one\\n "_s, u"R+|three"_s };
}

void tst_ReactNativeTextParagraph::forcedBreakStaysInParagraph()
{
    QFETCH(QString, text);
    QFETCH(int, splitAt);
    QFETCH(bool, firstIndent);
    QFETCH(QStringList, expected);
    QByteArray insert = "/StartIndent\n10.0\n/SpaceBefore\n25.0\n";
    if (firstIndent)
        insert += "/FirstLineIndent\n30.0\n";
    QTemporaryDir dir;
    const QString psd = writeParagraphText(dir.path(), text, insert, true, 0, {}, splitAt, "/Tracking 50\n");
    QVERIFY(!psd.isEmpty());
    QTemporaryDir out;
    const FixtureExport e = exportFixture(psd, &out);
    QVERIFY2(!e.code.isEmpty(), "export failed or wrote an image of its own");
    QVERIFY2(e.reported.isEmpty(), qPrintable(e.reported.join(u", "_s)));
    QVERIFY2(!hasLineSeparator(e.code), qPrintable(e.code));

    QStringList actual;
    for (const ColumnText &t : columnContent(e.code)) {
        QString geometry;
        if (t.style.contains(u"marginLeft: 40,"_s))
            geometry += u'F';
        if (t.style.contains(u"paddingLeft: 10,"_s))
            geometry += u'R';
        if (t.style.contains(u"marginTop: 25,"_s))
            geometry += u'+';
        QCOMPARE(t.style.count(u"margin"_s) + t.style.count(u"padding"_s), geometry.size());
        actual << geometry + u'|' + t.text;
    }
    QCOMPARE(actual, expected);
}

// Justify-all stretches the last line of a paragraph, never the line a forced
// break ends, which stays at the left. Each expected line is its text, with
// "<>" in front when it is stretched (letter spacing added)
void tst_ReactNativeTextParagraph::forcedBreakJustifyAll_data()
{
    QTest::addColumn<QString>("text");
    QTest::addColumn<QStringList>("expected");
    QTest::newRow("break") << u"one two\u0003three four\rfive"_s
                           << QStringList { u"one two"_s, u"<>three four"_s, u"<>five"_s };
    QTest::newRow("leading blanks") << u"  one two\u0003three four\rfive"_s
                                    << QStringList { u"one two"_s, u"<>three four"_s, u"<>five"_s };
    QTest::newRow("two breaks") << u"one two\u0003\u0003three four"_s
                                << QStringList { u"one two"_s, u" "_s, u"<>three four"_s };
    QTest::newRow("break before the paragraph end") << u"one two\u0003\rfive"_s
                                                    << QStringList { u"one two"_s, u" "_s, u"<>five"_s };
    // The exporter drops the empty line at the end, not what ended the line
    QTest::newRow("break at the end") << u"five\rone two\u0003"_s
                                      << QStringList { u"<>five"_s, u"one two"_s };
}

void tst_ReactNativeTextParagraph::forcedBreakJustifyAll()
{
    QFETCH(QString, text);
    QFETCH(QStringList, expected);
    QTemporaryDir dir;
    const QString psd = writeParagraphText(dir.path(), text, QByteArray(), true, 6);
    QVERIFY(!psd.isEmpty());
    QTemporaryDir out;
    const FixtureExport e = exportFixture(psd, &out);
    QVERIFY2(!e.code.isEmpty(), "export failed or wrote an image of its own");
    QVERIFY2(e.reported.isEmpty(), qPrintable(e.reported.join(u", "_s)));
    QVERIFY2(!hasLineSeparator(e.code), qPrintable(e.code));

    QStringList actual;
    for (const ColumnText &t : columnContent(e.code)) {
        QVERIFY2(t.style.contains(u"textAlign: 'left'"_s), qPrintable(e.code));
        const bool stretched = t.spanStyles.join(u' ').contains(u"letterSpacing"_s);
        actual << (stretched ? u"<>"_s : QString()) + t.text;
    }
    QCOMPARE(actual, expected);
}

// "Justify Last Right": the line a forced break ends is aligned as the last
// line of the paragraph is
void tst_ReactNativeTextParagraph::forcedBreakJustifyLastRight()
{
    QTemporaryDir dir;
    const QString psd = writeParagraphText(dir.path(), u"one two\u0003three four\rfive"_s, QByteArray(), true, 4);
    QVERIFY(!psd.isEmpty());
    QTemporaryDir out;
    const FixtureExport e = exportFixture(psd, &out);
    QVERIFY2(!e.code.isEmpty(), "export failed or wrote an image of its own");
    QVERIFY2(e.reported.isEmpty(), qPrintable(e.reported.join(u", "_s)));
    QVERIFY2(!hasLineSeparator(e.code), qPrintable(e.code));
    QStringList lines;
    for (const ColumnText &t : columnContent(e.code)) {
        lines << t.text;
        QVERIFY2(t.style.contains(u"textAlign: 'right'"_s), qPrintable(e.code));
        QVERIFY2(t.style.contains(u"width: 220,"_s), qPrintable(e.code));
        QVERIFY2(!t.spanStyles.join(u' ').contains(u"letterSpacing"_s), qPrintable(e.code));
    }
    QCOMPARE(lines, QStringList({ u"one two"_s, u"three four"_s, u"five"_s }));
}

// The bars follow the same lines: the one after a forced break is one line
// step (16.8 px) below the first, at the left indent
void tst_ReactNativeTextParagraph::forcedBreakDecorations()
{
    QTemporaryDir dir;
    const QString psd = writeParagraphText(dir.path(), u"one\u0003two\rthree"_s,
        "/FirstLineIndent\n30.0\n/StartIndent\n10.0\n/SpaceBefore\n25.0\n", true, 0, "/Underline true\n");
    QVERIFY(!psd.isEmpty());
    QTemporaryDir out;
    const FixtureExport e = exportFixture(psd, &out);
    QVERIFY2(!e.code.isEmpty(), "export failed or wrote an image of its own");
    QVERIFY2(e.reported.isEmpty(), qPrintable(e.reported.join(u", "_s)));
    QVERIFY2(!hasLineSeparator(e.code), qPrintable(e.code));
    QVERIFY2(!e.code.contains(u"textDecorationLine"_s), qPrintable(e.code));

    const QList<Bar> bars = decorationBars(e.code);
    QCOMPARE(bars.size(), 3);
    QCOMPARE(bars.at(0).left, 20 + 10 + 30);
    QCOMPARE(bars.at(1).left, 20 + 10);
    QCOMPARE(bars.at(2).left, 20 + 10 + 30);
    const int step = bars.at(1).top - bars.at(0).top;
    QVERIFY2(step == 16 || step == 17, qPrintable(QString::number(step)));
    const int paragraphStep = bars.at(2).top - bars.at(1).top; // 16.8 + 25
    QVERIFY2(paragraphStep == 41 || paragraphStep == 42, qPrintable(QString::number(paragraphStep)));

    // A forced break right before the paragraph's end leaves one empty line
    QTemporaryDir emptyDir;
    const QString emptyPsd = writeParagraphText(emptyDir.path(), u"one\u0003\rthree"_s,
        "/FirstLineIndent\n30.0\n/SpaceBefore\n25.0\n", true, 0, "/Underline true\n");
    QVERIFY(!emptyPsd.isEmpty());
    QTemporaryDir emptyOut;
    const QList<Bar> emptyBars = decorationBars(exportFixture(emptyPsd, &emptyOut).code);
    QCOMPARE(emptyBars.size(), 2);
    const int emptyStep = emptyBars.at(1).top - emptyBars.at(0).top; // 2 x 16.8 + 25
    QVERIFY2(emptyStep == 58 || emptyStep == 59, qPrintable(QString::number(emptyStep)));
}

// Box text with a forced break and nothing a column is needed for stays one
// <Text>
void tst_ReactNativeTextParagraph::forcedBreakAloneStaysOneText()
{
    QTemporaryDir dir;
    const QString psd = writeParagraphText(dir.path(), u"one\u0003two\rthree"_s, QByteArray());
    QVERIFY(!psd.isEmpty());
    QTemporaryDir out;
    const FixtureExport e = exportFixture(psd, &out);
    QVERIFY2(!e.code.isEmpty(), "export failed or wrote an image of its own");
    QVERIFY2(e.reported.isEmpty(), qPrintable(e.reported.join(u", "_s)));
    QVERIFY2(columnTexts(e.code).isEmpty(), qPrintable(e.code));
    QVERIFY2(!hasLineSeparator(e.code), qPrintable(e.code));
    QVERIFY2(e.code.contains(u"{'one\\ntwo\\nthree'}"_s), qPrintable(e.code));
}

// All caps text can grow when it is set ("\u00df" to "SS"); the bars count the
// characters as they are in the layer. The underlined word after a run with
// such a character is the whole word: as wide as after one that keeps its
// length, whatever the font
void tst_ReactNativeTextParagraph::allCapsDecorationOffsets()
{
    QList<Bar> bars;
    for (const QString &text : { u"ase two"_s, u"a\u00dfe two"_s, u"\u00df\u00df\u00df two"_s }) {
        QTemporaryDir dir;
        const QString psd = writeParagraphText(dir.path(), text, "/FirstLineIndent\n16.0\n", true, 0,
                                               "/FontCaps 2\n", 4, "/Underline true\n");
        QVERIFY(!psd.isEmpty());
        QTemporaryDir out;
        const FixtureExport e = exportFixture(psd, &out);
        QVERIFY2(!e.code.isEmpty(), "export failed or wrote an image of its own");
        QCOMPARE(columnTexts(e.code).size(), 1);
        const QList<Bar> own = decorationBars(e.code);
        QCOMPARE(own.size(), 1);
        bars << own;
    }
    // (the Svg is on whole pixels around the bar)
    for (const Bar &bar : std::as_const(bars))
        QVERIFY2(qAbs(bar.width - bars.first().width) <= 1, qPrintable(QString::number(bar.width)));
}

// Point text is not set per paragraph: its indents and spacing stay one
// <Text> and are reported
void tst_ReactNativeTextParagraph::pointTextKeepsReporting()
{
    QTemporaryDir dir;
    const QString psd = writeParagraphText(dir.path(), u"Point\rtext"_s,
                                           "/FirstLineIndent\n12.0\n/SpaceBefore\n6.0\n", false);
    QVERIFY(!psd.isEmpty());
    QTemporaryDir out;
    const FixtureExport e = exportFixture(psd, &out);
    QVERIFY2(!e.code.isEmpty(), "export failed or wrote an image of its own");
    QVERIFY(columnTexts(e.code).isEmpty());
    QVERIFY2(e.reported.contains(u"paragraph indent"_s), qPrintable(e.reported.join(u", "_s)));
    QVERIFY2(e.reported.contains(u"paragraph spacing"_s), qPrintable(e.reported.join(u", "_s)));
}

QTEST_MAIN(tst_ReactNativeTextParagraph)
#include "tst_psdexporter_reactnative_text_paragraph.moc"
