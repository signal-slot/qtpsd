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
// fonts of the documents are mapped to the font that ships with the exporter
// regression test (tests/auto/psdexporter/regression/fonts). That keeps the
// results the same on every host, whatever fonts it has installed.

#include <QtTest/QtTest>
#include <array>
#include <cmath>
#include <functional>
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
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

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

// The thresholds of the psd-zoo guards were measured with the face the
// document was written with (Roboto for psd-zoo). The test font only stands
// in when the host lacks it, and the ink measures follow whatever face the
// host substitutes, so the guards only mean something when the document's
// own face is the one resolved. Returns why it is not (empty when it is);
// the guard must then QSKIP with it.
QString faceProblem(const QPsdTextLayerItem::Run &run)
{
    const QString postScriptName = run.originalFontName;
    const QString wantedFamily = postScriptName.section(u'-', 0, 0);
    const QString wantedStyle = postScriptName.section(u'-', 1);
    const QFontInfo info(run.font);
    if (info.family() != wantedFamily) {
        return u"%1 is not the resolved face (got \"%2\"); install the font the document was written with (Debian/Ubuntu: fonts-roboto)"_s
            .arg(postScriptName, info.family());
    }
    if (wantedStyle == "Bold"_L1 ? !info.bold() : (wantedStyle == "Regular"_L1 && (info.bold() || info.italic()))) {
        return u"%1 is not the resolved face (got \"%2\", style \"%3\")"_s
            .arg(postScriptName, info.family(), info.styleName());
    }
    const QFontMetricsF metrics(run.font);
    const QList<uint> ucs4 = run.text.toUcs4();
    for (const uint c : ucs4) {
        if (!QChar::isSpace(c) && !metrics.inFontUcs4(c)) {
            return u"%1 has no glyph for U+%2, so the host would draw it with another face"_s
                .arg(postScriptName).arg(c, 4, 16, QLatin1Char('0'));
        }
    }
    return {};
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

    void largeText_data();
    void largeText();

private:
    QString psdPath(const QString &relative) const;
    QImage reference(const QString &relative) const;
    QImage render(const QString &relative) const;
    QImage renderTextLayer(const QString &relative) const;
    void loadModel(const QString &relative, QPsdParser *parser,
                   QPsdWidgetTreeItemModel *model) const;
    void loadModelFromPath(const QString &path, QPsdParser *parser,
                           QPsdWidgetTreeItemModel *model) const;
    QImage renderView(QPsdWidgetTreeItemModel *model) const;
    void skipWithoutAgPsd() const;
    void pinFonts(const QString &path, const QPsdWidgetTreeItemModel &model,
                  const QModelIndex &parent = {}) const;
    const QPsdTextLayerItem *firstTextLayer(const QPsdWidgetTreeItemModel &model,
                                            const QModelIndex &parent = {}) const;
    void zooText(const QString &file, ZooInk *out,
                 const std::function<void(QList<QPsdTextLayerItem::Run> &)> &tweak = {}) const;

    QString m_zooDir;
    QString m_agPsdDir;
    QString m_referenceDir;
    QString m_fontFamily;
};

void tst_TextLayout::initTestCase()
{
    m_zooDir = QFINDTESTDATA("../../3rdparty/psd-zoo/text/");
    m_agPsdDir = QFINDTESTDATA("../../3rdparty/ag-psd/test/");
    m_referenceDir = QFINDTESTDATA("../../../../docs/images/psd2png/ag-psd/");
    if (m_agPsdDir.isEmpty() && m_zooDir.isEmpty())
        QSKIP("neither the ag-psd nor the psd-zoo submodule is checked out");

    const QString fontFile = QFINDTESTDATA("../../psdexporter/regression/fonts/LINESeedJP_A_OTF_Rg.otf");
    QVERIFY2(!fontFile.isEmpty(), "test font not found");
    const int fontId = QFontDatabase::addApplicationFont(fontFile);
    QVERIFY2(fontId >= 0, qPrintable(fontFile));
    const QStringList families = QFontDatabase::applicationFontFamilies(fontId);
    QVERIFY(!families.isEmpty());
    m_fontFamily = families.first();

    // Font mappings saved by a user in QSettings would change the result
    auto *fontMapper = QPsdFontMapper::instance();
    const auto mappings = fontMapper->globalMappings();
    for (auto it = mappings.cbegin(); it != mappings.cend(); ++it)
        fontMapper->removeGlobalMapping(it.key());
}

