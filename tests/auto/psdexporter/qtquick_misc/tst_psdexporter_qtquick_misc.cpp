// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtQuick/QQuickWindow>
#include <QtQuick/QQuickView>
#include <QtTest/QtTest>

#include "../../shared/textface.h"

// Guard suite for the QtQuick exporter on the psd-zoo categories that no other
// suite covers. Covered categories (every Photoshop-authored .psd in them):
//   adjustment, bevel, blend_mode, channel, color_mode, filter, layer,
//   layer_comp, misc, smart, text_warp
// Not covered here: text, effect, group, mask, canvas, document, fill and
// shape (other suites), and psb (huge canvases, runtime).
//
// Each file is exported with the QtQuick exporter, the QML is rendered
// offscreen in-process and compared with the Photoshop-merged Image Data of
// the same PSD, decoded by qtpsd, using the metric of
// scripts/measure_exporter_similarity.sh (tst_psdexporter_similarity,
// compareImages). Thresholds are the measured score minus about two points;
// a threshold of 0 marks a file that is only a crash/no-hang smoke test.
// Set QTPSD_MISC_REPORT=1 to print the measured scores of every file instead
// of asserting (use it to refresh the table below).
//
// The thresholds were measured with the software scene graph backend, where
// MultiEffect cannot run and is stripped from the QML before rendering (as in
// tst_psdexporter_qtquick_effects).
class tst_QtQuickMisc : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void score_data();
    void score();

private:
    static double compareImages(const QImage &img1, const QImage &img2);
    static QImage decodeImageData(const QString &psd);
    QImage render(const QString &psd, const QSize &size, QString *faceProblem);

    QString m_zoo;
    bool m_report = false;
};

void tst_QtQuickMisc::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/misc/normal_content.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
    m_report = qEnvironmentVariableIsSet("QTPSD_MISC_REPORT");
}

struct Row { const char *file; double minimum; };

