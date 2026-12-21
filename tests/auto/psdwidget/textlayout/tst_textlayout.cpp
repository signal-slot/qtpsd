// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Font-independent text layout checks against the Photoshop renderings of
// the ag-psd corpus (docs/images/psd2png/ag-psd) and against the
// Photoshop-merged composite stored in psd-zoo documents. The test machine usually
// lacks the fonts Photoshop used, so glyph shapes are never compared; only
// layout properties are: the number of text lines, where each line starts
// vertically, the ink bounds and the text colour.
//
// Glyph widths still change the ink bounds and where box text wraps, so the
// layout checks of the ag-psd documents, justifyAllLastLine and dropShadow
// map every font of their documents (and the bullet font of their lists) to
// the font that ships with the exporter regression test
// (tests/auto/psdexporter/regression/fonts): that face is the same file on
// every host, whatever fonts it has installed. The test font is registered
// only while such a check runs (see pinnedModel()), so it never becomes the
// fallback of a family another check asks for.
//
// The other psd-zoo checks (caps, the scale/shift guards, rotated text,
// glyph placement, large text and the glyph style guards) do not pin: their
// limits were measured with the face Photoshop used (Roboto).
//
// Either way every check states the face it needs and QSKIPs, naming the
// needed and the resolved face, when the host resolves another one
// (tests/auto/shared/textface.h). The face includes the font engine: the
// limits were validated with FreeType on Linux only, so the checks skip on
// Windows and macOS, the pinned ones included (the bundled font is the same
// file there, but another engine draws other pixels from it).

#include <QtTest/QtTest>
#include <array>
#include <cmath>
#include <functional>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtWidgets/QApplication>
#include <QtWidgets/QGraphicsScene>
#include <QtWidgets/QStyleOptionGraphicsItem>
#include <QtGui/QFontDatabase>
#include <QtGui/QFontInfo>
#include <QtGui/QFontMetricsF>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdGui/QPsdFontMapper>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdWidget/QPsdAbstractItem>
#include <QtPsdWidget/QPsdScene>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

#include "../../shared/textface.h"

using namespace Qt::Literals::StringLiterals;

namespace {

// A pixel is ink when, composited over white, its darkest channel is below
// this value (anti-aliased fringes are ignored).
constexpr int inkThreshold = 160;

bool isInk(QRgb p)
{
    const int a = qAlpha(p);
    const int v = qMin(qMin(qRed(p), qGreen(p)), qBlue(p)) * a / 255 + 255 - a;
    return v < inkThreshold;
}

QRect inkBounds(const QImage &image)
{
    QRect r;
    for (int y = 0; y < image.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            if (isInk(line[x]))
                r |= QRect(x, y, 1, 1);
        }
    }
    return r;
}

struct Band {
    int top;
    int bottom;
};

// Horizontal ink extent of the rows top..bottom
QPair<int, int> inkExtent(const QImage &image, int top, int bottom)
{
    int left = image.width(), right = -1;
    for (int y = top; y <= bottom; ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            if (isInk(line[x])) {
                left = qMin(left, x);
                right = qMax(right, x);
            }
        }
    }
    return {left, right};
}

// Horizontal bands of rows containing ink, i.e. text lines. Bands separated
// by at most maxGap empty rows are merged, so descenders that the ink
// threshold detaches from their line do not count as lines of their own.
QList<Band> lineBands(const QImage &image, int maxGap = 2)
{
    QList<Band> bands;
    for (int y = 0; y < image.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        bool ink = false;
        for (int x = 0; x < image.width() && !ink; ++x)
            ink = isInk(line[x]);
        if (!ink)
            continue;
        if (!bands.isEmpty() && y - bands.last().bottom - 1 <= maxGap)
            bands.last().bottom = y;
        else
            bands.append({y, y});
    }
    return bands;
}

QString describe(const QList<Band> &bands)
{
    QStringList parts;
    for (const auto &b : bands)
        parts.append(u"%1-%2"_s.arg(b.top).arg(b.bottom));
    return parts.join(u' ');
}

QString describe(const QRect &r)
{
    return u"(%1,%2 %3x%4)"_s.arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height());
}

// Average colour of the fully covered text pixels (darkest quarter by value).
QColor textColor(const QImage &image)
{
    QList<QRgb> ink;
    for (int y = 0; y < image.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            if (isInk(line[x]) && qAlpha(line[x]) == 255)
                ink.append(line[x]);
        }
    }
    if (ink.isEmpty())
        return QColor();
    std::sort(ink.begin(), ink.end(), [](QRgb a, QRgb b) {
        return qMax(qMax(qRed(a), qGreen(a)), qBlue(a)) < qMax(qMax(qRed(b), qGreen(b)), qBlue(b));
    });
    const qsizetype n = qMax<qsizetype>(1, ink.size() / 4);
    qint64 r = 0, g = 0, b = 0;
    for (qsizetype i = 0; i < n; ++i) {
        r += qRed(ink.at(i));
        g += qGreen(ink.at(i));
        b += qBlue(ink.at(i));
    }
    return QColor(int(r / n), int(g / n), int(b / n));
}


// Drop shadow of a text layer on a flat background, measured without
// looking at glyph shapes. Each image is described by its own text: the text
// coverage is estimated from the distance to the background colour, and the
// darkening of the background around the text is fitted with that coverage
// shifted by `offset` and blurred by a gaussian of `sigma`, scaled by
// `strength`. Pixels on or next to the text are left out of the fit.
struct ShadowStats {
    int textPixels = 0;
    int shadowPixels = 0;      // darkened by more than 5 %
    QPoint offset;
    qreal sigma = 0;
    qreal strength = 0;        // darkening where the shadow is fully covered
    qreal fit = 0;             // share of the darkening the model explains
    qreal tint[3] = {0, 0, 0}; // share of the darkening per R, G, B channel

    QString describe() const
    {
        return u"text %1 px, shadow %2 px, offset (%3, %4), sigma %5, strength %6, fit %7, tint (%8, %9, %10)"_s
            .arg(textPixels).arg(shadowPixels).arg(offset.x()).arg(offset.y())
            .arg(sigma, 0, 'f', 1).arg(strength, 0, 'f', 2).arg(fit, 0, 'f', 2)
            .arg(tint[0], 0, 'f', 2).arg(tint[1], 0, 'f', 2).arg(tint[2], 0, 'f', 2);
    }
};

int colorDistance(QRgb a, QRgb b)
{
    return qMax(qMax(qAbs(qRed(a) - qRed(b)), qAbs(qGreen(a) - qGreen(b))), qAbs(qBlue(a) - qBlue(b)));
}

// Separable gaussian blur of a w x h field
QList<float> gaussianBlurred(const QList<float> &field, int w, int h, qreal sigma)
{
    const int radius = qCeil(sigma * 3);
    QList<float> kernel(2 * radius + 1);
    float sum = 0;
    for (int i = -radius; i <= radius; ++i)
        sum += kernel[i + radius] = float(std::exp(-i * i / (2 * sigma * sigma)));
    for (auto &k : kernel)
        k /= sum;
    QList<float> tmp(w * h, 0.0f);
    QList<float> out(w * h, 0.0f);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int i = -radius; i <= radius; ++i)
                if (x + i >= 0 && x + i < w)
                    tmp[y * w + x] += kernel[i + radius] * field[y * w + x + i];
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int i = -radius; i <= radius; ++i)
                if (y + i >= 0 && y + i < h)
                    out[y * w + x] += kernel[i + radius] * tmp[(y + i) * w + x];
    return out;
}

ShadowStats shadowStats(const QImage &source)
{
    const QImage image = source.convertToFormat(QImage::Format_RGB32);
    const int w = image.width();
    const int h = image.height();
    ShadowStats s;
    if (w == 0 || h == 0)
        return s;
    const QRgb bg = image.pixel(0, 0);

    // Text coverage: the distance to the background relative to the text
    // colour, i.e. the pixel farthest from the background
    int far = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            far = qMax(far, colorDistance(image.pixel(x, y), bg));
    if (far == 0)
        return s;
    const int textThreshold = far * 3 / 4;
    QList<float> coverage(w * h, 0.0f);
    QList<bool> nearText(w * h, false);
    constexpr int textFringe = 2;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const int d = colorDistance(image.pixel(x, y), bg);
            if (d < textThreshold)
                continue;
            coverage[y * w + x] = qMin(1.0f, float(d) / far);
            ++s.textPixels;
            for (int dy = -textFringe; dy <= textFringe; ++dy)
                for (int dx = -textFringe; dx <= textFringe; ++dx)
                    if (x + dx >= 0 && x + dx < w && y + dy >= 0 && y + dy < h)
                        nearText[(y + dy) * w + x + dx] = true;
        }
    }
    if (s.textPixels == 0)
        return s;

    // Darkening of the background (0-1) away from the text
    const qreal bgChannels[3] = { qreal(qMax(1, qRed(bg))), qreal(qMax(1, qGreen(bg))), qreal(qMax(1, qBlue(bg))) };
    QList<int> samples;
    QList<float> darkening;
    qreal channelSum[3] = {0, 0, 0};
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (nearText[y * w + x])
                continue;
            const QRgb p = image.pixel(x, y);
            const qreal c[3] = { 1.0 - qRed(p) / bgChannels[0], 1.0 - qGreen(p) / bgChannels[1],
                                 1.0 - qBlue(p) / bgChannels[2] };
            const qreal r = qMax(0.0, (c[0] + c[1] + c[2]) / 3.0);
            samples.append(y * w + x);
            darkening.append(float(r));
            if (r >= 0.05) {
                ++s.shadowPixels;
                for (int i = 0; i < 3; ++i)
                    channelSum[i] += qMax(0.0, c[i]);
            }
        }
    }
    const qreal total = channelSum[0] + channelSum[1] + channelSum[2];
    for (int i = 0; i < 3; ++i)
        s.tint[i] = total > 0 ? channelSum[i] / total : 0;

    // Least squares fit of strength * blur(shift(coverage)) to the darkening
    qreal dd = 0;
    for (float d : std::as_const(darkening))
        dd += qreal(d) * d;
    if (dd <= 0)
        return s;
    constexpr int maxShift = 8;
    qreal bestResidual = dd;
    for (int step = 1; step <= 12; ++step) {
        const qreal sigma = step * 0.5;
        const QList<float> blurred = gaussianBlurred(coverage, w, h, sigma);
        for (int oy = -maxShift; oy <= maxShift; ++oy) {
            for (int ox = -maxShift; ox <= maxShift; ++ox) {
                qreal dp = 0;
                qreal pp = 0;
                for (qsizetype i = 0; i < samples.size(); ++i) {
                    const int x = samples.at(i) % w - ox;
                    const int y = samples.at(i) / w - oy;
                    if (x < 0 || y < 0 || x >= w || y >= h)
                        continue;
                    const qreal pred = blurred.at(y * w + x);
                    dp += pred * darkening.at(i);
                    pp += pred * pred;
                }
                if (pp <= 0)
                    continue;
                const qreal residual = dd - dp * dp / pp;
                if (residual < bestResidual) {
                    bestResidual = residual;
                    s.offset = QPoint(ox, oy);
                    s.sigma = sigma;
                    s.strength = dp / pp;
                }
            }
        }
    }
    s.fit = 1.0 - bestResidual / dd;
    return s;
}

// Similarity in percent of two images of the same size, the metric of
// tst_psdexporter_similarity::compareImages (the QPsdView column of
// docs/similarity_report_psd-zoo.md).
double imageSimilarity(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull())
        return 0.0;
    const QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    const QImage b = img2.convertToFormat(QImage::Format_ARGB32);

    auto overWhite = [](QRgb p) {
        const int alpha = qAlpha(p);
        return std::array<int, 3>{ (qRed(p) * alpha + 255 * (255 - alpha)) / 255,
                                   (qGreen(p) * alpha + 255 * (255 - alpha)) / 255,
                                   (qBlue(p) * alpha + 255 * (255 - alpha)) / 255 };
    };
    auto hsv = [](const std::array<int, 3> &c) {
        const double r = c[0] / 255.0, g = c[1] / 255.0, bl = c[2] / 255.0;
        const double cmax = qMax(qMax(r, g), bl);
        const double diff = cmax - qMin(qMin(r, g), bl);
        double h = 0.0;
        if (diff > 0.0) {
            if (cmax == r)
                h = 60.0 * std::fmod((g - bl) / diff, 6.0);
            else if (cmax == g)
                h = 60.0 * ((bl - r) / diff + 2.0);
            else
                h = 60.0 * ((r - g) / diff + 4.0);
        }
        if (h < 0.0)
            h += 360.0;
        return std::array<double, 3>{ h, cmax > 0.0 ? diff / cmax : 0.0, cmax };
    };
    auto pixelDist = [&](QRgb p1, QRgb p2) {
        const auto c1 = hsv(overWhite(p1));
        const auto c2 = hsv(overWhite(p2));
        double hDiff = qAbs(c1[0] - c2[0]);
        if (hDiff > 180.0)
            hDiff = 360.0 - hDiff;
        hDiff /= 180.0;
        const double sDiff = qAbs(c1[1] - c2[1]);
        const double vDiff = qAbs(c1[2] - c2[2]);
        return qMax(hDiff * 0.3 + sDiff * 0.3 + vDiff * 0.4, vDiff);
    };
    constexpr double rampStart = 0.08;
    constexpr double rampFull = 0.30;

    const int w = a.width();
    const int h = a.height();
    double totalDiff = 0.0;
    qint64 pixelsWithContent = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const QRgb p1 = a.pixel(x, y);
            const QRgb p2 = b.pixel(x, y);
            const auto c1 = overWhite(p1);
            const auto c2 = overWhite(p2);
            if (c1[0] >= 250 && c1[1] >= 250 && c1[2] >= 250
                && c2[0] >= 250 && c2[1] >= 250 && c2[2] >= 250)
                continue;
            ++pixelsWithContent;
            double d = pixelDist(p1, p2);
            // One-pixel misalignment is tolerated, in both directions
            for (int dy = -1; dy <= 1 && d > rampStart; ++dy) {
                for (int dx = -1; dx <= 1 && d > rampStart; ++dx) {
                    const int nx = x + dx;
                    const int ny = y + dy;
                    if (nx < 0 || ny < 0 || nx >= w || ny >= h || (dx == 0 && dy == 0))
                        continue;
                    d = qMin(d, pixelDist(p1, b.pixel(nx, ny)));
                    d = qMin(d, pixelDist(a.pixel(nx, ny), p2));
                }
            }
            totalDiff += qBound(0.0, (d - rampStart) / (rampFull - rampStart), 1.0);
        }
    }
    if (pixelsWithContent == 0)
        return 100.0;
    return 100.0 * (1.0 - totalDiff / double(pixelsWithContent));
}

// A psd-zoo text file as QPsdView draws it next to Photoshop's own rendering
// of it: the ink bounds of both, and the character formatting of the first
// run that decides where they may differ.
struct ZooInk {
    QRect ink;             // QPsdView
    QRect composite;       // the Photoshop-merged Image Data of the same file
    QString text;          // the text of the first run
    qreal verticalScale = 1.0;
    qreal horizontalScale = 1.0;
    qreal baselineShift = 0;
    // Not empty when the face the rendering needs is not the one the host
    // resolved; the guard must then QSKIP with it (see zooText)
    QString faceProblem;

    // Not "describe": that name is the free function over QRect in this
    // namespace, and a member would hide it from the calls below.
    QString facts() const
    {
        return u"rendered ink %1, composite ink %2, text \"%3\", vertical scale %4, horizontal scale %5, baseline shift %6"_s
            .arg(describe(ink), describe(composite), text)
            .arg(verticalScale, 0, 'f', 3).arg(horizontalScale, 0, 'f', 3).arg(baselineShift, 0, 'f', 2);
    }
};

} // namespace

