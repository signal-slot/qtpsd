// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtGui/QFont>
#include <QtGui/QFontDatabase>
#include <QtGui/QFontInfo>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/QPsdFontMapper>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

#include <tuple>

#include "../../shared/textface.h"

using namespace Qt::Literals::StringLiterals;

// Emoji-aware PostScript font resolution in QPsdFontMapper. text/emoji.psd
// (Photoshop-authored) uses the PostScript name "NotoColorEmoji-SVG";
// resolving it to a family whose name lacks "Emoji" (the fuzzy matcher used
// to pick "Noto Kufi Arabic" from the "Noto" prefix) paints monochrome
// glyphs or empty boxes where Photoshop paints colour glyphs.
//
// The invariants must hold on any host: colour emoji render only from
// colour-emoji families, whose names all contain "Emoji" ("Noto Color
// Emoji", "Apple Color Emoji", "Segoe UI Emoji", "Twemoji Mozilla", ...).
// The render check compares QPsdView's offscreen rendering of text/emoji.psd
// with the Photoshop-merged composite ("Image Data") decoded by qtpsd from
// the same file, using the metric of scripts/measure_qpsdview_similarity.sh.
// Only Photoshop output is used as ground truth.

namespace {

QString normalize(const QString &name)
{
    QString n;
    for (const QChar &c : name) {
        if (c.isLetterOrNumber())
            n += c.toLower();
    }
    return n;
}

bool mentionsEmoji(const QString &name)
{
    return normalize(name).contains(u"emoji");
}

// The mapper's colour-emoji fallback families, in mapper order.
const QStringList &knownColorEmojiFamilies()
{
    static const QStringList families = {
        "Noto Color Emoji"_L1,  // Linux, Android, ChromeOS
        "Apple Color Emoji"_L1, // macOS, iOS
        "Segoe UI Emoji"_L1     // Windows
    };
    return families;
}

// An installed family suitable for colour emoji, or an empty string when the
// host has none.
QString installedColorEmojiFamily()
{
    for (const QString &family : QFontDatabase::families()) {
        if (mentionsEmoji(family))
            return family;
    }
    return {};
}

} // namespace

class tst_EmojiFont : public QObject
{
    Q_OBJECT
private slots:
    // Release the mapper's cached QFont objects while the application is
    // still alive; the font mapper singleton outlives it otherwise.
    void cleanupTestCase() { QPsdFontMapper::instance()->clearCache(); }

    void emojiPostScriptNames_data();
    void emojiPostScriptNames();
    void colorEmojiFamilyPreferredWhenInstalled();
    void noEmojiForTextFonts();
    void resolvedFontRendersColorEmoji();

    void renderMatchesPhotoshopComposite();
};

void tst_EmojiFont::emojiPostScriptNames_data()
{
    QTest::addColumn<QString>("postScriptName");

    // PostScript names of colour emoji fonts, as Photoshop records them.
    QTest::newRow("NotoColorEmoji-SVG") << "NotoColorEmoji-SVG"; // text/emoji.psd
    QTest::newRow("NotoColorEmoji") << "NotoColorEmoji";
    QTest::newRow("AppleColorEmoji") << "AppleColorEmoji";
    QTest::newRow("TwemojiMozilla") << "TwemojiMozilla";
}

