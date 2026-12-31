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

// Guard suite for the QtQuick exporter on every Photoshop-authored .psd in
// psd-zoo/text/.
//
// Each file is exported with the QtQuick exporter, the QML is rendered
// offscreen in-process and compared with the Photoshop-merged Image Data of
// the same PSD, decoded by qtpsd, using the metric of
// scripts/measure_exporter_similarity.sh (tst_psdexporter_similarity,
// compareImages). The thresholds come from the Photoshop Image Data: each is
// the lower of two offscreen runs minus 1.0 point, rounded down to one decimal (measured on 321ff9ac with
// QT_QPA_PLATFORM=offscreen); a threshold of 0 marks a file
// that is only a crash/no-hang smoke test. To refresh them, run this test with
// QTPSD_TEXT_REPORT=1 (it prints the measured score of every file instead of
// asserting) and update the table below.
//
// The thresholds were measured with the software scene graph backend, where
// MultiEffect cannot run and is stripped from the QML before rendering (as in
// tst_psdexporter_qtquick_effects).
//
// The score accepts a pixel that matches any neighbour, so it can rate thin
// text one pixel off its place higher than text in place. The floors marked
// "strict a -> b" were lowered (to the score minus 0.5) when point text and
// list rows, and later paragraph boxes, were put on Photoshop's pixels: a and
// b are the scores without that tolerance before and after
// (<exporter>_strict_scores.tsv of scripts/measure_exporter_similarity.sh).
// The placement itself is guarded by tst_psdexporter_qtquick_text_placement
// and tst_psdexporter_qtquick_paragraph_placement. Those marked "unhinted,
// strict a -> b" were lowered in the same way when the exporter turned hinting
// off (tst_psdexporter_qtquick_text_hinting).
// The strikeout of text/strikethrough was put on Photoshop's rows too
// (tst_psdexporter_qtquick_text_lines). The software scene graph draws it in
// whole rows, where Photoshop and OpenGL draw two rows of partial coverage.
class tst_QtQuickTextGuard : public QObject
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

void tst_QtQuickTextGuard::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/text/single_text_layer.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
    m_report = qEnvironmentVariableIsSet("QTPSD_TEXT_REPORT");
}

struct Row { const char *file; double minimum; };

static const Row rows[] = {
    {"text/align_center.psd", 91.5},
    {"text/align_justify.psd", 96.1}, // was 98.7; strict 18.73 -> 23.81
    {"text/align_left.psd", 93.3},
    {"text/align_right.psd", 91.7},
    {"text/all_caps.psd", 94.9}, // was 95.7; unhinted, strict 71.42 -> 76.80
    {"text/anti_alias_crisp.psd", 94.8},
    {"text/anti_alias_none.psd", 98.9},
    {"text/anti_alias_sharp.psd", 93.6},
    {"text/anti_alias_smooth.psd", 94.9},
    {"text/anti_alias_strong.psd", 96.6},
    {"text/baseline_shift.psd", 97},
    {"text/bold.psd", 98.2},
    {"text/drop_shadow.psd", 98.9},
    {"text/emoji.psd", 64},
    {"text/faux_bold.psd", 98.1},
    {"text/faux_italic.psd", 96.8}, // was 98; strict 32.39 -> 46.27
    {"text/horizontal_scale.psd", 94.7},
    {"text/hyphenation.psd", 93.5}, // was 98.8; strict 19.37 -> 52.83
    {"text/indent_lr.psd", 91.4}, // was 98.3; strict 21.70 -> 46.42
    {"text/italic.psd", 97.7},
    {"text/justify_all.psd", 95.9}, // was 98.7; strict 20.00 -> 24.18
    {"text/large_font.psd", 96.1},
    {"text/leading.psd", 90.8},
    {"text/list_alpha_lower.psd", 93.3}, // was 97.6; strict 34.70 -> 73.03
    {"text/list_alpha_upper.psd", 93.5}, // was 97.7; strict 35.89 -> 74.34
    {"text/list_bullet.psd", 94},
    {"text/list_bullet_bold_font.psd", 97.3},
    {"text/list_bullet_centered.psd", 94.5},
    {"text/list_bullet_colored.psd", 98},
    {"text/list_bullet_paragraph_box.psd", 96.3},
    {"text/list_bullet_three_tiers.psd", 95.3},
    {"text/list_bullet_with_effect.psd", 86.2},
    {"text/list_mixed_with_plain.psd", 93.6}, // was 97.2; strict 48.73 -> 55.42
    {"text/list_nested.psd", 93.9},
    {"text/list_numbered.psd", 93.2}, // was 97.5; strict 33.89 -> 73.04
    {"text/list_numbered_long.psd", 90.9}, // was 97.7; strict 38.21 -> 61.92
    {"text/list_numbered_mixed_fonts.psd", 94.7}, // was 97.4; strict 41.79 -> 75.57
    {"text/list_numbered_nested_alpha.psd", 92.5}, // was 96.9; strict 41.20 -> 50.64
    {"text/list_numbered_paragraph_box.psd", 95.1},
    {"text/list_numbered_zero_prefix.psd", 95},
    {"text/list_roman_lower.psd", 93.2}, // was 97.4; strict 35.76 -> 73.06
    {"text/list_roman_upper.psd", 92.5}, // was 96.9; strict 35.24 -> 73.41
    {"text/list_two_layers.psd", 94.5}, // was 95.3; strict 52.92 -> 70.05
    {"text/long_content.psd", 91.1}, // was 98.5; strict 21.05 -> 38.87
    {"text/mixed_fonts.psd", 93.5},
    {"text/mixed_styles.psd", 96},
    {"text/multiline.psd", 92.1},
    {"text/multiple_text_layers.psd", 94.8},
    {"text/nobreak.psd", 99},
    {"text/on_shape.psd", 98.9},
    {"text/paragraph_box.psd", 95.8}, // was 97.4; strict 17.95 -> 63.74
    {"text/paragraph_indent.psd", 92.1}, // was 98.7; strict 19.20 -> 49.19
    {"text/paragraph_spacing.psd", 94.4}, // was 98.9; strict 18.08 -> 51.38
    {"text/positioned.psd", 95.2},
    {"text/rasterized.psd", 99},
    {"text/rotated.psd", 97.5},
    {"text/single_text_layer.psd", 93},
    {"text/small_caps.psd", 94.5},
    {"text/small_font.psd", 95.4}, // was 97.4; unhinted, strict 57.45 -> 69.94
    {"text/strikethrough.psd", 91.8}, // was 96.6; strict 63.31 -> 80.34
    {"text/tracking.psd", 94.5}, // was 95.5; unhinted, strict 68.42 -> 81.86
    {"text/underline.psd", 94.2},
    {"text/vertical.psd", 93.8}, // was 94.7; unhinted, strict 50.11 -> 54.78
    {"text/vertical_scale.psd", 95.4},
    {"text/white_on_black.psd", 98.9},
    {"text/with_color.psd", 99},
    {"text/with_effect.psd", 78},
};

void tst_QtQuickTextGuard::score_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("minimum");

    if (m_report) {
        const QStringList dirs = {"text"};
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

QImage tst_QtQuickTextGuard::decodeImageData(const QString &psd)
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

QImage tst_QtQuickTextGuard::render(const QString &psd, const QSize &size, QString *faceProblem)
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

void tst_QtQuickTextGuard::score()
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
double tst_QtQuickTextGuard::compareImages(const QImage &img1, const QImage &img2)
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

QTEST_MAIN(tst_QtQuickTextGuard)
#include "tst_psdexporter_qtquick_text_guard.moc"
