// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QMutex>
#include <QtCore/QSemaphore>
#include <QtCore/QTemporaryDir>
#include <QtCore/QThreadPool>
#include <QtTest/QtTest>

#include "slintcapture.h"

using namespace Qt::StringLiterals;

// Self-test of shared/slintcapture.h: exports two simple psd-zoo files with the
// Slint exporter, renders them with slint-viewer under xvfb-run and scores them
// against the Photoshop-merged Image Data. Skips without the capture tools.
//
// Survey mode: QTPSD_SLINT_SURVEY=<out.tsv> scores every .psd/.psb of psd-zoo
// (QTPSD_SLINT_SURVEY_FILTER=<glob on the relative path> restricts it,
// QTPSD_SLINT_SURVEY_JOBS=<n> renders n files at once) and writes
//   relative/path <TAB> score|FAIL <TAB> unsupported reports <TAB> image files
// ctest -V prints the reason of each FAIL, and the files beyond the X window
// limit that were rendered with the software renderer.
class tst_SlintCaptureSelftest : public QObject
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

void tst_SlintCaptureSelftest::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    m_root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    if (!QFileInfo::exists(m_zoo + "/shape/rect_full.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
}

// Floors are the measured score minus 1.5 (Linux, slint-viewer 1.19.1 FemtoVG)
void tst_SlintCaptureSelftest::score_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    QTest::newRow("shape/rect_full") << u"shape/rect_full.psd"_s << 98.5;
    QTest::newRow("blend_mode/multiply") << u"blend_mode/multiply.psd"_s << 98.5;
}

void tst_SlintCaptureSelftest::score()
{
    const QString reason = SlintCapture::skipReason(m_root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));
    QFETCH(QString, file);
    QFETCH(double, floor);
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const SlintCapture::Score s = SlintCapture::score(m_zoo + "/" + file, tmp.path(), m_root);
    QVERIFY2(s.exported, qPrintable(s.log));
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    qInfo().noquote() << "SCORE" << file << QString::number(s.score, 'f', 2)
                      << "reports" << s.report.size() << "images" << s.imageCount;
    QVERIFY2(s.score >= floor, qPrintable(u"%1: %2 < %3"_s.arg(file).arg(s.score).arg(floor)));
    QCOMPARE(SlintCapture::unallowedImages(m_zoo + "/" + file, s.exportInfo.images), QStringList());
}

void tst_SlintCaptureSelftest::survey()
{
    const QString outPath = qEnvironmentVariable("QTPSD_SLINT_SURVEY");
    if (outPath.isEmpty())
        QSKIP("set QTPSD_SLINT_SURVEY=<out.tsv> to survey psd-zoo");
    const QString reason = SlintCapture::skipReason(m_root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));

    const QString filter = qEnvironmentVariable("QTPSD_SLINT_SURVEY_FILTER");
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
    QVERIFY2(!files.isEmpty(), qPrintable(u"no file matches "_s + filter));

    QFile out(outPath);
    QVERIFY2(out.open(QIODevice::WriteOnly | QIODevice::Truncate), qPrintable(outPath));
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    // Exports run here one after the other; renders run in the pool
    const int jobs = qMax(1, qEnvironmentVariableIntValue("QTPSD_SLINT_SURVEY_JOBS"));
    QThreadPool pool;
    pool.setMaxThreadCount(jobs);
    QSemaphore slots_(jobs);
    QMutex mutex;
    QStringList lines(files.size());

    for (int i = 0; i < files.size(); ++i) {
        const QString rel = files.at(i);
        // Only files whose Image Data decodes are surveyed
        const QImage truth = SlintCapture::decodeImageData(m_zoo + "/" + rel);
        if (truth.isNull())
            continue;
        slots_.acquire();
        const QString workDir = tmp.path() + u'/' + QString::number(i);
        const SlintCapture::Score exported = SlintCapture::exportScore(m_zoo + "/" + rel, workDir);
        pool.start([&, i, rel, truth, workDir, exported] {
            SlintCapture::Score s = exported;
            SlintCapture::renderScore(&s, truth, workDir, m_root);
            QDir(workDir).removeRecursively();
            const QString sc = s.rendered ? QString::number(s.score, 'f', 2) : u"FAIL"_s;
            const QString line = rel + u'\t' + sc + u'\t' + QString::number(s.report.size()) + u'\t'
                + QString::number(s.imageCount) + u'\n';
            {
                QMutexLocker locker(&mutex);
                lines[i] = line;
                // Progress survives an interrupted run; sorted at the end
                out.write(line.toUtf8());
                out.flush();
                // stderr, not qWarning(): Qt Test drops messages after 2000,
                // which the PSD parser's warnings alone exceed
                if (!s.rendered)
                    fprintf(stderr, "FAIL %s\n%s\n", qPrintable(rel), qPrintable(s.log.right(1000)));
                else if (s.software)
                    fprintf(stderr, "SOFTWARE renderer %s\n", qPrintable(rel));
            }
            slots_.release();
        });
    }
    pool.waitForDone();

    QVERIFY(out.resize(0) && out.seek(0));
    out.write(lines.join(QString()).toUtf8());
    out.close();
}

QTEST_MAIN(tst_SlintCaptureSelftest)
#include "tst_psdexporter_slint_capture_selftest.moc"