void tst_EmojiFont::emojiPostScriptNames()
{
    QFETCH(QString, postScriptName);

    const QFont font = QPsdFontMapper::instance()->resolveFont(postScriptName);

    QVERIFY2(!font.family().isEmpty(), qPrintable(postScriptName));
    QVERIFY2(mentionsEmoji(font.family()),
             qPrintable(u"%1 resolved to family '%2'"_s
                            .arg(postScriptName, font.family())));
    // No fallback may sneak in a monochrome text family ("sans-serif",
    // "Noto Kufi Arabic", ...).
    for (const QString &family : font.families()) {
        QVERIFY2(mentionsEmoji(family),
                 qPrintable(u"%1 resolved to %2, family '%3' lacks Emoji"_s
                                .arg(postScriptName, font.family(), family)));
    }

    if (installedColorEmojiFamily().isEmpty()) {
        // Nothing colour-emoji installed: the family list must carry a
        // colour-emoji fallback instead of a fuzzy-matched text family.
        bool hasKnownFallback = false;
        for (const QString &family : knownColorEmojiFamilies()) {
            if (font.families().contains(family, Qt::CaseInsensitive)) {
                hasKnownFallback = true;
                break;
            }
        }
        QVERIFY2(hasKnownFallback,
                 qPrintable(u"%1 fallbacks %2 hold no colour-emoji family"_s
                                .arg(postScriptName, font.families().join(u','))));
    }
}

void tst_EmojiFont::colorEmojiFamilyPreferredWhenInstalled()
{
    const QString installed = installedColorEmojiFamily();
    if (installed.isEmpty())
        QSKIP("no colour-emoji font is installed");

    // A requested emoji family that is not installed must still resolve to
    // the installed colour-emoji family ("AppleColorEmoji" resolves to
    // "Noto Color Emoji" on Linux), not to a monochrome text family.
    const QFont font = QPsdFontMapper::instance()->resolveFont("AppleColorEmoji");
    QVERIFY2(QFontDatabase::families().contains(font.family()),
             qPrintable(u"AppleColorEmoji resolved to non-installed family '%2'"_s
                            .arg(font.family())));
    QVERIFY2(mentionsEmoji(font.family()),
             qPrintable(u"AppleColorEmoji resolved to family '%1'"_s
                            .arg(font.family())));
}

void tst_EmojiFont::noEmojiForTextFonts()
{
    // Mapping for non-emoji fonts must stay unchanged: none of these may
    // pick a family whose name mentions Emoji.
    auto *mapper = QPsdFontMapper::instance();
    const QStringList textFonts = {
        "MyriadPro-Regular"_L1,
        "Helvetica-Bold"_L1,
        "CourierNewPS-BoldMT"_L1,
        "TimesNewRomanPS-ItalicMT"_L1,
        "ThisFontWillNeverBeInstalled9000"_L1,
    };
    for (const QString &name : textFonts) {
        const QFont font = mapper->resolveFont(name);
        for (const QString &family : font.families()) {
            QVERIFY2(!mentionsEmoji(family),
                     qPrintable(u"%1 resolved to %2, family '%3' mentions Emoji"_s
                                    .arg(name, font.family(), family)));
        }
    }
}

// ---------------------------------------------------------------------------
// Render check against the Photoshop merged composite of text/emoji.psd.

// faceProblem: why the faces of the rendering are not the ones the floor
// was measured with (empty when they are)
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

// Same metric as tst_psdexporter_similarity (compareImages).
static double compareImages(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull())
        return 0.0;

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
        return 100.0;
    return 100.0 * (1.0 - totalDiff / static_cast<double>(pixelsWithContent));
}

void tst_EmojiFont::resolvedFontRendersColorEmoji()
{
    // Any colour-emoji face will do: this checks that the mapper picks one,
    // not how its artwork compares with Photoshop's (that is
    // renderMatchesPhotoshopComposite, which needs Noto Color Emoji 2.051)
    if (installedColorEmojiFamily().isEmpty())
        QSKIP("needs a colour-emoji face (Noto Color Emoji, Apple Color Emoji or Segoe UI Emoji); the host has none");

    // The font the mapper resolves for NotoColorEmoji-SVG must actually
    // paint colour glyphs through Qt's text engine (Photoshop paints colour
    // emoji in the file's Image Data; a fuzzy-matched text family paints
    // monochrome boxes or nothing).
    QFont font = QPsdFontMapper::instance()->resolveFont("NotoColorEmoji-SVG");
    font.setPointSize(40);

    const QString text = QString::fromUtf8("\xF0\x9F\x98\x84\xF0\x9F\x9A\x80\xE2\x9D\xA4\xEF\xB8\x8F\xF0\x9F\x8C\x9F");
    QImage image(400, 80, QImage::Format_ARGB32);
    image.fill(Qt::white);
    {
        QPainter painter(&image);
        painter.setFont(font);
        painter.drawText(QPointF(10, 60), text);
    }

    int nonWhite = 0;
    int colored = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QRgb c = image.pixel(x, y);
            if (qRed(c) < 250 || qGreen(c) < 250 || qBlue(c) < 250) {
                ++nonWhite;
                if (qRed(c) != qGreen(c) || qGreen(c) != qBlue(c))
                    ++colored;
            }
        }
    }
    QVERIFY2(nonWhite >= 100,
             qPrintable(u"the resolved font painted %1 non-white pixels for '%2'"_s
                            .arg(nonWhite).arg(font.families().join(u','))));
    QVERIFY2(colored >= 50,
             qPrintable(u"the resolved font painted no colour glyphs (%1 of %2 pixels are coloured)"_s
                            .arg(colored).arg(nonWhite)));
}