static const Row rows[] = {
    {"adjustment/black_white.psd", 0},
    {"adjustment/brightness.psd", 47},
    {"adjustment/brightness_legacy.psd", 0},
    {"adjustment/clarity_clipped.psd", 98},
    {"adjustment/clarity_dehaze.psd", 98},
    {"adjustment/clarity_dehaze_both.psd", 95},
    {"adjustment/clarity_dehaze_max.psd", 38},
    {"adjustment/clarity_grain_stacked.psd", 31},
    {"adjustment/clarity_negative.psd", 98},
    {"adjustment/clarity_positive.psd", 98},
    {"adjustment/clipped.psd", 82},
    {"adjustment/color_balance.psd", 98},
    {"adjustment/color_lookup.psd", 98},
    {"adjustment/curves.psd", 98},
    {"adjustment/curves_perchannel.psd", 88},
    {"adjustment/dehaze_negative.psd", 97},
    {"adjustment/dehaze_positive.psd", 88},
    {"adjustment/disabled.psd", 98},
    {"adjustment/exposure.psd", 0},
    {"adjustment/gradient_map.psd", 84},
    {"adjustment/gradient_map_custom.psd", 38},
    {"adjustment/gradient_map_perceptual.psd", 0},
    {"adjustment/grain.psd", 98},
    {"adjustment/grain_blend_overlay.psd", 98},
    {"adjustment/grain_clipped.psd", 97},
    {"adjustment/grain_coarse.psd", 97},
    {"adjustment/grain_fine.psd", 97},
    {"adjustment/grain_hidden.psd", 98},
    {"adjustment/grain_max.psd", 97},
    {"adjustment/grain_smooth_large.psd", 97},
    {"adjustment/hue_saturation.psd", 98},
    {"adjustment/invert.psd", 0},
    {"adjustment/levels.psd", 98},
    {"adjustment/levels_perchannel.psd", 36},
    {"adjustment/photo_filter.psd", 98},
    {"adjustment/posterize.psd", 36},
    {"adjustment/selective_color.psd", 98},
    {"adjustment/selective_perchannel.psd", 98},
    {"adjustment/threshold.psd", 0},
    {"adjustment/vibrance.psd", 98},
    {"adjustment/with_mask.psd", 67},
    {"bevel/chisel_hard.psd", 95},
    {"bevel/chisel_soft.psd", 95},
    {"bevel/emboss.psd", 93},
    {"bevel/emboss_style.psd", 96},
    {"bevel/outer.psd", 98},
    {"bevel/pillow.psd", 97},
    {"bevel/stroke_emboss.psd", 98},
    {"bevel/texture.psd", 95},
    {"blend_mode/blend_interior_effects.psd", 98},
    {"blend_mode/color.psd", 98},
    {"blend_mode/colorburn.psd", 98},
    {"blend_mode/colordodge.psd", 98},
    {"blend_mode/darken.psd", 0},
    {"blend_mode/darkercolor.psd", 0},
    {"blend_mode/difference.psd", 0},
    // Dissolve left out and reported (no-rasterization policy): 67.79
    {"blend_mode/dissolve.psd", 65},
    {"blend_mode/divide.psd", 98},
    {"blend_mode/exclusion.psd", 0},
    {"blend_mode/hardlight.psd", 0},
    {"blend_mode/hardmix.psd", 98},
    {"blend_mode/hue.psd", 98},
    {"blend_mode/lighten.psd", 98},
    {"blend_mode/lightercolor.psd", 0},
    {"blend_mode/linearburn.psd", 0},
    {"blend_mode/lineardodge.psd", 98},
    {"blend_mode/linearlight.psd", 13},
    {"blend_mode/luminosity.psd", 0},
    {"blend_mode/multiply.psd", 0},
    {"blend_mode/opacity_fill_blend_combined.psd", 0},
    {"blend_mode/overlay.psd", 98},
    {"blend_mode/pinlight.psd", 13},
    {"blend_mode/saturation.psd", 98},
    {"blend_mode/screen.psd", 98},
    {"blend_mode/softlight.psd", 98},
    {"blend_mode/subtract.psd", 0},
    {"blend_mode/vividlight.psd", 98},
    {"channel/alpha.psd", 98},
    {"channel/multiple_alpha.psd", 98},
    {"channel/selection.psd", 98},
    {"channel/spot_color.psd", 98},
    {"color_mode/bitmap_1bit.psd", 98},
    {"color_mode/bitmap_mode.psd", 98},
    {"color_mode/cmyk_16bit.psd", 98},
    {"color_mode/cmyk_mode.psd", 98},
    {"color_mode/cmyk_with_color.psd", 98},
    {"color_mode/depth_16bit.psd", 98},
    {"color_mode/depth_16bit_layers.psd", 98},
    {"color_mode/depth_32bit.psd", 98},
    {"color_mode/depth_32bit_layers.psd", 98},
    {"color_mode/grayscale_16bit.psd", 98},
    {"color_mode/grayscale_alpha.psd", 98},
    {"color_mode/grayscale_mode.psd", 98},
    {"color_mode/indexed_color.psd", 98},
    {"color_mode/lab_mode.psd", 98},
    {"color_mode/lab_with_layers.psd", 98},
    {"color_mode/multichannel_mode.psd", 98},
    {"filter/add_noise.psd", 98},
    {"filter/emboss.psd", 98},
    {"filter/gaussian_blur.psd", 98},
    {"filter/median.psd", 98},
    {"filter/motion_blur.psd", 98},
    {"filter/radial_blur.psd", 98},
    {"filter/spherize.psd", 98},
    {"filter/twirl.psd", 98},
    {"filter/unsharp_mask.psd", 98},
    {"layer/100.psd", 98},
    {"layer/50.psd", 98},
    {"layer/background_layer.psd", 98},
    {"layer/background_locked.psd", 98},
    {"layer/color_blue.psd", 98},
    {"layer/color_gray.psd", 98},
    {"layer/color_green.psd", 98},
    {"layer/color_orange.psd", 98},
    {"layer/color_red.psd", 98},
    {"layer/color_tag.psd", 98},
    {"layer/color_violet.psd", 98},
    {"layer/color_yellow.psd", 98},
    {"layer/empty.psd", 98},
    {"layer/empty_layer.psd", 98},
    {"layer/flipped_horizontal.psd", 98},
    {"layer/flipped_vertical.psd", 98},
    {"layer/hidden.psd", 98},
    {"layer/linked_layers.psd", 98},
    {"layer/locked_all.psd", 98},
    {"layer/locked_layer.psd", 98},
    {"layer/locked_pixels.psd", 98},
    {"layer/locked_position.psd", 98},
    {"layer/locked_transparent.psd", 98},
    {"layer/long_name.psd", 98},
    {"layer/many_layers.psd", 97},
    {"layer/mixed_layers.psd", 97},
    {"layer/moved.psd", 98},
    {"layer/name_empty.psd", 98},
    {"layer/name_special.psd", 98},
    {"layer/name_special_chars.psd", 98},
    {"layer/name_unicode.psd", 98},
    {"layer/negative_bounds.psd", 98},
    {"layer/opacity.psd", 98},
    {"layer/opacity_1.psd", 98},
    {"layer/opacity_99.psd", 98},
    {"layer/opacity_gradient.psd", 98},
    {"layer/order.psd", 98},
    {"layer/order_rgb.psd", 98},
    {"layer/outside_canvas.psd", 98},
    {"layer/raster_transparency.psd", 98},
    {"layer/rotated.psd", 98},
    {"layer/scaled.psd", 98},
    {"layer/transformed.psd", 98},
    {"layer/transparency_shapes_layer.psd", 98},
    {"layer_comp/appearance.psd", 98},
    {"layer_comp/comp.psd", 98},
    {"layer_comp/comps.psd", 98},
    {"layer_comp/position.psd", 98},
    {"layer_comp/visibility.psd", 98},
    {"misc/complex_layout.psd", 97},
    {"misc/mixed_text_shape_raster.psd", 97},
    {"misc/normal_content.psd", 98},
    {"smart/filter_blur.psd", 98},
    {"smart/filter_gaussian_20.psd", 98},
    {"smart/filter_motion_blur.psd", 98},
    {"smart/filter_multiple.psd", 98},
    {"smart/filter_noise.psd", 98},
    {"smart/filter_sharpen.psd", 98},
    {"smart/filter_stack.psd", 98},
    {"smart/object_embedded.psd", 98},
    {"smart/object_linked.psd", 98},
    // text_warp: the warp is no longer baked from the layer raster
    // (no-rasterization policy, owner 2026-12-23): the Text is drawn
    // unwarped and "text warp" is reported, so these floors are the
    // scores measured with that change minus about two points
    {"text_warp/arc.psd", 64},
    {"text_warp/arclower.psd", 62},
    {"text_warp/arcupper.psd", 58},
    {"text_warp/bulge.psd", 67},
    {"text_warp/fish.psd", 81},
    {"text_warp/fisheye.psd", 69},
    {"text_warp/flag.psd", 74},
    {"text_warp/hdistort.psd", 62},
    {"text_warp/inflate.psd", 63},
    {"text_warp/negative.psd", 47},
    {"text_warp/rise.psd", 57},
    {"text_warp/shelllower.psd", 62},
    {"text_warp/shellupper.psd", 58},
    {"text_warp/squeeze.psd", 70},
    {"text_warp/twist.psd", 73},
    {"text_warp/vdistort.psd", 65},
    {"text_warp/wave.psd", 89},
};

