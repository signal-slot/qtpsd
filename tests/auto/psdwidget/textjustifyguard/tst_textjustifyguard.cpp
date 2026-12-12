// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Guard for justified paragraph text in QPsdTextItem. psd-zoo
// text/justify_all.psd and text/align_justify.psd are the only psd-zoo files
// with a justified paragraph (both Justification 6, justify all; Roboto
// Regular 14 px; WordSpacing [0.8 1 1.33], LetterSpacing [0 0 0],
// GlyphSpacing [1 1 1]; boxes 280 and 250 px wide). Their first line is too
// short for the word spacing limit, so Photoshop spreads its glyphs, and keeps
// the "fi" ligature of "justified" one glyph while doing so. When QPsdView
// drew "f" and "i" apart (Qt drops ligatures under letter spacing) the line
// had one gap more than Photoshop's and every word after "fi" sat 0.5 to
// 0.9 px right of the composite's: strict 69.88 and 70.51.
//
// QPsdView's offscreen rendering, with QPsdScene::setCompositeFallbackEnabled(false),
// is compared with the Photoshop-merged composite ("Image Data") of the same
// file, with the strict score of scripts/measure_qpsdview_similarity.sh (the
// metric without the 3x3 neighbourhood search). The floors are the strict
// scores measured on Linux (offscreen; Qt 6.10.2, FreeType, Roboto 2.138,
// the faces of TextFace::measuredFaces) minus 2.0 points, rounded down; the
// comment of a row is the measured score. On a host that resolves another
// face or font engine the guard skips (tests/auto/shared/textface.h).

#include <QtTest/QtTest>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdGui/QPsdFontMapper>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdWidget/QPsdScene>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

#include <tuple>

#include "../../shared/textface.h"

using namespace Qt::Literals::StringLiterals;

namespace {

struct Row {
    const char *file;
    int floor; // strict, percent
};

const Row kRows[] = {
    {"align_justify.psd", 94}, // 96.84
    {"justify_all.psd", 95}, // 97.15
};

// The Photoshop-merged composite, prepared like tst_image_data_to_image does
QImage compositeImage(const QPsdParser &parser)
{
    const auto imageData = parser.imageData();
    QImage image;
    if (imageData.width() > 0 && imageData.height() > 0) {
        image = QtPsdGui::imageDataToImage(imageData, parser.fileHeader(), parser.colorModeData(),
                                           parser.iccProfile());
        if (!parser.layerAndMaskInformation().hasMergedAlpha())
            image = image.convertToFormat(QImage::Format_RGB32);
    }
    if (!image.isNull() && image.format() != QImage::Format_ARGB32)
        image = image.convertToFormat(QImage::Format_ARGB32);
    return image;
}

// Strict score of tst_psdexporter_similarity's compareImages (no 3x3 search)
double strictScore(const QImage &img1, const QImage &img2)
{
    const QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    const QImage b = img2.convertToFormat(QImage::Format_ARGB32);

    auto overWhite = [](QRgb p) -> std::tuple<int, int, int> {
        const int alpha = qAlpha(p);
        return {(qRed(p) * alpha + 255 * (255 - alpha)) / 255,
                (qGreen(p) * alpha + 255 * (255 - alpha)) / 255,
                (qBlue(p) * alpha + 255 * (255 - alpha)) / 255};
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
    constexpr double rampStart = 0.08;
    constexpr double rampFull = 0.30;

    double total = 0.0;
    qint64 pixels = 0;
    for (int y = 0; y < a.height(); ++y) {
        const auto *la = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const auto *lb = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        for (int x = 0; x < a.width(); ++x) {
            const auto [r1, g1, b1] = overWhite(la[x]);
            const auto [r2, g2, b2] = overWhite(lb[x]);
            if (r1 >= 250 && g1 >= 250 && b1 >= 250 && r2 >= 250 && g2 >= 250 && b2 >= 250)
                continue;
            ++pixels;
            const auto [h1, s1, v1] = rgbToHsv(r1, g1, b1);
            const auto [h2, s2, v2] = rgbToHsv(r2, g2, b2);
            double hDiff = qAbs(h1 - h2);
            if (hDiff > 180.0)
                hDiff = 360.0 - hDiff;
            hDiff /= 180.0;
            const double vDiff = qAbs(v1 - v2);
            const double d = qMax(hDiff * 0.3 + qAbs(s1 - s2) * 0.3 + vDiff * 0.4, vDiff);
            total += qBound(0.0, (d - rampStart) / (rampFull - rampStart), 1.0);
        }
    }
    return pixels ? 100.0 * (1.0 - total / double(pixels)) : 100.0;
}

} // namespace

class tst_TextJustifyGuard : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void strict_data();
    void strict();

private:
    QDir m_zooDir;
};

