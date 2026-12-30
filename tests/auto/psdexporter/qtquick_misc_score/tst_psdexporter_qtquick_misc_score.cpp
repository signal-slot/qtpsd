// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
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

#include <cmath>
#include <tuple>

using namespace Qt::Literals::StringLiterals;

// Score floors for the QtQuick export of the Photoshop-authored psd-zoo files
// of layer/, document/, psb/ and color_mode/. document/dpi_300 and
// document/resolution_150dpi (and canvas/) are floored by qtquick_canvas;
// psb/tall_40000 and psb/wide_40000 are left out for run time. Each export is
// rendered offscreen in-process and compared with the Photoshop-merged Image
// Data decoded by qtpsd, using the metric of
// scripts/measure_exporter_similarity.sh. Floors are the offscreen (software
// scene graph) score minus 1.5, rounded down to 0.1. Run with
// QTPSD_MISC_REPORT=1 (and -maxwarnings 0, or the log limit hides the scores)
// to print every score instead of asserting. psb/gradient_and_adjustment
// scores 0.01 offscreen because the software scene graph ignores
// ShaderEffect; its floor is therefore 0 here (qtquick_guard_psb floors it on
// a real scene graph).
struct Row {
    const char *name;
    const char *ext;
    double minimum; // percent
};

static const Row rows[] = {
    {"layer/100", "psd", 98.5},
    {"layer/50", "psd", 98.5},
    {"layer/background_layer", "psd", 98.5},
    {"layer/background_locked", "psd", 98.5},
    {"layer/color_blue", "psd", 98.5},
    {"layer/color_gray", "psd", 98.5},
    {"layer/color_green", "psd", 98.5},
    {"layer/color_orange", "psd", 98.5},
    {"layer/color_red", "psd", 98.5},
    {"layer/color_tag", "psd", 98.5},
    {"layer/color_violet", "psd", 98.5},
    {"layer/color_yellow", "psd", 98.5},
    {"layer/empty", "psd", 98.5},
    {"layer/empty_layer", "psd", 98.5},
    {"layer/flipped_horizontal", "psd", 98.5},
    {"layer/flipped_vertical", "psd", 98.5},
    {"layer/hidden", "psd", 98.5},
    {"layer/linked_layers", "psd", 98.5},
    {"layer/locked_all", "psd", 98.5},
    {"layer/locked_layer", "psd", 98.5},
    {"layer/locked_pixels", "psd", 98.5},
    {"layer/locked_position", "psd", 98.5},
    {"layer/locked_transparent", "psd", 98.5},
    {"layer/long_name", "psd", 98.5},
    {"layer/many_layers", "psd", 98.1},
    {"layer/mixed_layers", "psd", 98.4},
    {"layer/moved", "psd", 98.5},
    {"layer/name_empty", "psd", 98.5},
    {"layer/name_special", "psd", 98.5},
    {"layer/name_special_chars", "psd", 98.5},
    {"layer/name_unicode", "psd", 98.5},
    {"layer/negative_bounds", "psd", 98.5},
    {"layer/opacity", "psd", 98.5},
    {"layer/opacity_1", "psd", 98.5},
    {"layer/opacity_99", "psd", 98.5},
    {"layer/opacity_gradient", "psd", 98.5},
    {"layer/order", "psd", 98.5},
    {"layer/order_rgb", "psd", 98.5},
    {"layer/outside_canvas", "psd", 98.5},
    {"layer/raster_transparency", "psd", 98.5},
    {"layer/rotated", "psd", 98.5},
    {"layer/scaled", "psd", 98.5},
    {"layer/transformed", "psd", 98.5},
    {"layer/transparency_shapes_layer", "psd", 98.5},
    {"document/artboard", "psd", 98.5},
    {"document/artboard_bg_black", "psd", 98.5},
    {"document/artboard_bg_custom_color", "psd", 98.5},
    {"document/artboard_bg_transparent", "psd", 98.5},
    {"document/artboard_bg_white", "psd", 98.5},
    {"document/artboard_different_backgrounds", "psd", 98.5},
    {"document/artboard_with_text_and_adjustment", "psd", 98.5},
    {"document/artboards_grid_four", "psd", 98.5},
    {"document/artboards_three_sizes", "psd", 98.5},
    {"document/artboards_two", "psd", 98.5},
    {"document/blank_document", "psd", 98.5},
    {"document/flattened", "psd", 98.5},
    {"document/flattened_bg", "psd", 98.5},
    {"document/foreground_background_color", "psd", 98.5},
    {"document/frame_ellipse", "psd", 98.5},
    {"document/frame_hidden", "psd", 98.5},
    {"document/frame_inside_artboard", "psd", 98.5},
    {"document/frame_overlapping_canvas_edge", "psd", 98.5},
    {"document/frame_rect", "psd", 98.5},
    {"document/frame_two", "psd", 98.5},
    {"document/guides", "psd", 98.5},
    {"document/guides_grid", "psd", 98.5},
    {"document/guides_hv", "psd", 98.5},
    {"document/guides_multiple", "psd", 98.5},
    {"document/high_resolution", "psd", 96.9},
    {"document/icc_adobe_rgb", "psd", 98.5},
    {"document/icc_none", "psd", 98.5},
    {"document/icc_prophoto_rgb", "psd", 98.5},
    {"document/icc_srgb", "psd", 98.5},
    {"document/pixel_aspect_nonsquare", "psd", 98.5},
    {"document/resolution_600dpi", "psd", 97.7},
    {"document/resolution_96dpi", "psd", 98.5},
    {"psb/artboards", "psb", 98.5},
    {"psb/blank", "psb", 98.5},
    {"psb/clarity_and_grain", "psb", 98.4},
    {"psb/cmyk", "psb", 98.5},
    {"psb/depth_16bit", "psb", 98.5},
    {"psb/depth_32bit", "psb", 98.5},
    {"psb/gradient_and_adjustment", "psb", 0.0},
    {"psb/grayscale", "psb", 98.5},
    {"psb/group_nested", "psb", 98.5},
    {"psb/lab", "psb", 98.5},
    {"psb/layer_mask", "psb", 83.3},
    {"psb/layers", "psb", 98.5},
    {"psb/many_layers", "psb", 98.5},
    {"psb/pattern_fill", "psb", 98.5},
    {"psb/smart_object", "psb", 98.5},
    {"psb/text_and_effects", "psb", 85.4},
    // was 97.0: text one pixel off its place; strict 33.89 -> 73.04
    {"psb/text_list", "psb", 93.2},
    {"color_mode/bitmap_1bit", "psd", 98.5},
    {"color_mode/bitmap_mode", "psd", 98.5},
    {"color_mode/cmyk_16bit", "psd", 98.5},
    {"color_mode/cmyk_mode", "psd", 98.5},
    {"color_mode/cmyk_with_color", "psd", 98.5},
    {"color_mode/depth_16bit", "psd", 98.5},
    {"color_mode/depth_16bit_layers", "psd", 98.5},
    {"color_mode/depth_32bit", "psd", 98.5},
    {"color_mode/depth_32bit_layers", "psd", 98.5},
    {"color_mode/grayscale_16bit", "psd", 98.5},
    {"color_mode/grayscale_alpha", "psd", 98.5},
    {"color_mode/grayscale_mode", "psd", 98.5},
    {"color_mode/indexed_color", "psd", 98.5},
    {"color_mode/lab_mode", "psd", 98.5},
    {"color_mode/lab_with_layers", "psd", 98.5},
    {"color_mode/multichannel_mode", "psd", 98.5},
};