void tst_EmojiFont::renderMatchesPhotoshopComposite()
{
    const QString probe = QFINDTESTDATA("../../3rdparty/psd-zoo/text/emoji.psd");
    if (probe.isEmpty() || !QFile::exists(probe))
        QSKIP("psd-zoo submodule is not available");

    // The floor is for the face the score was measured with: Noto Color
    // Emoji 2.051 (Ubuntu 26.04's fonts-noto-color-emoji 2.051-1build1, the
    // package of the CI runner too), resolved for the document's
    // NotoColorEmoji-SVG, and Noto Sans 2.004 standing in for the
    // NotoSansJP-Regular of its spaces (TextFace::measuredFaces). Measured
    // 2026-12-10 on Linux (offscreen): 66.27 while Qt scaled the colour
    // bitmap strike by its line height instead of its ppem (glyphs 0.85
    // times too small), 99.81 after QPsdTextItem corrected it; 99.827 on
    // 2026-12-11 with the faces above and both the distribution's Qt 6.10.2
    // and the Qt 6.10.2 binaries the CI job installs (install-qt-action). The
    // 91.47 CI once measured was an earlier version of that correction. Other emoji
    // artwork (another version of Noto Color Emoji, Apple Color Emoji, Segoe
    // UI Emoji, a monochrome fallback) is another face: the test skips,
    // naming the needed and the resolved face, rather than lowering the floor.
    constexpr double kFloor = 95;

    QDir root(QFileInfo(probe).absolutePath());
    QVERIFY2(root.cdUp(), qPrintable(u"cannot reach the psd-zoo root from %1"_s
                                     .arg(QFileInfo(probe).absolutePath())));
    const QString path = root.filePath(u"text/emoji.psd"_s);
    QVERIFY2(QFile::exists(path), qPrintable(path));

    QPsdParser parser;
    parser.load(path);
    const QSize docSize = parser.fileHeader().size();
    QVERIFY2(!docSize.isEmpty(), "no PSD file header");

    const QImage composite = compositeImage(parser);
    QVERIFY2(!composite.isNull(), "no Image Data composite");
    QVERIFY2(composite.size() == docSize, "composite is not the document size");

    QString faceProblem;
    const QImage rendered = renderPsdView(parser, &faceProblem);
    QPSD_REQUIRE_FACES(faceProblem);
    QVERIFY2(!rendered.isNull(), "QPsdView rendering is empty");
    QVERIFY2(rendered.size() == docSize, "rendering is not the document size");

    const double score = compareImages(composite, rendered);
    qInfo().noquote() << "SCORE text/emoji.psd" << QString::number(score, 'f', 3);
    QVERIFY2(score >= kFloor,
             qPrintable(u"text/emoji.psd: similarity %1 < floor %2"_s
                            .arg(score, 0, 'f', 2).arg(kFloor, 0, 'f', 0)));
}

QTEST_MAIN(tst_EmojiFont)

#include "tst_emojifont.moc"