class tst_TextLayout : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void cleanup();

    void carriageReturnLineBreaks();
    void paragraphRunsFollowParagraphs();
    void multiParagraphLineSpacing();
    void boxTextBounds();
    void boxTextAutoLeading();

    void justifyAllLastLine_data();
    void justifyAllLastLine();

    void dropShadow_data();
    void dropShadow();

    void caps_data();
    void caps();

    void verticalScale();
    void horizontalScaleGuard();
    void baselineShiftGuard();
    void rotatedText();

    void glyphPlacement_data();
    void glyphPlacement();

    void textOverEffects_data();
    void textOverEffects();

    void largeText_data();
    void largeText();

    void glyphStyle_data();
    void glyphStyle();
    void emojiKeepsColour_data();
    void emojiKeepsColour();
    void listMarkerStrong_data();
    void listMarkerStrong();
    void sharpSmallTextInk_data();
    void sharpSmallTextInk();
    void crispStemEdges_data();
    void crispStemEdges();
    void sharpStemEdges_data();
    void sharpStemEdges();
    void crispAlphaLevels_data();
    void crispAlphaLevels();
    void paragraphFauxItalicPerRun();
    void rotatedTextExcluded();

private:
    QString psdPath(const QString &relative) const;
    QImage reference(const QString &relative) const;
    QImage render(const QString &relative, QString *faceProblem) const;
    QImage renderTextLayer(const QString &relative, QString *faceProblem) const;
    QString pinnedModel(const QString &path, QPsdParser *parser,
                        QPsdWidgetTreeItemModel *model) const;
    void ownFontsModel(const QString &path, QPsdParser *parser,
                       QPsdWidgetTreeItemModel *model) const;
    QImage renderView(QPsdWidgetTreeItemModel *model) const;
    void skipWithoutAgPsd() const;
    bool registerTestFont() const;
    void pinFonts(const QPsdWidgetTreeItemModel &model, const QModelIndex &parent = {}) const;
    void unpinFonts() const;
    void checkStemEdges(QPsdTextLayerItem::AntiAliasMethod method, qreal limit) const;
    const QPsdTextLayerItem *firstTextLayer(const QPsdWidgetTreeItemModel &model,
                                            const QModelIndex &parent = {}) const;
    void zooText(const QString &file, ZooInk *out,
                 const std::function<void(QList<QPsdTextLayerItem::Run> &)> &tweak = {}) const;
    void styledText(const QString &file, const QByteArray &antiAlias, QImage *out, QString *faceProblem,
                    const std::function<void(QPsdTextLayerItem *, QList<QPsdTextLayerItem::Run> &)> &tweak = {}) const;

    QString m_zooDir;
    QString m_agPsdDir;
    QString m_referenceDir;
    QString m_fontFile;
    mutable int m_fontId = -1;
    mutable QString m_fontFamily;
};

void tst_TextLayout::initTestCase()
{
    m_zooDir = QFINDTESTDATA("../../3rdparty/psd-zoo/text/");
    m_agPsdDir = QFINDTESTDATA("../../3rdparty/ag-psd/test/");
    m_referenceDir = QFINDTESTDATA("../../../../docs/images/psd2png/ag-psd/");
    if (m_agPsdDir.isEmpty() && m_zooDir.isEmpty())
        QSKIP("neither the ag-psd nor the psd-zoo submodule is checked out");

    m_fontFile = QFINDTESTDATA("../../psdexporter/regression/fonts/LINESeedJP_A_OTF_Rg.otf");
    QVERIFY2(!m_fontFile.isEmpty(), "test font not found");

    // Font mappings saved by a user in QSettings would change the result
    unpinFonts();
}

void tst_TextLayout::cleanup()
{
    unpinFonts();
}

// The test font is registered only for the checks that pin their documents
// to it, and unregistered after each of them (cleanup()): an application
// font is a candidate for every family fontconfig cannot match, so
// registered for the whole run it would become the face of a missing Roboto
// in the checks that measure the document's own face.
bool tst_TextLayout::registerTestFont() const
{
    if (m_fontId >= 0)
        return true;
    m_fontId = QFontDatabase::addApplicationFont(m_fontFile);
    if (m_fontId < 0)
        return false;
    const QStringList families = QFontDatabase::applicationFontFamilies(m_fontId);
    if (families.isEmpty())
        return false;
    m_fontFamily = families.first();
    return true;
}

// Maps every font used by the text layers of the document, and the bullet
// font of its lists, to the test font. The mappings are global ones:
// QPsdGuiLayerTreeItemModel::fromParser() resolves fonts with the path of a
// file it loaded itself (none here: QPsdTextLayerItem::setCurrentPsdPath()
// is reset to the model's empty fileName()), so per-document mappings
// (setContextMappings) are never looked up.
void tst_TextLayout::pinFonts(const QPsdWidgetTreeItemModel &model, const QModelIndex &parent) const
{
    auto *fontMapper = QPsdFontMapper::instance();
    fontMapper->setGlobalMapping(TextFace::bulletFontName(), m_fontFamily);
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (item && item->type() == QPsdAbstractLayerItem::Text) {
            for (const auto &run : static_cast<const QPsdTextLayerItem *>(item)->runs()) {
                if (!run.originalFontName.isEmpty())
                    fontMapper->setGlobalMapping(run.originalFontName, m_fontFamily);
            }
        }
        pinFonts(model, index);
    }
}

// Removes every global mapping (the pinning, and those a user saved in
// QSettings) and the test font
void tst_TextLayout::unpinFonts() const
{
    auto *fontMapper = QPsdFontMapper::instance();
    const auto mappings = fontMapper->globalMappings();
    for (auto it = mappings.cbegin(); it != mappings.cend(); ++it)
        fontMapper->removeGlobalMapping(it.key());
    fontMapper->clearCache();
    if (m_fontId >= 0) {
        QFontDatabase::removeApplicationFont(m_fontId);
        m_fontId = -1;
        m_fontFamily.clear();
    }
}

QString tst_TextLayout::psdPath(const QString &relative) const
{
    return QDir(m_agPsdDir).filePath(relative);
}

QImage tst_TextLayout::reference(const QString &relative) const
{
    if (m_referenceDir.isEmpty())
        return QImage();
    QString png = relative;
    png.replace(".psd"_L1, ".png"_L1);
    return QImage(QDir(m_referenceDir).filePath(png)).convertToFormat(QImage::Format_ARGB32);
}

void tst_TextLayout::skipWithoutAgPsd() const
{
    if (m_agPsdDir.isEmpty())
        QSKIP("ag-psd submodule not checked out");
    if (m_referenceDir.isEmpty())
        QSKIP("Photoshop reference images not found");
}

// Loads the document with every font pinned to the test font. Returns why
// not when a run does not resolve to the test font after all (empty when
// every run does); the check must then QSKIP with it.
QString tst_TextLayout::pinnedModel(const QString &path, QPsdParser *parser,
                                    QPsdWidgetTreeItemModel *model) const
{
    if (!registerTestFont())
        return u"the test font %1 cannot be registered"_s.arg(m_fontFile);
    QPsdTextLayerItem::setCurrentPsdPath(path);
    parser->load(path);

    // Fonts are resolved while the model is built: find the fonts the
    // document uses, map them to the test font and build the model again.
    {
        QPsdWidgetTreeItemModel probe;
        probe.fromParser(*parser);
        pinFonts(probe);
        QPsdFontMapper::instance()->clearCache();
    }
    model->fromParser(*parser);

    // The bundled file: LINE Seed JP (App, OTF) Regular, version 1.003
    const TextFace::FaceTable pinned{
        { u"*"_s, { m_fontFamily, u"Regular"_s, u"1.003"_s } },
    };
    return TextFace::modelMismatch(*model, pinned);
}

// Loads the document with its own fonts, as the host resolves them (no
// mapping, no test font)
void tst_TextLayout::ownFontsModel(const QString &path, QPsdParser *parser,
                                   QPsdWidgetTreeItemModel *model) const
{
    unpinFonts();
    QPsdTextLayerItem::setCurrentPsdPath(path);
    parser->load(path);
    model->fromParser(*parser);
}

QImage tst_TextLayout::render(const QString &relative, QString *faceProblem) const
{
    QPsdParser parser;
    QPsdWidgetTreeItemModel model;
    *faceProblem = pinnedModel(psdPath(relative), &parser, &model);
    return renderView(&model);
}

QImage tst_TextLayout::renderView(QPsdWidgetTreeItemModel *model) const
{
    const QSize canvasSize = model->size();
    if (canvasSize.isEmpty())
        return QImage();

    QPsdView view;
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvasSize.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvasSize);
    view.setModel(model);

    QImage rendered(canvasSize, QImage::Format_ARGB32);
    rendered.fill(Qt::transparent);
    QPainter painter(&rendered);
    view.render(&painter);
    painter.end();
    return rendered;
}

// Renders only the first text layer of the document, as QPsdView paints it,
// without the rest of the scene. QPsdScene clips documents with a
// transparent background to the alpha of the merged image, i.e. to the
// glyphs Photoshop drew, which would hide where the text really is.
QImage tst_TextLayout::renderTextLayer(const QString &relative, QString *faceProblem) const
{
    QPsdParser parser;
    QPsdWidgetTreeItemModel model;
    *faceProblem = pinnedModel(psdPath(relative), &parser, &model);

    const QSize canvasSize = model.size();
    QPsdView view;
    view.resize(canvasSize);
    view.setModel(&model);

    QImage rendered(canvasSize, QImage::Format_ARGB32);
    rendered.fill(Qt::transparent);
    QPainter painter(&rendered);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    const auto items = view.scene()->items();
    for (auto *graphicsItem : items) {
        // QPsdScene only holds QPsdAbstractItems for layered documents
        auto *item = static_cast<QPsdAbstractItem *>(graphicsItem);
        if (item->abstractLayer()->type() != QPsdAbstractLayerItem::Text)
            continue;
        QStyleOptionGraphicsItem option;
        painter.save();
        painter.translate(item->scenePos());
        item->paint(&painter, &option, nullptr);
        painter.restore();
        break;
    }
    painter.end();
    return rendered;
}

const QPsdTextLayerItem *tst_TextLayout::firstTextLayer(const QPsdWidgetTreeItemModel &model,
                                                       const QModelIndex &parent) const
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (item && item->type() == QPsdAbstractLayerItem::Text)
            return static_cast<const QPsdTextLayerItem *>(item);
        if (const auto *child = firstTextLayer(model, index))
            return child;
    }
    return nullptr;
}

// "1" Shift+Enter "2" Enter "3": 14 px fixed leading, 10 px space after
// each paragraph. Lines 1 and 2 share a paragraph, so the gap 1→2 is the
// leading and the gap 2→3 is leading + space after.
void tst_TextLayout::carriageReturnLineBreaks()
{
    skipWithoutAgPsd();
    const QString file = u"read/text-carriage-return/src.psd"_s;
    const QImage ref = reference(file);
    QVERIFY(!ref.isNull());
    QString faceProblem;
    const QImage img = render(file, &faceProblem);
    QPSD_REQUIRE_FACES(faceProblem);
    QCOMPARE(img.size(), ref.size());

    const auto refBands = lineBands(ref);
    const auto bands = lineBands(img);
    const QString info = u"reference lines: %1, rendered lines: %2"_s.arg(describe(refBands), describe(bands));
    QCOMPARE(refBands.size(), 3);
    QVERIFY2(bands.size() == refBands.size(), qPrintable(info));
    for (int i = 0; i < bands.size(); ++i)
        QVERIFY2(qAbs(bands.at(i).top - refBands.at(i).top) <= 2, qPrintable(info));

    const QRect refInk = inkBounds(ref);
    const QRect ink = inkBounds(img);
    const QString inkInfo = u"reference ink %1, rendered ink %2"_s.arg(describe(refInk), describe(ink));
    QVERIFY2(qAbs(ink.top() - refInk.top()) <= 2, qPrintable(inkInfo));
    QVERIFY2(qAbs(ink.bottom() - refInk.bottom()) <= 2, qPrintable(inkInfo));
    QVERIFY2(qAbs(ink.left() - refInk.left()) <= 3, qPrintable(inkInfo));

    const QColor refColor = textColor(ref);
    const QColor color = textColor(img);
    const QString colorInfo = u"reference %1, rendered %2"_s.arg(refColor.name(), color.name());
    QVERIFY2(qAbs(color.red() - refColor.red()) <= 40
                 && qAbs(color.green() - refColor.green()) <= 40
                 && qAbs(color.blue() - refColor.blue()) <= 40,
             qPrintable(colorInfo));
}

// "Hello" (centered) Enter "World" (left): the style run "llo\rWo" spans
// both paragraphs and must be split so "Wo" gets the second paragraph's
// properties.
void tst_TextLayout::paragraphRunsFollowParagraphs()
{
    skipWithoutAgPsd();
    const QString path = psdPath(u"read/text-simple2/src.psd"_s);
    QPsdParser parser;
    parser.load(path);
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    const auto *text = firstTextLayer(model);
    QVERIFY(text);

    QString all;
    for (const auto &run : text->runs()) {
        const int newline = run.text.indexOf(u'\n');
        QVERIFY2(newline < 0 || newline == run.text.size() - 1,
                 qPrintable(u"run crosses a paragraph end: %1"_s.arg(run.text)));
        const auto hAlign = run.alignment & Qt::AlignHorizontal_Mask;
        if (all.size() < 6) // "Hello\n"
            QCOMPARE(hAlign, Qt::AlignHCenter);
        else
            QCOMPARE(hAlign, Qt::AlignLeft);
        all += run.text;
    }
    QVERIFY(all.startsWith("Hello\nWorld"_L1));
}

// Two 60 px lines with auto leading: baselines are 1.2 × 60 = 72 px apart,
// whatever the fallback font's own line height is.
void tst_TextLayout::multiParagraphLineSpacing()
{
    skipWithoutAgPsd();
    const QString file = u"read/text-simple2/src.psd"_s;
    const QImage ref = reference(file);
    QVERIFY(!ref.isNull());
    QString faceProblem;
    const QImage img = render(file, &faceProblem);
    QPSD_REQUIRE_FACES(faceProblem);
    QCOMPARE(img.size(), ref.size());

    const auto refBands = lineBands(ref);
    const auto bands = lineBands(img);
    const QString info = u"reference lines: %1, rendered lines: %2"_s.arg(describe(refBands), describe(bands));
    QCOMPARE(refBands.size(), 2);
    QVERIFY2(bands.size() == 2, qPrintable(info));
    for (int i = 0; i < bands.size(); ++i) {
        QVERIFY2(qAbs(bands.at(i).top - refBands.at(i).top) <= 3, qPrintable(info));
        QVERIFY2(qAbs(bands.at(i).bottom - refBands.at(i).bottom) <= 3, qPrintable(info));
    }

    // The second line is left aligned at the text origin
    auto lineInk = [](const QImage &image, const Band &band) {
        return inkBounds(image.copy(0, band.top, image.width(), band.bottom - band.top + 1));
    };
    const QRect refLine2 = lineInk(ref, refBands.at(1));
    const QRect line2 = lineInk(img, bands.at(1));
    QVERIFY2(qAbs(line2.left() - refLine2.left()) <= 4,
             qPrintable(u"reference line 2 ink %1, rendered %2"_s.arg(describe(refLine2), describe(line2))));
}

// Paragraph (box) text: capitals start at the top of the text box. The
// height and width of the capitals depend on the font, so only the top
// edge, the horizontal centre of the centred line and the line count are
// compared.
void tst_TextLayout::boxTextBounds()
{
    skipWithoutAgPsd();
    const QString file = u"read-write/text-box/src.psd"_s;
    const QImage ref = reference(file);
    QVERIFY(!ref.isNull());
    QString faceProblem;
    const QImage img = renderTextLayer(file, &faceProblem);
    QPSD_REQUIRE_FACES(faceProblem);
    QCOMPARE(img.size(), ref.size());

    const QRect refInk = inkBounds(ref);
    const QRect ink = inkBounds(img);
    const QString info = u"reference ink %1, rendered ink %2"_s.arg(describe(refInk), describe(ink));
    QVERIFY2(qAbs(ink.top() - refInk.top()) <= 2, qPrintable(info));
    QVERIFY2(qAbs(ink.center().x() - refInk.center().x()) <= 3, qPrintable(info));
    QCOMPARE(lineBands(img).size(), 1);
}