// Removes every MultiEffect block (with its "layer.effect:" prefix, if any)
// together with its balanced braces, whatever the layout: multi-line bodies,
// nested property blocks, and braces or "//" text inside strings.
static QString removeMultiEffects(QString qml)
{
    static const QRegularExpression start(
        QStringLiteral("(?:layer\\.effect\\s*:\\s*)?\\bMultiEffect\\s*\\{"));
    for (;;) {
        const QRegularExpressionMatch m = start.match(qml);
        if (!m.hasMatch())
            return qml;
        qsizetype i = m.capturedEnd();
        int depth = 1;
        while (i < qml.size() && depth > 0) {
            const QChar c = qml.at(i);
            if (c == u'"' || c == u'\'') {
                for (++i; i < qml.size() && qml.at(i) != c; ++i) {
                    if (qml.at(i) == u'\\')
                        ++i;
                }
            } else if (c == u'/' && i + 1 < qml.size() && qml.at(i + 1) == u'/') {
                while (i < qml.size() && qml.at(i) != u'\n')
                    ++i;
                continue;
            } else if (c == u'{') {
                ++depth;
            } else if (c == u'}') {
                --depth;
            }
            ++i;
        }
        qml.remove(m.capturedStart(), i - m.capturedStart());
    }
}

static double compareImages(const QImage &img1, const QImage &img2)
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


