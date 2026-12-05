// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Headless similarity measurement of QPsdView / Image Data against the
// committed Photoshop reference PNGs (docs/images/psd2png/<source>/...).
// See README.md.

#include "compare.h"

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QProcess>
#include <QtCore/QTextStream>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdAdditionalLayerInformationPlugin>
#include <QtPsdCore/QPsdDescriptorPlugin>
#include <QtPsdCore/QPsdEffectsLayerPlugin>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>
#include <QtWidgets/QApplication>

#include <algorithm>
#include <cstdlib>
#include <cstdio>

using namespace Qt::Literals::StringLiterals;

namespace {

constexpr double kNone = -1.0; // metric not available

QString sourceSubPath(const QString &source)
{
    if (source == "ag-psd"_L1)
        return u"tests/auto/3rdparty/ag-psd/test"_s;
    if (source == "psd-zoo"_L1)
        return u"tests/auto/3rdparty/psd-zoo"_s;
    if (source == "psd-tools"_L1)
        return u"tests/auto/3rdparty/psd-tools/tests/psd_files"_s;
    return {};
}

// Reference PNG name: relative path without extension. Output PNG name keeps
// ".psb" so that foo.psd and foo.psb do not overwrite each other.
QString stripExt(const QString &rel)
{
    return rel.left(rel.lastIndexOf('.'));
}

QString outName(const QString &rel)
{
    return rel.endsWith(".psb"_L1, Qt::CaseInsensitive) ? rel : stripExt(rel);
}

QString findRoot(const QString &explicitRoot)
{
    auto isRoot = [](const QDir &d) { return d.exists(u"tests/auto/3rdparty"_s) && d.exists(u"docs"_s); };
    if (!explicitRoot.isEmpty())
        return QFileInfo(explicitRoot).absoluteFilePath();
    for (const QString &start : {QCoreApplication::applicationDirPath(), QDir::currentPath()}) {
        QDir d(start);
        do {
            if (isRoot(d))
                return d.absolutePath();
        } while (d.cdUp());
    }
    return {};
}

// Same rendering as tst_QPsdView::renderPsdView().
QImage renderPsdView(const QString &filePath)
{
    QPsdParser parser;
    parser.load(filePath);

    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);

    QPsdView view;
    const QSize canvasSize = model.size();
    if (canvasSize.isEmpty())
        return QImage();

    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvasSize.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvasSize);
    view.setModel(&model);

    QImage rendered(canvasSize, QImage::Format_ARGB32);
    rendered.fill(Qt::transparent);

    QPainter painter(&rendered);
    view.render(&painter);

    return rendered;
}

// Same as tst_QPsdView::generateImages() fallback.
QImage renderPsdViewWithFallback(const QString &psd)
{
    QImage viewRendering = renderPsdView(psd);
    if (viewRendering.isNull()) {
        QPsdParser parser;
        parser.load(psd);
        const auto header = parser.fileHeader();
        const QSize canvasSize(header.width(), header.height());
        if (!canvasSize.isEmpty()) {
            viewRendering = QImage(canvasSize, QImage::Format_ARGB32);
            viewRendering.fill(Qt::transparent);
        }
    }
    return viewRendering;
}

// Same as tst_ImageDataToImage::generateImages().
QImage decodeImageData(const QString &psd)
{
    QPsdParser parser;
    parser.load(psd);

    const auto header = parser.fileHeader();
    const auto colorModeData = parser.colorModeData();
    const auto iccProfile = parser.iccProfile();
    const auto imageData = parser.imageData();
    const auto hasMergedAlpha = parser.layerAndMaskInformation().hasMergedAlpha();

    QImage image;
    if (imageData.width() > 0 && imageData.height() > 0) {
        image = QtPsdGui::imageDataToImage(imageData, header, colorModeData, iccProfile);
        if (!hasMergedAlpha)
            image = image.convertToFormat(QImage::Format_RGB32);
    }

    if (image.isNull()) {
        const QSize canvasSize(header.width(), header.height());
        if (!canvasSize.isEmpty()) {
            image = QImage(canvasSize, QImage::Format_ARGB32);
            image.fill(Qt::transparent);
        }
    }

    if (!image.isNull() && image.format() != QImage::Format_ARGB32
        && image.format() != QImage::Format_RGBA8888
        && image.format() != QImage::Format_RGBA64) {
        image = image.convertToFormat(QImage::Format_ARGB32);
    }
    return image;
}

