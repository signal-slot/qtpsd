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

#include "../../shared/textface.h"

using namespace Qt::Literals::StringLiterals;

// Regression guard for the psd-zoo shape, layer, color_mode and document
// files that no other qtquick_* suite covers. The layer/ and color_mode/
// categories are already guarded file by file by qtquick_misc, and the
// shape/ files by qtquick_shapes, so only shape/vector_stroke and the
// document/ files (apart from artboards_two, artboards_grid_four in
// qtquick_artboard and dpi_300, resolution_150dpi in qtquick_canvas) are
// left here. Each export is rendered offscreen in-process and compared with
// the Photoshop-merged Image Data decoded by qtpsd, using the metric of
// scripts/measure_exporter_similarity.sh (compareImages below is the one of
// tst_psdexporter_similarity). The minimum is the score measured on the tip
// minus 2 points, rounded down to one decimal (never lowered). Every score
// below is identical over repeated runs of this suite, so no file had to be
// left out for an unstable render. Every one of these files carries a
// Photoshop-merged Image Data, so none is skipped for a missing composite.
struct Guard {
    const char *name;
    double minimum; // percent
};

static const Guard guards[] = {
    {"shape/vector_stroke", 98.0},
    {"document/artboard", 98.0},
    {"document/artboard_bg_black", 98.0},
    {"document/artboard_bg_custom_color", 98.0},
    {"document/artboard_bg_transparent", 98.0},
    {"document/artboard_bg_white", 98.0},
    {"document/artboard_different_backgrounds", 98.0},
    {"document/artboard_with_text_and_adjustment", 98.0},
    {"document/artboards_three_sizes", 98.0},
    {"document/blank_document", 98.0},
    {"document/flattened", 98.0},
    {"document/flattened_bg", 98.0},
    {"document/foreground_background_color", 98.0},
    {"document/frame_ellipse", 98.0},
    {"document/frame_hidden", 98.0},
    {"document/frame_inside_artboard", 98.0},
    {"document/frame_overlapping_canvas_edge", 98.0},
    {"document/frame_rect", 98.0},
    {"document/frame_two", 98.0},
    {"document/guides", 98.0},
    {"document/guides_grid", 98.0},
    {"document/guides_hv", 98.0},
    {"document/guides_multiple", 98.0},
    // 98.44 on the tip. The export carries a Text element for the document's
    // text layer; the rest of the gap is the QtQuick text edge gap the text
    // guard suites record.
    {"document/high_resolution", 96.4},
    {"document/icc_adobe_rgb", 98.0},
    {"document/icc_none", 98.0},
    {"document/icc_prophoto_rgb", 98.0},
    {"document/icc_srgb", 98.0},
    {"document/pixel_aspect_nonsquare", 98.0},
    // 99.27 on the tip: same text edge gap as high_resolution.
    {"document/resolution_600dpi", 97.2},
    {"document/resolution_96dpi", 98.0},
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


class tst_QtQuickShapeLayerGuard : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void similarity_data();
    void similarity();

private:
    QString m_zoo;
};

void tst_QtQuickShapeLayerGuard::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/shape/vector_stroke.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

void tst_QtQuickShapeLayerGuard::similarity_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<double>("minimum");
    for (const Guard &g : guards)
        QTest::newRow(g.name) << QString::fromLatin1(g.name) << g.minimum;
}

void tst_QtQuickShapeLayerGuard::similarity()
{
    QFETCH(QString, name);
    QFETCH(double, minimum);

    // Photoshop's merged composite, decoded by qtpsd.
    const QString psd = m_zoo + "/" + name + ".psd";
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
    // Rows whose QML draws text need the faces the floors were measured with
    QPSD_REQUIRE_FACES(TextFace::qmlMismatch(dir, guiModel, TextFace::measuredFaces(true)));

    // The software scene graph backend (the only one on a headless machine)
    // cannot run MultiEffect; it drops the layer it is attached to. Render
    // without the effects there, as the other QtQuick effect tests do.
    if (QQuickWindow::sceneGraphBackend() == "software"_L1
        || qEnvironmentVariable("QT_QUICK_BACKEND") == "software"_L1) {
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
        rendered.save(qEnvironmentVariable("QTPSD_TEST_DUMP") + "/" + name + ".png");

    const double score = compareImages(truth, rendered);
    qInfo().noquote() << "SCORE" << name << QString::number(score, 'f', 2);
    QVERIFY2(score >= minimum,
             qPrintable(QStringLiteral("%1: %2%% is below the guard %3%%")
                            .arg(name).arg(score, 0, 'f', 2).arg(minimum, 0, 'f', 2)));
}

QTEST_MAIN(tst_QtQuickShapeLayerGuard)
#include "tst_psdexporter_qtquick_guard_shape_layer.moc"