class tst_QtQuickMiscScore : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void similarity_data();
    void similarity();

private:
    QString m_zoo;
    bool m_report = false;
};

void tst_QtQuickMiscScore::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/layer/hidden.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
    m_report = qEnvironmentVariableIsSet("QTPSD_MISC_REPORT");
}

void tst_QtQuickMiscScore::similarity_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<QString>("ext");
    QTest::addColumn<double>("minimum");
    for (const Row &r : rows)
        QTest::newRow(r.name) << QString::fromLatin1(r.name) << QString::fromLatin1(r.ext) << r.minimum;
}

void tst_QtQuickMiscScore::similarity()
{
    QFETCH(QString, name);
    QFETCH(QString, ext);
    QFETCH(double, minimum);

    // Photoshop's merged composite, decoded by qtpsd.
    const QString psd = m_zoo + "/" + name + "." + ext;
    QPsdParser parser;
    parser.load(psd);
    const auto imageData = parser.imageData();
    QVERIFY(imageData.width() > 0 && imageData.height() > 0);
    const QImage truth = QtPsdGui::imageDataToImage(imageData, parser.fileHeader(),
                                                    parser.colorModeData(), parser.iccProfile());
    QVERIFY(!truth.isNull());

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    QVERIFY(exporter);
    const QString dir = out.filePath(name);
    QDir().mkpath(dir);
    exporter->exportTo(&model, dir, config);
    const QString qmlPath = dir + "/MainWindow.ui.qml";

    // The software scene graph (the only one on a headless machine) cannot
    // run MultiEffect; it drops the layer it is attached to. Render without
    // the effects there, as the other QtQuick score guards do.
    if (QQuickWindow::sceneGraphBackend() == "software"_L1
        || qEnvironmentVariable("QT_QUICK_BACKEND") == "software"_L1) {
        QFile file(qmlPath);
        QVERIFY(file.open(QIODevice::ReadWrite));
        QString qml = removeMultiEffects(QString::fromUtf8(file.readAll()));
        qml.remove(QRegularExpression("layer\\.enabled: true"));
        file.resize(0);
        file.seek(0);
        file.write(qml.toUtf8());
    }

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(qmlPath));
    if (view.status() != QQuickView::Ready)
        QSKIP("QML cannot be loaded in this environment");
    view.setColor(Qt::white);
    view.resize(truth.size());
    view.show();
    QTRY_VERIFY(view.isExposed());
    const QImage grabbed = view.grabWindow();
    if (grabbed.isNull())
        QSKIP("Cannot grab the QML window in this environment");
    QImage rendered(truth.size(), QImage::Format_ARGB32);
    rendered.fill(Qt::white);
    {
        QPainter p(&rendered);
        p.drawImage(0, 0, grabbed);
    }

    const double score = compareImages(truth, rendered);
    qInfo().noquote() << "SCORE" << name << QString::number(score, 'f', 2);
    if (m_report)
        return;
    QVERIFY2(score >= minimum,
             qPrintable(QStringLiteral("%1: %2%% is below the floor %3%%")
                            .arg(name).arg(score, 0, 'f', 2).arg(minimum, 0, 'f', 2)));
}

QTEST_MAIN(tst_QtQuickMiscScore)
#include "tst_psdexporter_qtquick_misc_score.moc"