void tst_TextJustifyGuard::initTestCase()
{
    m_zooDir = QFINDTESTDATA("../../3rdparty/psd-zoo/text/");
    if (m_zooDir.isEmpty())
        QSKIP("the psd-zoo submodule is not checked out");

    // Font mappings saved by a user in QSettings would change the faces
    auto *fontMapper = QPsdFontMapper::instance();
    const auto mappings = fontMapper->globalMappings();
    for (auto it = mappings.cbegin(); it != mappings.cend(); ++it)
        fontMapper->removeGlobalMapping(it.key());
}

void tst_TextJustifyGuard::strict_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("floor");
    for (const auto &row : kRows)
        QTest::newRow(row.file) << QString::fromLatin1(row.file) << row.floor;
}

void tst_TextJustifyGuard::strict()
{
    QFETCH(QString, file);
    QFETCH(int, floor);

    const QString path = m_zooDir.filePath(file);
    QVERIFY2(QFile::exists(path), qPrintable(u"%1: file not found"_s.arg(file)));

    QPsdParser parser;
    parser.load(path);
    QPsdTextLayerItem::setCurrentPsdPath(path);
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    QPSD_REQUIRE_FACES(TextFace::modelMismatch(model, TextFace::measuredFaces(true)));

    // The file is still what this guard is about: one justify-all paragraph
    const QPsdTextLayerItem *text = nullptr;
    for (int row = 0; row < model.rowCount(); ++row) {
        const auto *item = model.layerItem(model.index(row, 0));
        if (item && item->type() == QPsdAbstractLayerItem::Text)
            text = static_cast<const QPsdTextLayerItem *>(item);
    }
    QVERIFY(text);
    QCOMPARE(text->textType(), QPsdTextLayerItem::TextType::ParagraphText);
    const auto runs = text->runs();
    QVERIFY(!runs.isEmpty());
    QVERIFY(runs.first().alignment & Qt::AlignJustify);
    QVERIFY(runs.first().justifyAll);

    const QImage composite = compositeImage(parser);
    QVERIFY2(!composite.isNull(), "no Image Data composite");

    const QSize canvasSize = model.size();
    QPsdView view;
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvasSize.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvasSize);
    auto *scene = qobject_cast<QPsdScene *>(view.scene());
    QVERIFY(scene);
    scene->setCompositeFallbackEnabled(false);
    view.setModel(&model);
    QImage rendered(canvasSize, QImage::Format_ARGB32);
    rendered.fill(Qt::transparent);
    QPainter painter(&rendered);
    view.render(&painter);
    painter.end();
    QCOMPARE(rendered.size(), composite.size());

    const double score = strictScore(composite, rendered);
    qInfo().noquote() << "SCORE" << file << "strict" << QString::number(score, 'f', 3);
    QVERIFY2(score >= floor, qPrintable(u"%1: strict similarity %2 < floor %3"_s
                                            .arg(file).arg(score, 0, 'f', 2).arg(floor)));
}

QTEST_MAIN(tst_TextJustifyGuard)

#include "tst_textjustifyguard.moc"
