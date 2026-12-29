// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef SLINTCAPTURE_H
#define SLINTCAPTURE_H

// Exports a PSD with the Slint exporter, renders MainWindow.slint to PNG with
// slint-viewer (FemtoVG renderer, scripts/slint2png.sh under xvfb-run) and
// scores the PNG against the Photoshop-merged Image Data stored in the PSD,
// with the metric of shared/lvglcapture.h.
//
//   const QString skip = SlintCapture::skipReason(QStringLiteral(PROJECT_ROOT));
//   if (!skip.isEmpty()) QSKIP(qPrintable(skip));
//   const SlintCapture::Score s = SlintCapture::score(psdPath, workDir, QStringLiteral(PROJECT_ROOT));
//   QVERIFY2(s.rendered, qPrintable(s.log));
//
// Needs slint-viewer (SLINT_VIEWER_BIN, QTPSD_SLINT_VIEWER or PATH), xvfb-run,
// xdotool and ImageMagick import. SLINT_CAPTURE_DELAY sets the first delay in
// seconds between the window showing up and the capture. No DISPLAY is needed.
// Build all Qt plugins first: without them shapes export with wrong colours.
//
// Header-only; link Qt::Gui, Qt::PsdCore, Qt::PsdGui, Qt::PsdExporter.

// The metric, the Image Data decoder and the image policy are shared with LVGL
#include "lvglcapture.h"

#include <QtCore/QLockFile>
#include <QtCore/QRandomGenerator>
#include <QtCore/QThread>

#ifdef Q_OS_UNIX
#include <signal.h>
#include <unistd.h>
#endif

