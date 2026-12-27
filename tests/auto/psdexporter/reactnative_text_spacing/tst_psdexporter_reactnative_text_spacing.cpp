// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "reactnativereport.h"
#include "policyfixtures.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QFontDatabase>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Character spacing of text in the React Native exporter (outputText(),
// textRunStyles() and reactNativeTextSpacingOmissions() in
// src/plugins/psdexporter/reactnative/reactnative.cpp):
//  - drawn natively: tracking as letterSpacing, the leading as lineHeight,
//    one baseline shift for the whole text as the position of the <Text>.
//    psd-zoo text/tracking, text/leading and text/baseline_shift score
//    against their Photoshop-merged Image Data (the only ground truth); the
//    ink of the captures sits within half a pixel of Photoshop's, so no
//    fault was found in these;
//  - what a <Text> cannot draw keeps the native <Text> and is reported as
//    layer name + attribute: "superscript", "subscript", "manual kerning",
//    "kerning mode" (AutoKerning false) and "line leading" (lines whose own
//    leading differs from the layer's largest). psd-zoo has no sample of
//    these, so they are checked on files written with QPsdWriter, whose
//    pixels are never compared (no ground truth).
// structure tests need no toolchain; render() QSKIPs without the capture
// toolchain of tools/reactnative_capture or without Roboto.
// QTPSD_REACTNATIVE_REPORT=1 prints the scores instead of asserting floors.
class tst_ReactNativeTextSpacing : public QObject
{
    Q_OBJECT
private slots:
    void fixtures_data();
    void fixtures();
    void baselineShift();
    void zooStructure_data() { addZooRows(); }
    void zooStructure();
    void render_data() { addZooRows(); }
    void render();

private:
    static void addZooRows();
};

