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
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guard of the React Native exporter's underline and strikethrough
// (outputTextDecorations() in src/plugins/psdexporter/reactnative/reactnative.cpp).
// textDecorationLine draws them where the font's metrics put them; the
// exporter draws each line of each decorated run as a react-native-svg Rect
// (an <Svg> on whole pixels with the Rect at its fractional place) instead:
//  - geometry(): where the Photoshop-merged composite (Image Data) of
//    psd-zoo text/underline.psd and text/strikethrough.psd, the only psd-zoo
//    files with either, has the line;
//  - partialRuns(), lines(), both(), emojiThickness(): copies of psd-zoo
//    files with the Underline / Strikethrough flag of chosen style runs
//    switched on in their EngineData (structure only: those copies have no
//    Photoshop composite of their own);
//  - render(): the two Photoshop files scored against their Image Data with
//    the metric of tst_psdexporter_similarity; QSKIPs without the capture
//    toolchain (tools/reactnative_capture) or without Roboto.
//    QTPSD_REACTNATIVE_REPORT=1 prints the scores instead of asserting.
// The thickness and the advance come from the face's own tables; without
// Roboto installed (the macOS and Windows CI runners) the exporter reads a
// substitute face, so only a plausible bar is asserted there.
// Nothing is rasterized: the text stays a native <Text>.
class tst_ReactNativeTextDecoration : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void geometry_data();
    void geometry();
    void partialRuns();
    void lines();
    void both();
    void emojiThickness();
    void render_data();
    void render();

private:
    QTemporaryDir m_tmp;
};

namespace {

struct Decoration {
    QRectF rect; // in root View pixels
    QString fill;
};

struct Export {
    QString tsx;
    QString reported;
    QStringList rasters;
    QList<Decoration> decorations;
};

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

double styleNumber(const QString &tsx, const QString &style, const QString &name)
{
    const QRegularExpression block(u"\\n  %1: \\{([^}]*)\\}"_s.arg(style));
    const auto m = block.match(tsx);
    if (!m.hasMatch())
        return qQNaN();
    const QRegularExpression value(u"\\b%1: ([-0-9.]+),"_s.arg(name));
    const auto v = value.match(m.captured(1));
    return v.hasMatch() ? v.captured(1).toDouble() : qQNaN();
}

double propNumber(const QString &tag, const QString &name)
{
    const QRegularExpression re(u"\\b%1=\\{([-0-9.]+)\\}"_s.arg(name));
    const auto m = re.match(tag);
    return m.hasMatch() ? m.captured(1).toDouble() : qQNaN();
}

Export exportFile(const QString &psd, const QString &outDir)
{
    Export ret;
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    if (!plugin->exportTo(&model, outDir, config))
        return ret;
    ret.tsx = readComponents(outDir);
    ret.reported = ReactNativeReport::reported(plugin);
    ret.rasters = ReactNativeReport::compositeRasters(outDir);
    // <Svg width={..} height={..} style={styles.styleN}> holding one <Rect>
    static const QRegularExpression svgRe(u"<Svg [^>]*style=\\{styles\\.(\\w+)\\}>\\s*(<Rect [^>]*/>)\\s*</Svg>"_s);
    auto it = svgRe.globalMatch(ret.tsx);
    while (it.hasNext()) {
        const auto m = it.next();
        const QString rect = m.captured(2);
        const double left = styleNumber(ret.tsx, m.captured(1), u"left"_s);
        const double top = styleNumber(ret.tsx, m.captured(1), u"top"_s);
        static const QRegularExpression fillRe(u"fill=\"([^\"]+)\""_s);
        Decoration d;
        d.rect = QRectF(left + propNumber(rect, u"x"_s), top + propNumber(rect, u"y"_s),
                        propNumber(rect, u"width"_s), propNumber(rect, u"height"_s));
        d.fill = fillRe.match(rect).captured(1);
        ret.decorations.append(d);
    }
    return ret;
}

// A copy of a psd-zoo file with "/<key> false" of the given occurrences in
// its EngineData switched to "/<key> true " (same length; an empty list
// switches every one). The n-th occurrence is the n-th style run's.
QString patched(const QString &dir, const QString &zooFile, const QByteArray &key, const QList<int> &which)
{
    QFile in(QStringLiteral(PSD_ZOO_DIR) + u'/' + zooFile);
    if (!in.open(QIODevice::ReadOnly))
        return {};
    QByteArray data = in.readAll();
    const QByteArray off = '/' + key + " false";
    const QByteArray on = '/' + key + " true ";
    int n = 0;
    for (qsizetype i = data.indexOf(off); i >= 0; i = data.indexOf(off, i + 1), ++n) {
        if (which.isEmpty() || which.contains(n))
            data.replace(i, off.size(), on);
    }
    if (n == 0)
        return {};
    static int serial = 0;
    const QString out = dir + u"/patched%1.psd"_s.arg(++serial);
    QFile o(out);
    if (!o.open(QIODevice::WriteOnly) || o.write(data) != data.size())
        return {};
    return out;
}

QString newDir(const QTemporaryDir &tmp)
{
    static int serial = 0;
    const QString dir = tmp.path() + u"/export%1"_s.arg(++serial);
    QDir().mkpath(dir);
    return dir;
}

// The thickness is read from the font the exporter resolves for the run.
// Where Roboto (the font of the psd-zoo text files) is not installed, as on
// the macOS and Windows CI runners, that is a substitute face with its own
// tables: only a plausible bar can be asserted there
bool robotoInstalled()
{
    return QFontDatabase::hasFamily(u"Roboto"_s)
        && QRawFont::fromFont(QFont(u"Roboto"_s)).familyName() == u"Roboto"_s;
}

void checkThickness(double height, double pixelSize, double expected)
{
    if (robotoInstalled()) {
        QVERIFY2(qAbs(height - expected) <= 0.05, qPrintable(QString::number(height)));
    } else {
        QVERIFY2(height > 0 && height <= pixelSize / 8.0, qPrintable(QString::number(height)));
    }
}

void checkNative(const Export &e)
{
    QVERIFY2(!e.tsx.isEmpty(), "no components/*.tsx written");
    QVERIFY2(e.tsx.contains(u"<Text"_s), "the text is not a native <Text>");
    QVERIFY2(!e.tsx.contains(u"textDecorationLine"_s), "textDecorationLine is still emitted");
    QCOMPARE(e.rasters, QStringList());
}

} // namespace

