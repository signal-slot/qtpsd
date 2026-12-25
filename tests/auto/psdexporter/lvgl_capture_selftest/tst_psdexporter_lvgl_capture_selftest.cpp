// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include "lvglcapture.h"

using namespace Qt::StringLiterals;

// Self-test of shared/lvglcapture.h: exports two simple psd-zoo files with the
// LVGL exporter, renders them with scripts/lvgl2png.sh and scores them against
// the Photoshop-merged Image Data. Skips without a tools/lvgl_capture build
// (QTPSD_LVGL_CAPTURE, LVGL_CAPTURE_ENV, $CONNECTED_DEPS_DIR/lvgl_capture_build).
//
// Survey mode: QTPSD_LVGL_SURVEY=<out.tsv> scores every .psd/.psb of psd-zoo
// (QTPSD_LVGL_SURVEY_FILTER=<glob on the relative path> restricts it) and writes
//   relative/path <TAB> score|FAIL <TAB> unsupported reports <TAB> image files
class tst_LvglCaptureSelftest : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void score_data();
    void score();
    void survey();

private:
    QString m_zoo;
    QString m_root;
};

void tst_LvglCaptureSelftest::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    m_root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    if (!QFileInfo::exists(m_zoo + "/shape/rect_full.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("LVGL"));
}

// Floors are the measured score minus 1.5 (Linux offscreen, LVGL v9.4.0 lvgl_capture)
void tst_LvglCaptureSelftest::score_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    QTest::newRow("shape/rect_full") << u"shape/rect_full.psd"_s << 98.5;
    QTest::newRow("blend_mode/multiply") << u"blend_mode/multiply.psd"_s << 98.5;
}

void tst_LvglCaptureSelftest::score()
{
    const QString reason = LvglCapture::skipReason(m_root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));
    QFETCH(QString, file);
    QFETCH(double, floor);
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const LvglCapture::Score s = LvglCapture::score(m_zoo + "/" + file, tmp.path(), m_root);
    QVERIFY2(s.exported, qPrintable(s.log));
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    qInfo().noquote() << "SCORE" << file << QString::number(s.score, 'f', 2)
                      << "reports" << s.report.size() << "images" << s.imageCount;
    QVERIFY2(s.score >= floor, qPrintable(u"%1: %2 < %3"_s.arg(file).arg(s.score).arg(floor)));
}

void tst_LvglCaptureSelftest::survey()
{
    const QString outPath = qEnvironmentVariable("QTPSD_LVGL_SURVEY");
    if (outPath.isEmpty())
        QSKIP("set QTPSD_LVGL_SURVEY=<out.tsv> to survey psd-zoo");
    const QString reason = LvglCapture::skipReason(m_root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));

    const QString filter = qEnvironmentVariable("QTPSD_LVGL_SURVEY_FILTER");
    const QRegularExpression glob = filter.isEmpty()
        ? QRegularExpression()
        : QRegularExpression(QRegularExpression::wildcardToRegularExpression(filter));

    QStringList files;
    QDirIterator it(m_zoo, { "*.psd", "*.psb" }, QDir::Files, QDirIterator::Subdirectories);
    const QDir zoo(m_zoo);
    while (it.hasNext()) {
        const QString rel = zoo.relativeFilePath(it.next());
        if (rel.startsWith(u"scripts/"_s))
            continue;
        if (!filter.isEmpty() && !glob.match(rel).hasMatch())
            continue;
        files.append(rel);
    }
    files.sort();

    QFile out(outPath);
    QVERIFY2(out.open(QIODevice::WriteOnly | QIODevice::Truncate), qPrintable(outPath));
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    for (const QString &rel : std::as_const(files)) {
        // Only files whose Image Data decodes are surveyed
        if (LvglCapture::decodeImageData(m_zoo + "/" + rel).isNull())
            continue;
        const LvglCapture::Score s = LvglCapture::score(m_zoo + "/" + rel, tmp.path(), m_root);
        const QString sc = s.rendered ? QString::number(s.score, 'f', 2) : u"FAIL"_s;
        out.write((rel + u'\t' + sc + u'\t' + QString::number(s.report.size()) + u'\t'
                   + QString::number(s.imageCount) + u'\n').toUtf8());
        out.flush();
    }
    out.close();
}

QTEST_MAIN(tst_LvglCaptureSelftest)
#include "tst_psdexporter_lvgl_capture_selftest.moc"