namespace {

const QStringList spacingAttributes {
    u"superscript"_s, u"subscript"_s, u"manual kerning"_s, u"kerning mode"_s, u"line leading"_s,
};

constexpr char SpacingLayerName[] = "Spacing Text";

// One style run of a fixture text layer
struct FixtureRun {
    QString text;
    double fontSize = 24.0;
    double tracking = 0.0;      // 1/1000 em
    double leading = 0.0;       // > 0: AutoLeading false
    int fontBaseline = 0;       // 1 superscript, 2 subscript
    double kerning = 0.0;       // manual kerning, 1/1000 em
    bool autoKerning = true;
    double baselineShift = 0.0; // points, positive up
};

QVariant spacingTypeTool(const QList<FixtureRun> &runs, const QPointF &origin, const QRectF &bounds)
{
    using namespace PolicyFixtures::detail;
    QString text;
    QCborArray styleRuns, styleLengths;
    for (const FixtureRun &r : runs) {
        const QCborArray fill { 1.0, 0.1, 0.2, 0.8 };
        QCborMap style {
            { u"Font"_s, 0 },
            { u"FontSize"_s, r.fontSize },
            { u"AutoKerning"_s, r.autoKerning },
            { u"FillColor"_s, QCborMap { { u"Type"_s, 1 }, { u"Values"_s, fill } } },
            { u"FontBaseline"_s, r.fontBaseline },
            { u"Kerning"_s, r.kerning },
        };
        if (r.tracking != 0.0)
            style.insert(u"Tracking"_s, r.tracking);
        if (r.leading > 0.0) {
            style.insert(u"AutoLeading"_s, false);
            style.insert(u"Leading"_s, r.leading);
        }
        if (r.baselineShift != 0.0)
            style.insert(u"BaselineShift"_s, r.baselineShift);
        styleRuns.append(QCborMap { { u"StyleSheet"_s, QCborMap { { u"StyleSheetData"_s, style } } } });
        styleLengths.append(qint64(r.text.size()));
        text += r.text;
    }
    // The text ends with '\r', which belongs to the last run
    styleLengths[styleLengths.size() - 1] = styleLengths.at(styleLengths.size() - 1).toInteger() + 1;
    text.replace(u'\n', u'\r');
    const qint64 length = text.size() + 1;
    const QCborMap engineDict {
        { u"Editor"_s, QCborMap { { u"Text"_s, text + u'\r' } } },
        { u"ParagraphRun"_s, QCborMap {
              { u"RunArray"_s, QCborArray { QCborMap {
                    { u"ParagraphSheet"_s, QCborMap {
                          { u"DefaultStyleSheet"_s, 0 },
                          { u"Properties"_s, QCborMap { { u"Justification"_s, 0 } } },
                      } },
                } } },
              { u"RunLengthArray"_s, QCborArray { length } },
              { u"IsJoinable"_s, 1 },
          } },
        { u"StyleRun"_s, QCborMap {
              { u"RunArray"_s, styleRuns },
              { u"RunLengthArray"_s, styleLengths },
              { u"IsJoinable"_s, 2 },
          } },
        { u"AntiAlias"_s, 4 },
        { u"UseFractionalGlyphWidths"_s, true },
    };
    const QCborArray baseFill { 1.0, 0.0, 0.0, 0.0 };
    const QCborMap baseStyle {
        { u"Font"_s, 0 },
        { u"FontSize"_s, 24.0 },
        { u"AutoKerning"_s, true },
        { u"FillColor"_s, QCborMap { { u"Type"_s, 1 }, { u"Values"_s, baseFill } } },
    };
    const QCborMap resources {
        { u"FontSet"_s, QCborArray { QCborMap {
              { u"Name"_s, u"ArialMT"_s },
              { u"Script"_s, 0 },
              { u"FontType"_s, 1 },
              { u"Synthetic"_s, 0 },
          } } },
        { u"StyleSheetSet"_s, QCborArray { QCborMap {
              { u"Name"_s, u"Normal RGB"_s },
              { u"StyleSheetData"_s, baseStyle },
          } } },
    };
    const QCborMap root {
        { u"EngineDict"_s, engineDict },
        { u"ResourceDict"_s, resources },
        { u"DocumentResources"_s, resources },
    };
    QByteArray engine = "\n\n";
    engineMap(engine, root, 0);

    const auto box = [&](const QByteArray &classID) {
        return var(descriptor(classID, {
            { "Left", unitFloat("#Pnt", bounds.left()) },
            { "Top ", unitFloat("#Pnt", bounds.top()) },
            { "Rght", unitFloat("#Pnt", bounds.right()) },
            { "Btom", unitFloat("#Pnt", bounds.bottom()) },
        }));
    };
    const QPsdDescriptor textData = descriptor("TxLr", {
        { "Txt ", QString(text).replace(u'\r', u'\n') },
        { "textGridding", enumValue("textGridding", "None") },
        { "Ornt", enumValue("Ornt", "Hrzn") },
        { "AntA", enumValue("Annt", "antiAliasSharp") },
        { "bounds", box("bounds") },
        { "boundingBox", box("boundingBox") },
        { "TextIndex", 0 },
        { "EngineData", engine },
    });
    const QPsdDescriptor warpData = descriptor("warp", {
        { "warpStyle", enumValue("warpStyle", "warpNone") },
        { "warpValue", 0.0 },
        { "warpPerspective", 0.0 },
        { "warpPerspectiveOther", 0.0 },
        { "warpRotate", enumValue("Ornt", "Hrzn") },
    });
    QPsdTypeToolObjectSetting tysh;
    tysh.setTransform({ 1.0, 0.0, 0.0, 1.0, origin.x(), origin.y() });
    tysh.setTextData(textData);
    tysh.setWarpData(warpData);
    tysh.setRectF(bounds);
    return QVariant::fromValue(tysh);
}

QString writeSpacingFixture(const QString &dir, const QString &fileName, const QList<FixtureRun> &runs, QString *error)
{
    using namespace PolicyFixtures::detail;
    const QPointF origin(40, 100);
    const QRectF bounds(QPointF(0, -24), QPointF(120, 40));
    const QRect rect = bounds.translated(origin).toAlignedRect();
    const Layer text = makeLayer(SpacingLayerName, rect, QColor(), {
        { "lyid", layerId(PolicyFixtures::FeatureLayerId) },
        { "TySh", spacingTypeTool(runs, origin, bounds) },
    });
    return write(dir, fileName, { pixelLayer(), text }, mergedImage(), error);
}

QString readComponents(const QString &dir)
{
    QString all;
    QDirIterator it(dir + u"/components"_s, { u"*.tsx"_s }, QDir::Files);
    while (it.hasNext()) {
        QFile f(it.next());
        if (f.open(QIODevice::ReadOnly))
            all += QString::fromUtf8(f.readAll());
    }
    return all;
}

// Exports psd into dir; the components and the report ("layer '<name>':
// <attribute>" lines)
bool exportPsd(const QString &psd, const QString &dir, QString *tsx, QString *reported)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    if (!plugin->exportTo(&model, dir, config))
        return false;
    *tsx = readComponents(dir);
    *reported = ReactNativeReport::reported(plugin);
    return ReactNativeReport::reportFile(dir) == (reported->isEmpty() ? QString() : *reported);
}

// The spacing attributes among the reported omissions, each with its layer
QStringList spacingOmissions(const QString &reported)
{
    QStringList ret;
    const QStringList lines = reported.split(u'\n', Qt::SkipEmptyParts);
    for (const QString &line : lines) {
        for (const QString &attribute : spacingAttributes) {
            if (line.endsWith(u"': "_s + attribute))
                ret.append(line);
        }
    }
    return ret;
}

