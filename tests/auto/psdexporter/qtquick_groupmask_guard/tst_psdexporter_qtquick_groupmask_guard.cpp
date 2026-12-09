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

// Guard suite for the QtQuick exporter on the psd-zoo group and mask
// categories: every Photoshop-authored .psd in
//   tests/auto/3rdparty/psd-zoo/group/
//   tests/auto/3rdparty/psd-zoo/mask/
// Each file is exported with the QtQuick exporter, the QML is rendered
// offscreen in-process and compared with the Photoshop-merged Image Data of
// the same PSD, decoded by qtpsd, using the metric of
// scripts/measure_exporter_similarity.sh (tst_psdexporter_similarity,
// compareImages).
//
// The thresholds below are the scores measured against that Photoshop Image
// Data when the guard was written, minus about two points; a threshold of 0
// marks a file that is only a crash/no-hang smoke test. To refresh them:
// set QTPSD_GROUPMASK_REPORT=1 and run the test (e.g. with
// QT_QPA_PLATFORM=offscreen); it prints "SCORE <file> <score>" for every
// file instead of asserting. Use the printed scores minus two as the new
// minimums, keeping 0 for files that are still far below Photoshop.
//
// The thresholds were measured with the software scene graph backend, where
// MultiEffect cannot run and is stripped from the QML before rendering (as
// in tst_psdexporter_qtquick_effects).
class tst_QtQuickGroupMaskGuard : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void score_data();
    void score();

private:
    static double compareImages(const QImage &img1, const QImage &img2);
    static QImage decodeImageData(const QString &psd);
    QImage render(const QString &psd, const QSize &size);

    QString m_zoo;
    bool m_report = false;
};

void tst_QtQuickGroupMaskGuard::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/group/group.psd")
        || !QFileInfo::exists(m_zoo + "/mask/mask.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
    m_report = qEnvironmentVariableIsSet("QTPSD_GROUPMASK_REPORT");
}

struct Row { const char *file; double minimum; };

// The rendered score of a file depends on whether the scene graph can run
// the ShaderEffect/blend.frag.qsb shaders the blend groups export to: on the
// software backend the shader fails and the blended items render blank, so
// the same file scores differently on machines with and without a working
// RHI context (observed here: blend_mode 0 vs 38, nested_groups_blend 41 vs
// 75, opacity 68 vs 100, vector_mask_feather 43 vs 92). The floors below
// are therefore the worst score seen across the observed backends minus
// about two points, so the guard passes on every backend and still fails if
// a fix regresses the worst case. 0 means smoke only.
//
// group/passthrough.psd, mask/multiple_masks.psd and
// mask/vector_mask_density.psd are being fixed by other plan items; their
// floors stay at 0 (smoke only) so the guard cannot block those fixes,
// which only raise the scores.
static const Row rows[] = {
    {"group/blend_clipped.psd", 98},
    {"group/blend_mode.psd", 0},
    {"group/blend_multiply.psd", 0},
    {"group/blend_normal.psd", 98},
    {"group/deep_nesting_10.psd", 98},
    {"group/empty_group.psd", 98},
    {"group/group.psd", 98},
    {"group/group_closed.psd", 98},
    {"group/many_groups.psd", 98},
    {"group/nested_groups.psd", 98},
    {"group/nested_groups_blend.psd", 39},
    {"group/nesting_5_levels.psd", 98},
    {"group/opacity.psd", 66},
    {"group/pass_through_group.psd", 98},
    {"group/passthrough.psd", 0},
    {"group/siblings.psd", 98},
    {"group/with_vector_mask.psd", 98},
    {"mask/clipping_chain.psd", 98},
    {"mask/clipping_mask.psd", 98},
    {"mask/clipping_mask_chain.psd", 98},
    {"mask/density.psd", 98},
    {"mask/disabled.psd", 98},
    {"mask/feather.psd", 98},
    {"mask/mask.psd", 98},
    {"mask/mask_disabled.psd", 98},
    {"mask/mask_inverted.psd", 98},
    {"mask/multiple_layer_masks.psd", 98},
    {"mask/multiple_masks.psd", 0},
    {"mask/vector_mask_combined.psd", 0},
    {"mask/vector_mask_density.psd", 0},
    {"mask/vector_mask_disabled.psd", 0},
    {"mask/vector_mask_ellipse.psd", 0},
    {"mask/vector_mask_feather.psd", 40},
    {"mask/vector_mask_rectangle.psd", 0},
    {"mask/vector_mask_triangle.psd", 98},
};

void tst_QtQuickGroupMaskGuard::score_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("minimum");

    if (m_report) {
        const QStringList dirs = {"group", "mask"};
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

QImage tst_QtQuickGroupMaskGuard::decodeImageData(const QString &psd)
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

QImage tst_QtQuickGroupMaskGuard::render(const QString &psd, const QSize &size)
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
    }
    const QString qmlPath = out.filePath("MainWindow.ui.qml");
    if (!QFileInfo::exists(qmlPath))
        return {};

    // The software scene graph backend (the only one on a headless machine)
    // cannot run MultiEffect; it drops the layer it is attached to. Render
    // without the effects there, as the other QtQuick effect tests do.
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

void tst_QtQuickGroupMaskGuard::score()
{
    QFETCH(QString, file);
    QFETCH(double, minimum);

    const QString psd = m_zoo + "/" + file;
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");
    const QImage truth = decodeImageData(psd);
    QVERIFY(!truth.isNull());

    const QImage rendered = render(psd, truth.size());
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
    QVERIFY2(s >= minimum, qPrintable(QStringLiteral("%1: %2 < %3").arg(file).arg(s).arg(minimum)));
}

// Same metric as tst_PsdExporterSimilarity::compareImages.
double tst_QtQuickGroupMaskGuard::compareImages(const QImage &img1, const QImage &img2)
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

QTEST_MAIN(tst_QtQuickGroupMaskGuard)
#include "tst_psdexporter_qtquick_groupmask_guard.moc"