// True if every pixel has the same colour (all fully transparent pixels count as equal).
bool isUniform(const QImage &img)
{
    if (img.isNull())
        return false;
    const QImage i = img.convertToFormat(QImage::Format_ARGB32);
    const QRgb first = i.pixel(0, 0);
    for (int y = 0; y < i.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(i.constScanLine(y));
        for (int x = 0; x < i.width(); ++x) {
            if (line[x] == first || (qAlpha(line[x]) == 0 && qAlpha(first) == 0))
                continue;
            return false;
        }
    }
    return true;
}

// True if every pixel is within `tol` per channel of the first one. Alpha is
// compared too, except when the colour is near-white: an all-white composite
// with a varying alpha channel carries no usable colour information either.
// Catches all-white composites that are not bit-exact uniform.
bool isNearUniform(const QImage &img, int tol = 8)
{
    if (img.isNull())
        return false;
    const QImage i = img.convertToFormat(QImage::Format_ARGB32);
    const QRgb first = i.pixel(0, 0);
    const bool white = qRed(first) >= 255 - tol && qGreen(first) >= 255 - tol && qBlue(first) >= 255 - tol;
    for (int y = 0; y < i.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(i.constScanLine(y));
        for (int x = 0; x < i.width(); ++x) {
            const QRgb p = line[x];
            if (std::abs(qRed(p) - qRed(first)) > tol || std::abs(qGreen(p) - qGreen(first)) > tol
                || std::abs(qBlue(p) - qBlue(first)) > tol || (!white && std::abs(qAlpha(p) - qAlpha(first)) > tol))
                return false;
        }
    }
    return true;
}

// Image resource 1057 (version info) has hasRealMergedData == 0 when the file
// was saved without a composite ("not saved with a composite image" placeholder
// or an empty one). Reads the raw file; PSD and PSB share this layout.
bool hasNoRealMergedData(const QString &psd)
{
    QFile f(psd);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    auto u32 = [](const QByteArray &b, qint64 p) -> quint32 {
        return (quint8(b[p]) << 24) | (quint8(b[p + 1]) << 16) | (quint8(b[p + 2]) << 8) | quint8(b[p + 3]);
    };
    QByteArray h = f.read(30);
    if (h.size() < 30 || !h.startsWith("8BPS"))
        return false;
    qint64 p = 26 + 4 + u32(h, 26);
    if (!f.seek(p))
        return false;
    const QByteArray lenb = f.read(4);
    if (lenb.size() < 4)
        return false;
    const qint64 end = p + 4 + u32(lenb, 0);
    p += 4;
    while (p + 12 <= end) {
        if (!f.seek(p))
            return false;
        const QByteArray b = f.read(8);
        if (b.size() < 8 || !b.startsWith("8BIM"))
            return false;
        const quint16 id = (quint8(b[4]) << 8) | quint8(b[5]);
        const int nameLen = quint8(b[6]);
        qint64 q = p + 7 + nameLen + ((1 + nameLen) % 2);
        if (!f.seek(q))
            return false;
        const QByteArray sb = f.read(4);
        if (sb.size() < 4)
            return false;
        const quint32 size = u32(sb, 0);
        if (id == 1057) {
            if (size < 5)
                return false;
            const QByteArray d = f.read(5);
            return d.size() == 5 && d[4] == 0;
        }
        p = q + 4 + size + (size % 2);
    }
    return false;
}

QString fmtSize(const QImage &i)
{
    return i.isNull() ? u"null"_s : QStringLiteral("%1x%2").arg(i.width()).arg(i.height());
}

