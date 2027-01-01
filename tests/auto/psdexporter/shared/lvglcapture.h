// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef LVGLCAPTURE_H
#define LVGLCAPTURE_H

// Exports a PSD with the LVGL exporter, renders main_screen.c to PNG with
// scripts/lvgl2png.sh (tools/lvgl_capture harness) and scores the PNG against
// the Photoshop-merged Image Data stored in the PSD, with the metric of
// scripts/measure_exporter_similarity.sh.
//
//   const QString skip = LvglCapture::skipReason(QStringLiteral(PROJECT_ROOT));
//   if (!skip.isEmpty()) QSKIP(qPrintable(skip));
//   const LvglCapture::Score s = LvglCapture::score(psdPath, workDir, QStringLiteral(PROJECT_ROOT));
//   QVERIFY2(s.rendered, qPrintable(s.log));
//
// Header-only; link Qt::Gui, Qt::PsdCore, Qt::PsdGui, Qt::PsdExporter.

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QList>
#include <QtCore/QProcess>
#include <QtCore/QProcessEnvironment>
#include <QtCore/QStandardPaths>
#include <QtCore/QString>
#include <QtCore/QRegularExpression>
#include <QtCore/QSet>
#include <QtGui/QImage>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdImageLayerItem>
#include <QtPsdGui/QPsdPatternFill>
#include <QtPsdGui/QPsdShapeLayerItem>

#include <cmath>
#include <tuple>

namespace LvglCapture {

using namespace Qt::StringLiterals;

// capture_env.sh of a tools/lvgl_capture build; empty when none exists.
// Order: QTPSD_LVGL_CAPTURE, LVGL_CAPTURE_ENV,
// $CONNECTED_DEPS_DIR/lvgl_capture_build, <root>/tools/lvgl_capture/build.
inline QString captureEnv(const QString &projectRoot)
{
    QStringList candidates;
    candidates << qEnvironmentVariable("QTPSD_LVGL_CAPTURE") << qEnvironmentVariable("LVGL_CAPTURE_ENV");
    const QString deps = qEnvironmentVariable("CONNECTED_DEPS_DIR");
    if (!deps.isEmpty())
        candidates << deps + u"/lvgl_capture_build/capture_env.sh"_s;
    candidates << projectRoot + u"/tools/lvgl_capture/build/capture_env.sh"_s;
    for (const QString &c : std::as_const(candidates)) {
        if (!c.isEmpty() && QFileInfo::exists(c))
            return QFileInfo(c).absoluteFilePath();
    }
    return {};
}

// Empty when capturing is possible, else why not
inline QString skipReason(const QString &projectRoot)
{
    if (!QFileInfo::exists(projectRoot + u"/scripts/lvgl2png.sh"_s))
        return u"scripts/lvgl2png.sh not found"_s;
    if (captureEnv(projectRoot).isEmpty())
        return u"lvgl_capture build not found (set QTPSD_LVGL_CAPTURE to its capture_env.sh, or build tools/lvgl_capture into $CONNECTED_DEPS_DIR/lvgl_capture_build)"_s;
    if (QStandardPaths::findExecutable(u"cc"_s).isEmpty())
        return u"C compiler 'cc' not found"_s;
    return {};
}

struct Export
{
    bool ok = false;
    QString error;
    QStringList images;                                      // files below images/, relative to outDir
    QStringList fonts;                                       // TTF/OTF files below fonts/ (TinyTTF), relative to outDir
    QList<QPsdExporterPlugin::UnsupportedAttribute> report;  // what the exporter left out
};

// Exports psdPath to outDir with the LVGL plugin (targetSize = document size)
inline Export exportLvgl(const QString &psdPath, const QString &outDir)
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
    auto *exporter = QPsdExporterPlugin::plugin("LVGL");
    if (!exporter) {
        r.error = u"LVGL exporter plugin not found"_s;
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
    QDirIterator fontIt(outDir + u"/fonts"_s, QDir::Files);
    while (fontIt.hasNext())
        r.fonts.append(QDir(outDir).relativeFilePath(fontIt.next()));
    r.fonts.sort();
    return r;
}

struct Render
{
    bool ok = false;
    bool timedOut = false;
    QString log;
};

// Runs scripts/lvgl2png.sh <exportDir>/main_screen.c <png>. The font files
// TinyTTF loads are read from <exportDir>/fonts (Export::fonts), or from the
// directory named by QTPSD_LVGL_FONT_DIR, passed on as LVGL_FONT_DIR.
inline Render render(const QString &exportDir, const QString &png, const QString &projectRoot,
                     int timeoutMs = 180000)
{
    Render r;
    QFile::remove(png);
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert(u"LVGL_CAPTURE_ENV"_s, captureEnv(projectRoot));
    const QString fontDir = qEnvironmentVariable("QTPSD_LVGL_FONT_DIR");
    if (!fontDir.isEmpty())
        env.insert(u"LVGL_FONT_DIR"_s, QFileInfo(fontDir).absoluteFilePath());
    else
        env.remove(u"LVGL_FONT_DIR"_s);
    QProcess p;
    p.setProcessEnvironment(env);
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(projectRoot + u"/scripts/lvgl2png.sh"_s, { exportDir + u"/main_screen.c"_s, png });
    if (!p.waitForFinished(timeoutMs)) {
        p.kill();
        p.waitForFinished();
        r.timedOut = true;
        r.log = u"timeout: lvgl2png.sh\n"_s + QString::fromUtf8(p.readAll());
        return r;
    }
    r.log = QString::fromUtf8(p.readAll());
    r.ok = p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0 && QFileInfo(png).size() > 0;
    return r;
}

// The Photoshop-merged composite stored in the file (null when it cannot be decoded)
inline QImage decodeImageData(const QString &psd)
{
    QPsdParser parser;
    parser.load(psd);
    const auto header = parser.fileHeader();
    const auto imageData = parser.imageData();
    QImage image;
    if (imageData.width() > 0 && imageData.height() > 0) {
        image = QtPsdGui::imageDataToImage(imageData, header, parser.colorModeData(), parser.iccProfile());
        if (!parser.layerAndMaskInformation().hasMergedAlpha())
            image = image.convertToFormat(QImage::Format_RGB32);
    }
    return image;
}

// Same metric as tst_PsdExporterSimilarity::compareImages (copied from
// tst_psdexporter_flutter_effects_score).
inline double compareImages(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull())
        return 0.0;

    QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    QImage b = img2.convertToFormat(QImage::Format_ARGB32);
    if (a.isNull() || b.isNull())
        return 0.0;

    auto compositeOverWhite = [](int r, int g, int b, int alpha) -> std::tuple<int, int, int> {
        const int rr = (r * alpha + 255 * (255 - alpha)) / 255;
        const int gg = (g * alpha + 255 * (255 - alpha)) / 255;
        const int bb = (b * alpha + 255 * (255 - alpha)) / 255;
        return {rr, gg, bb};
    };

    auto rgbToHsv = [](int r, int g, int b) -> std::tuple<double, double, double> {
        const double rf = r / 255.0;
        const double gf = g / 255.0;
        const double bf = b / 255.0;

        const double cmax = qMax(qMax(rf, gf), bf);
        const double cmin = qMin(qMin(rf, gf), bf);
        const double diff = cmax - cmin;

        double h = 0.0;
        if (diff > 0.0) {
            if (cmax == rf)
                h = 60.0 * fmod((gf - bf) / diff, 6.0);
            else if (cmax == gf)
                h = 60.0 * ((bf - rf) / diff + 2.0);
            else
                h = 60.0 * ((rf - gf) / diff + 4.0);
        }
        if (h < 0.0)
            h += 360.0;

        const double s = cmax > 0.0 ? (diff / cmax) : 0.0;
        return {h, s, cmax};
    };