// Wrapped box text, 18 px with auto leading: wrapped lines are
// 1.2 × 18 = 21.6 px apart, not the fallback font's line height.
void tst_TextLayout::boxTextAutoLeading()
{
    skipWithoutAgPsd();
    const QString file = u"read/text-paragraph-align/src.psd"_s;
    const QImage ref = reference(file);
    QVERIFY(!ref.isNull());
    QString faceProblem;
    const QImage img = render(file, &faceProblem);
    QPSD_REQUIRE_FACES(faceProblem);
    QCOMPARE(img.size(), ref.size());

    const auto refBands = lineBands(ref);
    const auto bands = lineBands(img);
    const QString info = u"reference lines: %1, rendered lines: %2"_s.arg(describe(refBands), describe(bands));
    QVERIFY2(refBands.size() >= 3 && bands.size() >= 3, qPrintable(info));
    for (int i = 0; i < 3; ++i)
        QVERIFY2(qAbs(bands.at(i).top - refBands.at(i).top) <= 2, qPrintable(info));
}

void tst_TextLayout::justifyAllLastLine_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("align_justify") << u"align_justify.psd"_s;
    QTest::newRow("justify_all") << u"justify_all.psd"_s;
}

// Justification 6 (justify all) stretches the last line of a paragraph to
// the box width too. Photoshop's composite ends every line, the last one
// included, at the right edge of the box; so must the rendering, whatever
// font is substituted. Qt alone leaves the last line at its natural width.
void tst_TextLayout::justifyAllLastLine()
{
    QFETCH(QString, file);
    if (m_zooDir.isEmpty())
        QSKIP("psd-zoo submodule not checked out");
    const QString path = QDir(m_zooDir).filePath(file);
    QVERIFY2(QFile::exists(path), qPrintable(path));

    QPsdParser parser;
    QPsdWidgetTreeItemModel model;
    QPSD_REQUIRE_FACES(pinnedModel(path, &parser, &model));
    const QImage composite = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                        parser.colorModeData(), parser.iccProfile())
                                 .convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!composite.isNull());
    const QImage img = renderView(&model);
    QCOMPARE(img.size(), composite.size());

    const auto refBands = lineBands(composite);
    const auto bands = lineBands(img);
    QVERIFY2(refBands.size() >= 2 && bands.size() >= 2,
             qPrintable(u"%1 / %2"_s.arg(describe(refBands), describe(bands))));
    const auto refLast = inkExtent(composite, refBands.last().top, refBands.last().bottom);
    const auto refFirst = inkExtent(composite, refBands.first().top, refBands.first().bottom);
    const auto last = inkExtent(img, bands.last().top, bands.last().bottom);
    const auto first = inkExtent(img, bands.first().top, bands.first().bottom);
    const QString info = u"composite: first %1..%2, last %3..%4; rendered: first %5..%6, last %7..%8"_s
        .arg(refFirst.first).arg(refFirst.second).arg(refLast.first).arg(refLast.second)
        .arg(first.first).arg(first.second).arg(last.first).arg(last.second);
    qDebug().noquote() << file << info << describe(refBands) << describe(bands) << composite.size();

    // The composite's last line ends where the lines above it end
    QVERIFY2(qAbs(refLast.second - refFirst.second) <= 4, qPrintable(info));
    // So does the rendered one, and it starts at the left edge of the box
    QVERIFY2(qAbs(last.second - first.second) <= 4, qPrintable(info));
    QVERIFY2(qAbs(last.second - refLast.second) <= 4, qPrintable(info));
    QVERIFY2(qAbs(last.first - refLast.first) <= 4, qPrintable(info));
}

void tst_TextLayout::dropShadow_data()
{
    QTest::addColumn<QString>("file");
    // Bulleted list, black text on white; multiply black 60 %, 120 degrees,
    // distance 3 px, size 3 px
    QTest::newRow("list_bullet_with_effect") << u"list_bullet_with_effect.psd"_s;
    // White text on dark grey; multiply black 90 %, global light (straight
    // down in this document), distance 4 px, size 8 px
    QTest::newRow("drop_shadow") << u"drop_shadow.psd"_s;
}

// The drop shadow of a text layer, compared with the Photoshop-merged
// composite of the same document by its attributes only (presence, offset
// from the text, colour, blur and darkness), so that the font substituted
// for Photoshop's does not matter.
void tst_TextLayout::dropShadow()
{
    QFETCH(QString, file);
    if (m_zooDir.isEmpty())
        QSKIP("psd-zoo submodule not checked out");
    const QString path = QDir(m_zooDir).filePath(file);
    QVERIFY2(QFile::exists(path), qPrintable(path));

    QPsdParser parser;
    QPsdWidgetTreeItemModel model;
    QPSD_REQUIRE_FACES(pinnedModel(path, &parser, &model));
    const QImage composite = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                        parser.colorModeData(), parser.iccProfile());
    QVERIFY(!composite.isNull());
    const QImage img = renderView(&model);
    QCOMPARE(img.size(), composite.size());

    const ShadowStats ref = shadowStats(composite);
    const ShadowStats out = shadowStats(img);
    const QString info = u"\n  composite: %1\n  rendered:  %2"_s.arg(ref.describe(), out.describe());
    qDebug().noquote() << file << info;

    // The composite has a shadow that the model describes, and so has the
    // rendering
    QVERIFY2(ref.textPixels > 0 && ref.shadowPixels > 100 && ref.fit > 0.5, qPrintable(info));
    QVERIFY2(out.textPixels > 0 && out.shadowPixels > ref.shadowPixels / 3 && out.fit > 0.5,
             qPrintable(info));

    // Offset from the text: downwards (light from above), and on the same
    // whole pixels as in the composite. list_bullet_with_effect: 3 px at
    // 120 degrees, 1.5 px to the right, which Photoshop draws 2 px to the
    // right (composite (2, 3); (1, 3) when the 1.5 is rounded down).
    QVERIFY2(ref.offset.y() > 0, qPrintable(info));
    QVERIFY2(out.offset == ref.offset, qPrintable(info));

    // Colour: the same share of darkening in each channel
    for (int i = 0; i < 3; ++i)
        QVERIFY2(qAbs(out.tint[i] - ref.tint[i]) <= 0.05, qPrintable(info));

    // Blur and opacity: the same spread, to the step of the fit (0.5 px of
    // sigma), and about the same darkness. Composite / rendered with the
    // shadow softened by a Gaussian of a third of its size / by Photoshop's
    // box applied twice: list_bullet_with_effect 1.5 / 1.0 / 1.5,
    // drop_shadow 3.5 / 2.5 / 3.5.
    QVERIFY2(out.sigma > 0 && qAbs(out.sigma - ref.sigma) <= 0.25, qPrintable(info));
    QVERIFY2(qAbs(out.strength - ref.strength) <= 0.25, qPrintable(info));
}

void tst_TextLayout::caps_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("minSimilarity");
    // "all caps", Roboto Regular 36 px, All Caps: Photoshop spaces the
    // capitals with the font's capital spacing (OpenType "cpsp")
    QTest::newRow("all_caps") << u"all_caps.psd"_s << 90.0;
    // "Small Caps", Roboto Regular 36 px, Small Caps: Photoshop draws the
    // font's own small capitals (OpenType "smcp"), which are wider than
    // capitals scaled down to 70 %
    QTest::newRow("small_caps") << u"small_caps.psd"_s << 92.0;
}

// All Caps and Small Caps, compared with the Photoshop-merged composite of
// the document: the overall similarity (the metric of
// tst_psdexporter_similarity) and the ink bounds of the text line, whose
// width shows how the capitals are spaced and sized. Photoshop used Roboto,
// which has the OpenType features it applied; the comparison is only
// meaningful with that font (Debian/Ubuntu: fonts-roboto, as in
// docker/similarity/Dockerfile), so the test is skipped without it.
void tst_TextLayout::caps()
{
    QFETCH(QString, file);
    QFETCH(double, minSimilarity);
    if (m_zooDir.isEmpty())
        QSKIP("psd-zoo submodule not checked out");
    const QString path = QDir(m_zooDir).filePath(file);
    QVERIFY2(QFile::exists(path), qPrintable(path));

    // The document's own font, not the pinned test font
    QPsdParser parser;
    QPsdWidgetTreeItemModel model;
    ownFontsModel(path, &parser, &model);
    const auto *text = firstTextLayer(model);
    QVERIFY(text);
    // runs() returns a copy: keep it alive while the run is used
    const QList<QPsdTextLayerItem::Run> runs = text->runs();
    QVERIFY(!runs.isEmpty());
    const QPsdTextLayerItem::Run &run = runs.first();
    QCOMPARE(run.originalFontName, u"Roboto-Regular"_s);
    QCOMPARE(run.fontCaps, file == "all_caps.psd"_L1 ? 2 : 1);
    // The face must be the real Roboto Regular the similarity floor was
    // measured with, not a fallback: a different family or version, or a
    // Regular the host fakes from another weight, measures other capitals
    QPSD_REQUIRE_FACES(TextFace::modelMismatch(model, TextFace::measuredFaces(true)));

    const QImage composite = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                        parser.colorModeData(), parser.iccProfile())
                                 .convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!composite.isNull());
    const QImage img = renderView(&model);
    QCOMPARE(img.size(), composite.size());

    const QRect refInk = inkBounds(composite);
    const QRect ink = inkBounds(img);
    const double similarity = imageSimilarity(composite, img);
    const QString info = u"composite ink %1, rendered ink %2, similarity %3 %"_s
        .arg(describe(refInk), describe(ink)).arg(similarity, 0, 'f', 2);
    qDebug().noquote() << file << info;
    qInfo().noquote() << "SCORE" << file << QString::number(similarity, 'f', 3);

    QVERIFY2(similarity >= minSimilarity, qPrintable(info));
    QVERIFY2(qAbs(ink.left() - refInk.left()) <= 2, qPrintable(info));
    QVERIFY2(qAbs(ink.width() - refInk.width()) <= 3, qPrintable(info));
    QVERIFY2(qAbs(ink.top() - refInk.top()) <= 2, qPrintable(info));
    QVERIFY2(qAbs(ink.height() - refInk.height()) <= 2, qPrintable(info));
}

// Renders the first text layer of a psd-zoo text file with QPsdView and
// reports where its ink ends up next to the ink of Photoshop's own rendering
// of the same file. `tweak` changes the character formatting before the
// rendering, so that the same document can be drawn with and without the
// property under test.
//
// The host may not have the fonts the document was written with, so the
// checks below never compare a glyph measure with Photoshop's: they compare
// two renderings of the same document with each other, and the rendering
// with Photoshop only where the measure does not depend on the font (where
// the ink ends, i.e. the baseline).
void tst_TextLayout::zooText(const QString &file, ZooInk *out,
                             const std::function<void(QList<QPsdTextLayerItem::Run> &)> &tweak) const
{
    const QString path = QDir(m_zooDir).filePath(file);
    QVERIFY2(QFile::exists(path), qPrintable(path));

    // The document's own fonts, not the pinned test font
    QPsdParser parser;
    QPsdWidgetTreeItemModel model;
    ownFontsModel(path, &parser, &model);

    // setRuns() copies: the layer item is kept alive by the model
    auto *text = const_cast<QPsdTextLayerItem *>(firstTextLayer(model));
    QVERIFY2(text, qPrintable(file));
    const QList<QPsdTextLayerItem::Run> runs = text->runs();
    QVERIFY(!runs.isEmpty());
    out->text = runs.first().text;
    out->verticalScale = runs.first().verticalScale;
    out->horizontalScale = runs.first().horizontalScale;
    out->baselineShift = runs.first().baselineShift;

    // The limits of these guards were measured with the faces the documents
    // were written with (Roboto for psd-zoo), and the ink follows whatever
    // face the host substitutes, so the guards only mean something with the
    // documents' own faces
    out->faceProblem = TextFace::modelMismatch(model, TextFace::measuredFaces(false));
    if (tweak) {
        QList<QPsdTextLayerItem::Run> tweaked = runs;
        tweak(tweaked);
        text->setRuns(tweaked);
    }

    out->composite = inkBounds(QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                          parser.colorModeData(), parser.iccProfile())
                                   .convertToFormat(QImage::Format_ARGB32));
    const QImage rendered = renderView(&model);
    QVERIFY(!rendered.isNull());
    out->ink = inkBounds(rendered);
}

// Photoshop's vertical text scale stretches the glyphs about the baseline:
// the ink keeps its bottom edge and grows upwards, and only upwards. The
// bottom edge is compared with the ink of Photoshop's own rendering of the
// file (the baseline: the bottom row of the text in vertical_scale.psd), the
// height with the same document rendered without the scale, so that the font
// substituted for Photoshop's does not matter.
void tst_TextLayout::verticalScale()
{
    if (m_zooDir.isEmpty())
        QSKIP("psd-zoo submodule not checked out");
    const QString file = u"vertical_scale.psd"_s;

    ZooInk scaled, plain;
    zooText(file, &scaled);
    zooText(file, &plain, [](QList<QPsdTextLayerItem::Run> &runs) {
        for (auto &run : runs)
            run.verticalScale = 1.0;
    });

    if (!scaled.faceProblem.isEmpty())
        QSKIP(qPrintable(scaled.faceProblem));
    QVERIFY2(scaled.verticalScale > 1.0, qPrintable(scaled.facts()));
    QVERIFY(!scaled.ink.isEmpty() && !scaled.composite.isEmpty());
    QVERIFY(!plain.ink.isEmpty());
    const QString info = u"%1\n  without vertical scale: %2"_s.arg(scaled.facts(), plain.facts());
    qDebug().noquote() << file << info;

    // The bottom edge of the ink stays on the baseline, where Photoshop's
    // own ink ends (the document scales about the baseline)
    QVERIFY2(qAbs(scaled.ink.bottom() - scaled.composite.bottom()) <= 2, qPrintable(info));
    // The ink grows to the height the document asks for, measured from the
    // unscaled rendering of the very same text
    const qreal expected = scaled.verticalScale * plain.ink.height();
    QVERIFY2(qAbs(scaled.ink.height() - expected) <= 0.1 * expected, qPrintable(info));
    // The extra height goes upwards, not downwards, and the width is left alone
    QVERIFY2(scaled.ink.top() < plain.ink.top(), qPrintable(info));
    QVERIFY2(qAbs(scaled.ink.width() - plain.ink.width()) <= 3, qPrintable(info));
}

// Guard: the vertical scale change must keep the horizontal one. Photoshop's
// horizontal scale widens the text by its factor and leaves its left edge and
// its baseline alone.
void tst_TextLayout::horizontalScaleGuard()
{
    if (m_zooDir.isEmpty())
        QSKIP("psd-zoo submodule not checked out");
    const QString file = u"horizontal_scale.psd"_s;

    ZooInk scaled, plain;
    zooText(file, &scaled);
    zooText(file, &plain, [](QList<QPsdTextLayerItem::Run> &runs) {
        for (auto &run : runs)
            run.horizontalScale = 1.0;
    });

    if (!scaled.faceProblem.isEmpty())
        QSKIP(qPrintable(scaled.faceProblem));
    QVERIFY2(scaled.horizontalScale != 1.0, qPrintable(scaled.facts()));
    QVERIFY(!scaled.ink.isEmpty() && !plain.ink.isEmpty());
    const QString info = u"%1\n  without horizontal scale: %2"_s.arg(scaled.facts(), plain.facts());
    qDebug().noquote() << file << info;

    const qreal expected = scaled.horizontalScale * plain.ink.width();
    QVERIFY2(qAbs(scaled.ink.width() - expected) <= 0.05 * expected, qPrintable(info));
    // The left side bearing is scaled with the glyph, and the edge column is
    // a partly covered one: with the text gamma (QPsdTextItem's
    // blendTextWithGamma) that column of the scaled "S" comes out at 184
    // with DejaVu Sans (no Roboto, as on CI), lighter than inkThreshold, so
    // the measured edge can move by 2 px while the glyph moves by about 1.
    QVERIFY2(qAbs(scaled.ink.left() - plain.ink.left()) <= 2, qPrintable(info));
    QVERIFY2(qAbs(scaled.ink.bottom() - plain.ink.bottom()) <= 1, qPrintable(info));
}