// Maps every font used by the text layers of the document to the test font.
void tst_TextLayout::pinFonts(const QString &path, const QPsdWidgetTreeItemModel &model,
                              const QModelIndex &parent) const
{
    auto *fontMapper = QPsdFontMapper::instance();
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (item && item->type() == QPsdAbstractLayerItem::Text) {
            QHash<QString, QString> mappings = fontMapper->contextMappings(path);
            for (const auto &run : static_cast<const QPsdTextLayerItem *>(item)->runs()) {
                if (!run.originalFontName.isEmpty())
                    mappings.insert(run.originalFontName, m_fontFamily);
            }
            fontMapper->setContextMappings(path, mappings);
        }
        pinFonts(path, model, index);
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

void tst_TextLayout::loadModel(const QString &relative, QPsdParser *parser,
                               QPsdWidgetTreeItemModel *model) const
{
    loadModelFromPath(psdPath(relative), parser, model);
}

void tst_TextLayout::loadModelFromPath(const QString &path, QPsdParser *parser,
                                       QPsdWidgetTreeItemModel *model) const
{
    QPsdTextLayerItem::setCurrentPsdPath(path);
    parser->load(path);

    // Fonts are resolved while the model is built: find the fonts the
    // document uses, map them to the test font and build the model again.
    {
        QPsdWidgetTreeItemModel probe;
        probe.fromParser(*parser);
        pinFonts(path, probe);
        QPsdFontMapper::instance()->clearCache();
    }
    model->fromParser(*parser);
}

QImage tst_TextLayout::render(const QString &relative) const
{
    QPsdParser parser;
    QPsdWidgetTreeItemModel model;
    loadModel(relative, &parser, &model);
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
QImage tst_TextLayout::renderTextLayer(const QString &relative) const
{
    QPsdParser parser;
    QPsdWidgetTreeItemModel model;
    loadModel(relative, &parser, &model);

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
    const QImage img = render(file);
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
    const QImage img = render(file);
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
    const QImage img = renderTextLayer(file);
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
    const QImage img = render(file);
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
    loadModelFromPath(path, &parser, &model);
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
    loadModelFromPath(path, &parser, &model);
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

    // Offset from the text: downwards (light from above), as in the composite
    QVERIFY2(ref.offset.y() > 0, qPrintable(info));
    QVERIFY2(qAbs(out.offset.x() - ref.offset.x()) <= 1, qPrintable(info));
    QVERIFY2(qAbs(out.offset.y() - ref.offset.y()) <= 1, qPrintable(info));

    // Colour: the same share of darkening in each channel
    for (int i = 0; i < 3; ++i)
        QVERIFY2(qAbs(out.tint[i] - ref.tint[i]) <= 0.05, qPrintable(info));

    // Blur and opacity: about the same spread and darkness. The shared
    // drop shadow of QPsdAbstractItem blurs a little less than Photoshop for
    // image layers too (one fit step of 0.5 px sigma on effect/drop_shadow),
    // so this allows a step or two.
    QVERIFY2(out.sigma > 0 && qAbs(out.sigma - ref.sigma) <= 1.0, qPrintable(info));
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
    QPsdTextLayerItem::setCurrentPsdPath(path);
    QPsdFontMapper::instance()->setContextMappings(path, {});
    QPsdFontMapper::instance()->clearCache();
    QPsdParser parser;
    parser.load(path);
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    const auto *text = firstTextLayer(model);
    QVERIFY(text);
    // runs() returns a copy: keep it alive while the run is used
    const QList<QPsdTextLayerItem::Run> runs = text->runs();
    QVERIFY(!runs.isEmpty());
    const QPsdTextLayerItem::Run &run = runs.first();
    QCOMPARE(run.originalFontName, u"Roboto-Regular"_s);
    QCOMPARE(run.fontCaps, file == "all_caps.psd"_L1 ? 2 : 1);
    // The face must be the real Roboto Regular, not a fallback: a different
    // family, or a Regular the host fakes from another weight, measures
    // other capitals
    const QFontInfo faceInfo(run.font);
    if (faceInfo.family() != "Roboto"_L1)
        QSKIP(qPrintable(u"Roboto Regular is not the resolved face (got \"%1\"); install fonts-roboto"_s
                             .arg(faceInfo.family())));
    if (faceInfo.bold() || faceInfo.italic() || faceInfo.styleName() != "Regular"_L1)
        QSKIP(qPrintable(u"Roboto Regular is not the resolved face (got Roboto, style \"%1\")"_s
                             .arg(faceInfo.styleName())));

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

    QPsdParser parser;
    QPsdWidgetTreeItemModel model;
    loadModelFromPath(path, &parser, &model);

    // setRuns() copies: the layer item is kept alive by the model
    auto *text = const_cast<QPsdTextLayerItem *>(firstTextLayer(model));
    QVERIFY2(text, qPrintable(file));
    const QList<QPsdTextLayerItem::Run> runs = text->runs();
    QVERIFY(!runs.isEmpty());
    out->text = runs.first().text;
    out->verticalScale = runs.first().verticalScale;
    out->horizontalScale = runs.first().horizontalScale;
    out->baselineShift = runs.first().baselineShift;

    out->faceProblem = faceProblem(runs.first());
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
// Two checks. The first holds for whatever face the host resolves: the
// rendered ink must be the resolved face's own glyph outline at the text
// origin, mapped by the layer transform, so the pivot, the angle and the
// size all come from the transform and not from the rendered glyphs. A
// face wider than Photoshop's (DejaVu Sans Bold on a host without Roboto)
// then grows the box to the right and downwards from the same top left,
// which is what it should do.
//
// The second compares with the merged Image Data of text/rotated.psd (the
// Photoshop-merged composite): its ink spans 87 x 86 px centred on
// (134.5, 140). Its aspect (near square for this 45 degree rotation), its
// centre and its height depend on the face, so it only runs when the
// document's own face (Roboto Bold) is the one resolved, and skips naming
// the face otherwise. Drawn unrotated the text stays a horizontal strip
// and fails both.
void tst_TextLayout::rotatedText()
{
    if (m_zooDir.isEmpty())
        QSKIP("psd-zoo submodule not checked out");
    const QString path = QDir(m_zooDir).filePath(u"rotated.psd"_s);
    QVERIFY2(QFile::exists(path), qPrintable(path));

    QPsdParser parser;
    QPsdWidgetTreeItemModel model;
    loadModelFromPath(path, &parser, &model);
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

    // Any face: the ink is that face's outline where the transform puts it.
    // Every edge of the ink box is an edge of a glyph stem or bowl here, so
    // the ink ends within a partly covered pixel of the outline.
    const QRectF inkF(ink.x(), ink.y(), ink.width(), ink.height());
    QVERIFY2(qAbs(inkF.left() - expected.left()) <= 2.0, qPrintable(info));
    QVERIFY2(qAbs(inkF.top() - expected.top()) <= 2.0, qPrintable(info));
    QVERIFY2(qAbs(inkF.right() - expected.right()) <= 2.0, qPrintable(info));
    QVERIFY2(qAbs(inkF.bottom() - expected.bottom()) <= 2.0, qPrintable(info));

    // The rest compares with Photoshop's ink, which only means something
    // with the face Photoshop drew
    const QString problem = faceProblem(runs.first());
    if (!problem.isEmpty())
        QSKIP(qPrintable(problem));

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
    loadModelFromPath(QDir(m_zooDir).filePath(file), &parser, &model);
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
        loadModelFromPath(QDir(m_zooDir).filePath(file), &parser, &model);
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

QTEST_MAIN(tst_TextLayout)
#include "tst_textlayout.moc"