    // Perceptual distance between two composited pixels: HSV blend, but a
    // brightness-only gap counts on its own so a blank render over a flat
    // design cannot hide behind the weighting.
    auto pixelDist = [&](QRgb p1, QRgb p2) -> double {
        const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
        const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));

        const auto [h1, s1, v1] = rgbToHsv(cr1, cg1, cb1);
        const auto [h2, s2, v2] = rgbToHsv(cr2, cg2, cb2);

        double hDiff = qAbs(h1 - h2);
        if (hDiff > 180.0)
            hDiff = 360.0 - hDiff;
        hDiff /= 180.0;

        const double sDiff = qAbs(s1 - s2);
        const double vDiff = qAbs(v1 - v2);
        return qMax(hDiff * 0.3 + sDiff * 0.3 + vDiff * 0.4, vDiff);
    };

    // Distances below rampStart are invisible (anti-aliasing and hinting
    // noise); above rampFull the pixels read as entirely different colors.
    constexpr double rampStart = 0.08;
    constexpr double rampFull = 0.30;
    auto ramp = [](double d) -> double {
        return qBound(0.0, (d - rampStart) / (rampFull - rampStart), 1.0);
    };

    const int w = a.width();
    const int h = a.height();
    QList<const QRgb *> linesA(h), linesB(h);
    for (int y = 0; y < h; ++y) {
        linesA[y] = reinterpret_cast<const QRgb *>(a.scanLine(y));
        linesB[y] = reinterpret_cast<const QRgb *>(b.scanLine(y));
    }

    double totalDiff = 0.0;
    qint64 pixelsWithContent = 0;

    for (int y = 0; y < h; ++y) {
        const QRgb *lineA = linesA[y];
        const QRgb *lineB = linesB[y];

        for (int x = 0; x < w; ++x) {
            const QRgb p1 = lineA[x];
            const QRgb p2 = lineB[x];

            const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
            const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));

            if (cr1 >= 250 && cg1 >= 250 && cb1 >= 250 &&
                cr2 >= 250 && cg2 >= 250 && cb2 >= 250) {
                continue;
            }

            ++pixelsWithContent;

            double d = pixelDist(p1, p2);
            if (d > rampStart) {
                // Tolerate one-pixel misalignment: look for a better match in
                // the 3x3 neighborhood, in both directions.
                for (int dy = -1; dy <= 1 && d > rampStart; ++dy) {
                    const int ny = y + dy;
                    if (ny < 0 || ny >= h)
                        continue;
                    for (int dx = -1; dx <= 1 && d > rampStart; ++dx) {
                        const int nx = x + dx;
                        if (nx < 0 || nx >= w || (dx == 0 && dy == 0))
                            continue;
                        d = qMin(d, pixelDist(p1, linesB[ny][nx]));
                        d = qMin(d, pixelDist(linesA[ny][nx], p2));
                    }
                }
            }

            totalDiff += ramp(d);
        }
    }

    if (pixelsWithContent == 0)
        return 100.0;

    return 100.0 * (1.0 - totalDiff / static_cast<double>(pixelsWithContent));
}


struct Score
{
    bool exported = false;
    bool rendered = false;
    double score = -1;   // percent; -1 when not rendered
    QString log;         // export error or lvgl2png.sh output
    Export exportInfo;
    QStringList report;  // "layer: attribute" lines
    int imageCount = 0;  // image files written below images/
};

// Export, render and compare in one call; files are written below workDir
inline Score score(const QString &psdPath, const QString &workDir, const QString &projectRoot)
{
    Score s;
    const QImage truth = decodeImageData(psdPath);
    const QString outDir = workDir + u"/export"_s;
    QDir(outDir).removeRecursively();
    s.exportInfo = exportLvgl(psdPath, outDir);
    s.exported = s.exportInfo.ok;
    s.imageCount = s.exportInfo.images.size();
    for (const auto &u : std::as_const(s.exportInfo.report))
        s.report.append(u.layerName + u": "_s + u.attribute);
    if (!s.exported) {
        s.log = s.exportInfo.error;
        return s;
    }
    if (truth.isNull()) {
        s.log = u"Image Data could not be decoded"_s;
        return s;
    }
    const QString png = workDir + u"/render.png"_s;
    const Render r = render(outDir, png, projectRoot);
    s.log = r.log;
    if (!r.ok)
        return s;
    const QImage captured(png);
    if (captured.isNull()) {
        s.log += u"\ncapture produced no readable image"_s;
        return s;
    }
    s.rendered = true;
    s.score = compareImages(truth, captured);
    return s;
}