namespace SlintCapture {

using namespace Qt::StringLiterals;

using LvglCapture::decodeImageData;
using LvglCapture::compareImages;
// The files of `images` (Export::images) that map to no allowed layer
using LvglCapture::unallowedImages;

// Widest and tallest window that is captured from the X server: ImageMagick's
// policy stops import at 32000 (an X window itself ends at 32767). Larger
// documents are rendered with slint-viewer --screenshot (software renderer,
// which does not draw inner shadows or gradient borders).
constexpr int maxWindowExtent = 32000;

// slint-viewer to use; empty when there is none
inline QString viewerPath()
{
    for (const char *name : { "SLINT_VIEWER_BIN", "QTPSD_SLINT_VIEWER" }) {
        const QString fromEnv = qEnvironmentVariable(name);
        if (!fromEnv.isEmpty()) {
            const QFileInfo info(fromEnv);
            if (info.isFile() && info.isExecutable())
                return info.absoluteFilePath();
            return QStandardPaths::findExecutable(fromEnv);
        }
    }
    return QStandardPaths::findExecutable(u"slint-viewer"_s);
}

// Empty when capturing is possible, else why not
inline QString skipReason(const QString &projectRoot)
{
#ifndef Q_OS_UNIX
    Q_UNUSED(projectRoot);
    return u"Slint capture needs X (xvfb-run)"_s;
#else
    if (!QFileInfo::exists(projectRoot + u"/scripts/slint2png.sh"_s))
        return u"scripts/slint2png.sh not found"_s;
    if (viewerPath().isEmpty())
        return u"slint-viewer not found (set SLINT_VIEWER_BIN)"_s;
    for (const char *tool : { "xvfb-run", "xdotool", "import", "bash" }) {
        if (QStandardPaths::findExecutable(QLatin1StringView(tool)).isEmpty())
            return u"%1 not found"_s.arg(QLatin1StringView(tool));
    }
    return {};
#endif
}

struct Export
{
    bool ok = false;
    QString error;
    QStringList images;                                      // files below images/, relative to outDir
    QList<QPsdExporterPlugin::UnsupportedAttribute> report;  // what the exporter left out
    QSize size;                                              // document size
};

// Exports psdPath to outDir with the Slint plugin (targetSize = document size)
inline Export exportSlint(const QString &psdPath, const QString &outDir)
{
    Export r;
    QDir().mkpath(outDir);
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psdPath);
    if (model.size().isEmpty()) {
        r.error = u"PSD could not be loaded"_s;
        return r;
    }
    r.size = model.size();
    auto *exporter = QPsdExporterPlugin::plugin("Slint");
    if (!exporter) {
        r.error = u"Slint exporter plugin not found"_s;
        return r;
    }
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    r.ok = exporter->exportTo(&model, outDir, config);
    if (!r.ok)
        r.error = u"exportTo failed"_s;
    r.report = exporter->unsupportedAttributes();
    QDirIterator it(outDir + u"/images"_s, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        r.images.append(QDir(outDir).relativeFilePath(it.next()));
    r.images.sort();
    return r;
}

struct Render
{
    bool ok = false;
    bool timedOut = false;
    bool software = false;  // --screenshot with the software renderer
    QString log;
};

namespace Detail {

struct Run
{
    bool ok = false;
    bool timedOut = false;
    QString log;
};

// Runs a command in its own process group, so that a timeout also ends the
// Xvfb and slint-viewer it started
inline Run run(const QString &program, const QStringList &args, const QProcessEnvironment &env,
               int timeoutMs)
{
    Run r;
    QProcess p;
    p.setProcessEnvironment(env);
    p.setProcessChannelMode(QProcess::MergedChannels);
#ifdef Q_OS_UNIX
    p.setChildProcessModifier([] { ::setsid(); });
#endif
    p.start(program, args);
    if (!p.waitForStarted()) {
        r.log = u"cannot start "_s + program;
        return r;
    }
    const qint64 pid = p.processId();
    if (!p.waitForFinished(timeoutMs)) {
#ifdef Q_OS_UNIX
        ::kill(-pid_t(pid), SIGKILL);
#else
        Q_UNUSED(pid);
        p.kill();
#endif
        p.waitForFinished();
        r.timedOut = true;
        r.log = u"timeout: "_s + program + u'\n' + QString::fromUtf8(p.readAll());
        return r;
    }
    r.log = QString::fromUtf8(p.readAll());
    r.ok = p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
    return r;
}

// Failures of the X server or of the window appearing, worth another try
inline bool isXError(const QString &log)
{
    static const QRegularExpression re(
        u"open connection to X server|Xvfb failed to start|cannot open display|unable to open X server"
        "|initializing winit event loop|Failed to detect slint-viewer window|\\bX Error|\\bX connection"
        "|BadWindow|BadDrawable|BadMatch"_s,
        QRegularExpression::CaseInsensitiveOption);
    return re.match(log).hasMatch();
}

// The only colour of an image, or 0 (an invalid, transparent value) for more
inline QRgb singleColor(const QImage &image)
{
    const QImage img = image.convertToFormat(QImage::Format_RGB32);
    const QRgb first = img.pixel(0, 0);
    for (int y = 0; y < img.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            if (line[x] != first)
                return 0;
        }
    }
    return first;
}

// xvfb-run -a with a screen of at least `screen`; a random first server number
// keeps parallel runs from racing for the same one
inline QStringList xvfbArgs(const QSize &screen)
{
    return { u"-a"_s, u"-n"_s, QString::number(QRandomGenerator::global()->bounded(100, 20000)),
             u"-s"_s, u"-screen 0 %1x%2x24"_s.arg(screen.width()).arg(screen.height()) };
}

} // namespace Detail

