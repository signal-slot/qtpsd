// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtCore/QDir>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;
using namespace PF::detail;

// No-rasterization policy (owner, 2026-12-23) for clipping groups in the QML
// exporters. A clipping group (a base layer and the layers clipped to it)
// used to be baked: each clipped layer was drawn into a new image masked
// with the base layer's alpha. Now every layer of the group stays its own
// element, exported as it would be without the clip:
// - QtQuick masks the clipped layers natively (ShaderEffectSource of the
//   base element + MultiEffect mask) and reports nothing;
// - QtQuick NoGPU and Qt for MCUs have no mask: the clip is left out and
//   reported as "clipping mask" for each clipped layer.
// No composite image is written; image layers stay their own images.
//
// The fixture is written with QPsdWriter; it is no Photoshop rendering and
// is never compared against.
class tst_PsdExporterQtQuickClipPolicy : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void clippingGroup_data();
    void clippingGroup();

private:
    QTemporaryDir m_fixtures;
    QString m_psd;
};

static const char BaseName[] = "Clip Base";
static const char ShapeName[] = "Clip Shape";
static const char TextName[] = "Clip Text";
static const char ImageName[] = "Clip Image";
static const char TextContent[] = "ClipText";
static const QColor BaseColor(200, 40, 40);
static const QColor ShapeColor(40, 160, 80);
static const QColor ImageColor(20, 20, 220);

// Bottom to top: the ordinary pixel layer, the base (a pixel layer at
// 40,40 - 159,159) and three layers clipped to it, each reaching outside
// the base: a shape (solid fill + vector mask), a text and a pixel layer.
void tst_PsdExporterQtQuickClipPolicy::initTestCase()
{
    QVERIFY(m_fixtures.isValid());

    const Layer base = makeLayer(BaseName, QRect(QPoint(40, 40), QPoint(159, 159)), BaseColor,
                                 { { "lyid", layerId(10) } });

    const QRect shapeRect(QPoint(20, 20), QPoint(119, 119));
    const QVariant soco = var(descriptor("null", { { "Clr ", rgb(ShapeColor) } }));
    Layer shape = makeLayer(ShapeName, shapeRect, QColor(), {
        { "lyid", layerId(11) },
        { "SoCo", soco },
        { "vmsk", rectangleVectorMask(shapeRect) },
    });
    shape.record.setClipping(QPsdLayerRecord::NonBase);

    const QPointF origin(60, 100);
    const QRectF bounds(QPointF(0, -24), QPointF(150, 6));
    Layer text = makeLayer(TextName, bounds.translated(origin).toAlignedRect(), QColor(), {
        { "lyid", layerId(12) },
        { "TySh", typeTool(QString::fromLatin1(TextContent), origin, bounds) },
    });
    text.record.setClipping(QPsdLayerRecord::NonBase);

    Layer image = makeLayer(ImageName, QRect(QPoint(0, 0), QPoint(99, 99)), ImageColor,
                            { { "lyid", layerId(13) } });
    image.record.setClipping(QPsdLayerRecord::NonBase);

    QString error;
    m_psd = write(m_fixtures.path(), u"clip_group.psd"_s,
                  { pixelLayer(), base, shape, text, image }, mergedImage(), &error);
    QVERIFY2(!m_psd.isEmpty(), qPrintable(error));
}

void tst_PsdExporterQtQuickClipPolicy::clippingGroup_data()
{
    QTest::addColumn<int>("exporter");
    QTest::addColumn<bool>("native");
    QTest::newRow("QtQuick") << int(PA::QtQuick) << true;
    QTest::newRow("QtQuick NoGPU") << int(PA::QtQuickNoGPU) << false;
    QTest::newRow("Qt for MCUs") << int(PA::QtForMCU) << false;
}

void tst_PsdExporterQtQuickClipPolicy::clippingGroup()
{
    QFETCH(int, exporter);
    QFETCH(bool, native);

    QTemporaryDir dir;
    const auto r = PA::exportWith(PA::Exporter(exporter), m_psd, &dir);
    QVERIFY2(r.ok, qPrintable(r.error));

    // The clipped shape and text keep their elements
    QVERIFY2(r.code.contains(ShapeColor.name().mid(1), Qt::CaseInsensitive),
             "the clipped shape's fill is missing from the QML");
    QVERIFY2(r.code.contains(QLatin1String(TextContent)), "the clipped text is missing from the QML");
    QVERIFY(QRegularExpression(u"\\bText\\s*\\{"_s).match(r.code).hasMatch());

    // No composite: only the three pixel layers' own images are written,
    // each fully opaque (a clipped composite of the clip image would be
    // transparent outside the base)
    QCOMPARE(r.images.size(), 3);
    bool imageLayerKept = false;
    for (const QString &file : r.images) {
        const QImage img(QDir(r.dir).filePath(file));
        QVERIFY2(!img.isNull(), qPrintable(file));
        for (int y = 0; y < img.height(); ++y) {
            for (int x = 0; x < img.width(); ++x)
                QVERIFY2(qAlpha(img.pixel(x, y)) == 255, qPrintable(u"%1 has transparent pixels"_s.arg(file)));
        }
        // The clipped pixel layer stays its own whole image (100 x 100 at
        // 0,0; the base covers only 60 x 60 of it)
        if (img.size() == QSize(100, 100) && img.pixelColor(0, 0) == ImageColor)
            imageLayerKept = true;
    }
    QVERIFY2(imageLayerKept, "the clipped pixel layer is not exported as its own image");

    const QStringList clipped = { QString::fromLatin1(ShapeName), QString::fromLatin1(TextName),
                                  QString::fromLatin1(ImageName) };
    if (native) {
        // The base element has an id; each clipped layer reads it through a
        // ShaderEffectSource that is its MultiEffect mask
        const auto source = QRegularExpression(
            u"ShaderEffectSource\\s*\\{[^{}]*\\bid:\\s*(_clip_\\d+)[^{}]*sourceItem:\\s*(\\w+)"_s);
        auto it = source.globalMatch(r.code);
        int masks = 0;
        QString baseId;
        while (it.hasNext()) {
            const auto m = it.next();
            ++masks;
            if (baseId.isEmpty())
                baseId = m.captured(2);
            QCOMPARE(m.captured(2), baseId);
            QVERIFY2(r.code.contains(u"maskSource: "_s + m.captured(1)),
                     qPrintable(u"%1 is no mask source"_s.arg(m.captured(1))));
        }
        QCOMPARE(masks, clipped.size());
        QVERIFY2(QRegularExpression(u"\\bid:\\s*%1\\b"_s.arg(baseId)).match(r.code).hasMatch(),
                 qPrintable(u"no element has the base id %1"_s.arg(baseId)));
        QVERIFY(r.code.contains(u"maskEnabled: true"_s));
        for (const QString &layer : clipped)
            QVERIFY2(!PA::isReported(r.unsupported, layer, u"clipping mask"_s), qPrintable(layer));
    } else {
        QVERIFY(!r.code.contains(u"ShaderEffectSource"_s));
        QVERIFY(!r.code.contains(u"MultiEffect"_s));
        for (const QString &layer : clipped) {
            QVERIFY2(PA::isReported(r.unsupported, layer, u"clipping mask"_s),
                     qPrintable(u"%1: clipping mask is not reported"_s.arg(layer)));
        }
    }
    // The base itself is no clipped layer
    QVERIFY(!PA::isReported(r.unsupported, QString::fromLatin1(BaseName), u"clipping mask"_s));
}

QTEST_MAIN(tst_PsdExporterQtQuickClipPolicy)
#include "tst_psdexporter_qtquick_clip_policy.moc"
