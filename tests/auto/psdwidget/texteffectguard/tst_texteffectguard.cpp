// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Guard: QPsdView draws the layer effects other than the drop shadow on
// text layers: stroke, colour, gradient and pattern overlay, inner and outer
// glow, inner shadow and satin. They go through the code path of the other
// layers (QPsdAbstractItem::paintContentWithEffects()).
//
// NOT PHOTOSHOP-MEASURED. psd-zoo has no text layer with any of these
// effects enabled (its four text layers with effects carry a drop shadow
// only; the drop shadow is measured against the Image Data in
// tst_textlayout textOverEffects). So these checks only state that each
// effect is drawn on the text, where and in which colour it must show at
// all; they do not compare with Photoshop's pixels, and their limits are
// not Photoshop's numbers. Replace a row with a comparison against the
// Image Data as soon as a Photoshop-authored text file with that effect is
// in psd-zoo.
//
// Each row takes the text layer of psd-zoo text/with_effect.psd (Photoshop's
// own text, "STYLED", Roboto Bold 48 px, red), switches its drop shadow off
// and adds the effect descriptor exactly as Photoshop wrote it into a
// psd-zoo effect/ file (for an image layer there). The text item is painted
// alone over transparency, once without and once with the effect.
//
// The glyphs follow the face, so the rows need the face the document was
// written with (QPSD_REQUIRE_FACES, TextFace::measuredFaces()).

#include <QtTest/QtTest>
#include <QtCore/QDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtWidgets/QGraphicsScene>
#include <QtWidgets/QStyleOptionGraphicsItem>
#include <QtPsdWidget/QPsdAbstractItem>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

#include "../../shared/textface.h"

using namespace Qt::Literals::StringLiterals;

namespace {

using Descriptor = QHash<QByteArray, QVariant>;

// The lfx2 / lmfx descriptor of the first layer of `parser` that has one
// with `key` enabled
QVariant effectDescriptor(const QPsdParser &parser, const QByteArray &key)
{
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    for (const auto &record : records) {
        const auto ali = record.additionalLayerInformation();
        for (const char *fxKey : { "lmfx", "lfx2" }) {
            if (!ali.contains(fxKey))
                continue;
            const auto fx = ali.value(fxKey).value<QPsdDescriptor>().data();
            const QVariant effect = fx.value(key);
            if (effect.canConvert<QPsdDescriptor>()
                && effect.value<QPsdDescriptor>().data().value("enab").toBool())
                return effect;
        }
    }
    return {};
}

// The per-effect "...Multi" lists Photoshop writes into lfx2 alongside, and
// that the readers prefer to the single descriptor
QByteArray multiKey(const QByteArray &key)
{
    if (key == "FrFX")
        return "frameFXMulti";
    if (key == "SoFi")
        return "solidFillMulti";
    if (key == "GrFl")
        return "gradientFillMulti";
    if (key == "IrSh")
        return "innerShadowMulti";
    if (key == "DrSh")
        return "dropShadowMulti";
    return {};
}

struct Pixels {
    QImage without; // the text item without the effect (and without its drop shadow)
    QImage with;    // ... with it
};

double luminance(QRgb p)
{
    return 0.299 * qRed(p) + 0.587 * qGreen(p) + 0.114 * qBlue(p);
}

} // namespace

class tst_TextEffectGuard : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void drawn_data();
    void drawn();

private:
    // Paints the text item of text/with_effect.psd over transparency; with
    // `effectFile` and `key` set, with that effect added
    QImage render(const QString &effectFile, const QByteArray &key, QString *faceProblem) const;

    QString m_zoo;
};

void tst_TextEffectGuard::initTestCase()
{
    m_zoo = QFINDTESTDATA("../../3rdparty/psd-zoo/");
    if (m_zoo.isEmpty() || !QFile::exists(QDir(m_zoo).filePath(u"text/with_effect.psd"_s)))
        QSKIP("psd-zoo submodule not checked out");
}

