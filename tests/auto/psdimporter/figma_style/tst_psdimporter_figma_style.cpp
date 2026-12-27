// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "figmasynthetic.h"

#include <QtPsdGui/QPsdImageLayerItem>
#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Offline import of the synthetic style document (style.json): fractional
// rectangle geometry, stroke width/cap/join and font weights, as carried by
// the model today. Expected values are read from the JSON.
class tst_PsdImporterFigmaStyle : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void fixtureGroups();
    void fractionalBars();
    void checkMarkStroke();
    void fontWeights();
    void imageFillScaleMode();

private:
    const QPsdAbstractLayerItem *item(const QString &name) const
    {
        const auto i = FigmaSynthetic::findLayer(&m_model, name);
        return i.isValid() ? m_model.layerItem(i) : nullptr;
    }
    void collect(const QJsonObject &o)
    {
        m_nodes.insert(o["name"_L1].toString(), o);
        for (const auto &c : o["children"_L1].toArray())
            collect(c.toObject());
    }
    QJsonObject json(const QString &name) const { return m_nodes.value(name); }

    QTemporaryDir m_images;
    QPsdExporterTreeItemModel m_model;
    QHash<QString, QJsonObject> m_nodes;
};

void tst_PsdImporterFigmaStyle::initTestCase()
{
    const QString jsonPath = QFINDTESTDATA("../../shared/figma_synthetic/style.json");
    QVERIFY2(!jsonPath.isEmpty(), "style.json not found");
    QFile f(jsonPath);
    QVERIFY(f.open(QIODevice::ReadOnly));
    collect(QJsonDocument::fromJson(f.readAll()).object()["document"_L1].toObject());
    QVERIFY(m_nodes.contains(u"Style Section"_s));

    // The image fills refer to imageRef "stylechecker": <imageRef>.png in imagesDir.
    const QString png = QFINDTESTDATA("../../shared/figma_synthetic/style_checker.png");
    QVERIFY2(!png.isEmpty(), "style_checker.png not found");
    QVERIFY(m_images.isValid());
    QVERIFY(QFile::copy(png, QDir(m_images.path()).filePath(u"stylechecker.png"_s)));
    QVERIFY(QPsdImporterPlugin::plugin("figma"));
    QVERIFY(FigmaSynthetic::importDocument(&m_model, jsonPath, m_images.path()));
}

void tst_PsdImporterFigmaStyle::fixtureGroups()
{
    QCOMPARE(json(u"Style Section"_s)["type"_L1].toString(), u"SECTION"_s);
    QStringList modes;
    for (const char *name : {"Style Image Fill", "Style Image Fit", "Style Image Tile", "Style Image Stretch"}) {
        const auto j = json(QString::fromLatin1(name));
        QCOMPARE(j["cornerRadius"_L1].toDouble(), 24.0);
        QVERIFY(j["clipsContent"_L1].toBool());
        const auto fill = j["fills"_L1].toArray().first().toObject();
        QCOMPARE(fill["type"_L1].toString(), u"IMAGE"_s);
        modes << fill["scaleMode"_L1].toString();
        QVERIFY2(item(QString::fromLatin1(name)), name);
    }
    QCOMPARE(modes, (QStringList{u"FILL"_s, u"FIT"_s, u"TILE"_s, u"STRETCH"_s}));
    QVERIFY(json(u"Style Image Stretch"_s)["fills"_L1].toArray().first().toObject()
                .contains("imageTransform"_L1));
}

// 20 bars of 2.0 x 40 at x = 0.75 + i * 3.5 (fractional). The layer rect is
// the whole-pixel box around the bar and pathInfo().rect holds the exact
// geometry inside it, as a PSD vector rect does.
void tst_PsdImporterFigmaStyle::fractionalBars()
{
    const auto origin = json(u"Style Section"_s)["absoluteBoundingBox"_L1].toObject();
    int fractional = 0;
    for (int i = 0; i < 20; ++i) {
        const QString name = u"Style Bar %1"_s.arg(i, 2, 10, QLatin1Char('0'));
        const auto j = json(name);
        QCOMPARE(j["type"_L1].toString(), u"RECTANGLE"_s);
        const auto *bar = dynamic_cast<const QPsdShapeLayerItem *>(item(name));
        QVERIFY2(bar, qPrintable(name));
        const auto box = j["absoluteBoundingBox"_L1].toObject();
        const double x = box["x"_L1].toDouble();
        if (!qFuzzyIsNull(x - std::floor(x)))
            ++fractional;
        const double y = box["y"_L1].toDouble();
        const double ox = origin["x"_L1].toDouble();
        const double oy = origin["y"_L1].toDouble();
        const auto info = bar->pathInfo();
        QCOMPARE(info.type, QPsdAbstractLayerItem::PathInfo::Rectangle);
        // exact geometry: layer origin + path rect origin = the node's own x/y
        const QRect r = bar->rect();
        QVERIFY2(qAbs(r.x() + info.rect.x() - (x - qRound(ox))) < 1e-6, qPrintable(name));
        QVERIFY2(qAbs(r.y() + info.rect.y() - (y - qRound(oy))) < 1e-6, qPrintable(name));
        QVERIFY2(qAbs(info.rect.width() - box["width"_L1].toDouble()) < 1e-6, qPrintable(name));
        QVERIFY2(qAbs(info.rect.height() - box["height"_L1].toDouble()) < 1e-6, qPrintable(name));
        // the layer rect is the whole-pixel box that contains it
        QVERIFY2(info.rect.x() >= 0 && info.rect.y() >= 0, qPrintable(name));
        QVERIFY2(info.rect.right() <= r.width() + 1e-6 && info.rect.bottom() <= r.height() + 1e-6,
                 qPrintable(name));
        QVERIFY2(r.width() - info.rect.width() < 1.0 + 1e-6, qPrintable(name));
    }
    QCOMPARE(fractional, 20); // the fixture really has fractional x
}