// psd-zoo has no psd2png references; the reference is Photoshop's composite
// docs/images/imagedata/psd-zoo/<rel without ext>.png (as in tst_PsdExporterSimilarity).
int runSingleZoo(const QString &psd, const QString &root, const QString &outDir)
{
    const QString base = QDir(root + '/' + sourceSubPath(u"psd-zoo"_s)).relativeFilePath(psd);
    const QString relNoExt = stripExt(base);
    const QString refPath = root + "/docs/images/imagedata/psd-zoo/" + relNoExt + ".png";

    const QImage view = renderPsdViewWithFallback(psd);
    const QImage ref(refPath);
    double dataView = kNone;
    QString note;
    if (ref.isNull()) {
        note = u"no reference"_s;
    } else {
        dataView = compareImages(ref, view);
        if (ref.size() != view.size())
            note = QStringLiteral("size ref=%1 view=%2").arg(fmtSize(ref), fmtSize(view));
    }
    if (!outDir.isEmpty()) {
        const QString o = outDir + "/psd-zoo/" + outName(base);
        QDir().mkpath(QFileInfo(o).absolutePath());
        if (!view.isNull())
            view.save(o + ".psdview.png");
        if (!ref.isNull() && !view.isNull())
            createDiffImage(ref, view).save(o + ".diff.png");
    }
    QTextStream(stdout) << "RESULT\t" << kNone << '\t' << kNone << '\t' << dataView << '\t' << note << '\n';
    return 0;
}

int runSingle(const QString &psd, const QString &source, const QString &root, const QString &outDir)
{
    if (source == "psd-zoo"_L1)
        return runSingleZoo(psd, root, outDir);
    const QString base = QDir(root + '/' + sourceSubPath(source)).relativeFilePath(psd);
    const QString relNoExt = stripExt(base);
    const QString refPath = root + "/docs/images/psd2png/" + source + '/' + relNoExt + ".png";

    const QImage view = renderPsdViewWithFallback(psd);
    const QImage data = decodeImageData(psd);
    const QImage ref(refPath);
    const bool hasRef = !ref.isNull();

    double psView = kNone, psData = kNone, dataView = kNone;
    QStringList notes;
    if (hasRef) {
        psView = compareImages(ref, view);
        psData = compareImages(ref, data);
        if (ref.size() != view.size())
            notes << QStringLiteral("size ref=%1 view=%2").arg(fmtSize(ref), fmtSize(view));
        if (ref.size() != data.size())
            notes << QStringLiteral("size ref=%1 imagedata=%2").arg(fmtSize(ref), fmtSize(data));
    } else {
        notes << u"no reference"_s;
    }
    if (!view.isNull() && !data.isNull()) {
        dataView = compareImages(data, view);
        if (data.size() != view.size())
            notes << QStringLiteral("size imagedata=%1 view=%2").arg(fmtSize(data), fmtSize(view));
    }

    if (!outDir.isEmpty()) {
        const QString o = outDir + '/' + source + '/' + outName(base);
        QDir().mkpath(QFileInfo(o).absolutePath());
        if (!view.isNull())
            view.save(o + ".psdview.png");
        if (!data.isNull())
            data.save(o + ".imagedata.png");
        if (hasRef && !view.isNull())
            createDiffImage(ref, view).save(o + ".diff.png");
    }

    QTextStream(stdout) << "RESULT\t" << psView << '\t' << psData << '\t' << dataView << '\t'
                        << notes.join(u"; "_s) << '\t'
                        << (isUniform(data) ? 1 : hasNoRealMergedData(psd) ? 2 : isNearUniform(data) ? 3 : 0) << '\n';
    return 0;
}

struct Result
{
    QString rel;
    double psView = kNone, psData = kNone, dataView = kNone;
    QString note;
    bool crash = false;
    // Merged Image Data is not a valid reference: 1 uniform, 2 no real merged
    // data (placeholder), 3 near-uniform within a tolerance; 0 = valid.
    int blank = 0;
};

QString pct(double v)
{
    return v < 0 ? u"n/a"_s : QString::number(v, 'f', 2) + '%';
}

} // namespace

// Without the PSD plugins every shape/effect renders blank and no error is
// shown, which silently produces invalid scores. Refuse to measure instead.
static bool pluginsAvailable()
{
    struct Need { const char *what; QByteArrayList keys; QByteArray key; };
    const Need needs[] = {
        {"additional layer information", QPsdAdditionalLayerInformationPlugin::keys(), "lsct"},
        {"additional layer information", QPsdAdditionalLayerInformationPlugin::keys(), "vscg"},
        {"descriptor", QPsdDescriptorPlugin::keys(), {}},
        {"effects layer", QPsdEffectsLayerPlugin::keys(), {}},
    };
    bool ok = true;
    for (const Need &n : needs) {
        const bool found = n.key.isEmpty() ? !n.keys.isEmpty() : n.keys.contains(n.key);
        if (!found) {
            fprintf(stderr, "error: no %s PSD plugin%s%s is loadable\n", n.what,
                    n.key.isEmpty() ? "" : " for key ", n.key.constData());
            ok = false;
        }
    }
    if (!ok)
        fprintf(stderr,
                "The PSD plugins are missing, so scores would be invalid (shapes render blank).\n"
                "Run a full 'cmake --build <build-dir>' (not only the psdview_similarity target)\n"
                "so that the plugin directories next to the Qt PSD libraries are populated.\n");
    return ok;
}