// Guard: the vertical scale change must keep the baseline shift. Photoshop
// lifts the ink by the shift and puts it back down without it.
void tst_TextLayout::baselineShiftGuard()
{
    if (m_zooDir.isEmpty())
        QSKIP("psd-zoo submodule not checked out");
    const QString file = u"baseline_shift.psd"_s;

    ZooInk shifted, plain;
    zooText(file, &shifted);
    zooText(file, &plain, [](QList<QPsdTextLayerItem::Run> &runs) {
        for (auto &run : runs)
            run.baselineShift = 0;
    });

    if (!shifted.faceProblem.isEmpty())
        QSKIP(qPrintable(shifted.faceProblem));
    QVERIFY2(!qFuzzyIsNull(shifted.baselineShift), qPrintable(shifted.facts()));
    QVERIFY(!shifted.ink.isEmpty() && !plain.ink.isEmpty());
    const QString info = u"%1\n  without baseline shift: %2"_s.arg(shifted.facts(), plain.facts());
    qDebug().noquote() << file << info;

    // The ink sits baselineShift points higher than without the shift ...
    QVERIFY2(qAbs((plain.ink.bottom() - shifted.ink.bottom()) - shifted.baselineShift) <= 2, qPrintable(info));
    // ... and where Photoshop's own ink ends
    QVERIFY2(qAbs(shifted.ink.bottom() - shifted.composite.bottom()) <= 2, qPrintable(info));
}

// Rotated point text: the layer transform turns the text about its text
// origin (the translation of the TySh transform, the baseline anchor of the
// first line) and Photoshop draws every line in that rotated frame.
//
// Two checks. The first: the rendered ink must be the resolved face's own
// glyph outline at the text origin, mapped by the layer transform, so the
// pivot, the angle and the size all come from the transform and not from
// the rendered glyphs.
//
// The second compares with the merged Image Data of text/rotated.psd (the
// Photoshop-merged composite): its ink spans 87 x 86 px centred on
// (134.5, 140). Its aspect (near square for this 45 degree rotation), its
// centre and its height depend on the face. Drawn unrotated the text stays a
// horizontal strip and fails both.
//
// Both measure rendered ink, so both need the document's own face (Roboto
// Bold) drawn by the font engine the 2 px of the first were validated with
// (tests/auto/shared/textface.h), and skip naming the face otherwise. The
// first used to run with any face: with the test font registered for the
// whole run it was drawn in that font wherever Roboto was missing (Windows
// CI), and without it in whatever face the Windows font engine substituted,
// where it failed.
void tst_TextLayout::rotatedText()
{
    if (m_zooDir.isEmpty())
        QSKIP("psd-zoo submodule not checked out");
    const QString path = QDir(m_zooDir).filePath(u"rotated.psd"_s);
    QVERIFY2(QFile::exists(path), qPrintable(path));

    // The document's own fonts, not the pinned test font
    QPsdParser parser;
    QPsdWidgetTreeItemModel model;
    ownFontsModel(path, &parser, &model);
    const auto *text = firstTextLayer(model);
    QVERIFY(text);
    QVERIFY2(qAbs(text->rotationAngle() - 45.0) < 0.5,
             qPrintable(QString::number(text->rotationAngle(), 'f', 2)));
    const QTransform transform = text->transform();
    // A pure rotation: the run's font size is the drawn size
    QVERIFY2(qAbs(std::hypot(transform.m11(), transform.m12()) - 1.0) < 1e-3
                 && qAbs(std::hypot(transform.m21(), transform.m22()) - 1.0) < 1e-3,
             qPrintable(u"transform %1 %2 %3 %4"_s.arg(transform.m11()).arg(transform.m12())
                            .arg(transform.m21()).arg(transform.m22())));
    const auto runs = text->runs();
    QCOMPARE(runs.size(), 1);
    const QString runText = runs.first().text.trimmed();
    QVERIFY(!runText.isEmpty() && !runText.contains(u'\n'));

    // Everything below measures rendered ink: only with the face Photoshop
    // drew, by the engine the limits were validated with
    QPSD_REQUIRE_FACES(TextFace::modelMismatch(model, TextFace::measuredFaces(false)));

    const QImage composite = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                        parser.colorModeData(), parser.iccProfile())
                                 .convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!composite.isNull());
    const QImage img = renderView(&model);
    QCOMPARE(img.size(), composite.size());

    const QRect refInk = inkBounds(composite);
    const QRect ink = inkBounds(img);

    // The outline of the resolved face, its baseline origin at (0, 0) as in
    // the layer's own coordinates, mapped into the document by the transform
    QFont face = runs.first().font;
    face.setPixelSize(qRound(face.pointSizeF())); // run sizes are document pixels
    QPainterPath outline;
    outline.addText(QPointF(0, 0), face, runText);
    const QRectF expected = transform.map(outline).boundingRect();

    const QFontInfo faceInfo(face);
    const QString info = u"composite ink %1, rendered ink %2, resolved face %3 %4, its outline under the layer transform (%5, %6 %7 x %8)"_s
                             .arg(describe(refInk), describe(ink), faceInfo.family(), faceInfo.styleName())
                             .arg(expected.x(), 0, 'f', 2).arg(expected.y(), 0, 'f', 2)
                             .arg(expected.width(), 0, 'f', 2).arg(expected.height(), 0, 'f', 2);
    qDebug().noquote() << info;

    // Photoshop's own composite, as the constants below rely on it
    QVERIFY2(refInk == QRect(91, 97, 87, 86), qPrintable(info));
    QVERIFY2(!ink.isEmpty(), qPrintable(info));

    // The ink is the face's outline where the transform puts it.
    // Every edge of the ink box is an edge of a glyph stem or bowl here, so
    // the ink ends within a partly covered pixel of the outline.
    const QRectF inkF(ink.x(), ink.y(), ink.width(), ink.height());
    QVERIFY2(qAbs(inkF.left() - expected.left()) <= 2.0, qPrintable(info));
    QVERIFY2(qAbs(inkF.top() - expected.top()) <= 2.0, qPrintable(info));
    QVERIFY2(qAbs(inkF.right() - expected.right()) <= 2.0, qPrintable(info));
    QVERIFY2(qAbs(inkF.bottom() - expected.bottom()) <= 2.0, qPrintable(info));

    // Rotated: a near-square box, not a horizontal strip
    const qreal aspect = qreal(ink.width()) / ink.height();
    QVERIFY2(aspect >= 0.85 && aspect <= 1.15, qPrintable(info));
    // Centred where Photoshop draws it, and as tall as Photoshop's ink
    const QPointF centre = ink.center();
    const qreal dx = centre.x() - 134.5, dy = centre.y() - 140.0;
    QVERIFY2(std::hypot(dx, dy) <= 6.0, qPrintable(info));
    QVERIFY2(ink.height() >= 0.8 * 86, qPrintable(info));
}

// Guard: QPsdView puts the glyphs where Photoshop puts them, to a fraction
// of a pixel. The measure is the ink that is not where Photoshop's is: the
// summed difference of the gray levels of the rendering and of the
// Photoshop-merged Image Data of the same file, over the ink of the Image
// Data. Measured with Roboto (fonts-roboto), with QPainter::drawText()
// placing the glyphs / with the glyphs drawn from their outlines on
// Photoshop's position grid:
//   anti_alias_crisp  36 px Crisp, whole pixel grid  0.131 / 0.033
//   anti_alias_sharp  36 px Sharp, whole pixel grid  0.093 / 0.034
//   long_content      12 px Crisp, paragraph text    0.503 / 0.127
//   italic            36 px faux italic (10 degrees) 0.167 / 0.028
// The limits sit between the two.
// Audit (b98c2d04): the second number of each row reproduces with this test
// as it stands (0.033, 0.034, 0.127, 0.028; the qDebug line below). The
// first one is the rendering of QPainter::drawText() before 9a57946e4, which
// the code no longer has, and was not re-run: unverified. The grid and the
// shear behind these rows are audited in QPsdTextItem (glyphPositionGrid(),
// FauxItalicShear; scripts/measure_text_glyphs.py grid and shear).
void tst_TextLayout::glyphPlacement_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("maxMisplaced");

    QTest::newRow("crisp") << u"anti_alias_crisp.psd"_s << 0.07;
    QTest::newRow("sharp") << u"anti_alias_sharp.psd"_s << 0.06;
    QTest::newRow("paragraph text") << u"long_content.psd"_s << 0.25;
    QTest::newRow("faux italic") << u"italic.psd"_s << 0.08;
}

void tst_TextLayout::glyphPlacement()
{
    if (m_zooDir.isEmpty())
        QSKIP("psd-zoo submodule not checked out");
    QFETCH(QString, file);
    QFETCH(double, maxMisplaced);

    // The face check of the other psd-zoo guards: the positions follow the
    // advances of the face the document was written with
    ZooInk ink;
    zooText(file, &ink);
    if (!ink.faceProblem.isEmpty())
        QSKIP(qPrintable(ink.faceProblem));

    QPsdParser parser;
    QPsdWidgetTreeItemModel model;
    ownFontsModel(QDir(m_zooDir).filePath(file), &parser, &model);
    // Every psd-zoo text file has "Fractional Widths" on and "System
    // Layout" off, the setting the grid was measured with
    const auto *text = firstTextLayer(model);
    QVERIFY(text);
    QVERIFY(text->fractionalWidths());
    QVERIFY(!text->systemLayout());
    auto overWhite = [](const QImage &image) {
        QImage out(image.size(), QImage::Format_Grayscale8);
        out.fill(Qt::white);
        QPainter painter(&out);
        painter.drawImage(0, 0, image);
        return out;
    };
    const QImage composite = overWhite(QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                                  parser.colorModeData(), parser.iccProfile()));
    const QImage rendered = overWhite(renderView(&model));
    QVERIFY(!composite.isNull());
    QCOMPARE(rendered.size(), composite.size());

    qint64 difference = 0;
    qint64 inkSum = 0;
    for (int y = 0; y < composite.height(); ++y) {
        const uchar *a = composite.constScanLine(y);
        const uchar *b = rendered.constScanLine(y);
        for (int x = 0; x < composite.width(); ++x) {
            difference += qAbs(int(a[x]) - int(b[x]));
            inkSum += 255 - a[x];
        }
    }
    QVERIFY(inkSum > 0);
    const double misplaced = double(difference) / double(inkSum);
    const QString info = u"%1: misplaced ink %2 of the Image Data's (limit %3)"_s
        .arg(file).arg(misplaced, 0, 'f', 3).arg(maxMisplaced, 0, 'f', 3);
    qDebug().noquote() << info;
    QVERIFY2(misplaced <= maxMisplaced, qPrintable(info));
}

// Guard: text that carries a layer effect is the same ink as Photoshop's.
// The four psd-zoo files with an effect on a text layer (a drop shadow in
// all of them) against the Photoshop-merged Image Data of the same file, in
// gray levels over white:
//   ink        the summed distance from the background (the corner pixel)
//              of the rendering, relative to the Image Data's
//   misplaced  the summed difference between the two, over the ink of the
//              Image Data (the measure of glyphPlacement)
// Measured with Roboto (fonts-roboto), ink in percent / misplaced:
//                            before          now
//   list_bullet_with_effect   1.12 / 0.162    0.21 / 0.049
//   psb/text_and_effects      3.41 / 0.077    0.30 / 0.041
//   with_effect              -1.74 / 0.056   -0.27 / 0.012
//   drop_shadow              -3.58 / 0.044    0.08 / 0.020
// and with one of the four things that make the difference taken back:
//   the text over its effects blended in sRGB, not with the text gamma
//                             5.94, 4.66, 0.31, -3.56 / 0.080, 0.069, 0.013, 0.038
//   a knocked-out shadow hidden once more under partly covered pixels
//                             -2.40, -2.11, -1.83, 0.19 / 0.056, 0.051, 0.024, 0.021
//   the shadow softened by a Gaussian of a third of its size
//                             0.87, 0.75, -0.98, -0.25 / 0.077, 0.065, 0.051, 0.028
//   the shadow offset of 1.5 px rounded down (list_bullet_with_effect only)
//                             -2.45 / 0.131
// The ink limit, 0.6 %, sits between "now" and every one of these for at
// least one file; the limits of the misplaced ink sit between "before" and
// "now". list_bullet_with_effect (24 px Sharp) has 0.8 % since its stems are
// on quarter pixels (SharpOutlineXGridFrom in qpsdtextitem.cpp): -0.73 /
// 0.037. The rule takes 1.1 % of the ink off 24 px Sharp text, which
// brings it closer to Photoshop's own: list_bullet, the same text without
// the effect, has 1151.9 against Photoshop's layer alpha 1143.7 before and
// 1139.3 with the rule (the Image Data's ink over QPsdView's 0.995 ->
// 1.006). The +0.21 above was text 0.7 % too heavy making up for the rest.
// 0.8 % still sits below every one of the four for this file (0.87 the
// nearest).
void tst_TextLayout::textOverEffects_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("maxInkError");
    QTest::addColumn<double>("maxMisplaced");

    QTest::newRow("list_bullet_with_effect") << u"list_bullet_with_effect.psd"_s << 0.008 << 0.10;
    QTest::newRow("psb/text_and_effects") << u"../psb/text_and_effects.psb"_s << 0.006 << 0.055;
    QTest::newRow("with_effect") << u"with_effect.psd"_s << 0.006 << 0.03;
    QTest::newRow("drop_shadow") << u"drop_shadow.psd"_s << 0.006 << 0.03;
}

void tst_TextLayout::textOverEffects()
{
    if (m_zooDir.isEmpty())
        QSKIP("psd-zoo submodule not checked out");
    QFETCH(QString, file);
    QFETCH(double, maxInkError);
    QFETCH(double, maxMisplaced);

    // The face check of the other psd-zoo guards: the ink follows the face
    // the document was written with
    ZooInk zoo;
    zooText(file, &zoo);
    if (!zoo.faceProblem.isEmpty())
        QSKIP(qPrintable(zoo.faceProblem));

    // The document's own fonts, not the pinned test font
    QPsdParser parser;
    QPsdWidgetTreeItemModel model;
    ownFontsModel(QDir(m_zooDir).filePath(file), &parser, &model);
    auto overWhite = [](const QImage &image) {
        QImage out(image.size(), QImage::Format_Grayscale8);
        out.fill(Qt::white);
        QPainter painter(&out);
        painter.drawImage(0, 0, image);
        return out;
    };
    const QImage composite = overWhite(QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                                  parser.colorModeData(), parser.iccProfile()));
    const QImage rendered = overWhite(renderView(&model));
    QVERIFY(!composite.isNull());
    QCOMPARE(rendered.size(), composite.size());

    const int background = composite.constScanLine(0)[0];
    QCOMPARE(int(rendered.constScanLine(0)[0]), background);
    qint64 difference = 0;
    qint64 inkComposite = 0;
    qint64 inkRendered = 0;
    for (int y = 0; y < composite.height(); ++y) {
        const uchar *a = composite.constScanLine(y);
        const uchar *b = rendered.constScanLine(y);
        for (int x = 0; x < composite.width(); ++x) {
            difference += qAbs(int(a[x]) - int(b[x]));
            inkComposite += qAbs(int(a[x]) - background);
            inkRendered += qAbs(int(b[x]) - background);
        }
    }
    QVERIFY(inkComposite > 0);
    const double inkError = double(inkRendered - inkComposite) / double(inkComposite);
    const double misplaced = double(difference) / double(inkComposite);
    const QString info = u"%1: ink %2 % off the Image Data's (limit %3 %), misplaced ink %4 of the Image Data's (limit %5)"_s
        .arg(file).arg(100.0 * inkError, 0, 'f', 2).arg(100.0 * maxInkError, 0, 'f', 2)
        .arg(misplaced, 0, 'f', 3).arg(maxMisplaced, 0, 'f', 3);
    qDebug().noquote() << info;
    QVERIFY2(qAbs(inkError) <= maxInkError, qPrintable(info));
    QVERIFY2(misplaced <= maxMisplaced, qPrintable(info));
}