void tst_PsdImporterFigmaStyle::checkMarkStroke()
{
    const auto *ring = dynamic_cast<const QPsdShapeLayerItem *>(item(u"Style Check Circle"_s));
    QVERIFY(ring);
    QCOMPARE(ring->pen().widthF(), 1.5);
    const auto *mark = dynamic_cast<const QPsdShapeLayerItem *>(item(u"Style Check Mark"_s));
    QVERIFY(mark);
    QCOMPARE(mark->pen().widthF(), 1.5);
    QCOMPARE(mark->pen().capStyle(), Qt::RoundCap);
    QCOMPARE(mark->pen().joinStyle(), Qt::RoundJoin);
}

void tst_PsdImporterFigmaStyle::fontWeights()
{
    const struct { const char *name; int weight; double spacing; } cases[] = {
        {"Style Digits 500", 500, 0}, {"Style Decimal 500", 400, 0},
        {"Style Digits 600", 600, 0}, {"Style Decimal 600", 400, 0},
        {"Style Digits 400", 400, 0}, {"Style Digits 700", 700, 0},
        {"Style Digits Spaced", 500, 2.5},
    };
    for (const auto &c : cases) {
        const auto *text = dynamic_cast<const QPsdTextLayerItem *>(item(QString::fromLatin1(c.name)));
        QVERIFY2(text, c.name);
        const auto runs = text->runs();
        QVERIFY2(!runs.isEmpty(), c.name);
        const QFont font = runs.first().font;
        QCOMPARE(int(font.weight()), c.weight);
        QCOMPARE(font.family(), u"Inter"_s);
        if (c.spacing != 0.0) {
            QCOMPARE(font.letterSpacingType(), QFont::AbsoluteSpacing);
            QCOMPARE(font.letterSpacing(), c.spacing);
        } else {
            QCOMPARE(font.letterSpacing(), 0.0);
        }
    }
}

void tst_PsdImporterFigmaStyle::imageFillScaleMode()
{
    struct Case { const char *frame; QPsdImageLayerItem::ImageFit fit; };
    const Case cases[] = {
        {"Style Image Fill", QPsdImageLayerItem::Fill},
        {"Style Image Fit", QPsdImageLayerItem::Fit},
        {"Style Image Tile", QPsdImageLayerItem::Tile},
        {"Style Image Stretch", QPsdImageLayerItem::Stretch},
    };
    for (const auto &c : cases) {
        const QString frame = QString::fromLatin1(c.frame);
        const auto *img = dynamic_cast<const QPsdImageLayerItem *>(item(frame + u" image"_s));
        QVERIFY2(img, c.frame);
        QCOMPARE(img->imageFit(), c.fit);
        const auto fill = json(frame)["fills"_L1].toArray().first().toObject();
        if (c.fit == QPsdImageLayerItem::Tile)
            QCOMPARE(img->tileScale(), fill["scalingFactor"_L1].toDouble());
        else
            QCOMPARE(img->tileScale(), 0.0);
        QCOMPARE(img->hasImageTransform(), c.fit == QPsdImageLayerItem::Stretch);
        if (c.fit == QPsdImageLayerItem::Stretch) {
            const auto m = fill["imageTransform"_L1].toArray();
            const auto r0 = m.at(0).toArray();
            const auto r1 = m.at(1).toArray();
            const QTransform t = img->imageTransform();
            QCOMPARE(t.m11(), r0.at(0).toDouble());
            QCOMPARE(t.m21(), r0.at(1).toDouble());
            QCOMPARE(t.dx(), r0.at(2).toDouble());
            QCOMPARE(t.m12(), r1.at(0).toDouble());
            QCOMPARE(t.m22(), r1.at(1).toDouble());
            QCOMPARE(t.dy(), r1.at(2).toDouble());
        }
    }
    // A PSD-made (default constructed) image item keeps the default.
    QPsdImageLayerItem plain;
    QCOMPARE(plain.imageFit(), QPsdImageLayerItem::Unspecified);
    QCOMPARE(plain.tileScale(), 0.0);
    QVERIFY(!plain.hasImageTransform());
}

QTEST_MAIN(tst_PsdImporterFigmaStyle)
#include "tst_psdimporter_figma_style.moc"
