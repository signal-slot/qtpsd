// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QFontDatabase>
#include <QtTest/QtTest>

#include "renderdiff.h"
#include "slintcapture.h"

#include <cstdio>

using namespace Qt::StringLiterals;

// Scored guard of the Slint export of every Photoshop-authored .psd/.psb of
// psd-zoo/text/. Per file: the export succeeds, images/ holds only allowed
// images, and the FemtoVG render of MainWindow.slint (shared/slintcapture.h)
// meets two floors against the file's own Photoshop-merged Image Data:
//
// - overlap, the main one: RenderDiff::inkOverlap (shared/renderdiff.h), how
//   much of the ink of the two images falls on the same pixels. Floor: the
//   measured value minus 1 (not below 0).
// - score: the similarity metric of compareImages. Floor: the measured value
//   minus 6. It is loose on purpose. It barely sees thin text (a blank render
//   gets 88 to 97), and correcting the position of a text lowers it on files
//   such as align_right, single_text_layer and strikethrough while the overlap
//   rises.
//
// Many overlaps are near 0 today (lists drawn on one line, for example); they
// are recorded as they are, so that a floor of 0 asserts nothing there.
//
// The two floors are skipped without the capture tools, and for a file whose
// exported font family is not installed (measured with Roboto and Noto).
// Every scored file prints "SCORE <file> overlap <value> score <value>".
// QTPSD_SLINT_REPORT=1 renders every file twice, prints the lower values, the
// image count and the reported attributes, and does not assert the floors.
class tst_SlintGuardText : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void coverage();
    void guard_data();
    void guard();

private:
    QString m_zoo;
    QString m_root;
};

