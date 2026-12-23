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

// Regression guard for the psd-zoo adjustment/ and blend_mode/ files. Each
// export is rendered offscreen in-process and compared with the Photoshop-merged
// Image Data decoded by qtpsd, using the metric of
// scripts/measure_exporter_similarity.sh (compareImages below is the one of
// tst_psdexporter_similarity). The software minimums are the lowest of three
// offscreen runs minus 1 point, rounded down to one decimal (scores were
// identical across runs). The glMinimum values are the scores measured under
// xvfb-run with QT_QPA_PLATFORM=xcb and Mesa OpenGL (identical across three
// runs) minus 1 point, rounded down to one decimal. Real GPUs may differ from
// Mesa slightly.
//
// The offscreen software scene graph ignores ShaderEffect, so the adjustment
// and blend files that rely on it render blank there (score 0). Those rows
// (NeedsGl) are skipped on the software backend and asserted only
// when a real scene graph is available, e.g.
//   QT_QPA_PLATFORM=xcb xvfb-run -a tst_psdexporter_qtquick_guard_adjust_blend
// with Mesa OpenGL. glMinimum comes from that capture.
struct Guard {
    const char *category;
    const char *name;
    double softwareMinimum; // percent, software scene graph; NeedsGl = skipped there
    double glMinimum;       // percent, real GPU/Mesa OpenGL scene graph
};

// Marks rows that need ShaderEffect; they only run on a real scene graph.
static constexpr double NeedsGl = -1.0;

static const Guard guards[] = {
    {"adjustment", "black_white", NeedsGl, 99.0},
    {"adjustment", "brightness", 48.0, 99.0},
    {"adjustment", "brightness_legacy", NeedsGl, 99.0},
    {"adjustment", "clarity_clipped", 99.0, 99.0},
    {"adjustment", "clarity_dehaze", 99.0, 99.0},
    {"adjustment", "clarity_dehaze_both", 96.5, 96.7},
    {"adjustment", "clarity_dehaze_max", 39.3, 39.4},
    {"adjustment", "clarity_grain_stacked", 32.9, 98.1},
    {"adjustment", "clarity_negative", 99.0, 99.0},
    {"adjustment", "clarity_positive", 99.0, 99.0},
    {"adjustment", "clipped", 83.5, 99.0},
    {"adjustment", "color_balance", 99.0, 99.0},
    {"adjustment", "color_lookup", 99.0, 99.0},
    {"adjustment", "curves", 99.0, 99.0},
    {"adjustment", "curves_perchannel", 89.0, 99.0},
    {"adjustment", "dehaze_negative", 98.5, 98.4},
    {"adjustment", "dehaze_positive", 89.6, 89.9},
    {"adjustment", "disabled", 99.0, 99.0},
    {"adjustment", "exposure", NeedsGl, 99.0},
    {"adjustment", "gradient_map", 85.4, 99.0},
    {"adjustment", "gradient_map_custom", 39.2, 99.0},
    {"adjustment", "gradient_map_perceptual", NeedsGl, 99.0},
    {"adjustment", "grain", 99.0, 99.0},
    {"adjustment", "grain_blend_overlay", 99.0, 99.0},
    {"adjustment", "grain_clipped", 98.9, 98.9},
    {"adjustment", "grain_coarse", 98.9, 98.9},
    {"adjustment", "grain_fine", 98.9, 98.9},
    {"adjustment", "grain_hidden", 99.0, 99.0},
    {"adjustment", "grain_max", 98.6, 98.6},
    {"adjustment", "grain_smooth_large", 98.6, 98.6},
    {"adjustment", "hue_saturation", 99.0, 99.0},
    {"adjustment", "invert", NeedsGl, 99.0},
    {"adjustment", "levels", 99.0, 99.0},
    {"adjustment", "levels_perchannel", 37.3, 99.0},
    {"adjustment", "photo_filter", 99.0, 99.0},
    {"adjustment", "posterize", 37.3, 99.0},
    {"adjustment", "selective_color", 99.0, 99.0},
    {"adjustment", "selective_perchannel", 99.0, 99.0},
    {"adjustment", "threshold", NeedsGl, 99.0},
    {"adjustment", "vibrance", 99.0, 99.0},
    {"adjustment", "with_mask", 68.4, 99.0},
    {"blend_mode", "blend_interior_effects", 99.0, 99.0},
    {"blend_mode", "color", 99.0, 99.0},
    {"blend_mode", "colorburn", 99.0, 99.0},
    {"blend_mode", "colordodge", 99.0, 99.0},
    {"blend_mode", "darken", NeedsGl, 99.0},
    {"blend_mode", "darkercolor", NeedsGl, 99.0},
    {"blend_mode", "difference", NeedsGl, 99.0},
    // Dissolve is left out and reported (no-rasterization policy, owner
    // 2026-12-23): the layer is drawn Normal at its opacity, 67.79 measured
    // on the software backend; no ShaderEffect, so GL draws the same.
    {"blend_mode", "dissolve", 66.7, 66.7},
    {"blend_mode", "divide", 99.0, 99.0},
    {"blend_mode", "exclusion", NeedsGl, 99.0},
    {"blend_mode", "hardlight", NeedsGl, 99.0},
    {"blend_mode", "hardmix", 99.0, 99.0},
    {"blend_mode", "hue", 99.0, 99.0},
    {"blend_mode", "lighten", 99.0, 99.0},
    {"blend_mode", "lightercolor", NeedsGl, 99.0},
    {"blend_mode", "linearburn", NeedsGl, 99.0},
    {"blend_mode", "lineardodge", 99.0, 99.0},
    {"blend_mode", "linearlight", 14.5, 99.0},
    {"blend_mode", "luminosity", NeedsGl, 99.0},
    {"blend_mode", "multiply", NeedsGl, 99.0},
    {"blend_mode", "opacity_fill_blend_combined", NeedsGl, 99.0},
    {"blend_mode", "overlay", 99.0, 99.0},
    {"blend_mode", "pinlight", 14.5, 99.0},
    {"blend_mode", "saturation", 99.0, 99.0},
    {"blend_mode", "screen", 99.0, 99.0},
    {"blend_mode", "softlight", 99.0, 99.0},
    {"blend_mode", "subtract", NeedsGl, 99.0},
    {"blend_mode", "vividlight", 99.0, 99.0},
};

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