void tst_QtQuickMisc::score_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("minimum");

    if (m_report) {
        const QStringList dirs = {"adjustment", "bevel", "blend_mode", "channel", "color_mode",
                                  "filter", "layer", "layer_comp", "misc", "smart", "text_warp"};
        for (const QString &d : dirs) {
            const QStringList files = QDir(m_zoo + "/" + d).entryList({"*.psd"}, QDir::Files, QDir::Name);
            for (const QString &f : files)
                QTest::newRow(qPrintable(d + "/" + f)) << d + "/" + f << 0.0;
        }
        return;
    }
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.minimum;
}

QImage tst_QtQuickMisc::decodeImageData(const QString &psd)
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
    if (image.isNull() && header.width() > 0 && header.height() > 0) {
        image = QImage(QSize(header.width(), header.height()), QImage::Format_ARGB32);
        image.fill(Qt::transparent);
    }
    return image;
}

QImage tst_QtQuickMisc::render(const QString &psd, const QSize &size, QString *faceProblem)
{
    QTemporaryDir out;
    if (!out.isValid())
        return {};
    {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&guiModel);
        model.load(psd);
        QPsdExporterPlugin::ExportConfig config;
        config.targetSize = model.size();
        auto exporter = QPsdExporterPlugin::plugin("QtQuick");
        if (!exporter)
            return {};
        exporter->exportTo(&model, out.path(), config);
        *faceProblem = TextFace::qmlMismatch(out.path(), guiModel, TextFace::measuredFaces(true));
    }
    const QString qmlPath = out.filePath("MainWindow.ui.qml");
    if (!QFileInfo::exists(qmlPath))
        return {};

    if (QQuickWindow::sceneGraphBackend() == "software"_L1
        || qEnvironmentVariable("QT_QUICK_BACKEND") == "software"_L1) {
        QFile file(qmlPath);
        if (!file.open(QIODevice::ReadWrite))
            return {};
        QString qml = QString::fromUtf8(file.readAll());
        qml.remove(QRegularExpression("layer\\.effect: MultiEffect \\{[^}]*\\}"));
        qml.remove(QRegularExpression("layer\\.enabled: true"));
        file.resize(0);
        file.seek(0);
        file.write(qml.toUtf8());
    }

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(qmlPath));
    if (view.status() != QQuickView::Ready)
        return {};
    view.setColor(Qt::white);
    view.resize(size);
    view.show();
    if (!QTest::qWaitFor([&] { return view.isExposed(); }, 5000))
        return {};
    QImage grabbed = view.grabWindow();
    if (grabbed.isNull())
        return {};
    QImage rendered(size, QImage::Format_ARGB32);
    rendered.fill(Qt::transparent);
    QPainter p(&rendered);
    p.drawImage(0, 0, grabbed);
    return rendered;
}

