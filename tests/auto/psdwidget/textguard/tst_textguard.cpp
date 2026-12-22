// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include <QtTest/QtTest>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdGui/QPsdFontMapper>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

#include <tuple>

#include "../../shared/textface.h"

using namespace Qt::Literals::StringLiterals;

// QPsdView regression guard for the psd-zoo text files. QPsdView's offscreen
// rendering is compared with the Photoshop-merged composite ("Image Data")
// decoded by qtpsd from the same Photoshop-authored file, with the metric of
// scripts/measure_qpsdview_similarity.sh. Only Photoshop output is used as
// ground truth.
//
// Each floor is on the strict score (the metric without the 3x3 neighborhood
// search, the "strict" column of the measurement script) and is the strict
// score measured on Linux (offscreen; Qt 6.10.2, FreeType 2.14.2, Roboto 2.138,
// Noto Color Emoji 2.051, the faces of TextFace::measuredFaces) minus a margin
// of 1.5 points, rounded down (a floor more than 2 points below its score is
// raised that way; floors are never lowered); the comment of a row is that
// measured score.
// The margin stands for what one environment cannot show: CI's own scores were
// not available when these floors were set, so each floor comes from this one
// environment. Files below 95 strict are known defects (see the report of the
// commit that set these floors); their floor pins today's score, it does not
// hide it. Raise a floor when rendering of that file improves. Scores depend
// on the fonts installed, so the strict floors are Linux-specific: unless
// QTPSD_STRICT_TEXT_FLOORS is set, every floor is capped at kPortableFloor so
// that machines with other fonts (CI) only catch gross regressions.
//
// Every row needs the faces its floor was measured with
// (TextFace::measuredFaces: Roboto 2.138, Noto Color Emoji 2.051, ...) and
// is skipped, naming the needed and the resolved face, on a host that
// resolves another face for any run of the document.
enum class RowCheck {
    ScoreFloor,
};

struct Row {
    const char *file;
    RowCheck check;
    int floor; // percent
};

