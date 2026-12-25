// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef FLUTTERCAPTURE_H
#define FLUTTERCAPTURE_H

// Renders Flutter exports to PNG with scripts/flutter2png.sh for the Flutter
// exporter tests.
//
// Starting `flutter test` costs seconds of tool start-up, kernel compile and
// asset bundling, so a data-driven test that captured every row on its own
// spent most of its time there and could not finish within the gate timeout.
// FlutterCapture::Batch exports every row first and captures all of them in
// one `flutter test` run (flutter2png.sh --batch); a row that the batch could
// not capture is captured again on its own, so its result and its log are the
// same as with a single capture.
//
//   FlutterCapture::Batch m_batch;                          // test member
//   ...
//   if (!m_batch.isPrepared()) {                            // first row
//       for (const Row &r : rows)
//           m_batch.add(r.file, [=] { return exportRow(r.file); });
//       m_batch.prepare(QStringLiteral(PROJECT_ROOT));
//   }
//   const FlutterCapture::Result &c = m_batch.result(file);
//   QVERIFY2(c.exported, ...);                              // exportTo() succeeded
//   if (c.timedOut) QFAIL(qPrintable(c.log));
//   if (!c.ok) QSKIP(qPrintable("Flutter capture failed: " + c.log.right(2000)));
//   const QImage captured(c.png);
//
// Header-only; link Qt::Core.

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QHash>
#include <QtCore/QList>
#include <QtCore/QProcess>
#include <QtCore/QStandardPaths>
#include <QtCore/QString>
#include <QtCore/QTemporaryDir>

#include <functional>

namespace FlutterCapture {

using namespace Qt::StringLiterals;

// Flutter: FLUTTER, $CONNECTED_DEPS_DIR/flutter, or PATH; empty when missing
inline QString flutterExecutable()
{
    const QString deps = qEnvironmentVariable("CONNECTED_DEPS_DIR");
    QString flutter = qEnvironmentVariable("FLUTTER");
    if (flutter.isEmpty() && !deps.isEmpty() && QFileInfo::exists(deps + "/flutter/bin/flutter"))
        flutter = deps + "/flutter/bin/flutter";
    if (flutter.isEmpty())
        flutter = QStandardPaths::findExecutable("flutter");
    return flutter;
}

// The environment the Flutter tests have always given flutter2png.sh
inline QProcessEnvironment environment(const QString &flutter)
{
    const QString deps = qEnvironmentVariable("CONNECTED_DEPS_DIR");
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    const QString flutterBin = QFileInfo(flutter).absolutePath();
    QString path = flutterBin + ":" + env.value("PATH");
    if (!deps.isEmpty() && QFileInfo::exists(deps + "/shim"))
        path = deps + "/shim:" + path;
    env.insert("PATH", path);
    if (!env.contains("FLUTTER_ROOT"))
        env.insert("FLUTTER_ROOT", QFileInfo(flutterBin).absolutePath());
    if (!env.contains("PUB_CACHE") && !deps.isEmpty() && QFileInfo::exists(deps + "/pub-cache"))
        env.insert("PUB_CACHE", deps + "/pub-cache");
    return env;
}

struct Job
{
    QString dart; // exported main_window.dart
    QString png;  // where the capture is written
};

struct Result
{
    bool exported = false; // the export function returned a Dart file
    bool ok = false;       // the PNG was written
    bool timedOut = false; // the capture process was killed by the timeout
    QString png;
    QString log;           // flutter2png.sh output when the capture failed
};

class Runner
{
public:
    Runner(const QString &script, const QString &flutter)
        : m_script(script), m_env(environment(flutter))
    {
        // Same defaults as flutter2png.sh
        m_testTimeout = qEnvironmentVariableIntValue("QTPSD_FLUTTER_TEST_TIMEOUT");
        if (m_testTimeout <= 0)
            m_testTimeout = 240;
        m_perCapture = qEnvironmentVariableIntValue("QTPSD_FLUTTER_TEST_TIMEOUT_PER_CAPTURE");
        if (m_perCapture <= 0)
            m_perCapture = 5;
        m_pubTimeout = qEnvironmentVariableIntValue("QTPSD_FLUTTER_PUB_TIMEOUT");
        if (m_pubTimeout <= 0)
            m_pubTimeout = 180;
    }