void tst_QtQuickMisc::score()
{
    QFETCH(QString, file);
    QFETCH(double, minimum);

    const QString psd = m_zoo + "/" + file;
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");
    const QImage truth = decodeImageData(psd);
    QVERIFY(!truth.isNull());

    QString faceProblem;
    const QImage rendered = render(psd, truth.size(), &faceProblem);
    double s = 0;
    if (!rendered.isNull())
        s = compareImages(truth, rendered);
    if (m_report) {
        qInfo().noquote() << "SCORE" << file << QString::number(s, 'f', 2)
                          << (rendered.isNull() ? "norender" : "");
        return;
    }
    if (minimum <= 0)
        return; // smoke only: must export and render without crashing
    // The floors were measured with the faces of TextFace::measuredFaces
    QPSD_REQUIRE_FACES(faceProblem);
    QVERIFY2(s >= minimum, qPrintable(QStringLiteral("%1: %2 < %3").arg(file).arg(s).arg(minimum)));
}

// Same metric as tst_PsdExporterSimilarity::compareImages.
double tst_QtQuickMisc::compareImages(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull()) {
        return 0.0;
    }

    QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    QImage b = img2.convertToFormat(QImage::Format_ARGB32);
    if (a.isNull() || b.isNull()) {
        return 0.0;
    }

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
            if (cmax == rf) {
                h = 60.0 * fmod((gf - bf) / diff, 6.0);
            } else if (cmax == gf) {
                h = 60.0 * ((bf - rf) / diff + 2.0);
            } else {
                h = 60.0 * ((rf - gf) / diff + 4.0);
            }
        }
        if (h < 0.0) {
            h += 360.0;
        }

        const double s = cmax > 0.0 ? (diff / cmax) : 0.0;
        const double v = cmax;
        return {h, s, v};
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
        if (hDiff > 180.0) {
            hDiff = 360.0 - hDiff;
        }
        hDiff /= 180.0;

        const double sDiff = qAbs(s1 - s2);
        const double vDiff = qAbs(v1 - v2);
        return qMax(hDiff * 0.3 + sDiff * 0.3 + vDiff * 0.4, vDiff);
    };

    // Distances below rampStart are invisible (anti-aliasing and hinting
    // noise); above rampFull the pixels read as entirely different colors.
    // In between, similarity degrades linearly instead of falling off a
    // hard threshold cliff, so slight tone shifts lose points gradually.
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
                // Tolerate one-pixel misalignment (font hinting, rounding):
                // look for a better match in the 3x3 neighborhood, in both
                // directions so missing and extra content still count.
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

    if (pixelsWithContent == 0) {
        return 100.0;
    }

    return 100.0 * (1.0 - totalDiff / static_cast<double>(pixelsWithContent));
}

QTEST_MAIN(tst_QtQuickMisc)
#include "tst_psdexporter_qtquick_misc.moc"