// Guard: text of 1024 px and more is drawn, and as wide as its face makes
// it. The glyphs are laid out with the font enlarged for the precision of
// the advances (up to 64 times), and Qt answers a font request above
// 0xffff px with a placeholder face that draws boxes with advances of a
// few pixels: with a fixed factor of 64 every run above 1023 px was laid
// out with it, and QPsdView crashed in QRawFont::familyName() of that
// placeholder (SIGSEGV in all four 1100 px rows below).
//
// The documents are psd-zoo's (Photoshop-authored); only the size and the
// text of the layer's runs are changed here, so nothing is compared with
// the Image Data. Photoshop's largest text is 1296 pt. 1000 px is the
// largest row that still gets the factor 64.
//
// Measure: the ink of the layer set to `count` times "i" is `count` - 1
// advances wider than the ink of a single "i", whatever the alignment. The
// advance is QFontMetricsF's of the same face at the text's own size; the
// tolerance is 1 px, as each end of the ink is counted in whole pixels
// (measured: 0.06 to 0.47 px).
// `count` 0: a list in its own layout (the marker columns are measured in
// the enlarged font too). At these sizes it lies outside its 300 x 200
// canvas, so the rows only show that drawing it does not crash.
void tst_TextLayout::largeText_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("count");
    QTest::addColumn<double>("pixelSize");

    for (const double size : { 1000.0, 1100.0, 1296.0 }) {
        const QByteArray tag = QByteArray::number(int(size)) + " px";
        // 1920 x 1080, point text
        QTest::newRow(("point text, " + tag).constData()) << u"../canvas/landscape.psd"_s << 3 << size;
        // 600 x 400, paragraph text
        QTest::newRow(("paragraph text, " + tag).constData()) << u"long_content.psd"_s << 2 << size;
        QTest::newRow(("bullet list, " + tag).constData()) << u"list_bullet.psd"_s << 0 << size;
        QTest::newRow(("numbered list, " + tag).constData()) << u"list_numbered.psd"_s << 0 << size;
    }
}

void tst_TextLayout::largeText()
{
    if (m_zooDir.isEmpty())
        QSKIP("psd-zoo submodule not checked out");
    QFETCH(QString, file);
    QFETCH(int, count);
    QFETCH(double, pixelSize);

    // The widths follow the advances of the document's own face
    ZooInk zoo;
    zooText(file, &zoo);
    if (!zoo.faceProblem.isEmpty())
        QSKIP(qPrintable(zoo.faceProblem));

    QFont face;
    // The rendering with the runs at `pixelSize`, reading `string` if not
    // empty
    auto render = [&](const QString &string) {
        QPsdParser parser;
        QPsdWidgetTreeItemModel model;
        ownFontsModel(QDir(m_zooDir).filePath(file), &parser, &model);
        auto *text = const_cast<QPsdTextLayerItem *>(firstTextLayer(model));
        if (!text)
            return QImage();
        QList<QPsdTextLayerItem::Run> runs = text->runs();
        if (!string.isNull())
            runs.resize(1);
        for (auto &run : runs) {
            run.font.setPointSizeF(pixelSize);
            run.listMarkerFont.setPointSizeF(pixelSize);
            if (!string.isNull())
                run.text = string;
        }
        face = runs.first().font;
        text->setRuns(runs);
        return renderView(&model).convertToFormat(QImage::Format_ARGB32);
    };
    // Where `image` is not `blank`
    auto difference = [](const QImage &image, const QImage &blank) {
        QRect bounds;
        for (int y = 0; y < image.height(); ++y) {
            const QRgb *a = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            const QRgb *b = reinterpret_cast<const QRgb *>(blank.constScanLine(y));
            for (int x = 0; x < image.width(); ++x) {
                if (a[x] != b[x])
                    bounds |= QRect(x, y, 1, 1);
            }
        }
        return bounds;
    };

    if (count == 0) {
        // The marker column alone is wider than the 300 px canvas: there
        // is no ink to look at
        QVERIFY(!render(QString()).isNull());
        return;
    }

    const QImage blank = render(u" "_s);
    const QImage one = render(u"i"_s);
    const QImage many = render(QString(count, u'i'));
    QVERIFY(!blank.isNull());
    QCOMPARE(one.size(), blank.size());
    QCOMPARE(many.size(), blank.size());
    const QRect oneInk = difference(one, blank);
    const QRect manyInk = difference(many, blank);
    QVERIFY2(!oneInk.isEmpty() && !manyInk.isEmpty(), "nothing is drawn");

    // The face as QPsdView sets it, at its own size
    face.setPointSizeF(pixelSize / (QGuiApplication::primaryScreen()->logicalDotsPerInchY() / 72.0));
    face.setHintingPreference(QFont::PreferNoHinting);
    const qreal expected = (count - 1) * QFontMetricsF(face).horizontalAdvance(u'i');
    const qreal measured = manyInk.width() - oneInk.width();
    const QString info = u"%1 at %2 px: %3 x \"i\" is %4 px wider than one, %5 px by QFontMetricsF; ink %6 and %7 of %8 x %9"_s
        .arg(file).arg(pixelSize).arg(count).arg(measured).arg(expected, 0, 'f', 2)
        .arg(describe(oneInk), describe(manyInk)).arg(many.width()).arg(many.height());
    qDebug().noquote() << info;
    // The measure needs both ends of the ink inside the canvas
    QVERIFY2(manyInk.left() > 0 && manyInk.right() < many.width() - 1, qPrintable(info));
    QVERIFY2(expected > pixelSize / 8, qPrintable(info));
    QVERIFY2(qAbs(measured - expected) <= 1.0, qPrintable(info));
}

namespace {

// The ink of a rendering: the darkness of every pixel over white paper,
// summed, in pixels of full ink (the coverage the text put down, as the
// text gamma leaves it)
double inkSum(const QImage &image)
{
    const QImage argb = image.convertToFormat(QImage::Format_ARGB32);
    double sum = 0;
    for (int y = 0; y < argb.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
        for (int x = 0; x < argb.width(); ++x) {
            const int a = qAlpha(line[x]);
            sum += (255 - qGray(line[x])) * a / (255.0 * 255.0);
        }
    }
    return sum;
}

// The pixels of a rendering that are coloured, as those of a colour emoji
// are and those of black text are not
int colouredPixels(const QImage &image)
{
    const QImage argb = image.convertToFormat(QImage::Format_ARGB32);
    int count = 0;
    for (int y = 0; y < argb.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
        for (int x = 0; x < argb.width(); ++x) {
            const QRgb p = line[x];
            if (qAlpha(p) > 128
                && qMax(qMax(qRed(p), qGreen(p)), qBlue(p)) - qMin(qMin(qRed(p), qGreen(p)), qBlue(p)) > 64)
                ++count;
        }
    }
    return count;
}

// The share of the ink of `b` that `a` has elsewhere: the summed difference
// of the gray levels over white, over the ink of `b`
double inkMoved(const QImage &a, const QImage &b)
{
    auto overWhite = [](const QImage &image) {
        QImage out(image.size(), QImage::Format_Grayscale8);
        out.fill(Qt::white);
        QPainter painter(&out);
        painter.drawImage(0, 0, image);
        return out;
    };
    const QImage ga = overWhite(a), gb = overWhite(b);
    qint64 difference = 0, ink = 0;
    for (int y = 0; y < gb.height(); ++y) {
        const uchar *la = ga.constScanLine(y);
        const uchar *lb = gb.constScanLine(y);
        for (int x = 0; x < gb.width(); ++x) {
            difference += qAbs(int(la[x]) - int(lb[x]));
            ink += 255 - lb[x];
        }
    }
    return ink > 0 ? double(difference) / double(ink) : 0.0;
}

// How the runs of a psd-zoo file are changed to reach one of QPsdTextItem's
// drawing paths
enum class StylePath {
    AsAuthored,
    Underline,
    Strikethrough,
    EmojiInRun,   // a colour emoji the run's face lacks: drawn from a fallback face
};

constexpr char32_t GrinningFace = 0x1F600;

// Why the colour emoji the EmojiInRun path adds is not drawn by the face the
// limits were measured with (empty when it is): the run's own face lacks it,
// so the host's fallback for it must be Noto Color Emoji
QString emojiFallbackProblem(const QPsdTextLayerItem::Run &run)
{
    const TextFace::Face need = TextFace::measuredFaces(false).value(u"NotoColorEmoji-SVG"_s);
    return TextFace::fallbackMismatch(run.font, QString::fromUcs4(&GrinningFace, 1), need,
                                      u"U+1F600 in a %1 run"_s.arg(run.originalFontName));
}

void applyPath(StylePath path, QList<QPsdTextLayerItem::Run> &runs)
{
    for (auto &run : runs) {
        if (path == StylePath::Underline)
            run.underline = true;
        else if (path == StylePath::Strikethrough)
            run.strikethrough = true;
    }
    if (path == StylePath::EmojiInRun) {
        // Before the line break the run may end with: on the text's own line
        QString &text = runs.last().text;
        qsizetype at = text.size();
        while (at > 0 && text.at(at - 1) == u'\n')
            --at;
        text.insert(at, u' ' + QString::fromUcs4(&GrinningFace, 1));
    }
}

// A vertical stem edge in one row of an alpha image: the row goes from no
// ink to full ink across one pixel; `pos` is where the edge lies, in pixels
struct StemEdge {
    bool left = true;
    int x = 0;
    int alpha = 0;
    qreal pos = 0;
};

QList<StemEdge> stemEdges(const QList<int> &row)
{
    constexpr int full = 238;
    QList<StemEdge> out;
    for (int x = 1; x + 1 < row.size(); ++x) {
        const int a = row.at(x);
        if (a > 0 && a < 255) {
            if (row.at(x - 1) == 0 && row.at(x + 1) >= full)
                out.append({ true, x, a, x + 1 - a / 255.0 });
            else if (row.at(x + 1) == 0 && row.at(x - 1) >= full)
                out.append({ false, x, a, x + a / 255.0 });
        } else if (a == 255) {
            if (row.at(x - 1) == 0)
                out.append({ true, x, a, qreal(x) });
            if (row.at(x + 1) == 0)
                out.append({ false, x, a, qreal(x + 1) });
        }
    }
    return out;
}

QList<int> alphaRow(const QImage &image, int y)
{
    QList<int> row(image.width());
    const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
    for (int x = 0; x < image.width(); ++x)
        row[x] = qAlpha(line[x]);
    return row;
}

// The vertical stems of `ours` (an edge that keeps its side, its column and
// its level within 3 for 4 rows or more) and, for each, how far
// Photoshop's edge in `photoshop` (the same rows, the nearest edge of the
// same side within a pixel) lies from ours, averaged over the rows (the end
// rows left out from 5 rows on). Returns the mean of that distance over the
// stems; `stems` gets their number.
qreal meanStemEdgeDistance(const QImage &photoshop, const QImage &ours, int *stems)
{
    struct Segment {
        StemEdge first;
        QList<int> rows;
        QList<int> alphas;
        QList<qreal> positions;
    };
    QList<Segment> segments;
    QHash<QPair<bool, int>, int> open;
    for (int y = 0; y < ours.height(); ++y) {
        QHash<QPair<bool, int>, int> current;
        for (const StemEdge &e : stemEdges(alphaRow(ours, y))) {
            const QPair<bool, int> key(e.left, e.x);
            int index = open.value(key, -1);
            if (index >= 0 && qAbs(segments.at(index).alphas.last() - e.alpha) <= 3
                && segments.at(index).rows.last() == y - 1) {
                segments[index].rows.append(y);
                segments[index].alphas.append(e.alpha);
                segments[index].positions.append(e.pos);
            } else {
                segments.append({ e, { y }, { e.alpha }, { e.pos } });
                index = segments.size() - 1;
            }
            current.insert(key, index);
        }
        open = current;
    }
    qreal sum = 0;
    *stems = 0;
    for (const Segment &segment : std::as_const(segments)) {
        if (segment.rows.size() < 4)
            continue;
        QList<int> rows = segment.rows;
        if (rows.size() >= 5)
            rows = rows.mid(1, rows.size() - 2);
        qreal ourEdge = 0;
        for (const qreal pos : segment.positions)
            ourEdge += pos;
        ourEdge /= segment.positions.size();
        qreal theirs = 0;
        int found = 0;
        for (const int y : std::as_const(rows)) {
            const StemEdge *best = nullptr;
            const QList<StemEdge> edges = stemEdges(alphaRow(photoshop, y));
            for (const StemEdge &e : edges) {
                if (e.left == segment.first.left && qAbs(e.pos - ourEdge) < 1
                    && (!best || qAbs(e.pos - ourEdge) < qAbs(best->pos - ourEdge)))
                    best = &e;
            }
            if (best) {
                theirs += best->pos;
                ++found;
            }
        }
        if (found < qMax(2, int(rows.size()) / 2))
            continue;
        sum += qAbs(theirs / found - ourEdge);
        ++*stems;
    }
    return *stems > 0 ? sum / *stems : 0;
}

} // namespace

// Renders the psd-zoo text file `file` with its first text layer changed:
// drawn with the anti-aliasing method `antiAlias` (the four-character code of
// the text descriptor's AntA enum: "AnSm" Smooth, "AnSt" Strong; empty: as
// authored) and with its runs passed through `tweak`. QPsdTextLayerItem has
// no setter for the method, so the code is replaced in a copy of the file,
// which must be authored with a four-character one (Crisp, as all psd-zoo
// text files used here are). Such a copy is no Photoshop file any more: its
// Image Data is that of the original and is not looked at.
//
// The patched copy is for code-path guards only: it shows that a path of
// QPsdTextItem reacts to the method, by comparing QPsdView with itself.
// The patched data is not a Photoshop file, and no score, floor or
// composite may ever be drawn from it; the files' Photoshop pixels are
// only those of the unpatched originals. Do not extend the technique to
// other fields.
void tst_TextLayout::styledText(const QString &file, const QByteArray &antiAlias, QImage *out,
                                QString *faceProblem,
                                const std::function<void(QPsdTextLayerItem *, QList<QPsdTextLayerItem::Run> &)> &tweak) const
{
    QString path = QDir(m_zooDir).filePath(file);
    QVERIFY2(QFile::exists(path), qPrintable(path));

    QTemporaryDir dir;
    if (!antiAlias.isEmpty()) {
        QVERIFY(dir.isValid());
        QCOMPARE(antiAlias.size(), 4);
        QFile source(path);
        QVERIFY(source.open(QIODevice::ReadOnly));
        QByteArray data = source.readAll();
        // 'AntA' 'enum', the type ('Annt', with its zero length before it),
        // then the value: a zero length and the four-character code
        const QByteArray key("AntAenum\0\0\0\0Annt\0\0\0\0", 20);
        const qsizetype at = data.indexOf(key);
        QVERIFY2(at >= 0, qPrintable(file));
        QCOMPARE(data.indexOf(key, at + 1), -1);
        QCOMPARE(data.mid(at + key.size(), 4), QByteArray("AnCr"));
        data.replace(at + key.size(), 4, antiAlias);
        path = dir.filePath(QFileInfo(file).fileName());
        QFile copy(path);
        QVERIFY(copy.open(QIODevice::WriteOnly));
        QCOMPARE(copy.write(data), data.size());
    }

    // The document's own fonts, not the pinned test font
    QPsdParser parser;
    QPsdWidgetTreeItemModel model;
    ownFontsModel(path, &parser, &model);
    auto *text = const_cast<QPsdTextLayerItem *>(firstTextLayer(model));
    QVERIFY2(text, qPrintable(file));
    if (antiAlias == "AnSt")
        QCOMPARE(text->antiAliasMethod(), QPsdTextLayerItem::AntiAliasMethod::Strong);
    else if (antiAlias == "AnSm")
        QCOMPARE(text->antiAliasMethod(), QPsdTextLayerItem::AntiAliasMethod::Smooth);
    QList<QPsdTextLayerItem::Run> runs = text->runs();
    QVERIFY(!runs.isEmpty());
    // The limits were measured with the documents' own faces (Roboto; Noto
    // Color Emoji for text/emoji)
    *faceProblem = TextFace::modelMismatch(model, TextFace::measuredFaces(false));
    if (tweak) {
        tweak(text, runs);
        text->setRuns(runs);
    }
    *out = renderView(&model).convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!out->isNull());
}