// Every text stays a native <Text>; no raster of the composite
void verifyNativeText(const QString &dir, const QString &tsx)
{
    QVERIFY2(tsx.contains(u"<Text"_s), "no <Text> in the export");
    QCOMPARE(ReactNativeReport::compositeRasters(dir), QStringList());
}

} // namespace

void tst_ReactNativeTextSpacing::fixtures_data()
{
    QTest::addColumn<QList<FixtureRun>>("runs");
    QTest::addColumn<QStringList>("omitted");   // spacing attributes reported
    QTest::addColumn<QStringList>("expects");   // fragments of the export

    const auto run = [](const QString &text) { FixtureRun r; r.text = text; return r; };
    {
        FixtureRun r = run(u"Tracked"_s);
        r.tracking = 200; // 200/1000 em of 24 px
        QTest::newRow("tracking") << QList<FixtureRun> { r } << QStringList() << QStringList { u"letterSpacing: 4.8,"_s };
    }
    {
        FixtureRun r = run(u"Line one\nLine two"_s);
        r.leading = 30;
        QTest::newRow("leading") << QList<FixtureRun> { r } << QStringList() << QStringList { u"lineHeight: 30,"_s };
    }
    {
        FixtureRun sup = run(u"2"_s);
        sup.fontBaseline = 1;
        QTest::newRow("superscript") << QList<FixtureRun> { run(u"x"_s), sup }
                                     << QStringList { u"superscript"_s } << QStringList { u"{'x2'}"_s };
    }
    {
        FixtureRun sub = run(u"2"_s);
        sub.fontBaseline = 2;
        QTest::newRow("subscript") << QList<FixtureRun> { run(u"H"_s), sub, run(u"O"_s) }
                                   << QStringList { u"subscript"_s } << QStringList { u"{'H2O'}"_s };
    }
    {
        FixtureRun a = run(u"A"_s);
        a.kerning = -80;
        QTest::newRow("manual kerning") << QList<FixtureRun> { a, run(u"V"_s) }
                                        << QStringList { u"manual kerning"_s } << QStringList();
    }
    {
        FixtureRun r = run(u"AVATAR"_s);
        r.autoKerning = false;
        QTest::newRow("kerning off") << QList<FixtureRun> { r } << QStringList { u"kerning mode"_s } << QStringList();
    }
    {
        // The second line advances by its own leading, the largest: drawn
        FixtureRun one = run(u"Line one\n"_s);
        one.leading = 30;
        FixtureRun two = run(u"Line two"_s);
        two.leading = 60;
        QTest::newRow("larger second line") << QList<FixtureRun> { one, two }
                                            << QStringList() << QStringList { u"lineHeight: 60,"_s };
    }
    {
        // The third line's leading is smaller than the second one's
        FixtureRun one = run(u"a\n"_s);
        one.leading = 30;
        FixtureRun two = run(u"b\n"_s);
        two.leading = 60;
        FixtureRun three = run(u"c"_s);
        three.leading = 30;
        QTest::newRow("line leading") << QList<FixtureRun> { one, two, three }
                                      << QStringList { u"line leading"_s } << QStringList { u"lineHeight: 60,"_s };
    }
    {
        // The first line's leading never moves a line of point text, but
        // the one lineHeight is the largest
        FixtureRun one = run(u"Line one\n"_s);
        one.leading = 60;
        FixtureRun two = run(u"Line two"_s);
        two.leading = 30;
        QTest::newRow("first line leading") << QList<FixtureRun> { one, two }
                                            << QStringList { u"line leading"_s } << QStringList();
    }
    {
        // Mixed leading on one line: Photoshop takes the largest, as the
        // lineHeight does
        FixtureRun big = run(u"Big "_s);
        big.leading = 60;
        FixtureRun small = run(u"small"_s);
        small.leading = 30;
        QTest::newRow("mixed leading on one line") << QList<FixtureRun> { big, small }
                                                   << QStringList() << QStringList { u"lineHeight: 60,"_s };
    }
    {
        FixtureRun one = run(u"a\n"_s);
        one.leading = 30;
        FixtureRun two = run(u"b"_s);
        two.leading = 30;
        QTest::newRow("equal line leading") << QList<FixtureRun> { one, two }
                                            << QStringList() << QStringList { u"lineHeight: 30,"_s };
    }
}