static const Row kRows[] = {
    {"text/align_center.psd", RowCheck::ScoreFloor, 95}, // 97.06
    {"text/align_justify.psd", RowCheck::ScoreFloor, 95}, // 97.33
    {"text/align_left.psd", RowCheck::ScoreFloor, 96}, // 97.97
    {"text/align_right.psd", RowCheck::ScoreFloor, 96}, // 97.56
    {"text/all_caps.psd", RowCheck::ScoreFloor, 97}, // 98.64
    {"text/anti_alias_crisp.psd", RowCheck::ScoreFloor, 96}, // 98.22
    {"text/anti_alias_none.psd", RowCheck::ScoreFloor, 98}, // 99.74
    {"text/anti_alias_sharp.psd", RowCheck::ScoreFloor, 97}, // 99.00
    {"text/anti_alias_smooth.psd", RowCheck::ScoreFloor, 93}, // 95.11
    {"text/anti_alias_strong.psd", RowCheck::ScoreFloor, 97}, // 98.62
    {"text/baseline_shift.psd", RowCheck::ScoreFloor, 97}, // 99.12
    {"text/bold.psd", RowCheck::ScoreFloor, 96}, // 98.20
    {"text/drop_shadow.psd", RowCheck::ScoreFloor, 98}, // 99.99
    {"text/emoji.psd", RowCheck::ScoreFloor, 83}, // 85.31
    {"text/faux_bold.psd", RowCheck::ScoreFloor, 89}, // 91.08
    {"text/faux_italic.psd", RowCheck::ScoreFloor, 96}, // 98.19
    {"text/horizontal_scale.psd", RowCheck::ScoreFloor, 97}, // 99.37
    {"text/hyphenation.psd", RowCheck::ScoreFloor, 96}, // 98.05
    {"text/indent_lr.psd", RowCheck::ScoreFloor, 96}, // 98.27
    {"text/italic.psd", RowCheck::ScoreFloor, 97}, // 98.98
    {"text/justify_all.psd", RowCheck::ScoreFloor, 96}, // 97.69
    {"text/large_font.psd", RowCheck::ScoreFloor, 97}, // 99.17
    {"text/leading.psd", RowCheck::ScoreFloor, 95}, // 96.25
    {"text/list_alpha_lower.psd", RowCheck::ScoreFloor, 96}, // 98.17
    {"text/list_alpha_upper.psd", RowCheck::ScoreFloor, 96}, // 98.32
    {"text/list_bullet.psd", RowCheck::ScoreFloor, 95}, // 97.42
    {"text/list_bullet_bold_font.psd", RowCheck::ScoreFloor, 96}, // 97.69
    {"text/list_bullet_centered.psd", RowCheck::ScoreFloor, 94}, // 96.46
    {"text/list_bullet_colored.psd", RowCheck::ScoreFloor, 97}, // 99.13
    {"text/list_bullet_paragraph_box.psd", RowCheck::ScoreFloor, 96}, // 98.23
    {"text/list_bullet_three_tiers.psd", RowCheck::ScoreFloor, 95}, // 97.26
    {"text/list_bullet_with_effect.psd", RowCheck::ScoreFloor, 97}, // 99.13
    {"text/list_mixed_with_plain.psd", RowCheck::ScoreFloor, 97}, // 98.70
    {"text/list_nested.psd", RowCheck::ScoreFloor, 96}, // 97.83
    {"text/list_numbered.psd", RowCheck::ScoreFloor, 96}, // 97.85
    {"text/list_numbered_long.psd", RowCheck::ScoreFloor, 97}, // 98.69
    {"text/list_numbered_mixed_fonts.psd", RowCheck::ScoreFloor, 96}, // 97.61
    {"text/list_numbered_nested_alpha.psd", RowCheck::ScoreFloor, 97}, // 98.80
    {"text/list_numbered_paragraph_box.psd", RowCheck::ScoreFloor, 96}, // 98.03
    {"text/list_numbered_zero_prefix.psd", RowCheck::ScoreFloor, 96}, // 98.02
    {"text/list_roman_lower.psd", RowCheck::ScoreFloor, 97}, // 98.52
    {"text/list_roman_upper.psd", RowCheck::ScoreFloor, 97}, // 98.56
    {"text/list_two_layers.psd", RowCheck::ScoreFloor, 96}, // 97.50
    {"text/long_content.psd", RowCheck::ScoreFloor, 96}, // 98.00
    {"text/mixed_fonts.psd", RowCheck::ScoreFloor, 96}, // 97.86
    {"text/mixed_styles.psd", RowCheck::ScoreFloor, 96}, // 97.69
    {"text/multiline.psd", RowCheck::ScoreFloor, 95}, // 96.68
    {"text/multiple_text_layers.psd", RowCheck::ScoreFloor, 96}, // 97.76
    {"text/nobreak.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"text/on_shape.psd", RowCheck::ScoreFloor, 98}, // 99.99
    {"text/paragraph_box.psd", RowCheck::ScoreFloor, 96}, // 98.06
    {"text/paragraph_indent.psd", RowCheck::ScoreFloor, 96}, // 97.52
    {"text/paragraph_spacing.psd", RowCheck::ScoreFloor, 95}, // 97.23
    {"text/positioned.psd", RowCheck::ScoreFloor, 96}, // 97.65
    {"text/rasterized.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"text/rotated.psd", RowCheck::ScoreFloor, 89}, // 91.17
    {"text/single_text_layer.psd", RowCheck::ScoreFloor, 96}, // 98.41
    {"text/small_caps.psd", RowCheck::ScoreFloor, 97}, // 98.55
    {"text/small_font.psd", RowCheck::ScoreFloor, 97}, // 98.52
    {"text/strikethrough.psd", RowCheck::ScoreFloor, 79}, // 80.66
    {"text/tracking.psd", RowCheck::ScoreFloor, 97}, // 98.99
    {"text/underline.psd", RowCheck::ScoreFloor, 70}, // 72.05
    {"text/vertical.psd", RowCheck::ScoreFloor, 91}, // 92.67
    {"text/vertical_scale.psd", RowCheck::ScoreFloor, 98}, // 99.70
    {"text/white_on_black.psd", RowCheck::ScoreFloor, 98}, // 99.98
    {"text/with_color.psd", RowCheck::ScoreFloor, 98}, // 100.00
    {"text/with_effect.psd", RowCheck::ScoreFloor, 98}, // 100.00
};

static constexpr int kPortableFloor = 30;

class tst_Textguard : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void similarity_data();
    void similarity();

private:
    QDir m_zoo;
};

// faceProblem: why the faces of the rendering are not the ones the floors
// were measured with (empty when they are)
static QImage renderPsdView(const QPsdParser &parser, QString *faceProblem)
{
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    *faceProblem = TextFace::modelMismatch(model, TextFace::measuredFaces(true));
    const QSize canvasSize = model.size();
    if (canvasSize.isEmpty())
        return QImage();

    QPsdView view;
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvasSize.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvasSize);
    view.setModel(&model);

    QImage rendered(canvasSize, QImage::Format_ARGB32);
    rendered.fill(Qt::transparent);
    QPainter painter(&rendered);
    view.render(&painter);
    painter.end();
    return rendered;
}

// The Photoshop-merged composite, prepared like tst_image_data_to_image does.
static QImage compositeImage(const QPsdParser &parser)
{
    const auto header = parser.fileHeader();
    const auto imageData = parser.imageData();
    QImage image;
    if (imageData.width() > 0 && imageData.height() > 0) {
        image = QtPsdGui::imageDataToImage(imageData, header, parser.colorModeData(), parser.iccProfile());
        if (!parser.layerAndMaskInformation().hasMergedAlpha())
            image = image.convertToFormat(QImage::Format_RGB32);
    }
    if (!image.isNull() && image.format() != QImage::Format_ARGB32)
        image = image.convertToFormat(QImage::Format_ARGB32);
    return image;
}

// Same metric as tst_psdexporter_similarity (compareImages). strict is the
// score without the 3x3 neighborhood search (the "strict" column of
// scripts/measure_qpsdview_similarity.sh); tolerant is the one with it.
struct Scores {
    double strict = 0.0;
    double tolerant = 0.0;
};