namespace {

// To stdout rather than qInfo(): Qt Test drops messages after 2000, which the
// warnings of the PSD parser use up
void print(const QString &line)
{
    std::printf("%s\n", qPrintable(line));
    std::fflush(stdout);
}

QStringList zooFiles(const QString &zoo)
{
    QStringList files;
    const QDir dir(zoo + u"/text"_s);
    for (const QString &f : dir.entryList({ u"*.psd"_s, u"*.psb"_s }, QDir::Files, QDir::Name))
        files << u"text/"_s + f;
    return files;
}

// The font families named in the exported .slint files that are not installed
QStringList missingFonts(const QString &exportDir)
{
    static const QRegularExpression re(uR"re(\bfont-family:\s*"([^"]+)")re"_s);
    QStringList missing;
    QDirIterator it(exportDir, { u"*.slint"_s }, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QFile file(it.next());
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
            continue;
        auto matches = re.globalMatch(QString::fromUtf8(file.readAll()));
        while (matches.hasNext()) {
            const QString family = matches.next().captured(1);
            if (!QFontDatabase::hasFamily(family) && !missing.contains(family))
                missing.append(family);
        }
    }
    return missing;
}

// Row comment: measured overlap and score (the lower of two renders, Linux,
// slint-viewer 1.19.1 FemtoVG), image files written, attributes reported as
// unsupported ("layer: attribute").
struct Row { const char *file; double overlap; double score; };
const Row rows[] = {
    { "text/align_center.psd", 73.66, 91.33 }, // measured 74.66, 97.33; images 1; reported: none
    { "text/align_justify.psd", 0.00, 93.62 }, // measured 0.00, 99.62; images 1; reported: Justify: text justification
    { "text/align_left.psd", 75.65, 88.81 }, // measured 76.65, 94.81; images 1; reported: none
    { "text/align_right.psd", 74.55, 87.23 }, // measured 75.55, 93.23; images 1; reported: none
    { "text/all_caps.psd", 32.66, 75.39 }, // measured 33.66, 81.39; images 1; reported: none
    { "text/anti_alias_crisp.psd", 84.12, 89.53 }, // measured 85.12, 95.53; images 1; reported: none
    { "text/anti_alias_none.psd", 84.95, 93.81 }, // measured 85.95, 99.81; images 1; reported: NoAA: anti-aliasing None
    { "text/anti_alias_sharp.psd", 85.51, 88.96 }, // measured 86.51, 94.96; images 1; reported: none
    { "text/anti_alias_smooth.psd", 87.71, 91.05 }, // measured 88.71, 97.05; images 1; reported: none
    { "text/anti_alias_strong.psd", 87.58, 92.78 }, // measured 88.58, 98.78; images 1; reported: Strong: anti-aliasing Strong
    { "text/baseline_shift.psd", 34.35, 74.43 }, // measured 35.35, 80.43; images 1; reported: BaselineShift: baseline shift
    { "text/bold.psd", 71.16, 80.37 }, // measured 72.16, 86.37; images 1; reported: none
    { "text/drop_shadow.psd", 98.69, 93.97 }, // measured 99.69, 99.97; images 2; reported: Shadow: drop shadow blur
    { "text/emoji.psd", 38.17, 54.76 }, // measured 39.17, 60.76; images 1; reported: 😀🚀❤: color emoji glyphs
    { "text/faux_bold.psd", 42.88, 72.60 }, // measured 43.88, 78.60; images 1; reported: none
    { "text/faux_italic.psd", 24.60, 80.64 }, // measured 25.60, 86.64; images 1; reported: none
    { "text/horizontal_scale.psd", 32.09, 68.94 }, // measured 33.09, 74.94; images 1; reported: HScale: glyph scale
    { "text/hyphenation.psd", 0.00, 93.81 }, // measured 0.00, 99.81; images 1; reported: none
    { "text/indent_lr.psd", 0.00, 93.64 }, // measured 0.00, 99.64; images 1; reported: none
    { "text/italic.psd", 23.66, 73.99 }, // measured 24.66, 78.80, 27.40 (floor 26.40), 79.99 before the text baseline fix: the baseline is Photoshop's now, the glyphs stay 2px and more too far left; images 1; reported: none
    { "text/justify_all.psd", 0.00, 93.76 }, // measured 0.00, 99.76; images 1; reported: This text is fully justified including the last line of each pa: text justification
    { "text/large_font.psd", 81.36, 89.60 }, // measured 82.36, 95.60; images 1; reported: none
    { "text/leading.psd", 10.85, 82.52 }, // measured 11.85, 88.52; images 1; reported: Leading: leading
    { "text/list_alpha_lower.psd", 3.49, 84.88 }, // measured 4.49, 90.88; images 1; reported: Apples Pears Plums: list marker
    { "text/list_alpha_upper.psd", 6.45, 85.02 }, // measured 7.45, 91.02; images 1; reported: Apples Pears Plums: list marker
    { "text/list_bullet.psd", 5.00, 84.84 }, // measured 6.00, 90.84; images 1; reported: Apples Pears Plums: list marker
    { "text/list_bullet_bold_font.psd", 8.92, 64.99 }, // measured 9.92, 70.99; images 1; reported: Apples Pears Plums: list marker
    { "text/list_bullet_centered.psd", 6.14, 83.31 }, // measured 7.14, 89.31; images 1; reported: One Two Three: list marker
    { "text/list_bullet_colored.psd", 6.75, 77.08 }, // measured 7.75, 83.08; images 1; reported: Red Green Blue: list marker
    { "text/list_bullet_paragraph_box.psd", 0.00, 91.18 }, // measured 0.00, 97.18; images 1; reported: A first item long enough to wrap onto a second line A second it: list marker
    { "text/list_bullet_three_tiers.psd", 2.58, 85.54 }, // measured 3.58, 91.54; images 1; reported: Food Fruit Apples Pears Bread: list marker
    { "text/list_bullet_with_effect.psd", 8.67, 67.37 }, // measured 9.67, 73.37; images 1; reported: Apples Pears Plums: list marker; Apples Pears Plums: drop shadow effect
    { "text/list_mixed_with_plain.psd", 6.20, 88.43 }, // measured 7.20, 94.43; images 1; reported: Steps Mix Bake Serve: list marker
    { "text/list_nested.psd", 5.65, 86.28 }, // measured 6.65, 92.28; images 1; reported: Fruit Apples Pears Bread: list marker
    { "text/list_numbered.psd", 4.50, 84.75 }, // measured 5.50, 90.75; images 1; reported: Apples Pears Plums: list marker
    { "text/list_numbered_long.psd", 0.00, 86.17 }, // measured 0.00, 92.17; images 1; reported: Item 1 Item 2 Item 3 Item 4 Item 5 Item 6 Item 7 Item 8 Item 9 : list marker
    { "text/list_numbered_mixed_fonts.psd", 3.88, 76.47 }, // measured 4.88, 82.47; images 1; reported: Regular Bold Italic: list marker
    { "text/list_numbered_nested_alpha.psd", 2.93, 87.63 }, // measured 3.93, 93.63; images 1; reported: Plan Draft Review Build Ship: list marker
    { "text/list_numbered_paragraph_box.psd", 0.00, 89.55 }, // measured 0.00, 95.55; images 1; reported: Measure the flour and sugar into a bowl Stir until everything i: list marker
    { "text/list_numbered_zero_prefix.psd", 4.73, 85.46 }, // measured 5.73, 91.46; images 1; reported: Apples Pears Plums: list marker
    { "text/list_roman_lower.psd", 6.39, 84.89 }, // measured 7.39, 90.89; images 1; reported: Apples Pears Plums: list marker
    { "text/list_roman_upper.psd", 3.97, 83.51 }, // measured 4.97, 89.51; images 1; reported: Apples Pears Plums: list marker
    { "text/list_two_layers.psd", 11.61, 86.02 }, // measured 12.61, 92.02; images 1; reported: Apples Pears: list marker; First Second: list marker
    { "text/long_content.psd", 0.00, 93.49 }, // measured 0.00, 99.49; images 1; reported: none
    { "text/mixed_fonts.psd", 78.65, 89.96 }, // measured 79.65, 95.96; images 1; reported: none
    { "text/mixed_styles.psd", 76.83, 90.84 }, // measured 77.83, 96.84; images 1; reported: none
    { "text/multiline.psd", 16.27, 84.34 }, // measured 17.27, 90.34; images 1; reported: none
    { "text/multiple_text_layers.psd", 77.02, 91.40 }, // measured 78.02, 97.40; images 1; reported: none
    { "text/nobreak.psd", 99.00, 94.00 }, // measured 100.00, 100.00; images 1; reported: none
    { "text/on_shape.psd", 98.64, 93.97 }, // measured 99.64, 99.97; images 1; reported: none
    { "text/paragraph_box.psd", 0.00, 92.68 }, // measured 0.00, 98.68; images 1; reported: none
    { "text/paragraph_indent.psd", 0.00, 93.85 }, // measured 0.00, 99.85; images 1; reported: none
    { "text/paragraph_spacing.psd", 0.00, 93.91 }, // measured 0.00, 99.91; images 1; reported: none
    { "text/positioned.psd", 72.44, 91.50 }, // measured 73.44, 97.50; images 1; reported: none
    { "text/rasterized.psd", 99.00, 94.00 }, // measured 100.00, 100.00; images 2; reported: none
    { "text/rotated.psd", 5.18, 58.06 }, // measured 6.18, 64.06; images 1; reported: Rotated: text transform
    { "text/single_text_layer.psd", 78.59, 88.33 }, // measured 79.59, 94.33; images 1; reported: none
    { "text/small_caps.psd", 33.94, 72.25 }, // measured 34.94, 78.25; images 1; reported: SmallCaps: small caps
    { "text/small_font.psd", 75.60, 91.82 }, // measured 76.60, 97.82; images 1; reported: none
    { "text/strikethrough.psd", 74.87, 91.63 }, // measured 75.87, 97.63; images 1; reported: Strike: strikethrough
    { "text/tracking.psd", 77.19, 93.07 }, // measured 78.19, 99.07; images 1; reported: none
    { "text/underline.psd", 79.09, 88.58 }, // measured 80.09, 94.58; images 1; reported: Underline: underline
    { "text/vertical.psd", 0.00, 85.82 }, // measured 0.16, 91.82; images 1; reported: Vertical: vertical text
    { "text/vertical_scale.psd", 49.37, 70.26 }, // measured 50.37, 76.26; images 1; reported: VScale: glyph scale
    { "text/white_on_black.psd", 98.75, 93.93 }, // measured 99.75, 99.93; images 0; reported: none
    { "text/with_color.psd", 72.76, 94.00 }, // measured 73.76, 100.00; images 1; reported: none
    { "text/with_effect.psd", 82.90, 86.56 }, // measured 83.90, 92.56; images 1; reported: STYLED: drop shadow blur
};

} // namespace

void tst_SlintGuardText::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    m_root = QStringLiteral(PROJECT_ROOT);
    if (zooFiles(m_zoo).isEmpty())
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
}

// Every file of the directory has a row
void tst_SlintGuardText::coverage()
{
    QStringList listed;
    for (const Row &r : rows)
        listed << QString::fromLatin1(r.file);
    listed.sort();
    QStringList files = zooFiles(m_zoo);
    files.sort();
    QCOMPARE(listed, files);
}

void tst_SlintGuardText::guard_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("overlapFloor");
    QTest::addColumn<double>("scoreFloor");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.overlap << r.score;
}