// Guard: the dilation of the "Strong" anti-aliasing method and of faux bold
// reaches every path of QPsdTextItem that draws text, not point text alone.
// The measure is the ink (inkSum) of one and the same text drawn Strong, and
// drawn with faux bold, over its ink drawn Smooth without faux bold (Smooth
// places the glyphs like Strong does). Two renderings of QPsdView are
// compared, never a made-up expectation: Photoshop's own Strong and faux
// bold are in psd-zoo as point text only (text/anti_alias_strong, faux_bold,
// bold; tst_fauxbold and the similarity measurement hold those).
// This is a code-path guard, every row of it: its limits are QPsdView's
// own, not Photoshop's, and say nothing about how close it comes to
// Photoshop's pixels.
//
// Measured with Roboto (fonts-roboto) by this test, before (run on
// 2cdd2a737) / with QPsdTextItem's GlyphStyle deciding the dilation for
// all paths:
//                               Strong          faux bold
//   point text (36 px)          1.095 / 1.095   1.376 / 1.376
//   paragraph text (16 px)      1.000 / 1.222   1.000 / 1.393
//   justified paragraph (14 px) 1.000 / 1.266   1.000 / 1.415
//   underline (36 px)           1.000 / 1.072   1.435 / 1.297
//   strike-out (30 px)          1.000 / 1.099   1.487 / 1.329
//   paragraph, underlined       1.000 / 1.163   1.451 / 1.305
//   rotated (30 px)             1.077 / 1.077   1.243 / 1.243
//   vertical (24 px)            1.137 / 1.137   1.386 / 1.386
//   vertical, underlined        1.000 / 1.113   1.474 / 1.329
//   emoji in the run (36 px)    0.761 / 1.066   0.957 / 1.261
//   paragraph, emoji in the run 1.000 / 1.216   1.000 / 1.383
// Audit (b98c2d04): every number of the "with" column above reproduces with
// this test as it stands (the qDebug line of each row). The "before" column
// is the code of 2cdd2a737 and was not re-run: unverified. Both columns are
// QPsdView against QPsdView, so none of them says that Photoshop's dilation
// is 1.095 or 1.376 of the ink: StrongAntiAliasStroke and
// FauxBoldStrokeFactor are audited against Photoshop's pixels in
// qpsdtextitem.cpp (scripts/measure_text_glyphs.py stroke and fauxbold).
// Before, paragraph text was not dilated at all, decorated runs took the
// real bold face for faux bold (heavier, and it thickens the bar too) and no
// Strong, and a run with a colour emoji lost the emoji when dilated. The
// fixed amount of Strong (StrongAntiAliasStroke, measured at 36 px) weighs
// more on small text. Since faux bold grows the glyphs half as much
// vertically as sideways (FauxBoldVerticalGrowth, measured at 8eecbdd0) its
// column reads, row by row: 1.303, 1.328, 1.350, 1.251, 1.267, 1.258, 1.194,
// 1.313, 1.269, 1.210, 1.320, all inside the limits, which were not changed.
// The limits sit between the two columns where they
// differ; the three rows that did not change (point text, rotated,
// vertical) hold what was there. Rotated point text is excluded from the
// outline fill on purpose (rotatedTextExcluded): its row is what it had,
// the dilated outlines of its own-size layout off the grid.
void tst_TextLayout::glyphStyle_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<StylePath>("path");
    QTest::addColumn<double>("minStrong");
    QTest::addColumn<double>("maxStrong");
    QTest::addColumn<double>("minFauxBold");
    QTest::addColumn<double>("maxFauxBold");

    QTest::newRow("point text") << u"anti_alias_crisp.psd"_s << StylePath::AsAuthored
                                << 1.05 << 1.15 << 1.25 << 1.50;
    QTest::newRow("paragraph text") << u"paragraph_box.psd"_s << StylePath::AsAuthored
                                    << 1.10 << 1.35 << 1.20 << 1.55;
    QTest::newRow("justified paragraph") << u"align_justify.psd"_s << StylePath::AsAuthored
                                         << 1.10 << 1.40 << 1.20 << 1.60;
    QTest::newRow("underline") << u"underline.psd"_s << StylePath::AsAuthored
                               << 1.035 << 1.15 << 1.15 << 1.37;
    QTest::newRow("strike-out") << u"strikethrough.psd"_s << StylePath::AsAuthored
                                << 1.05 << 1.16 << 1.15 << 1.40;
    QTest::newRow("paragraph, underlined") << u"paragraph_box.psd"_s << StylePath::Underline
                                           << 1.08 << 1.30 << 1.15 << 1.38;
    QTest::newRow("rotated") << u"rotated.psd"_s << StylePath::AsAuthored
                             << 1.04 << 1.15 << 1.12 << 1.40;
    QTest::newRow("vertical") << u"vertical.psd"_s << StylePath::AsAuthored
                              << 1.06 << 1.22 << 1.20 << 1.55;
    QTest::newRow("vertical, underlined") << u"vertical.psd"_s << StylePath::Underline
                                          << 1.05 << 1.20 << 1.15 << 1.40;
    QTest::newRow("emoji in the run") << u"anti_alias_crisp.psd"_s << StylePath::EmojiInRun
                                      << 1.03 << 1.12 << 1.12 << 1.40;
    QTest::newRow("paragraph, emoji in the run") << u"paragraph_box.psd"_s << StylePath::EmojiInRun
                                                 << 1.10 << 1.35 << 1.20 << 1.55;
}

void tst_TextLayout::glyphStyle()
{
    if (m_zooDir.isEmpty())
        QSKIP("psd-zoo submodule not checked out");
    QFETCH(QString, file);
    QFETCH(StylePath, path);
    QFETCH(double, minStrong);
    QFETCH(double, maxStrong);
    QFETCH(double, minFauxBold);
    QFETCH(double, maxFauxBold);

    QImage plain, strong, fauxBold;
    QString problem;
    styledText(file, "AnSm", &plain, &problem, [&](QPsdTextLayerItem *, QList<QPsdTextLayerItem::Run> &runs) {
        if (path == StylePath::EmojiInRun && problem.isEmpty())
            problem = emojiFallbackProblem(runs.last());
        applyPath(path, runs);
    });
    if (QTest::currentTestFailed())
        return;
    if (!problem.isEmpty())
        QSKIP(qPrintable(problem));
    styledText(file, "AnSt", &strong, &problem, [&](QPsdTextLayerItem *, QList<QPsdTextLayerItem::Run> &runs) {
        applyPath(path, runs);
    });
    if (QTest::currentTestFailed())
        return;
    styledText(file, "AnSm", &fauxBold, &problem, [&](QPsdTextLayerItem *, QList<QPsdTextLayerItem::Run> &runs) {
        applyPath(path, runs);
        for (auto &run : runs)
            run.fauxBold = true;
    });
    if (QTest::currentTestFailed())
        return;
    // The face check above makes sure Noto Color Emoji draws it
    if (path == StylePath::EmojiInRun)
        QVERIFY2(colouredPixels(plain) > 0, "Noto Color Emoji drew no coloured pixel for U+1F600");

    const double plainInk = inkSum(plain);
    QVERIFY(plainInk > 100);
    const double strongRatio = inkSum(strong) / plainInk;
    const double fauxBoldRatio = inkSum(fauxBold) / plainInk;
    const QString info = u"%1: ink %2; Strong %3 of it (%4 to %5), faux bold %6 of it (%7 to %8)"_s
        .arg(file).arg(plainInk, 0, 'f', 1)
        .arg(strongRatio, 0, 'f', 3).arg(minStrong).arg(maxStrong)
        .arg(fauxBoldRatio, 0, 'f', 3).arg(minFauxBold).arg(maxFauxBold);
    qDebug().noquote() << info;
    QVERIFY2(strongRatio >= minStrong && strongRatio <= maxStrong, qPrintable(info));
    QVERIFY2(fauxBoldRatio >= minFauxBold && fauxBoldRatio <= maxFauxBold, qPrintable(info));
}

// Guard: a colour bitmap emoji has no outline to dilate, and is drawn as it
// is whatever the anti-aliasing method and the faux styles of its run say.
// psd-zoo has colour emoji with the Crisp method and without faux bold only
// (text/emoji), so what Photoshop does to them under Strong or faux bold is
// not known; QPsdView used to drop them: a run set in the emoji face drew
// nothing with faux bold, and an emoji that a run of another face fell back
// for disappeared with Strong and with faux bold. The coloured pixels of the
// rendering are the emoji's (the text is black).
// This is a code-path guard: it compares QPsdView with itself, and its
// limits are QPsdView's own, not Photoshop's.
// Measured with Noto Color Emoji by this test, coloured pixels plain /
// Strong / faux bold, before (run on 2cdd2a737) and with the fix:
//   emoji face run (text/emoji, 36 px)  3227 / 3227 / 0     3227 / 3227 / 3227
//   emoji in a Roboto run (36 px)       718 / 0 / 0         718 / 718 / 718
//   the same in paragraph text (16 px)  150 / 150 / 150     150 / 150 / 150
void tst_TextLayout::emojiKeepsColour_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<StylePath>("path");

    QTest::newRow("emoji face run") << u"emoji.psd"_s << StylePath::AsAuthored;
    QTest::newRow("emoji in the run") << u"anti_alias_crisp.psd"_s << StylePath::EmojiInRun;
    QTest::newRow("paragraph, emoji in the run") << u"paragraph_box.psd"_s << StylePath::EmojiInRun;
}

void tst_TextLayout::emojiKeepsColour()
{
    if (m_zooDir.isEmpty())
        QSKIP("psd-zoo submodule not checked out");
    QFETCH(QString, file);
    QFETCH(StylePath, path);

    QImage plain, strong, fauxBold;
    QString problem;
    QString emojiProblem;
    auto tweak = [&](bool bold) {
        return [=, &emojiProblem](QPsdTextLayerItem *, QList<QPsdTextLayerItem::Run> &runs) {
            if (path == StylePath::EmojiInRun && emojiProblem.isEmpty())
                emojiProblem = emojiFallbackProblem(runs.last());
            applyPath(path, runs);
            for (auto &run : runs)
                run.fauxBold = bold;
        };
    };
    styledText(file, "AnSm", &plain, &problem, tweak(false));
    if (QTest::currentTestFailed())
        return;
    // text/emoji is set in the emoji face itself, the others in Roboto with
    // the emoji drawn by the host's fallback: both must be Noto Color Emoji,
    // the face the numbers were measured with
    if (!problem.isEmpty())
        QSKIP(qPrintable(problem));
    if (!emojiProblem.isEmpty())
        QSKIP(qPrintable(emojiProblem));
    const int plainColour = colouredPixels(plain);
    QVERIFY2(plainColour > 0, "Noto Color Emoji drew no coloured pixel");
    styledText(file, "AnSt", &strong, &problem, tweak(false));
    if (QTest::currentTestFailed())
        return;
    styledText(file, "AnSm", &fauxBold, &problem, tweak(true));
    if (QTest::currentTestFailed())
        return;

    const int strongColour = colouredPixels(strong);
    const int fauxBoldColour = colouredPixels(fauxBold);
    const QString info = u"%1: coloured pixels %2, Strong %3, faux bold %4"_s
        .arg(file).arg(plainColour).arg(strongColour).arg(fauxBoldColour);
    qDebug().noquote() << info;
    // The same glyphs, neither dropped nor dilated; a line of other
    // advances may clip or wrap them elsewhere, hence not to the pixel
    QVERIFY2(qAbs(strongColour - plainColour) <= 0.05 * plainColour, qPrintable(info));
    QVERIFY2(qAbs(fauxBoldColour - plainColour) <= 0.05 * plainColour, qPrintable(info));
}

// Guard: the marker of a numbered list is text of its layer and is dilated
// with it under the Strong method (psd-zoo has lists with the Sharp method
// only, so this follows from the method being the layer's, not from a
// Photoshop list). The first paragraph of the file is made a list item with
// the marker "1." set 40 px before its text; the marker's ink is what is
// left of that gap.
// This is a code-path guard: it compares QPsdView with itself, and its
// limits are QPsdView's own, not Photoshop's.
// Measured with Roboto by this test, the marker's ink Strong over Smooth,
// before (run on 2cdd2a737) / with the fix: point text (24 px)
// 1.000 / 1.162, paragraph text (16 px) 1.000 / 1.274.
void tst_TextLayout::listMarkerStrong_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("minStrong");
    QTest::addColumn<double>("maxStrong");

    QTest::newRow("point text") << u"multiline.psd"_s << 1.05 << 1.25;
    QTest::newRow("paragraph text") << u"paragraph_box.psd"_s << 1.08 << 1.35;
}

void tst_TextLayout::listMarkerStrong()
{
    if (m_zooDir.isEmpty())
        QSKIP("psd-zoo submodule not checked out");
    QFETCH(QString, file);
    QFETCH(double, minStrong);
    QFETCH(double, maxStrong);

    constexpr int gap = 40;
    auto numbered = [](QPsdTextLayerItem *, QList<QPsdTextLayerItem::Run> &runs) {
        auto &run = runs.first();
        run.listMarker = u"1."_s;
        run.listMarkerFont = run.font;
        run.listId = 1;
        run.listLevel = 0;
        run.listBullet = false;
        run.listGap = gap;
    };
    // The ink before the first run of at least gap / 2 columns without any
    auto markerInk = [](const QImage &image) {
        QList<double> columns(image.width(), 0.0);
        for (int y = 0; y < image.height(); ++y) {
            const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            for (int x = 0; x < image.width(); ++x)
                columns[x] += (255 - qGray(line[x])) * qAlpha(line[x]) / (255.0 * 255.0);
        }
        double ink = 0;
        int empty = 0;
        for (int x = 0; x < image.width(); ++x) {
            if (columns.at(x) > 0.01) {
                ink += columns.at(x);
                empty = 0;
            } else if (ink > 0 && ++empty >= gap / 2) {
                return ink;
            }
        }
        return 0.0; // no gap: no marker column to tell from the text
    };

    QImage plain, strong;
    QString problem;
    styledText(file, "AnSm", &plain, &problem, numbered);
    if (QTest::currentTestFailed())
        return;
    if (!problem.isEmpty())
        QSKIP(qPrintable(problem));
    styledText(file, "AnSt", &strong, &problem, numbered);
    if (QTest::currentTestFailed())
        return;

    const double plainInk = markerInk(plain);
    const double strongInk = markerInk(strong);
    const QString info = u"%1: ink of the marker \"1.\" %2, Strong %3 (%4 of it, %5 to %6)"_s
        .arg(file).arg(plainInk, 0, 'f', 1).arg(strongInk, 0, 'f', 1)
        .arg(plainInk > 0 ? strongInk / plainInk : 0.0, 0, 'f', 3).arg(minStrong).arg(maxStrong);
    qDebug().noquote() << info;
    QVERIFY2(plainInk > 5, qPrintable(info));
    const double ratio = strongInk / plainInk;
    QVERIFY2(ratio >= minStrong && ratio <= maxStrong, qPrintable(info));
}

