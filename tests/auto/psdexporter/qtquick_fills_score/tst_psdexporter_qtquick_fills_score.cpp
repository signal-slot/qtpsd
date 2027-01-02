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
#include <QtQuick/QQuickView>
#include <QtQuick/QQuickWindow>
#include <QtQuick/QSGRendererInterface>
#include <QtTest/QtTest>

#include <cmath>
#include <tuple>


using namespace Qt::Literals::StringLiterals;

// Score floors for the QtQuick export of the Photoshop-authored psd-zoo
// files of fill/ and shape/. Each export is rendered offscreen in-process
// and compared with the Photoshop-merged Image Data decoded by qtpsd, using
// the metric of scripts/measure_exporter_similarity.sh (compareImages below
// is the one of tst_psdexporter_similarity). softwareMinimum is the score
// measured on Linux offscreen (software scene graph, MultiEffect stripped)
// minus 1.5 points, rounded down to 0.1. Set QTPSD_TEST_DUMP to a directory to
// keep the renders.
//
// Diamond gradients (diamond.frag) and pattern fills and strokes on paths
// (ShapePath.fillItem) need a real scene graph. The rows marked "software"
// guard what the software backend shows without them (floor: that score
// minus about 1 point, none where it is near 0); glMinimum guards the real
// rendering.
//
// The glMinimum floors apply on an OpenGL scene graph, e.g.
//   QT_QPA_PLATFORM=xcb xvfb-run -a tst_psdexporter_qtquick_fills_score
// They are the lowest of three such runs with Mesa OpenGL minus 1 point,
// rounded down to one decimal. Real GPUs may differ from Mesa slightly.
struct Guard {
    const char *name;
    double softwareMinimum; // percent, software scene graph
    double glMinimum;       // percent, OpenGL scene graph
};

static const Guard guards[] = {

    {"fill/gradient_angle", 98.5, 99.0},
    {"fill/gradient_diamond", 0.0, 99.0},  // software: 0.00
    {"fill/gradient_dither", 98.5, 99.0},
    {"fill/gradient_interp_all_stacked", 98.5, 99.0},
    {"fill/gradient_interp_classic", 98.5, 99.0},
    {"fill/gradient_interp_classic_midpoint", 98.5, 99.0},
    {"fill/gradient_interp_linear", 98.5, 99.0},
    {"fill/gradient_interp_linear_reverse_dither", 98.5, 99.0},
    {"fill/gradient_interp_perceptual", 98.5, 99.0},
    {"fill/gradient_interp_perceptual_angle", 98.5, 99.0},
    {"fill/gradient_interp_perceptual_diamond", 0.0, 99.0},  // software: 0.28
    {"fill/gradient_interp_perceptual_radial", 98.5, 99.0},
    {"fill/gradient_interp_perceptual_reflected", 98.5, 99.0},
    {"fill/gradient_interp_perceptual_scale_offset", 98.5, 99.0},
    {"fill/gradient_interp_smooth", 98.5, 99.0},
    {"fill/gradient_interp_smooth_transparency", 98.5, 99.0},
    {"fill/gradient_interp_stripes", 98.5, 99.0},
    {"fill/gradient_interp_stripes_five", 98.5, 99.0},
    {"fill/gradient_interp_stripes_radial", 98.5, 99.0},
    {"fill/gradient_linear", 98.5, 99.0},
    {"fill/gradient_opacity_stops", 98.5, 99.0},
    {"fill/gradient_radial", 98.5, 99.0},
    {"fill/gradient_reflected", 98.5, 99.0},
    {"fill/gradient_three_stops", 98.5, 99.0},
    {"fill/multiple_solid_colors", 98.5, 99.0},
    {"fill/opacity", 98.5, 99.0},
    {"fill/opacity_1", 98.5, 99.0},
    {"fill/pattern", 98.5, 99.0},
    {"fill/pattern_angle_0", 98.5, 99.0},
    {"fill/pattern_angle_30", 98.5, 99.0},
    {"fill/pattern_angle_45_scale_50", 98.5, 99.0},
    {"fill/pattern_angle_negative_scale_200", 98.5, 99.0},
    {"fill/solid_color_fill", 98.5, 99.0},
    {"fill/vs_opacity", 98.5, 99.0},
    {"shape/circle", 98.5, 99.0},
    {"shape/ellipse", 98.5, 99.0},
    {"shape/ellipse_tall", 98.5, 99.0},
    {"shape/ellipse_wide", 98.5, 99.0},
    {"shape/gradient_fill", 98.5, 99.0},
    {"shape/gradient_fill_perceptual", 97.0, 97.8},  // 98.51
    {"shape/gradient_fill_stripes", 98.5, 99.0},
    {"shape/multiple_on_layer", 98.5, 99.0},
    {"shape/multiple_paths", 98.5, 99.0},
    {"shape/no_fill", 98.5, 99.0},
    {"shape/path_bezier", 98.5, 99.0},
    {"shape/pattern_fill_angle", 58.8, 98.9},  // software: 59.87
    {"shape/rect_full", 98.5, 99.0},
    {"shape/rect_small", 98.5, 99.0},
    {"shape/saved_path", 98.5, 99.0},
    {"shape/square", 98.5, 99.0},
    {"shape/stroke_gradient", 98.5, 99.0},
    {"shape/stroke_gradient_perceptual", 98.5, 99.0},
    {"shape/stroke_pattern_angle", 88.4, 98.9},  // software: 89.45
    {"shape/vector_stroke", 98.5, 99.0},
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


class tst_QtQuickFillsScore : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void coverage();
    void similarity_data();
    void similarity();

private:
    QString m_zoo;
};

void tst_QtQuickFillsScore::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/fill/solid_color_fill.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

// The table covers every file of the two directories
void tst_QtQuickFillsScore::coverage()
{
    QStringList onDisk;
    for (const QString &dir : { u"fill"_s, u"shape"_s }) {
        const QStringList names = QDir(m_zoo + "/" + dir).entryList({ "*.psd" }, QDir::Files, QDir::Name);
        for (const QString &f : names)
            onDisk.append(dir + "/" + f.chopped(4));
    }
    QStringList listed;
    for (const Guard &g : guards)
        listed.append(QString::fromLatin1(g.name));
    listed.sort();
    onDisk.sort();
    QCOMPARE(listed, onDisk);
}

void tst_QtQuickFillsScore::similarity_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<double>("softwareMinimum");
    QTest::addColumn<double>("glMinimum");
    for (const Guard &g : guards)
        QTest::newRow(g.name) << QString::fromLatin1(g.name) << g.softwareMinimum << g.glMinimum;
}

void tst_QtQuickFillsScore::similarity()
{
    QFETCH(QString, name);
    QFETCH(double, softwareMinimum);
    QFETCH(double, glMinimum);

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
    // Only OpenGL has its own floors; any other scene graph, such as Direct3D
    // or Metal on CI, keeps the software ones.
    const bool openGl = view.rendererInterface()->graphicsApi() == QSGRendererInterface::OpenGL;
    const double minimum = openGl ? glMinimum : softwareMinimum;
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
    qInfo().noquote() << "SCORE" << name << QString::number(score, 'f', 2)
                      << (openGl ? "GL floor" : "software floor") << QString::number(minimum, 'f', 1);
    QVERIFY2(score >= minimum,
             qPrintable(QStringLiteral("%1: %2%% is below the guard %3%%")
                            .arg(name).arg(score, 0, 'f', 2).arg(minimum, 0, 'f', 2)));
}

QTEST_MAIN(tst_QtQuickFillsScore)
#include "tst_psdexporter_qtquick_fills_score.moc"