    // Captures every job; the result of each job is stored under its PNG path
    void run(const QList<Job> &jobs, QHash<QString, Result> *results)
    {
        if (jobs.isEmpty())
            return;
        for (const Job &job : jobs)
            QFile::remove(job.png);

        QString log;
        bool timedOut = false;
        if (jobs.size() == 1) {
            runScript({ jobs.first().dart, jobs.first().png }, 1, &log, &timedOut);
        } else {
            QTemporaryDir tmp;
            QFile list(tmp.filePath("jobs.tsv"));
            if (!tmp.isValid() || !list.open(QIODevice::WriteOnly)) {
                for (const Job &job : jobs)
                    (*results)[job.png] = { true, false, false, job.png, u"cannot write the batch job list"_s };
                return;
            }
            for (const Job &job : jobs)
                list.write((job.dart + u'\t' + job.png + u'\n').toUtf8());
            list.close();
            runScript({ u"--batch"_s, list.fileName() }, jobs.size(), &log, &timedOut);
        }

        QList<Job> missing;
        for (const Job &job : jobs) {
            if (QFileInfo(job.png).size() > 0)
                (*results)[job.png] = { true, true, false, job.png, QString() };
            else
                missing.append(job);
        }
        if (missing.isEmpty())
            return;
        // A timeout is not retried: that would multiply the time it already took
        if (timedOut || jobs.size() == 1) {
            for (const Job &job : missing)
                (*results)[job.png] = { true, false, timedOut, job.png, log };
            return;
        }
        if (missing.size() < jobs.size()) {
            // Captures that failed at run time are captured again without the others
            run(missing, results);
            return;
        }
        // Nothing was captured, e.g. one export does not compile: halve the batch
        const qsizetype half = jobs.size() / 2;
        run(jobs.mid(0, half), results);
        run(jobs.mid(half), results);
    }

private:
    void runScript(const QStringList &args, qsizetype captures, QString *log, bool *timedOut)
    {
        // The script bounds every flutter call with `timeout` (template
        // creation: pub get and a warm-up test; then the capture run); this
        // is the last resort for a process that still does not end
        const int seconds = m_pubTimeout + 2 * m_testTimeout + int(captures - 1) * m_perCapture + 60;
        QProcess proc;
        proc.setProcessEnvironment(m_env);
        proc.setProcessChannelMode(QProcess::MergedChannels);
        proc.start(u"bash"_s, QStringList { m_script } + args);
        if (!proc.waitForFinished(seconds * 1000)) {
            proc.kill();
            proc.waitForFinished(10000);
            *timedOut = true;
            *log = u"Flutter capture of %1 export(s) did not finish within %2 s and was killed\n"_s
                           .arg(captures).arg(seconds)
                   + QString::fromUtf8(proc.readAll()).right(2000);
            return;
        }
        *log = QString::fromUtf8(proc.readAll());
        if (proc.exitStatus() != QProcess::NormalExit)
            *log += u"\nflutter2png.sh crashed"_s;
    }

    QString m_script;
    QProcessEnvironment m_env;
    int m_testTimeout = 240;
    int m_perCapture = 5;
    int m_pubTimeout = 180;
};

// Exports every registered row once and captures all of them together
class Batch
{
public:
    // exportFn exports the row and returns its main_window.dart, or an empty
    // string when the export failed. The PNG is written next to it.
    void add(const QString &key, const std::function<QString()> &exportFn)
    {
        m_rows.append({ key, exportFn });
    }

    bool isPrepared() const { return m_prepared; }

    // Runs once; projectRoot is the source tree with scripts/flutter2png.sh
    void prepare(const QString &projectRoot)
    {
        if (m_prepared)
            return;
        m_prepared = true;
        QList<Job> jobs;
        for (const auto &row : std::as_const(m_rows)) {
            const QString dart = row.second();
            Result r;
            r.exported = !dart.isEmpty();
            if (r.exported) {
                r.png = QFileInfo(dart).absolutePath() + u"/capture.png"_s;
                jobs.append({ dart, r.png });
            }
            m_results.insert(row.first, r);
        }
        const QString flutter = flutterExecutable();
        const QString script = projectRoot + u"/scripts/flutter2png.sh"_s;
        if (flutter.isEmpty() || !QFileInfo::exists(script)) {
            for (Result &r : m_results)
                r.log = flutter.isEmpty() ? u"Flutter SDK is not available"_s : u"missing "_s + script;
            return;
        }
        QHash<QString, Result> byPng;
        Runner(script, flutter).run(jobs, &byPng);
        for (Result &r : m_results) {
            if (r.exported && byPng.contains(r.png))
                r = byPng.value(r.png);
        }
    }

    // The result of a registered row; a default Result for an unknown key
    Result result(const QString &key) const { return m_results.value(key); }

private:
    QList<QPair<QString, std::function<QString()>>> m_rows;
    QHash<QString, Result> m_results;
    bool m_prepared = false;
};

} // namespace FlutterCapture

#endif // FLUTTERCAPTURE_H