// Image policy (owner, 2026-12-23): the exporter writes an image file only for
// an allowed exception: an image layer (smart objects included), a linked
// image, a layer marked as image by export hint, or the merged image of a PSD
// without layers, or the tile of a pattern fill, a pattern stroke or a layer's pattern
// overlay, allowed by the name the exporter saves it under (pattern_<id>, one per pattern id). Adjustment
// LUT/weight images are allowed too, but have no layer to map to and are not
// written today, so they are not exempted by name. The same rules as
// tst_psdexporter_lvgl_image_policy.
namespace Detail {
struct Namer : QPsdExporterPlugin
{
    static QString name(const QString &n, const QString &f, const QByteArray &id = {})
    {
        return imageFileName(n, f, id);
    }
};

struct AllowedImages
{
    QSet<QString> names;
    bool hasLayers = false;
};

inline void collectAllowed(QPsdExporterTreeItemModel *model, const QModelIndex &parent, AllowedImages *out)
{
    for (int i = 0; i < model->rowCount(parent); ++i) {
        const QModelIndex index = model->index(i, 0, parent);
        if (const auto *item = model->layerItem(index)) {
            out->hasLayers = true;
            const auto hint = model->layerHint(index);
            bool allowed = false;
            if (item->type() == QPsdAbstractLayerItem::Image) {
                allowed = true;
                if (const auto *image = dynamic_cast<const QPsdImageLayerItem *>(item)) {
                    const auto linked = image->linkedFile();
                    if (!linked.type.isEmpty())
                        out->names.insert(Namer::name(linked.name, QString::fromLatin1(linked.type.trimmed()),
                                                      linked.uniqueId));
                }
            }
            // The tile of a pattern fill, saved once per pattern id
            if (const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(item)) {
                const QString patternId = shape->vscgPatternId();
                if (!patternId.isEmpty())
                    out->names.insert(Namer::name(u"pattern_%1"_s.arg(patternId), u"PNG"_s, patternId.toUtf8()));
            }
            // The tile of a pattern stroke: a shape's own one or the stroke effect
            if (const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(item)) {
                const QPsdBorder *border = item->border();
                const QString effectId = border && border->patternFill() ? border->patternFill()->patternID() : QString();
                for (const QString &patternId : { shape->strokePatternId(), effectId }) {
                    if (!patternId.isEmpty())
                        out->names.insert(Namer::name(u"pattern_%1"_s.arg(patternId), u"PNG"_s, patternId.toUtf8()));
                }
            }
            // The tile of a pattern overlay effect, under the same name
            if (const QPsdPatternFill *overlay = item->patternFill(); overlay && !overlay->patternID().isEmpty()) {
                const QString patternId = overlay->patternID();
                out->names.insert(Namer::name(u"pattern_%1"_s.arg(patternId), u"PNG"_s, patternId.toUtf8()));
            }
            if (hint.type == QPsdExporterTreeItemModel::ExportHint::Merged || !hint.imageSource.isEmpty())
                allowed = true;
            if (allowed)
                out->names.insert(Namer::name(item->name(), u"PNG"_s));
            // The tile of a pattern fill: one file per pattern id
            // (QPsdExporterLvglPlugin::outputPatternFill)
            if (const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(item)) {
                const QString patternId = shape->vscgPatternId();
                if (!patternId.isEmpty())
                    out->names.insert(Namer::name(u"pattern_"_s + patternId, u"PNG"_s, patternId.toUtf8()));
            }
        }
        collectAllowed(model, index, out);
    }
}
} // namespace Detail

// The files of `images` (Export::images) that map to no allowed layer of psdPath.
// A file "name.png" may also be written as "name_1.png", "name_2.png", ...
inline QStringList unallowedImages(const QString &psdPath, const QStringList &images)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psdPath);
    Detail::AllowedImages allowed;
    Detail::collectAllowed(&model, QModelIndex(), &allowed);
    if (!allowed.hasLayers)
        allowed.names.insert(u"merged.png"_s);

    static const QRegularExpression suffix(u"_\\d+(\\.[^.]+)$"_s);
    QStringList violations;
    for (const QString &image : images) {
        const QString base = QFileInfo(image).fileName();
        const QString stripped = QString(base).replace(suffix, u"\\1"_s);
        if (!allowed.names.contains(base) && !allowed.names.contains(stripped))
            violations.append(image);
    }
    return violations;
}

} // namespace LvglCapture

#endif // LVGLCAPTURE_H
