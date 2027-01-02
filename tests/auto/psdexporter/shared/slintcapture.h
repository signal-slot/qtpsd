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
// Documents wider or taller than maxWindowExtent are captured in tiles with
// the same renderer. An image file wider or taller than the GL texture limit
// (16384 with Mesa llvmpipe) is drawn black by slint-viewer, tiled or not.
//
// Header-only; link Qt::Gui, Qt::PsdCore, Qt::PsdGui, Qt::PsdExporter.

// The metric, the Image Data decoder and the image policy are shared with LVGL
#include "lvglcapture.h"

#include <QtCore/QLockFile>
#include <QtCore/QRandomGenerator>
#include <QtCore/QTemporaryDir>
#include <QtCore/QThread>

#include <cstring>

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
// documents are captured in tiles of at most tileExtent, see renderTiled().
constexpr int maxWindowExtent = 32000;
constexpr int tileExtent = 8192;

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
    bool software = false;  // always false: every document is drawn by FemtoVG
    int tiles = 0;          // captured windows; 1 for a document in one piece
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

// Renders the window of the .slint file input to png; size is the window size.
// X errors are retried (one at a time, behind a lock file), and so is a capture
// of a single colour, which may have been taken before the first paint.
inline Render captureWindow(const QString &input, const QString &png, const QString &projectRoot,
                            const QSize &size, int timeoutMs)
{
    Render r;
    QFile::remove(png);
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

    const QSize screen = size.expandedTo(QSize(640, 480));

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
        env.insert(u"SLINT_CAPTURE_DELAY"_s, QString::number(delay));
        args << u"bash"_s << projectRoot + u"/scripts/slint2png.sh"_s << input << png;
        const Detail::Run run = Detail::run(u"xvfb-run"_s, args, env, timeoutMs);
        r.timedOut = run.timedOut;
        r.log += run.log;
        const QImage captured = run.ok ? QImage(png) : QImage();
        const bool last = attempt == attempts - 1;
        if (run.ok && captured.size() == size) {
            const QRgb color = Detail::singleColor(captured);
            // A single colour is accepted once a slower capture repeats it
            if (color == 0 || color == previousColor || last) {
                r.ok = true;
                r.tiles = 1;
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

// Copies the export to outDir with MainWindow as a Rectangle instead of a
// Window, so that a tile's window can hold it. Returns an error, or nothing.
inline QString copyForTiles(const QString &exportDir, const QString &outDir)
{
    const QDir from(exportDir);
    const QDir to(outDir);
    QDirIterator it(exportDir, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString rel = from.relativeFilePath(it.next());
        if (!to.mkpath(QFileInfo(rel).path()) || !QFile::copy(it.filePath(), to.filePath(rel)))
            return u"cannot copy "_s + rel;
    }

    QFile file(to.filePath(u"MainWindow.slint"_s));
    if (!file.open(QIODevice::ReadOnly))
        return u"cannot read the copied MainWindow.slint"_s;
    QString source = QString::fromUtf8(file.readAll());
    file.close();
    const QString window = u"export component MainWindow inherits Window {\n"_s;
    const qsizetype start = source.indexOf(window);
    if (start < 0)
        return u"MainWindow.slint has no MainWindow that inherits Window"_s;
    // Of the properties the exporter gives the root, Rectangle lacks the title
    static const QRegularExpression title(u"^    title: .*;\\n"_s, QRegularExpression::MultilineOption);
    const auto match = title.match(source, start);
    if (match.hasMatch())
        source.remove(match.capturedStart(), match.capturedLength());
    source.replace(start, window.size(), u"export component MainWindow inherits Rectangle {\n"_s);
    const QByteArray bytes = source.toUtf8();
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(bytes) != bytes.size())
        return u"cannot write the copied MainWindow.slint"_s;
    return {};
}

} // namespace Detail

// Renders <exportDir>/MainWindow.slint in tiles of at most extent x extent and
// joins them in png. Each tile is a window of its own, which shows the document
// at a negative offset and clips it; exportDir is not changed.
inline Render renderTiled(const QString &exportDir, const QString &png, const QString &projectRoot,
                          const QSize &size, int extent = tileExtent, int timeoutMs = 180000)
{
    Render r;
    QFile::remove(png);
    QTemporaryDir tmp;
    if (!tmp.isValid() || size.isEmpty() || extent <= 0) {
        r.log = u"nothing to render in tiles: "_s + exportDir;
        return r;
    }
    r.log = Detail::copyForTiles(exportDir, tmp.path());
    if (!r.log.isEmpty())
        return r;

    QImage joined(size, QImage::Format_RGB32);
    if (joined.isNull()) {
        r.log = u"no memory for the joined tiles"_s;
        return r;
    }
    const QString input = tmp.filePath(u"qtpsd_capture_tile.slint"_s);
    const QString tilePng = tmp.filePath(u"qtpsd_capture_tile.png"_s);
    for (int y = 0; y < size.height(); y += extent) {
        for (int x = 0; x < size.width(); x += extent) {
            const QSize tile(qMin(extent, size.width() - x), qMin(extent, size.height() - y));
            QFile file(input);
            const QByteArray source = u"import { MainWindow } from \"MainWindow.slint\";\n"
                "export component QtPsdCaptureTile inherits Window {\n"
                "    width: %1px;\n    height: %2px;\n"
                "    MainWindow { x: %3px; y: %4px; }\n}\n"_s
                .arg(tile.width()).arg(tile.height()).arg(-x).arg(-y).toUtf8();
            if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)
                || file.write(source) != source.size()) {
                r.log += u"cannot write "_s + input;
                return r;
            }
            file.close();
            const Render part = Detail::captureWindow(input, tilePng, projectRoot, tile, timeoutMs);
            r.log += u"tile %1,%2 %3x%4\n"_s.arg(x).arg(y).arg(tile.width()).arg(tile.height()) + part.log;
            r.timedOut = part.timedOut;
            if (!part.ok)
                return r;
            // Not QPainter: its coordinates end at 32767
            const QImage image = QImage(tilePng).convertToFormat(QImage::Format_RGB32);
            for (int row = 0; row < tile.height(); ++row)
                std::memcpy(joined.scanLine(y + row) + x * 4, image.constScanLine(row), size_t(tile.width()) * 4);
            ++r.tiles;
        }
    }
    r.ok = joined.save(png);
    if (!r.ok)
        r.log += u"cannot write "_s + png;
    return r;
}

// Renders <exportDir>/MainWindow.slint to png; size is the document size
inline Render render(const QString &exportDir, const QString &png, const QString &projectRoot,
                     const QSize &size, int timeoutMs = 180000)
{
    if (size.width() > maxWindowExtent || size.height() > maxWindowExtent)
        return renderTiled(exportDir, png, projectRoot, size, tileExtent, timeoutMs);
    return Detail::captureWindow(exportDir + u"/MainWindow.slint"_s, png, projectRoot, size, timeoutMs);
}

struct Score
{
    bool exported = false;
    bool rendered = false;
    bool software = false;  // always false: every document is drawn by FemtoVG
    int tiles = 0;          // captured windows; more than 1 beyond the X window limit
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
    s->tiles = r.tiles;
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