QImage tst_TextEffectGuard::render(const QString &effectFile, const QByteArray &key, QString *faceProblem) const
{
    const QString path = QDir(m_zoo).filePath(u"text/with_effect.psd"_s);
    QPsdParser parser;
    parser.load(path);
    QPsdTextLayerItem::setCurrentPsdPath(path);

    auto lami = parser.layerAndMaskInformation();
    auto layerInfo = lami.layerInfo();
    auto records = layerInfo.records();
    bool found = false;
    for (auto &record : records) {
        auto ali = record.additionalLayerInformation();
        if (!ali.contains("TySh") || !ali.contains("lfx2"))
            continue;
        found = true;
        QPsdDescriptor lfx2 = ali.value("lfx2").value<QPsdDescriptor>();
        Descriptor fx = lfx2.data();
        // The drop shadow off: only the effect under test is drawn
        if (fx.contains("DrSh")) {
            QPsdDescriptor dropShadow = fx.value("DrSh").value<QPsdDescriptor>();
            Descriptor data = dropShadow.data();
            data.insert("enab", false);
            dropShadow.setData(data);
            fx.insert("DrSh", QVariant::fromValue(dropShadow));
        }
        if (!key.isEmpty()) {
            QPsdParser source;
            source.load(QDir(m_zoo).filePath(effectFile));
            const QVariant effect = effectDescriptor(source, key);
            if (!effect.isValid())
                return {};
            fx.remove(multiKey(key));
            fx.insert(key, effect);
            if (key == "patternFill") {
                // The pattern the overlay refers to, from the same document
                auto sourceGlobal = source.layerAndMaskInformation().additionalLayerInformation();
                auto global = lami.additionalLayerInformation();
                for (const char *patterns : { "Patt", "Pat2", "Pat3" }) {
                    if (sourceGlobal.contains(patterns))
                        global.insert(patterns, sourceGlobal.value(patterns));
                }
                lami.setAdditionalLayerInformation(global);
            }
        }
        lfx2.setData(fx);
        ali.insert("lfx2", QVariant::fromValue(lfx2));
        record.setAdditionalLayerInformation(ali);
    }
    if (!found)
        return {};
    layerInfo.setRecords(records);
    lami.setLayerInfo(layerInfo);
    parser.setLayerAndMaskInformation(lami);

    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    *faceProblem = TextFace::modelMismatch(model, TextFace::measuredFaces(false));

    const QSize canvasSize = model.size();
    QPsdView view;
    view.resize(canvasSize);
    view.setModel(&model);

    QImage rendered(canvasSize, QImage::Format_ARGB32_Premultiplied);
    rendered.fill(Qt::transparent);
    QPainter painter(&rendered);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    const auto items = view.scene()->items();
    for (auto *graphicsItem : items) {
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
    return rendered.convertToFormat(QImage::Format_ARGB32);
}

void tst_TextEffectGuard::drawn_data()
{
    QTest::addColumn<QString>("effectFile");
    QTest::addColumn<QByteArray>("key");

    // Every row: NOT Photoshop-measured on text (see the top of the file)
    QTest::newRow("stroke (unmeasured on text)") << u"effect/stroke_outside.psd"_s << "FrFX"_ba;
    QTest::newRow("colour overlay (unmeasured on text)") << u"effect/color_overlay.psd"_s << "SoFi"_ba;
    QTest::newRow("gradient overlay (unmeasured on text)") << u"effect/gradient_overlay.psd"_s << "GrFl"_ba;
    QTest::newRow("pattern overlay (unmeasured on text)") << u"effect/pattern_overlay_angle.psd"_s << "patternFill"_ba;
    QTest::newRow("inner glow (unmeasured on text)") << u"effect/inner_glow.psd"_s << "IrGl"_ba;
    QTest::newRow("outer glow (unmeasured on text)") << u"effect/outer_glow.psd"_s << "OrGl"_ba;
    QTest::newRow("inner shadow (unmeasured on text)") << u"effect/inner_shadow.psd"_s << "IrSh"_ba;
    QTest::newRow("satin (unmeasured on text)") << u"effect/satin.psd"_s << "ChFX"_ba;
}

void tst_TextEffectGuard::drawn()
{
    QFETCH(QString, effectFile);
    QFETCH(QByteArray, key);

    QString faceProblem;
    const QImage without = render({}, {}, &faceProblem);
    QPSD_REQUIRE_FACES(faceProblem);
    const QImage with = render(effectFile, key, &faceProblem);
    QPSD_REQUIRE_FACES(faceProblem);
    QVERIFY2(!without.isNull() && !with.isNull(), "text/with_effect.psd or the effect could not be read");
    QCOMPARE(with.size(), without.size());

    // Inside: the glyphs' fully covered pixels; outside: no glyph at all
    qint64 inside = 0;
    qint64 insideChanged = 0;   // by more than 24 levels in a channel
    qint64 insideDarker = 0;    // luminance down by 10 levels or more
    qint64 insideLighter = 0;   // luminance up by 10 levels or more
    qint64 outsideDrawn = 0;    // alpha 32 or more
    qint64 outsideBlack = 0;    // opaque and black
    qint64 insideOverlayColour = 0; // within 3 levels of (255, 0, 128)
    double topLuminance = 0, bottomLuminance = 0;
    qint64 topCount = 0, bottomCount = 0;
    double sum = 0, sumSquares = 0;
    QRect ink;
    for (int y = 0; y < without.height(); ++y) {
        for (int x = 0; x < without.width(); ++x) {
            if (qAlpha(without.pixel(x, y)) >= 250)
                ink |= QRect(x, y, 1, 1);
        }
    }
    QVERIFY(!ink.isEmpty());
    for (int y = 0; y < without.height(); ++y) {
        const auto *a = reinterpret_cast<const QRgb *>(without.constScanLine(y));
        const auto *b = reinterpret_cast<const QRgb *>(with.constScanLine(y));
        for (int x = 0; x < without.width(); ++x) {
            if (qAlpha(a[x]) == 0) {
                if (qAlpha(b[x]) >= 32)
                    ++outsideDrawn;
                if (qAlpha(b[x]) >= 250 && qMax(qMax(qRed(b[x]), qGreen(b[x])), qBlue(b[x])) <= 40)
                    ++outsideBlack;
                continue;
            }
            if (qAlpha(a[x]) < 250)
                continue;
            ++inside;
            const int change = qMax(qMax(qAbs(qRed(a[x]) - qRed(b[x])), qAbs(qGreen(a[x]) - qGreen(b[x]))),
                                    qAbs(qBlue(a[x]) - qBlue(b[x])));
            if (change > 24)
                ++insideChanged;
            const double delta = luminance(b[x]) - luminance(a[x]);
            if (delta <= -10)
                ++insideDarker;
            if (delta >= 10)
                ++insideLighter;
            if (qAbs(qRed(b[x]) - 255) <= 3 && qGreen(b[x]) <= 3 && qAbs(qBlue(b[x]) - 128) <= 3)
                ++insideOverlayColour;
            const double l = luminance(b[x]);
            sum += l;
            sumSquares += l * l;
            if (y < ink.top() + ink.height() / 4) {
                topLuminance += l;
                ++topCount;
            } else if (y > ink.bottom() - ink.height() / 4) {
                bottomLuminance += l;
                ++bottomCount;
            }
        }
    }
    QVERIFY(inside > 0 && topCount > 0 && bottomCount > 0);
    const double mean = sum / inside;
    const double spread = std::sqrt(qMax(0.0, sumSquares / inside - mean * mean));
    const QString info = u"%1 from %2: %3 glyph pixels, changed %4, darker %5, lighter %6, overlay colour %7, "
                         "luminance top %8 bottom %9 spread %10; outside: drawn %11, black %12 (not Photoshop-measured)"_s
            .arg(QString::fromLatin1(key), effectFile).arg(inside).arg(insideChanged).arg(insideDarker)
            .arg(insideLighter).arg(insideOverlayColour)
            .arg(topLuminance / topCount, 0, 'f', 1).arg(bottomLuminance / bottomCount, 0, 'f', 1)
            .arg(spread, 0, 'f', 1).arg(outsideDrawn).arg(outsideBlack);
    qDebug().noquote() << info;

    const double share = 1.0 / double(inside);
    if (key == "FrFX") {
        // A black 4 px stroke outside the glyphs; the glyphs keep their red
        QVERIFY2(outsideBlack >= inside / 4, qPrintable(info));
        QVERIFY2(insideChanged * share <= 0.01, qPrintable(info));
    } else if (key == "SoFi") {
        // Normal, 100 %, (255, 0, 128): the glyphs take the colour, nothing
        // is drawn around them
        QVERIFY2(insideOverlayColour * share >= 0.99, qPrintable(info));
        QVERIFY2(outsideDrawn == 0, qPrintable(info));
    } else if (key == "GrFl") {
        // Normal, 100 %, a vertical (90 degree) gradient over the layer: the
        // glyphs change colour, and differently at the top and the bottom
        QVERIFY2(insideChanged * share >= 0.9, qPrintable(info));
        QVERIFY2(qAbs(topLuminance / topCount - bottomLuminance / bottomCount) >= 30, qPrintable(info));
        QVERIFY2(outsideDrawn == 0, qPrintable(info));
    } else if (key == "patternFill") {
        // Normal, 100 %, a checker pattern: the glyphs change, unevenly
        QVERIFY2(insideChanged * share >= 0.5, qPrintable(info));
        QVERIFY2(spread >= 20, qPrintable(info));
        QVERIFY2(outsideDrawn == 0, qPrintable(info));
    } else if (key == "IrGl") {
        // White, Screen, 75 %, 10 px from the edges: the glyphs lighten
        QVERIFY2(insideLighter * share >= 0.5, qPrintable(info));
        QVERIFY2(insideDarker == 0, qPrintable(info));
        QVERIFY2(outsideDrawn == 0, qPrintable(info));
    } else if (key == "OrGl") {
        // Yellow, Screen, 75 %, 10 px: drawn around the glyphs, which keep
        // their colour
        QVERIFY2(outsideDrawn >= inside / 2, qPrintable(info));
        QVERIFY2(insideChanged * share <= 0.01, qPrintable(info));
    } else if (key == "IrSh") {
        // Black, Multiply, 75 %, 5 px at 120 degrees: darkens the glyphs
        // along their upper left edges
        QVERIFY2(insideDarker * share >= 0.1, qPrintable(info));
        QVERIFY2(insideLighter == 0, qPrintable(info));
        QVERIFY2(outsideDrawn == 0, qPrintable(info));
    } else if (key == "ChFX") {
        // Black, Multiply, 50 %: darkens parts of the glyphs
        QVERIFY2(insideDarker * share >= 0.1, qPrintable(info));
        QVERIFY2(insideLighter == 0, qPrintable(info));
        QVERIFY2(outsideDrawn == 0, qPrintable(info));
    } else {
        QFAIL("no check for this effect");
    }
}

QTEST_MAIN(tst_TextEffectGuard)

#include "tst_texteffectguard.moc"