void tst_ReactNativeTextDecoration::initTestCase()
{
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR) + u"/text/underline.psd"_s))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("ReactNative"));
    QVERIFY(m_tmp.isValid());
}

// The line where Photoshop's composite has it (y = 100 is the baseline in
// both files):
//  text/underline (Roboto 36 px, "Underline" at x = 30): columns 30-180, row
//  105 60% grey, row 106 black: about y 105.24-107.0;
//  text/strikethrough (Roboto 30 px, "Strikethrough" at x = 20): columns
//  20-198, rows 84 and 85 equally grey: centred on y = 85.0.
// The thickness is the font's underline thickness (Roboto post: 100 / 2048
// em) and strikeout size (Roboto OS/2: 102 / 2048 em).
void tst_ReactNativeTextDecoration::geometry_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("left");
    QTest::addColumn<double>("right");
    QTest::addColumn<double>("centre");
    QTest::addColumn<double>("thickness");
    QTest::addColumn<double>("size");
    QTest::newRow("underline") << u"text/underline.psd"_s << 30.0 << 181.0 << 106.12 << 36 * 100 / 2048.0 << 36.0;
    QTest::newRow("strikethrough") << u"text/strikethrough.psd"_s << 20.0 << 199.0 << 85.0 << 30 * 102 / 2048.0 << 30.0;
}

void tst_ReactNativeTextDecoration::geometry()
{
    QFETCH(QString, file);
    QFETCH(double, left);
    QFETCH(double, right);
    QFETCH(double, centre);
    QFETCH(double, thickness);
    QFETCH(double, size);
    const Export e = exportFile(QStringLiteral(PSD_ZOO_DIR) + u'/' + file, newDir(m_tmp));
    checkNative(e);
    QVERIFY2(e.reported.isEmpty(), qPrintable(u"unexpected omission: "_s + e.reported));
    QCOMPARE(e.decorations.size(), 1);
    const Decoration &d = e.decorations.first();
    QCOMPARE(d.fill, u"#000000"_s);
    // The advance comes from the font file, so allow a pixel of rounding
    QVERIFY2(qAbs(d.rect.left() - left) <= 1.0, qPrintable(QString::number(d.rect.left())));
    // A substitute face for Roboto has its own advances
    if (robotoInstalled())
        QVERIFY2(qAbs(d.rect.right() - right) <= 1.5, qPrintable(QString::number(d.rect.right())));
    else
        QVERIFY2(d.rect.width() > (right - left) / 2, qPrintable(QString::number(d.rect.width())));
    QVERIFY2(qAbs(d.rect.center().y() - centre) <= 0.25, qPrintable(QString::number(d.rect.center().y())));
    checkThickness(d.rect.height(), size, thickness);
}