// Guard: Photoshop's "Sharp" anti-aliasing dilates text below 24 px
// (SharpSmallTextStroke in qpsdtextitem.cpp). Against Photoshop's pixels
// only: the text layer's own alpha (its coverage as Photoshop wrote it)
// against the alpha of QPsdView's drawing of that layer alone, and the ink
// of the Image Data against that of QPsdView's whole rendering, both with
// the composite fallbacks off. Every Sharp layer of psd-zoo at 18 and 20 px
// is a row, with controls at 24 and 36 px, which the rule leaves alone.
// Measured with Roboto 2.138 and Liberation Serif 2.100 (the bullets) by
// this test, Photoshop's ink over QPsdView's, layer alpha / Image Data,
// before the rule (4b0c18a0) -> with it:
//   list_bullet_paragraph_box (18 px)    1.075 / 1.078 -> 1.021 / 1.016
//   list_numbered_paragraph_box (18 px)  1.077 / 1.079 -> 1.021 / 1.015
//   list_bullet_three_tiers (20 px)      1.055 / 1.055 -> 1.007 / 1.003
//   list_mixed_with_plain (20 px)        1.053 / 1.050 -> 1.002 / 0.993
//   list_nested (20 px)                  1.055 / 1.056 -> 1.007 / 1.005
//   list_numbered_long (20 px)           1.072 / 1.074 -> 1.020 / 1.016
//   list_numbered_nested_alpha (20 px)   1.054 / 1.052 -> 1.001 / 0.994
//   list_bullet (24 px)                  0.993 / 0.995 -> the same
//   list_numbered (24 px)                0.994 / 0.994 -> the same
//   anti_alias_sharp (36 px)             0.990 / 0.990 -> the same
// Both ratios must lie within 3 % of 1.
void tst_TextLayout::sharpSmallTextInk_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<qreal>("size");

    QTest::newRow("18 px bullets in a box") << u"list_bullet_paragraph_box.psd"_s << 18.0;
    QTest::newRow("18 px numbers in a box") << u"list_numbered_paragraph_box.psd"_s << 18.0;
    QTest::newRow("20 px three tiers") << u"list_bullet_three_tiers.psd"_s << 20.0;
    QTest::newRow("20 px mixed with plain") << u"list_mixed_with_plain.psd"_s << 20.0;
    QTest::newRow("20 px nested") << u"list_nested.psd"_s << 20.0;
    QTest::newRow("20 px numbered, long") << u"list_numbered_long.psd"_s << 20.0;
    QTest::newRow("20 px numbered, nested alpha") << u"list_numbered_nested_alpha.psd"_s << 20.0;
    QTest::newRow("24 px bullets") << u"list_bullet.psd"_s << 24.0;
    QTest::newRow("24 px numbered") << u"list_numbered.psd"_s << 24.0;
    QTest::newRow("36 px point text") << u"anti_alias_sharp.psd"_s << 36.0;
}

void tst_TextLayout::sharpSmallTextInk()
{
    if (m_zooDir.isEmpty())
        QSKIP("psd-zoo submodule not checked out");
    QFETCH(QString, file);
    QFETCH(qreal, size);

    const QString path = QDir(m_zooDir).filePath(file);
    QVERIFY2(QFile::exists(path), qPrintable(path));
    QPsdParser parser;
    QPsdWidgetTreeItemModel model;
    ownFontsModel(path, &parser, &model);
    QPSD_REQUIRE_FACES(TextFace::modelMismatch(model, TextFace::measuredFaces(true)));

    const auto *text = firstTextLayer(model);
    QVERIFY2(text, qPrintable(file));
    QCOMPARE(text->antiAliasMethod(), QPsdTextLayerItem::AntiAliasMethod::Sharp);

    // Photoshop's coverage: the layer's own alpha
    const QImage layerImage = text->image().convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!layerImage.isNull());
    double photoshopCoverage = 0;
    for (int y = 0; y < layerImage.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(layerImage.constScanLine(y));
        for (int x = 0; x < layerImage.width(); ++x)
            photoshopCoverage += qAlpha(line[x]) / 255.0;
    }
    const QImage composite = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                        parser.colorModeData(), parser.iccProfile());
    QVERIFY(!composite.isNull());

    const QSize canvasSize = model.size();
    QPsdView view;
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvasSize.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvasSize);
    auto *scene = qobject_cast<QPsdScene *>(view.scene());
    QVERIFY(scene);
    // Layers only: never the composite the rendering is compared with
    scene->setCompositeFallbackEnabled(false);
    view.setModel(&model);
    auto renderScene = [&] {
        QImage image(canvasSize, QImage::Format_ARGB32);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        view.render(&painter);
        return image;
    };
    const QImage whole = renderScene();
    QCOMPARE(whole.size(), composite.size());

    // The text layer alone: every other layer hidden
    QPsdAbstractItem *textItem = nullptr;
    QList<QPsdAbstractItem *> leaves;
    for (auto *graphicsItem : scene->items()) {
        auto *item = static_cast<QPsdAbstractItem *>(graphicsItem);
        if (item->abstractLayer() == text)
            textItem = item;
        else if (item->childItems().isEmpty())
            leaves.append(item);
    }
    QVERIFY(textItem);
    for (auto *item : leaves)
        item->setVisible(false);
    const QImage alone = renderScene();
    double ourCoverage = 0;
    for (int y = 0; y < alone.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(alone.constScanLine(y));
        for (int x = 0; x < alone.width(); ++x)
            ourCoverage += qAlpha(line[x]) / 255.0;
    }
    QVERIFY(ourCoverage > 100);

    const double layerRatio = photoshopCoverage / ourCoverage;
    const double imageDataRatio = inkSum(composite) / inkSum(whole);
    const QString info = u"%1 (%2 px Sharp): Photoshop's ink over QPsdView's, layer alpha %3 (%4 / %5), Image Data %6"_s
        .arg(file).arg(size).arg(layerRatio, 0, 'f', 3).arg(photoshopCoverage, 0, 'f', 1)
        .arg(ourCoverage, 0, 'f', 1).arg(imageDataRatio, 0, 'f', 3);
    qDebug().noquote() << info;
    QVERIFY2(qAbs(layerRatio - 1) <= 0.03, qPrintable(info));
    QVERIFY2(qAbs(imageDataRatio - 1) <= 0.03, qPrintable(info));
}

// Guard: Photoshop's "Crisp" anti-aliasing puts the vertical edges of the
// glyphs on quarter pixels (CrispOutlineXGrid in qpsdtextitem.cpp). Against
// Photoshop's pixels only: the text layer's own alpha against the alpha of
// QPsdView's drawing of that layer alone, composite fallbacks off. A stem
// is an edge of QPsdView's drawing that stays in one column for 4 rows or
// more (meanStemEdgeDistance()); the measure is how far Photoshop's edge
// lies from it, averaged over the stems of the layer. Rows: sizes 12 to
// 100 px, Roboto Regular and Bold, and horizontally scaled text. Measured
// with Roboto 2.138 by this test, mean distance in px, before the rule
// (a203152e) -> with it:
//   long_content (12 px)                 0.067 -> 0.005
//   justify_all (14 px)                  0.057 -> 0.008
//   paragraph_box (16 px)                0.049 -> 0.018
//   complex_layout Title (20 px Bold)    0.071 -> 0.014
//   mixed_fonts Bold (24 px Bold)        0.051 -> 0.013
//   single_text_layer (24 px)            0.063 -> 0.015
//   mixed_text_shape_raster (28 px Bold) 0.045 -> 0.018
//   small_caps (36 px)                   0.073 -> 0.027
//   horizontal_scale (36 px)             0.074 -> 0.024
//   portrait (48 px)                     0.075 -> 0.019
//   large canvas (72 px)                 0.065 -> 0.028
//   high_resolution (100 px)             0.075 -> 0.028
// The distance must stay below 0.035 px.
void tst_TextLayout::crispStemEdges_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");

    QTest::newRow("12 px") << u"long_content.psd"_s << QString();
    QTest::newRow("14 px") << u"justify_all.psd"_s << QString();
    QTest::newRow("16 px") << u"paragraph_box.psd"_s << QString();
    QTest::newRow("20 px Bold") << u"../misc/complex_layout.psd"_s << u"Title"_s;
    QTest::newRow("24 px Bold") << u"mixed_fonts.psd"_s << u"Bold"_s;
    QTest::newRow("24 px") << u"single_text_layer.psd"_s << QString();
    QTest::newRow("28 px Bold") << u"../misc/mixed_text_shape_raster.psd"_s << QString();
    QTest::newRow("36 px small caps") << u"small_caps.psd"_s << QString();
    QTest::newRow("36 px horizontal scale") << u"horizontal_scale.psd"_s << QString();
    QTest::newRow("48 px") << u"../canvas/portrait.psd"_s << QString();
    QTest::newRow("72 px") << u"../canvas/large.psd"_s << QString();
    QTest::newRow("100 px") << u"../document/high_resolution.psd"_s << QString();
}

void tst_TextLayout::crispStemEdges()
{
    checkStemEdges(QPsdTextLayerItem::AntiAliasMethod::Crisp, 0.035);
}

// Guard: Photoshop's "Sharp" anti-aliasing puts the vertical edges of the
// glyph outlines on quarter pixels as well, before its dilation of small
// text (SharpOutlineXGridFrom in qpsdtextitem.cpp). Measured as
// crispStemEdges, on Sharp layers of 18 to 36 px, Roboto Regular and Bold,
// one with three faces. Measured with Roboto 2.138 by this test, mean
// distance in px, before the rule (9e8c6390) -> with it, and the limit:
//   list_bullet_paragraph_box (18 px)          0.068 -> 0.018   0.045
//   list_numbered_paragraph_box (18 px)        0.064 -> 0.021   0.045
//   list_nested (20 px)                        0.084 -> 0.034   0.045
//   list_numbered_long (20 px)                 0.074 -> 0.015   0.045
//   list_bullet (24 px)                        0.066 -> 0.016   0.035
//   list_numbered (24 px)                      0.071 -> 0.027   0.035
//   list_bullet_bold_font (24 px Bold)         0.053 -> 0.019   0.035
//   list_numbered_mixed_fonts (24 px, 3 faces) 0.059 -> 0.022   0.035
//   anti_alias_sharp (36 px)                   0.034 -> 0.023   0.030
// Below 24 px the limit is wider: what remains there is mostly the
// dilation (SharpSmallTextStroke gives 0.04 px a side where Photoshop's
// levels say 0.06), which the rule does not touch.
void tst_TextLayout::sharpStemEdges_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<qreal>("limit");

    QTest::newRow("18 px bullets") << u"list_bullet_paragraph_box.psd"_s << QString() << 0.045;
    QTest::newRow("18 px numbers") << u"list_numbered_paragraph_box.psd"_s << QString() << 0.045;
    QTest::newRow("20 px nested") << u"list_nested.psd"_s << QString() << 0.045;
    QTest::newRow("20 px numbers") << u"list_numbered_long.psd"_s << QString() << 0.045;
    QTest::newRow("24 px bullets") << u"list_bullet.psd"_s << QString() << 0.035;
    QTest::newRow("24 px numbers") << u"list_numbered.psd"_s << QString() << 0.035;
    QTest::newRow("24 px Bold") << u"list_bullet_bold_font.psd"_s << QString() << 0.035;
    QTest::newRow("24 px three faces") << u"list_numbered_mixed_fonts.psd"_s << QString() << 0.035;
    QTest::newRow("36 px") << u"anti_alias_sharp.psd"_s << QString() << 0.030;
}

void tst_TextLayout::sharpStemEdges()
{
    QFETCH(qreal, limit);
    checkStemEdges(QPsdTextLayerItem::AntiAliasMethod::Sharp, limit);
}

// The body of crispStemEdges and sharpStemEdges: the layer `layer` (the
// first text layer if empty) of `file`, drawn with `method`, has at least 5
// stems, whose edges lie less than `limit` px from Photoshop's on average
void tst_TextLayout::checkStemEdges(QPsdTextLayerItem::AntiAliasMethod method, qreal limit) const
{
    if (m_zooDir.isEmpty())
        QSKIP("psd-zoo submodule not checked out");
    QFETCH(QString, file);
    QFETCH(QString, layer);

    const QString path = QDir(m_zooDir).filePath(file);
    QVERIFY2(QFile::exists(path), qPrintable(path));
    QPsdParser parser;
    QPsdWidgetTreeItemModel model;
    ownFontsModel(path, &parser, &model);
    QPSD_REQUIRE_FACES(TextFace::modelMismatch(model, TextFace::measuredFaces(true)));

    const std::function<const QPsdTextLayerItem *(const QModelIndex &)> find =
        [&](const QModelIndex &parent) -> const QPsdTextLayerItem * {
        for (int row = 0; row < model.rowCount(parent); ++row) {
            const QModelIndex index = model.index(row, 0, parent);
            const auto *item = model.layerItem(index);
            if (item && item->type() == QPsdAbstractLayerItem::Text
                && (layer.isEmpty() || item->name() == layer))
                return static_cast<const QPsdTextLayerItem *>(item);
            if (const auto *child = find(index))
                return child;
        }
        return nullptr;
    };
    const auto *text = find({});
    QVERIFY2(text, qPrintable(file));
    QCOMPARE(text->antiAliasMethod(), method);

    // Photoshop's coverage: the layer's own alpha
    const QImage photoshop = text->image().convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!photoshop.isNull());

    const QSize canvasSize = model.size();
    QPsdView view;
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvasSize.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvasSize);
    auto *scene = qobject_cast<QPsdScene *>(view.scene());
    QVERIFY(scene);
    // Layers only: never the composite
    scene->setCompositeFallbackEnabled(false);
    view.setModel(&model);
    // The text layer alone: every other layer hidden
    bool found = false;
    for (auto *graphicsItem : scene->items()) {
        auto *item = static_cast<QPsdAbstractItem *>(graphicsItem);
        if (item->abstractLayer() == text)
            found = true;
        else if (item->childItems().isEmpty())
            item->setVisible(false);
    }
    QVERIFY(found);
    QImage alone(canvasSize, QImage::Format_ARGB32);
    alone.fill(Qt::transparent);
    {
        QPainter painter(&alone);
        view.render(&painter);
    }
    const QImage ours = alone.copy(text->rect());
    QCOMPARE(ours.size(), photoshop.size());

    int stems = 0;
    const qreal distance = meanStemEdgeDistance(photoshop, ours, &stems);
    const QString info = u"%1 %2: Photoshop's vertical stem edges lie %3 px from QPsdView's on average (%4 stems)"_s
        .arg(file, layer).arg(distance, 0, 'f', 3).arg(stems);
    qDebug().noquote() << info;
    QVERIFY2(stems >= 5, qPrintable(info));
    QVERIFY2(distance < limit, qPrintable(info));
}