int main(int argc, char **argv)
{
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);

    if (!pluginsAvailable())
        return 3;

    QString source = u"ag-psd"_s, filter, outDir = QDir::currentPath(), single, rootArg;
    bool includePsb = false;
    const QStringList args = app.arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString &a = args.at(i);
        auto next = [&]() { return i + 1 < args.size() ? args.at(++i) : QString(); };
        if (a == "--source"_L1)
            source = next();
        else if (a == "--filter"_L1)
            filter = next();
        else if (a == "--out"_L1)
            outDir = next();
        else if (a == "--single"_L1)
            single = next();
        else if (a == "--include-psb"_L1)
            includePsb = true;
        else if (a == "--root"_L1)
            rootArg = next();
        else {
            fprintf(stderr,
                    "Usage: psdview_similarity [--source ag-psd|psd-tools|psd-zoo] [--filter <substring>]\n"
                    "                          [--out <dir>] [--root <repo>] [--include-psb]\n"
                    "  .psb files are scanned for all sources except ag-psd, where --include-psb is needed.\n");
            return a == "--help"_L1 || a == "-h"_L1 ? 0 : 2;
        }
    }

    const QString root = findRoot(rootArg);
    const QString srcRoot = root + '/' + sourceSubPath(source);
    if (root.isEmpty() || sourceSubPath(source).isEmpty() || !QDir(srcRoot).exists()) {
        fprintf(stderr, "Source '%s' not found (root '%s'); is the submodule initialised?\n",
                qPrintable(source), qPrintable(root));
        return 2;
    }
    outDir = QDir(outDir).absolutePath();

    if (!single.isEmpty())
        return runSingle(single, source, root, outDir);

    QStringList files;
    QStringList patterns{u"*.psd"_s};
    if (source != "ag-psd"_L1 || includePsb)
        patterns << u"*.psb"_s;
    QDirIterator it(srcRoot, patterns, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        files << it.next();
    std::sort(files.begin(), files.end());
    QDir().mkpath(outDir);

    QList<Result> results;
    for (const QString &file : std::as_const(files)) {
        Result r;
        r.rel = QDir(srcRoot).relativeFilePath(file);
        if (!filter.isEmpty() && !r.rel.contains(filter))
            continue;

        QProcess p;
        p.setProcessChannelMode(QProcess::SeparateChannels);
        p.start(QCoreApplication::applicationFilePath(),
                {u"--single"_s, file, u"--source"_s, source, u"--root"_s, root, u"--out"_s, outDir});
        if (!p.waitForFinished(600000)) {
            p.kill();
            p.waitForFinished();
            r.crash = true;
            r.note = u"TIMEOUT"_s;
        } else if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0) {
            r.crash = true;
            r.note = p.exitStatus() != QProcess::NormalExit ? u"CRASH"_s
                                                            : QStringLiteral("CRASH (exit %1)").arg(p.exitCode());
        } else {
            const auto lines = QString::fromUtf8(p.readAllStandardOutput()).split('\n');
            bool found = false;
            for (const QString &l : lines) {
                if (!l.startsWith("RESULT\t"_L1))
                    continue;
                const auto f = l.split('\t');
                if (f.size() < 5)
                    continue;
                r.psView = f[1].toDouble();
                r.psData = f[2].toDouble();
                r.dataView = f[3].toDouble();
                r.note = f[4];
                r.blank = f.size() > 5 ? f[5].trimmed().toInt() : 0;
                found = true;
            }
            if (!found) {
                r.crash = true;
                r.note = u"CRASH (no result)"_s;
            }
        }
        fprintf(stderr, "[%d] %s %s\n", int(results.size() + 1), qPrintable(r.rel),
                r.crash ? qPrintable(r.note) : "ok");
        results << r;
    }

    // Rank: crashes first, then ascending by the worst available metric
    // (Photoshop-vs-QPsdView when a reference exists).
    const bool isZoo = source == "psd-zoo"_L1;
    auto key = [isZoo](const Result &r) {
        if (r.crash)
            return -1.0;
        if (isZoo)
            return r.dataView >= 0 ? r.dataView : 1000.0; // no reference: last
        return r.psView >= 0 ? r.psView : (r.dataView >= 0 ? r.dataView : 0.0);
    };
    std::stable_sort(results.begin(), results.end(),
                     [&](const Result &a, const Result &b) { return key(a) < key(b); });

    QTextStream out(stdout);
    QFile csv(outDir + "/results.csv");
    QTextStream csvOut;
    if (csv.open(QIODevice::WriteOnly | QIODevice::Text)) {
        csvOut.setDevice(&csv);
        csvOut << "file,ps_vs_qpsdview,ps_vs_imagedata,imagedata_vs_qpsdview,note\n";
    }

    struct Agg { double sum = 0; int n = 0, pass = 0; };
    Agg aPV, aPD, aDV, aDVnb;
    int blankCount = 0;
    QStringList blankFiles;
    auto add = [](Agg &a, double v, bool crash, bool applicable) {
        if (!applicable)
            return;
        const double x = crash ? 0.0 : v;
        a.sum += x;
        ++a.n;
        if (x > 50.0)
            ++a.pass;
    };

    for (const Result &r : std::as_const(results)) {
        if (r.crash) {
            out << r.rel << "  CRASH  " << r.note << '\n';
        } else {
            out << r.rel;
            if (!isZoo)
                out << "  PS_vs_QPsdView=" << pct(r.psView) << "  PS_vs_ImageData=" << pct(r.psData);
            out << "  ImageData_vs_QPsdView=" << pct(r.dataView);
            if (!r.note.isEmpty())
                out << "  [" << r.note << ']';
            if (r.blank && !isZoo)
                out << "  [blank-placeholder"
                    << (r.blank == 2 ? ":no-composite" : r.blank == 3 ? ":near-uniform" : "") << ']';
            out << '\n';
        }
        if (csv.isOpen()) {
            csvOut << '"' << r.rel << "\"," << (r.crash ? u"CRASH"_s : pct(r.psView)) << ','
                   << (r.crash ? u"CRASH"_s : pct(r.psData)) << ',' << (r.crash ? u"CRASH"_s : pct(r.dataView))
                   << ",\"" << r.note << "\"\n";
        }
        // A crashed file counts as 0 everywhere; files without a reference
        // only take part in ImageData_vs_QPsdView.
        add(aPV, r.psView, r.crash, r.crash || r.psView >= 0);
        add(aPD, r.psData, r.crash, r.crash || r.psData >= 0);
        add(aDV, r.dataView, r.crash, r.crash || r.dataView >= 0);
        const bool blank = r.blank != 0 && !r.crash && !isZoo;
        if (blank) {
            ++blankCount;
            blankFiles << r.rel;
        }
        add(aDVnb, r.dataView, r.crash, !blank && (r.crash || r.dataView >= 0));
    }

    auto summary = [&](const char *name, const Agg &a) {
        out << name << " average: " << QString::number(a.n ? a.sum / a.n : 0.0, 'f', 2) << "%\n"
            << name << " passed: " << a.pass << '/' << a.n << '\n';
    };
    out << '\n';
    if (!isZoo) {
        summary("PS_vs_QPsdView", aPV);
        summary("PS_vs_ImageData", aPD);
    }
    summary("ImageData_vs_QPsdView", aDV);
    if (!isZoo) {
        // psd-zoo compares against Photoshop's composite, not Image Data, so no blank detection there.
        out << "ImageData_vs_QPsdView (non-blank) average: "
            << QString::number(aDVnb.n ? aDVnb.sum / aDVnb.n : 0.0, 'f', 2) << "%\n"
            << "ImageData_vs_QPsdView (non-blank) passed: " << aDVnb.pass << '/' << aDVnb.n << '\n'
            << "Blank-placeholder composites: " << blankCount << '\n';
    }
    return 0;
}
