// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QFontDatabase>
#include <QtTest/QtTest>

#include "slintcapture.h"

using namespace Qt::StringLiterals;

// Scored guard of the Slint export of the psd-zoo text_warp/, smart/ and
// filter/ files. Per file: the export succeeds, images/ holds only allowed
// images, and the FemtoVG render of MainWindow.slint scores at or above the
// floor against the Photoshop-merged Image Data.
//
// The score part skips without the capture tools (see shared/slintcapture.h),
// and for a text row whose exported font family is not installed.
// QTPSD_SLINT_REPORT=1 renders every file twice and prints both scores, the
// lower one, the image count and the reported attributes. Floors are the lower
// score minus 0.5 (Linux, slint-viewer 1.19.1, Roboto installed).
class tst_SlintGuardWarpSmartFilter : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void coverage();
    void score_data();
    void score();

private:
    QString m_zoo;
    QString m_root;
};

namespace {

QStringList zooFiles(const QString &zoo)
{
    QStringList files;
    for (const char *category : { "text_warp", "smart", "filter" }) {
        const QDir dir(zoo + u'/' + QLatin1StringView(category));
        for (const QString &f : dir.entryList({ u"*.psd"_s, u"*.psb"_s }, QDir::Files, QDir::Name))
            files << QLatin1StringView(category) + u'/' + f;
    }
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

// floor = measured - 0.5. Row comment: measured score, image files written,
// attributes reported as unsupported ("layer: attribute").
struct Row { const char *file; double floor; };
const Row rows[] = {
    { "filter/add_noise.psd", 99.50 }, // measured 100.00; images 2; reported none
    { "filter/emboss.psd", 99.50 }, // measured 100.00; images 2; reported none
    { "filter/gaussian_blur.psd", 99.50 }, // measured 100.00; images 2; reported none
    { "filter/median.psd", 99.50 }, // measured 100.00; images 2; reported none
    { "filter/motion_blur.psd", 99.50 }, // measured 100.00; images 2; reported none
    { "filter/radial_blur.psd", 99.50 }, // measured 100.00; images 2; reported none
    { "filter/spherize.psd", 99.50 }, // measured 100.00; images 2; reported none
    { "filter/twirl.psd", 99.50 }, // measured 100.00; images 2; reported none
    { "filter/unsharp_mask.psd", 99.50 }, // measured 100.00; images 2; reported none
    { "smart/filter_blur.psd", 99.50 }, // measured 100.00; images 2; reported none
    { "smart/filter_gaussian_20.psd", 99.50 }, // measured 100.00; images 2; reported none
    { "smart/filter_motion_blur.psd", 99.50 }, // measured 100.00; images 2; reported none
    { "smart/filter_multiple.psd", 99.50 }, // measured 100.00; images 2; reported none
    { "smart/filter_noise.psd", 99.50 }, // measured 100.00; images 2; reported none
    { "smart/filter_sharpen.psd", 99.50 }, // measured 100.00; images 2; reported none
    { "smart/filter_stack.psd", 99.50 }, // measured 100.00; images 2; reported none
    { "smart/object_embedded.psd", 99.50 }, // measured 100.00; images 2; reported none
    { "smart/object_linked.psd", 99.50 }, // measured 100.00; images 2; reported none
    { "text_warp/arc.psd", 65.86 }, // measured 66.36; images 1; reported WarpArc: text warp
    { "text_warp/arclower.psd", 64.11 }, // measured 64.61, 67.01 (floor 66.51) before the text baseline fix, ink overlap 45.17 to 41.42; images 1; reported ARCLOWER: text warp
    { "text_warp/arcupper.psd", 58.96 }, // measured 59.46; images 1; reported ARCUPPER: text warp
    { "text_warp/bulge.psd", 69.02 }, // measured 69.52; images 1; reported BULGE: text warp
    { "text_warp/fish.psd", 84.31 }, // measured 84.81; images 1; reported FISH: text warp
    { "text_warp/fisheye.psd", 71.65 }, // measured 72.15; images 1; reported FISHEYE: text warp
    { "text_warp/flag.psd", 76.94 }, // measured 77.44, 78.40 (floor 77.90) before the text baseline fix, ink overlap 50.24 to 49.72; images 1; reported WarpFlag: text warp
    { "text_warp/hdistort.psd", 62.55 }, // measured 63.05; images 1; reported DISTORT: text warp
    { "text_warp/inflate.psd", 63.78 }, // measured 64.28; images 1; reported INFLATE: text warp
    { "text_warp/negative.psd", 48.64 }, // measured 49.14, 49.78 (floor 49.28) before the text baseline fix, ink overlap 9.41 to 8.03; images 1; reported NEGATIVE: text warp
    { "text_warp/rise.psd", 59.00 }, // measured 59.50, 60.90 (floor 60.40) before the text baseline fix, ink overlap 29.78 to 25.86; images 1; reported RISE: text warp
    { "text_warp/shelllower.psd", 63.51 }, // measured 64.01, 64.85 (floor 64.35) before the text baseline fix, ink overlap 43.25 to 44.33; images 1; reported SHELLLOWER: text warp
    { "text_warp/shellupper.psd", 59.66 }, // measured 60.16; images 1; reported SHELLUPPER: text warp
    { "text_warp/squeeze.psd", 70.90 }, // measured 71.40; images 1; reported SQUEEZE: text warp
    { "text_warp/twist.psd", 74.71 }, // measured 75.21, 76.73 (floor 76.23) before the text baseline fix, ink overlap 49.79 to 48.05; images 1; reported TWIST: text warp
    { "text_warp/vdistort.psd", 66.84 }, // measured 67.34; images 1; reported VDISTORT: text warp
    { "text_warp/wave.psd", 90.93 }, // measured 91.43; images 1; reported WarpWave: text warp
};

} // namespace

void tst_SlintGuardWarpSmartFilter::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    m_root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    if (!QFileInfo::exists(m_zoo + "/text_warp/arc.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
}

// Every text_warp/, smart/ and filter/ file has a row
void tst_SlintGuardWarpSmartFilter::coverage()
{
    QStringList listed;
    for (const Row &r : rows)
        listed << QString::fromLatin1(r.file);
    listed.sort();
    QStringList files = zooFiles(m_zoo);
    files.sort();
    QCOMPARE(listed, files);
}

void tst_SlintGuardWarpSmartFilter::score_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

void tst_SlintGuardWarpSmartFilter::score()
{
    QFETCH(QString, file);
    QFETCH(double, floor);
    const QString psd = m_zoo + u'/' + file;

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
            qInfo().noquote() << "REPORT" << file << "(not scored) images" << s.imageCount
                              << "reported" << s.report;
        QSKIP(qPrintable(u"score skipped: "_s + reason));
    }

    const QImage truth = SlintCapture::decodeImageData(psd);
    SlintCapture::renderScore(&s, truth, tmp.path(), m_root);
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    QVERIFY2(!s.software, "not rendered with FemtoVG");
    if (report) {
        SlintCapture::Score again = s;
        again.rendered = false;
        SlintCapture::renderScore(&again, truth, tmp.path(), m_root);
        QVERIFY2(again.rendered, qPrintable(again.log.right(2000)));
        qInfo().noquote() << "SCORE" << file << QString::number(qMin(s.score, again.score), 'f', 2)
                          << "runs" << QString::number(s.score, 'f', 2)
                          << QString::number(again.score, 'f', 2) << "images" << s.imageCount
                          << "reported" << s.report.join(u"; "_s);
        s.score = qMin(s.score, again.score);
    }
    QVERIFY2(s.score >= floor, qPrintable(u"%1: %2 < floor %3"_s.arg(file).arg(s.score).arg(floor)));
}

QTEST_MAIN(tst_SlintGuardWarpSmartFilter)
#include "tst_psdexporter_slint_guard_warp_smart_filter.moc"