// Guard: Photoshop's "Crisp" anti-aliasing writes the coverage of the glyph
// outlines in 16 levels, the multiples of 17 (crispCoverageLevel() and
// CrispCoverageLevelsUpTo in qpsdtextitem.cpp). Against Photoshop's pixels
// only: the text layer's own alpha against the alpha of QPsdView's drawing
// of that layer alone, composite fallbacks off. Over the pixels of the
// layer that QPsdView covers partly: the share equal to Photoshop's, and
// the share on one of the 16 levels; and the mean difference over the
// pixels either drawing inks. Rows: upright Crisp text of 8 to 100 px,
// Roboto Regular and Bold, faux italic; and three layers the levels leave
// alone: Crisp at 200 px (Photoshop writes 17 levels there), Crisp faux
// bold and Sharp. Measured with Roboto 2.138 by this test, equal to
// Photoshop's / mean difference, before the levels (72f907eb) -> with them:
//   small_font (8 px)                    2.0 % / 10.18 -> 49.1 % /  9.84
//   long_content (12 px)                 2.3 % /  9.23 -> 54.8 % /  8.10
//   justify_all (14 px)                  0.8 % /  9.15 -> 55.3 % /  7.91
//   paragraph_box (16 px)                1.6 % /  8.52 -> 53.5 % /  7.39
//   complex_layout Title (20 px Bold)    1.2 % /  6.12 -> 50.5 % /  5.49
//   mixed_fonts Bold (24 px Bold)        0.8 % /  5.49 -> 44.8 % /  4.79
//   single_text_layer (24 px)            3.0 % /  5.72 -> 63.6 % /  4.52
//   mixed_text_shape_raster (28 px Bold) 2.2 % /  4.27 -> 58.4 % /  3.47
//   faux_italic (30 px)                  2.5 % /  6.32 -> 46.2 % /  6.14
//   anti_alias_crisp (36 px)             2.2 % /  5.57 -> 57.1 % /  4.60
//   portrait (48 px)                     2.0 % /  4.24 -> 55.3 % /  3.42
//   large_font (72 px)                   1.7 % /  2.99 -> 45.9 % /  2.59
//   high_resolution (100 px)             1.6 % /    -  -> 39.2 % /    -
//   resolution_600dpi (200 px)           4.0 % / 193.98   the same
//   faux_bold (30 px faux bold)          0.1 % / 13.31    the same
//   anti_alias_sharp (36 px Sharp)       2.2 % /  5.80    the same
// (high_resolution: QPsdView draws "300" of "300 DPI" only, so its mean
// difference says nothing about the levels and is not checked.) With the
// levels every partly covered pixel is on one of them and at least 30 %
// equal Photoshop's; the layers left alone keep QPsdView's coverage (under
// 20 % on the levels, as many as chance gives, and under 10 % equal).
void tst_TextLayout::crispAlphaLevels_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<bool>("levels");
    QTest::addColumn<qreal>("maxMeanDifference"); // 0: not checked

    QTest::newRow("8 px") << u"small_font.psd"_s << QString() << true << 10.0;
    QTest::newRow("12 px") << u"long_content.psd"_s << QString() << true << 8.6;
    QTest::newRow("14 px") << u"justify_all.psd"_s << QString() << true << 8.5;
    QTest::newRow("16 px") << u"paragraph_box.psd"_s << QString() << true << 7.9;
    QTest::newRow("20 px Bold") << u"../misc/complex_layout.psd"_s << u"Title"_s << true << 5.8;
    QTest::newRow("24 px Bold") << u"mixed_fonts.psd"_s << u"Bold"_s << true << 5.1;
    QTest::newRow("24 px") << u"single_text_layer.psd"_s << QString() << true << 5.1;
    QTest::newRow("28 px Bold") << u"../misc/mixed_text_shape_raster.psd"_s << QString() << true << 3.8;
    QTest::newRow("30 px faux italic") << u"faux_italic.psd"_s << QString() << true << 6.3;
    QTest::newRow("36 px") << u"anti_alias_crisp.psd"_s << QString() << true << 5.0;
    QTest::newRow("48 px") << u"../canvas/portrait.psd"_s << QString() << true << 3.8;
    QTest::newRow("72 px") << u"large_font.psd"_s << QString() << true << 2.8;
    QTest::newRow("100 px") << u"../document/high_resolution.psd"_s << QString() << true << 0.0;
    QTest::newRow("200 px, left alone") << u"../document/resolution_600dpi.psd"_s << QString() << false << 0.0;
    QTest::newRow("30 px faux bold, left alone") << u"faux_bold.psd"_s << QString() << false << 0.0;
    QTest::newRow("36 px Sharp, left alone") << u"anti_alias_sharp.psd"_s << QString() << false << 0.0;
}

void tst_TextLayout::crispAlphaLevels()
{
    if (m_zooDir.isEmpty())
        QSKIP("psd-zoo submodule not checked out");
    QFETCH(QString, file);
    QFETCH(QString, layer);
    QFETCH(bool, levels);
    QFETCH(qreal, maxMeanDifference);

    const QString path = QDir(m_zooDir).filePath(file);
    QVERIFY2(QFile::exists(path), qPrintable(path));
    QPsdParser parser;
    QPsdWidgetTreeItemModel model;
    ownFontsModel(path, &parser, &model);
    QPSD_REQUIRE_FACES(TextFace::modelMismatch(model, TextFace::measuredFaces(true)));

    const std::function<const QPsdTextLayerItem *(const QModelIndex &)> find =
        [&](const QModelIndex &parent) -> const QPsdTextLayerItem * {
        for (int row = 0; row < model.rowCount(parent); ++row) {
            const QModelIndex index = model.index(row, 0, parent);
            const auto *item = model.layerItem(index);
            if (item && item->type() == QPsdAbstractLayerItem::Text
                && (layer.isEmpty() || item->name() == layer))
                return static_cast<const QPsdTextLayerItem *>(item);
            if (const auto *child = find(index))
                return child;
        }
        return nullptr;
    };
    const auto *text = find({});
    QVERIFY2(text, qPrintable(file));

    // Photoshop's coverage: the layer's own alpha
    const QImage photoshop = text->image().convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!photoshop.isNull());

    const QSize canvasSize = model.size();
    QPsdView view;
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvasSize.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvasSize);
    auto *scene = qobject_cast<QPsdScene *>(view.scene());
    QVERIFY(scene);
    // Layers only: never the composite
    scene->setCompositeFallbackEnabled(false);
    view.setModel(&model);
    // The text layer alone: every other layer hidden
    bool found = false;
    for (auto *graphicsItem : scene->items()) {
        auto *item = static_cast<QPsdAbstractItem *>(graphicsItem);
        if (item->abstractLayer() == text)
            found = true;
        else if (item->childItems().isEmpty())
            item->setVisible(false);
    }
    QVERIFY(found);
    QImage alone(canvasSize, QImage::Format_ARGB32);
    alone.fill(Qt::transparent);
    {
        QPainter painter(&alone);
        view.render(&painter);
    }
    const QImage ours = alone.copy(text->rect());
    QCOMPARE(ours.size(), photoshop.size());

    qint64 partial = 0, equal = 0, onLevels = 0, inked = 0, difference = 0;
    for (int y = 0; y < ours.height(); ++y) {
        const auto *o = reinterpret_cast<const QRgb *>(ours.constScanLine(y));
        const auto *p = reinterpret_cast<const QRgb *>(photoshop.constScanLine(y));
        for (int x = 0; x < ours.width(); ++x) {
            const int a = qAlpha(o[x]);
            const int b = qAlpha(p[x]);
            if (a || b) {
                ++inked;
                difference += qAbs(a - b);
            }
            if (a == 0 || a == 255)
                continue;
            ++partial;
            equal += a == b;
            onLevels += a % 17 == 0;
        }
    }
    QVERIFY(partial > 100);
    const qreal equalShare = qreal(equal) / partial;
    const qreal levelShare = qreal(onLevels) / partial;
    const qreal meanDifference = qreal(difference) / inked;
    const QString info = u"%1 %2: of %3 partly covered pixels %4 % equal Photoshop's, %5 % on its 16 levels; mean difference %6 over %7 inked pixels"_s
        .arg(file, layer).arg(partial).arg(equalShare * 100, 0, 'f', 1).arg(levelShare * 100, 0, 'f', 1)
        .arg(meanDifference, 0, 'f', 2).arg(inked);
    qDebug().noquote() << info;
    if (levels) {
        QVERIFY2(levelShare == 1, qPrintable(info));
        QVERIFY2(equalShare >= 0.30, qPrintable(info));
    } else {
        QVERIFY2(levelShare < 0.20, qPrintable(info));
        QVERIFY2(equalShare < 0.10, qPrintable(info));
    }
    if (maxMeanDifference > 0)
        QVERIFY2(meanDifference <= maxMeanDifference, qPrintable(info));
}

// Guard: faux italic shears the runs that carry it and no others, in
// paragraph text too. QPsdView used to shear every line of a paragraph by
// what its first run said. The paragraph of text/paragraph_box is split in
// two runs; the measure is the share of the ink that one rendering has
// elsewhere than another (inkMoved).
// This is a code-path guard: it compares QPsdView with itself, and its
// limits are QPsdView's own, not Photoshop's.
// Measured with Roboto by this test, before (run on 2cdd2a737) / with the
// fix:
//   all italic against no italic           0.804 / 0.804
//   second half italic against no italic   0.000 / 0.410
//   second half italic against all italic  0.803 / 0.394
//   first half italic against no italic    0.804 / 0.395
//   first half italic against all italic   0.000 / 0.409
void tst_TextLayout::paragraphFauxItalicPerRun()
{
    if (m_zooDir.isEmpty())
        QSKIP("psd-zoo submodule not checked out");
    const QString file = u"paragraph_box.psd"_s;

    // The first run cut in two halves, each italic or not
    auto halves = [](bool first, bool second) {
        return [=](QPsdTextLayerItem *, QList<QPsdTextLayerItem::Run> &runs) {
            QPsdTextLayerItem::Run a = runs.first();
            QPsdTextLayerItem::Run b = a;
            const qsizetype half = a.text.size() / 2;
            b.text = a.text.mid(half);
            a.text.truncate(half);
            a.fauxItalic = first;
            b.fauxItalic = second;
            runs.removeFirst();
            runs.prepend(b);
            runs.prepend(a);
        };
    };
    QImage none, firstOnly, secondOnly, both;
    QString problem;
    styledText(file, {}, &none, &problem, halves(false, false));
    if (QTest::currentTestFailed())
        return;
    if (!problem.isEmpty())
        QSKIP(qPrintable(problem));
    styledText(file, {}, &firstOnly, &problem, halves(true, false));
    if (QTest::currentTestFailed())
        return;
    styledText(file, {}, &secondOnly, &problem, halves(false, true));
    if (QTest::currentTestFailed())
        return;
    styledText(file, {}, &both, &problem, halves(true, true));
    if (QTest::currentTestFailed())
        return;

    const double secondFromNone = inkMoved(secondOnly, none);
    const double secondFromBoth = inkMoved(secondOnly, both);
    const double firstFromNone = inkMoved(firstOnly, none);
    const double firstFromBoth = inkMoved(firstOnly, both);
    const double bothFromNone = inkMoved(both, none);
    const QString info = u"ink moved: all italic against none %1; second half italic against none %2, against all %3; first half italic against none %4, against all %5"_s
        .arg(bothFromNone, 0, 'f', 3).arg(secondFromNone, 0, 'f', 3).arg(secondFromBoth, 0, 'f', 3)
        .arg(firstFromNone, 0, 'f', 3).arg(firstFromBoth, 0, 'f', 3);
    qDebug().noquote() << info;
    QVERIFY2(bothFromNone > 0.5, qPrintable(info));
    // Half of the text moves, the other half stays
    for (const double moved : { secondFromNone, secondFromBoth, firstFromNone, firstFromBoth })
        QVERIFY2(moved > 0.2 * bothFromNone && moved < 0.8 * bothFromNone, qPrintable(info));
}

// Guard: rotated point text is EXCLUDED, on purpose, from the glyph grid,
// the whole-pixel baseline and the outline fill of QPsdTextItem.
// QPainter::drawText() draws it, as before the glyph placement (2cdd2a737).
// Why: the grid and the baseline were measured on upright text, whose axes
// are the document's; how Photoshop places the glyphs of a rotated line is
// not measured. Against the Photoshop-merged Image Data of psd-zoo
// text/rotated (30 px, 45 degrees) QPainter puts 6.5 % of the ink
// elsewhere and the file scores 98.54 (strict 91.17); with the outlines on
// the grid (9a57946e4) it was 9.5 % and 97.42 (85.51). Both measured with
// this test and scripts/measure_qpsdview_similarity.sh on each revision.
// Audit (b98c2d04): the 6.5 % (0.065 in the qDebug line) and 98.54 (strict
// 91.17) reproduce at this revision, which draws it with QPainter; the 9.5 %
// and 97.42 (85.51) belong to 9a57946e4 and were not re-run: unverified.
//
// - The ink that is not where Photoshop's is stays at QPainter's 0.065;
//   the limit sits below the 0.095 of the outline fill on the grid.
// - A rotated run with an underline is not dilated: QPainter draws it and
//   its bar and cannot thicken a glyph, so Strong and faux bold leave its
//   ink as it is (1.000, 1.000). Rotated text is not to be given a style
//   through the outline fill.
// What rotated text does get, as it did: a run without decoration that is
// dilated is filled from the outlines of its own-size layout, off the grid
// (glyphStyle "rotated": Strong 1.077, faux bold 1.243).
void tst_TextLayout::rotatedTextExcluded()
{
    if (m_zooDir.isEmpty())
        QSKIP("psd-zoo submodule not checked out");
    const QString file = u"rotated.psd"_s;

    QImage rendered;
    QString problem;
    styledText(file, {}, &rendered, &problem);
    if (QTest::currentTestFailed())
        return;
    if (!problem.isEmpty())
        QSKIP(qPrintable(problem));

    QPsdParser parser;
    QPsdWidgetTreeItemModel model;
    ownFontsModel(QDir(m_zooDir).filePath(file), &parser, &model);
    const auto *text = firstTextLayer(model);
    QVERIFY(text);
    QVERIFY2(!qFuzzyIsNull(text->rotationAngle()), "text/rotated is not rotated");
    const QImage composite = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                        parser.colorModeData(), parser.iccProfile());
    QCOMPARE(rendered.size(), composite.size());
    const double misplaced = inkMoved(rendered, composite);

    auto underlined = [](bool fauxBold) {
        return [=](QPsdTextLayerItem *, QList<QPsdTextLayerItem::Run> &runs) {
            for (auto &run : runs) {
                run.underline = true;
                run.fauxBold = fauxBold;
            }
        };
    };
    QImage plain, strong, fauxBold;
    styledText(file, "AnSm", &plain, &problem, underlined(false));
    if (QTest::currentTestFailed())
        return;
    styledText(file, "AnSt", &strong, &problem, underlined(false));
    if (QTest::currentTestFailed())
        return;
    styledText(file, "AnSm", &fauxBold, &problem, underlined(true));
    if (QTest::currentTestFailed())
        return;
    const double plainInk = inkSum(plain);
    QVERIFY(plainInk > 100);
    const double strongRatio = inkSum(strong) / plainInk;
    const double fauxBoldRatio = inkSum(fauxBold) / plainInk;

    const QString info = u"%1: ink not where Photoshop's is %2 (QPainter 0.065, outline fill on the grid 0.095); underlined run, Strong %3 and faux bold %4 of the plain ink"_s
        .arg(file).arg(misplaced, 0, 'f', 3).arg(strongRatio, 0, 'f', 3).arg(fauxBoldRatio, 0, 'f', 3);
    qDebug().noquote() << info;
    QVERIFY2(misplaced <= 0.075, qPrintable(info));
    QVERIFY2(qAbs(strongRatio - 1.0) <= 0.005, qPrintable(info));
    QVERIFY2(qAbs(fauxBoldRatio - 1.0) <= 0.005, qPrintable(info));
}

QTEST_MAIN(tst_TextLayout)
#include "tst_textlayout.moc"