class tst_QtQuickGuardAdjustBlend : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void similarity_data();
    void similarity();

private:
    QString m_zoo;
    bool m_software = false;
};

void tst_QtQuickGuardAdjustBlend::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/blend_mode/multiply.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));

    // The platform plugin picks the software backend when it has no GL, but
    // only once a window exists, so create one before asking.
    { QQuickWindow probe; }
    m_software = QQuickWindow::sceneGraphBackend() == "software"_L1
        || qEnvironmentVariable("QT_QUICK_BACKEND") == "software"_L1;
}

void tst_QtQuickGuardAdjustBlend::similarity_data()
{
    QTest::addColumn<QString>("category");
    QTest::addColumn<QString>("name");
    QTest::addColumn<double>("softwareMinimum");
    QTest::addColumn<double>("glMinimum");
    for (const Guard &g : guards)
        QTest::newRow(qPrintable(QLatin1String(g.category) + "/" + g.name))
            << QString::fromLatin1(g.category) << QString::fromLatin1(g.name)
            << g.softwareMinimum << g.glMinimum;
}

void tst_QtQuickGuardAdjustBlend::similarity()
{
    QFETCH(QString, category);
    QFETCH(QString, name);
    QFETCH(double, softwareMinimum);
    QFETCH(double, glMinimum);

    const bool software = m_software;
    if (software && softwareMinimum == NeedsGl)
        QSKIP("Needs ShaderEffect, which the software scene graph ignores; "
              "run with an OpenGL-capable platform (QT_QPA_PLATFORM=xcb under xvfb-run, Mesa)");
    const double minimum = software ? softwareMinimum : glMinimum;

    // Photoshop's merged composite, decoded by qtpsd.
    const QString psd = m_zoo + "/" + category + "/" + name + ".psd";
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
    const QString dir = out.filePath(category + "_" + name);
    QDir().mkpath(dir);
    exporter->exportTo(&model, dir, config);
    const QString qmlPath = dir + "/MainWindow.ui.qml";

    // The software scene graph backend (the only one on a headless machine)
    // cannot run MultiEffect; it drops the layer it is attached to. Render
    // without the effects there, as the other QtQuick effect tests do.
    if (software) {
        QFile file(qmlPath);
        QVERIFY(file.open(QIODevice::ReadWrite));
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
    if (qEnvironmentVariableIsSet("QTPSD_TEST_DUMP"))
        rendered.save(qEnvironmentVariable("QTPSD_TEST_DUMP") + "/" + category + "_" + name + ".png");

    const double score = compareImages(truth, rendered);
    qInfo().noquote() << "SCORE" << category + "/" + name << QString::number(score, 'f', 2);
    QVERIFY2(score >= minimum,
             qPrintable(QStringLiteral("%1: %2%% is below the guard %3%%")
                            .arg(category + "/" + name).arg(score, 0, 'f', 2).arg(minimum, 0, 'f', 2)));
}

QTEST_MAIN(tst_QtQuickGuardAdjustBlend)
#include "tst_psdexporter_qtquick_guard_adjust_blend.moc"