// A run that covers only part of the layer: text/list_numbered_mixed_fonts
// has the runs "Regular\n", "Bold\n" and "Italic" (Roboto 24 px, leading
// 28.8 px, left aligned); each underlined alone gets one line of its own
// width on its own line
void tst_ReactNativeTextDecoration::partialRuns()
{
    QList<Decoration> lines;
    for (int run = 0; run < 3; ++run) {
        const QString psd = patched(m_tmp.path(), u"text/list_numbered_mixed_fonts.psd"_s, "Underline", { run });
        QVERIFY(!psd.isEmpty());
        const Export e = exportFile(psd, newDir(m_tmp));
        checkNative(e);
        QCOMPARE(e.decorations.size(), 1);
        lines.append(e.decorations.first());
    }
    for (int run = 0; run < 3; ++run) {
        QVERIFY(lines.at(run).rect.width() > 20);
        QVERIFY2(qAbs(lines.at(run).rect.left() - lines.first().rect.left()) <= 1.0,
                 qPrintable(QString::number(lines.at(run).rect.left())));
        checkThickness(lines.at(run).rect.height(), 24, 24 * 100 / 2048.0);
        if (QTest::currentTestFailed())
            return;
    }
    // "Regular" is longer than "Bold"
    QVERIFY(lines.at(0).rect.width() > lines.at(1).rect.width() + 20);
    for (int run = 1; run < 3; ++run) {
        const double step = lines.at(run).rect.center().y() - lines.at(run - 1).rect.center().y();
        QVERIFY2(qAbs(step - 28.8) <= 0.6, qPrintable(QString::number(step)));
    }
}

// Every line of a multi-line run: text/multiline ("Line One\nLine Two\n
// Line Three", one run, leading 42 px)
void tst_ReactNativeTextDecoration::lines()
{
    const QString psd = patched(m_tmp.path(), u"text/multiline.psd"_s, "Underline", {});
    QVERIFY(!psd.isEmpty());
    const Export e = exportFile(psd, newDir(m_tmp));
    checkNative(e);
    QCOMPARE(e.decorations.size(), 3);
    for (int i = 1; i < 3; ++i) {
        const double step = e.decorations.at(i).rect.center().y() - e.decorations.at(i - 1).rect.center().y();
        QVERIFY2(qAbs(step - 42) <= 0.6, qPrintable(QString::number(step)));
        QVERIFY2(qAbs(e.decorations.at(i).rect.left() - e.decorations.first().rect.left()) <= 1.0,
                 qPrintable(QString::number(e.decorations.at(i).rect.left())));
    }
    // "Line Three" is the longest line
    QVERIFY(e.decorations.at(2).rect.width() > e.decorations.at(0).rect.width());
}

// Underline and strikethrough on one run: two lines of the same extent,
// 0.17 + 0.5 of the size apart
void tst_ReactNativeTextDecoration::both()
{
    const QString psd = patched(m_tmp.path(), u"text/underline.psd"_s, "Strikethrough", {});
    QVERIFY(!psd.isEmpty());
    const Export e = exportFile(psd, newDir(m_tmp));
    checkNative(e);
    QCOMPARE(e.decorations.size(), 2);
    const QRectF under = e.decorations.at(0).rect;
    const QRectF strike = e.decorations.at(1).rect;
    QVERIFY2(qAbs(under.center().y() - 106.12) <= 0.25, qPrintable(QString::number(under.center().y())));
    QVERIFY2(qAbs(under.center().y() - strike.center().y() - 0.67 * 36) <= 0.05,
             qPrintable(QString::number(under.center().y() - strike.center().y())));
    QCOMPARE(strike.left(), under.left());
    QCOMPARE(strike.width(), under.width());
}

// A colour emoji font: QRawFont reports the strike size of a bitmap font as
// its units per em, so the thickness is read with the head table's
// (Noto Color Emoji post: 131 / 2048 em), never a line as tall as the glyph
void tst_ReactNativeTextDecoration::emojiThickness()
{
    const QString psd = patched(m_tmp.path(), u"text/emoji.psd"_s, "Underline", { 2 });
    QVERIFY(!psd.isEmpty());
    const Export e = exportFile(psd, newDir(m_tmp));
    QVERIFY(!e.tsx.isEmpty());
    QVERIFY(!e.tsx.contains(u"textDecorationLine"_s));
    QCOMPARE(e.decorations.size(), 1);
    QVERIFY2(e.decorations.first().rect.height() <= 36 / 8.0, qPrintable(QString::number(e.decorations.first().rect.height())));
    QVERIFY(e.decorations.first().rect.width() > 0);
}

void tst_ReactNativeTextDecoration::render_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floorScore");
    // Measured with this exporter (Chromium headless, fonts-roboto) minus
    // 1.5; textDecorationLine scored 90.00 and 93.33
    QTest::newRow("underline") << u"text/underline.psd"_s << 90.8;          // 92.35
    QTest::newRow("strikethrough") << u"text/strikethrough.psd"_s << 94.0;  // 95.48
}

void tst_ReactNativeTextDecoration::render()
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

QTEST_MAIN(tst_ReactNativeTextDecoration)
#include "tst_psdexporter_reactnative_text_decoration.moc"