void tst_ReactNativeTextSpacing::fixtures()
{
    QFETCH(QList<FixtureRun>, runs);
    QFETCH(QStringList, omitted);
    QFETCH(QStringList, expects);
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString error;
    const QString psd = writeSpacingFixture(out.filePath(u"psd"_s), u"spacing.psd"_s, runs, &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));
    const QString dir = out.filePath(u"export"_s);
    QVERIFY(QDir().mkpath(dir));
    QString tsx, reported;
    QVERIFY2(exportPsd(psd, dir, &tsx, &reported), "export failed or its report file differs");
    verifyNativeText(dir, tsx);

    QStringList expected;
    for (const QString &attribute : std::as_const(omitted))
        expected.append(u"layer '%1': %2"_s.arg(QLatin1StringView(SpacingLayerName), attribute));
    QCOMPARE(spacingOmissions(reported), expected);
    for (const QString &expect : std::as_const(expects))
        QVERIFY2(tsx.contains(expect), qPrintable(u"missing in the export: "_s + expect + u"\n"_s + tsx));
}

// One baseline shift for the whole text moves the <Text> up by it
void tst_ReactNativeTextSpacing::baselineShift()
{
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");
    const auto topOf = [](double shift) -> int {
        QTemporaryDir out;
        if (!out.isValid())
            return INT_MIN;
        FixtureRun r;
        r.text = u"Shifted"_s;
        r.baselineShift = shift;
        QString error;
        const QString psd = writeSpacingFixture(out.filePath(u"psd"_s), u"shift.psd"_s, { r }, &error);
        const QString dir = out.filePath(u"export"_s);
        QString tsx, reported;
        if (psd.isEmpty() || !QDir().mkpath(dir) || !exportPsd(psd, dir, &tsx, &reported))
            return INT_MIN;
        if (!spacingOmissions(reported).isEmpty() || reported.contains(u"baseline shift"_s))
            return INT_MIN;
        static const QRegularExpression top(u"top: (-?\\d+),\\s+width: \\d+,\\s+fontFamily"_s);
        const auto match = top.match(tsx);
        return match.hasMatch() ? match.captured(1).toInt() : INT_MIN;
    };
    const int unshifted = topOf(0);
    const int up = topOf(10);
    const int down = topOf(-6);
    QVERIFY(unshifted != INT_MIN && up != INT_MIN && down != INT_MIN);
    QCOMPARE(up, unshifted - 10);
    QCOMPARE(down, unshifted + 6);
}

void tst_ReactNativeTextSpacing::addZooRows()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QStringList>("expects");
    QTest::addColumn<double>("floorScore");
    // Floors: the score measured with this exporter (Chromium's text
    // rasterization, fonts-roboto) minus 1.5
    QTest::newRow("tracking") << u"text/tracking.psd"_s
                              << QStringList { u"letterSpacing: 7.2,"_s } << 95.3; // 96.85
    QTest::newRow("leading") << u"text/leading.psd"_s
                             << QStringList { u"lineHeight: 48,"_s } << 92.7; // 94.26
    QTest::newRow("baseline_shift") << u"text/baseline_shift.psd"_s
                                    << QStringList { u"top: 67,"_s } << 96.2; // 97.73
}

void tst_ReactNativeTextSpacing::zooStructure()
{
    QFETCH(QString, file);
    QFETCH(QStringList, expects);
    const QString psd = QStringLiteral(PSD_ZOO_DIR) + u'/' + file;
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString tsx, reported;
    QVERIFY2(exportPsd(psd, out.path(), &tsx, &reported), "export failed or its report file differs");
    verifyNativeText(out.path(), tsx);
    // Drawn natively: nothing of the spacing is reported
    QVERIFY2(reported.isEmpty(), qPrintable(u"unexpected omission: "_s + reported));
    // The absolute top of a <Text> comes from the font's ascent, so it is
    // only checked when the file's face (Roboto) is installed; without it
    // Qt substitutes another face (macOS, Windows). baselineShift() checks
    // the shift itself independently of the font.
    const bool roboto = QFontDatabase::hasFamily(u"Roboto"_s);
    for (const QString &expect : std::as_const(expects)) {
        if (expect.startsWith(u"top: "_s) && !roboto)
            continue;
        QVERIFY2(tsx.contains(expect), qPrintable(u"missing in the export: "_s + expect));
    }
}

void tst_ReactNativeTextSpacing::render()
{
    QFETCH(QString, file);
    QFETCH(double, floorScore);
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
    if (ReactNativeCapture::reportOnly()) {
        qInfo("%s: %.2f", qPrintable(file), score);
        return;
    }
    QVERIFY2(score >= floorScore, qPrintable(u"%1: %2% < floor %3%"_s.arg(file).arg(score, 0, 'f', 2).arg(floorScore)));
}

QTEST_MAIN(tst_ReactNativeTextSpacing)
#include "tst_psdexporter_reactnative_text_spacing.moc"