// Renders <exportDir>/MainWindow.slint to png; size is the document size.
// X errors are retried (one at a time, behind a lock file), and so is a capture
// of a single colour, which may have been taken before the first paint.
inline Render render(const QString &exportDir, const QString &png, const QString &projectRoot,
                     const QSize &size, int timeoutMs = 180000)
{
    Render r;
    QFile::remove(png);
    const QString input = exportDir + u"/MainWindow.slint"_s;
    const QString viewer = viewerPath();
    if (!QFileInfo::exists(input) || viewer.isEmpty() || size.isEmpty()) {
        r.log = u"nothing to render: "_s + input;
        return r;
    }
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert(u"SLINT_VIEWER_BIN"_s, viewer);
    env.insert(u"SLINT_BACKEND"_s, u"winit-femtovg"_s);
    env.insert(u"SLINT_SCALE_FACTOR"_s, u"1"_s);
    env.remove(u"WAYLAND_DISPLAY"_s);

    // Compile errors first: they would otherwise look like a missing window
    const Detail::Run check = Detail::run(viewer, { u"--check"_s, input }, env, timeoutMs);
    if (!check.ok) {
        r.timedOut = check.timedOut;
        r.log = check.log;
        return r;
    }

    r.software = size.width() > maxWindowExtent || size.height() > maxWindowExtent;
    const QSize screen = r.software ? QSize(640, 480) : size.expandedTo(QSize(640, 480));

    bool hasDelay = false;
    double delay = qEnvironmentVariable("SLINT_CAPTURE_DELAY").toDouble(&hasDelay);
    if (!hasDelay)
        delay = 0.5;

    QLockFile lock(QDir::tempPath() + u"/qtpsd_slintcapture_xvfb.lock"_s);
    lock.setStaleLockTime(0);  // only a dead owner makes the lock stale

    constexpr int attempts = 4;
    QRgb previousColor = 0;
    for (int attempt = 0; attempt < attempts; ++attempt) {
        QFile::remove(png);
        QStringList args = Detail::xvfbArgs(screen);
        if (r.software) {
            args << viewer << u"--backend"_s << u"winit-software"_s << u"--screenshot"_s << png << input;
        } else {
            env.insert(u"SLINT_CAPTURE_DELAY"_s, QString::number(delay));
            args << u"bash"_s << projectRoot + u"/scripts/slint2png.sh"_s << input << png;
        }
        const Detail::Run run = Detail::run(u"xvfb-run"_s, args, env, timeoutMs);
        r.timedOut = run.timedOut;
        r.log += run.log;
        const QImage captured = run.ok ? QImage(png) : QImage();
        const bool last = attempt == attempts - 1;
        if (run.ok && captured.size() == size) {
            if (r.software) {
                r.ok = true;
                break;
            }
            const QRgb color = Detail::singleColor(captured);
            // A single colour is accepted once a slower capture repeats it
            if (color == 0 || color == previousColor || last) {
                r.ok = true;
                break;
            }
            previousColor = color;
            delay = qMax(delay * 4, 2.0);
            r.log += u"single-colour capture, retrying\n"_s;
            continue;
        }
        if (run.ok) {
            r.log += u"capture is %1x%2, expected %3x%4\n"_s.arg(captured.width())
                         .arg(captured.height()).arg(size.width()).arg(size.height());
        } else if (run.timedOut || (!run.log.isEmpty() && !Detail::isXError(run.log))) {
            break;  // xvfb-run is silent when its server does not come up
        }
        if (!last && !lock.isLocked() && !lock.tryLock(timeoutMs))
            r.log += u"could not take the capture lock\n"_s;
    }
    return r;
}

struct Score
{
    bool exported = false;
    bool rendered = false;
    bool software = false;  // beyond the X window limit: software renderer
    double score = -1;      // percent; -1 when not rendered
    QString log;            // export error or capture output
    Export exportInfo;
    QStringList report;     // "layer: attribute" lines
    int imageCount = 0;     // image files written below images/
};

// The export half of score(), into <workDir>/export. Uses the PSD models, so
// keep it on the main thread.
inline Score exportScore(const QString &psdPath, const QString &workDir)
{
    Score s;
    const QString outDir = workDir + u"/export"_s;
    QDir(outDir).removeRecursively();
    s.exportInfo = exportSlint(psdPath, outDir);
    s.exported = s.exportInfo.ok;
    s.imageCount = s.exportInfo.images.size();
    for (const auto &u : std::as_const(s.exportInfo.report))
        s.report.append(u.layerName + u": "_s + u.attribute);
    if (!s.exported)
        s.log = s.exportInfo.error;
    return s;
}

// The render and compare half of score(); may run on a worker thread
inline void renderScore(Score *s, const QImage &truth, const QString &workDir, const QString &projectRoot)
{
    if (!s->exported)
        return;
    if (truth.isNull()) {
        s->log = u"Image Data could not be decoded"_s;
        return;
    }
    const QString png = workDir + u"/render.png"_s;
    const Render r = render(workDir + u"/export"_s, png, projectRoot, truth.size());
    s->software = r.software;
    s->log = r.log;
    if (!r.ok)
        return;
    const QImage captured(png);
    if (captured.isNull()) {
        s->log += u"\ncapture produced no readable image"_s;
        return;
    }
    s->rendered = true;
    s->score = compareImages(truth, captured);
}

// Export, render and compare in one call; files are written below workDir
inline Score score(const QString &psdPath, const QString &workDir, const QString &projectRoot)
{
    Score s = exportScore(psdPath, workDir);
    renderScore(&s, decodeImageData(psdPath), workDir, projectRoot);
    return s;
}

} // namespace SlintCapture

#endif // SLINTCAPTURE_H