void tst_SlintGuardText::guard()
{
    QFETCH(QString, file);
    QFETCH(double, overlapFloor);
    QFETCH(double, scoreFloor);
    const QString psd = m_zoo + u'/' + file;

    // Export and image policy need no capture tools
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    SlintCapture::Score s = SlintCapture::exportScore(psd, tmp.path());
    QVERIFY2(s.exported, qPrintable(s.log));

    const QStringList unallowed = SlintCapture::unallowedImages(psd, s.exportInfo.images);
    QVERIFY2(unallowed.isEmpty(),
             qPrintable(u"images for no allowed layer: "_s + unallowed.join(u", "_s)));

    const bool report = qEnvironmentVariableIntValue("QTPSD_SLINT_REPORT") != 0;
    QString reason = SlintCapture::skipReason(m_root);
    if (reason.isEmpty()) {
        const QStringList missing = missingFonts(tmp.path() + u"/export"_s);
        if (!missing.isEmpty())
            reason = u"font family not installed: "_s + missing.join(u", "_s);
    }
    if (!reason.isEmpty()) {
        if (report)
            print(u"REPORT %1 (not scored) images %2 reported %3"_s
                      .arg(file).arg(s.imageCount).arg(s.report.join(u"; "_s)));
        QSKIP(qPrintable(u"score skipped: "_s + reason));
    }

    const QImage truth = SlintCapture::decodeImageData(psd);
    SlintCapture::renderScore(&s, truth, tmp.path(), m_root);
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    // The floors are FemtoVG values; the software renderer draws less
    QVERIFY2(!s.software, "not rendered with FemtoVG");
    const QString png = tmp.path() + u"/render.png"_s;
    double overlap = RenderDiff::inkOverlap(truth, QImage(png));
    double score = s.score;
    if (report) {
        SlintCapture::renderScore(&s, truth, tmp.path(), m_root);
        QVERIFY2(QFileInfo::exists(png), qPrintable(s.log.right(2000)));
        overlap = qMin(overlap, RenderDiff::inkOverlap(truth, QImage(png)));
        score = qMin(score, s.score);
    }
    print(u"SCORE %1 overlap %2 score %3"_s
              .arg(file).arg(overlap, 0, 'f', 2).arg(score, 0, 'f', 2));
    if (report) {
        print(u"REPORT %1 images %2 reported %3"_s
                  .arg(file).arg(s.imageCount).arg(s.report.join(u"; "_s)));
        return;
    }
    QVERIFY2(overlap >= overlapFloor,
             qPrintable(u"%1: overlap %2 < floor %3"_s.arg(file).arg(overlap).arg(overlapFloor)));
    QVERIFY2(score >= scoreFloor,
             qPrintable(u"%1: score %2 < floor %3"_s.arg(file).arg(score).arg(scoreFloor)));
}

QTEST_MAIN(tst_SlintGuardText)
#include "tst_psdexporter_slint_guard_text.moc"