static Scores compareImages(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull())
        return {};

    const QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    const QImage b = img2.convertToFormat(QImage::Format_ARGB32);

    auto compositeOverWhite = [](int r, int g, int b, int alpha) -> std::tuple<int, int, int> {
        return {(r * alpha + 255 * (255 - alpha)) / 255,
                (g * alpha + 255 * (255 - alpha)) / 255,
                (b * alpha + 255 * (255 - alpha)) / 255};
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
            // Pick the dominant channel by index instead of comparing the values:
            // an exact float equality on converted colours is fragile.
            const int dominant = (rf >= gf && rf >= bf) ? 0 : ((gf >= bf) ? 1 : 2);
            if (dominant == 0)
                h = 60.0 * fmod((gf - bf) / diff, 6.0);
            else if (dominant == 1)
                h = 60.0 * ((bf - rf) / diff + 2.0);
            else
                h = 60.0 * ((rf - gf) / diff + 4.0);
        }
        if (h < 0.0)
            h += 360.0;
        return {h, cmax > 0.0 ? (diff / cmax) : 0.0, cmax};
    };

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
    double totalStrictDiff = 0.0;
    qint64 pixelsWithContent = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const QRgb p1 = linesA[y][x];
            const QRgb p2 = linesB[y][x];
            const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
            const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));
            if (cr1 >= 250 && cg1 >= 250 && cb1 >= 250 && cr2 >= 250 && cg2 >= 250 && cb2 >= 250)
                continue;
            ++pixelsWithContent;
            double d = pixelDist(p1, p2);
            totalStrictDiff += ramp(d);
            if (d > rampStart) {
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
        return {100.0, 100.0};
    return {100.0 * (1.0 - totalStrictDiff / static_cast<double>(pixelsWithContent)),
            100.0 * (1.0 - totalDiff / static_cast<double>(pixelsWithContent))};
}

static QString sizeToString(const QSize &size)
{
    return u"%1x%2"_s.arg(size.width()).arg(size.height());
}

void tst_Textguard::initTestCase()
{
    const QString probe = QFINDTESTDATA("../../3rdparty/psd-zoo/text/align_center.psd");
    if (probe.isEmpty() || !QFile::exists(probe)) {
        QSKIP("psd-zoo submodule is not available");
        return;
    }
    QDir root(QFileInfo(probe).absolutePath());
    QVERIFY2(root.cdUp(), qPrintable(u"cannot reach the psd-zoo root from %1"_s
                                     .arg(QFileInfo(probe).absolutePath())));
    m_zoo = root;

    // Font mappings saved by a user in QSettings would change the faces
    auto *fontMapper = QPsdFontMapper::instance();
    const auto mappings = fontMapper->globalMappings();
    for (auto it = mappings.cbegin(); it != mappings.cend(); ++it)
        fontMapper->removeGlobalMapping(it.key());
}

void tst_Textguard::similarity_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("floor");
    const bool strict = qEnvironmentVariableIsSet("QTPSD_STRICT_TEXT_FLOORS");
    for (const auto &row : kRows)
        QTest::newRow(row.file) << QString::fromLatin1(row.file)
                                << (strict ? row.floor : qMin(row.floor, kPortableFloor));
}

void tst_Textguard::similarity()
{
    QFETCH(QString, file);
    QFETCH(int, floor);

    const QString path = m_zoo.filePath(file);
    QVERIFY2(QFile::exists(path), qPrintable(u"%1: file not found"_s.arg(file)));

    QPsdParser parser;
    parser.load(path);
    const QSize docSize = parser.fileHeader().size();
    QVERIFY2(!docSize.isEmpty(), qPrintable(u"%1: no PSD file header"_s.arg(file)));

    const QImage composite = compositeImage(parser);
    QVERIFY2(!composite.isNull(), "no Image Data composite");
    QVERIFY2(composite.size() == docSize,
             qPrintable(u"%1: composite is %2, not the document size %3"_s
                        .arg(file).arg(sizeToString(composite.size())).arg(sizeToString(docSize))));

    QString faceProblem;
    const QImage rendered = renderPsdView(parser, &faceProblem);
    QPSD_REQUIRE_FACES(faceProblem);
    QVERIFY2(!rendered.isNull(), "QPsdView rendering is empty");
    QVERIFY2(rendered.size() == docSize,
             qPrintable(u"%1: rendering is %2, not the document size %3"_s
                        .arg(file).arg(sizeToString(rendered.size())).arg(sizeToString(docSize))));

    const Scores scores = compareImages(composite, rendered);
    qInfo().noquote() << "SCORE" << file << QString::number(scores.strict, 'f', 3)
                      << "tolerant" << QString::number(scores.tolerant, 'f', 3);
    const double score = scores.strict;
    QVERIFY2(score >= floor, qPrintable(u"%1: strict similarity %2 < floor %3"_s
                                            .arg(file).arg(score, 0, 'f', 2).arg(floor)));
}

QTEST_MAIN(tst_Textguard)

#include "tst_textguard.moc"
