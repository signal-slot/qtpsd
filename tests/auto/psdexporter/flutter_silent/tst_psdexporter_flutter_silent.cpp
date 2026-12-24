// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Attributes the Flutter exporter leaves out are reported (layer name and
// attribute, through reportUnsupported) with the element kept and no
// generated image. The PSDs are written with QPsdWriter (PolicyFixtures):
// they check what the exporter keeps, reports and writes, not how it looks.

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;
namespace PD = PolicyFixtures::detail;

class tst_PsdExporterFlutterSilent : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void unsupportedAttribute_data();
    void unsupportedAttribute();

private:
    QString writeShape(const QString &name, const PD::Items &fx);
    QTemporaryDir m_psdDir;
    QMap<QString, QString> m_psds;
};

static QVariant enabledEffect(const QByteArray &classId)
{
    return PD::var(PD::descriptor(classId, { { "enab", true } }));
}

void tst_PsdExporterFlutterSilent::initTestCase()
{
    QVERIFY(m_psdDir.isValid());
    QString error;
    const QString dir = m_psdDir.path();
    const QRect rect = PF::FeatureRect;

    // Shape layer with effects Flutter does not draw
    const QVariant soco = PD::var(PD::descriptor("null", { { "Clr ", PD::rgb(PF::EffectsShapeFillColor) } }));
    PD::Layer shape = PD::makeLayer("Silent Shape", rect, QColor(), {
        { "lyid", PD::layerId(PF::FeatureLayerId) },
        { "SoCo", soco },
        { "vmsk", PD::rectangleVectorMask(rect) },
        { "lfx2", PD::effects({ { "IrSh", enabledEffect("IrSh") },
                                { "ebbl", enabledEffect("ebbl") },
                                { "OrGl", PD::outerGlow() } }) },
    });
    m_psds.insert(u"shape"_s, PD::write(dir, u"flutter_silent_shape.psd"_s, { PD::pixelLayer(), shape },
                                         PD::mergedImage(), &error));
    QVERIFY2(!m_psds.value(u"shape"_s).isEmpty(), qPrintable(error));

    // Text layer with a stroke effect and a satin effect
    const QPointF origin(40, 100);
    const QRectF bounds(QPointF(0, -24), QPointF(120, 6));
    PD::Layer text = PD::makeLayer("Silent Text", bounds.translated(origin).toAlignedRect(), QColor(), {
        { "lyid", PD::layerId(PF::FeatureLayerId) },
        { "TySh", PD::typeTool(QString::fromLatin1(PF::TextContent), origin, bounds) },
        { "lfx2", PD::effects({ { "FrFX", PD::stroke(Qt::red, 2.0) }, { "ChFX", enabledEffect("ChFX") } }) },
    });
    m_psds.insert(u"text"_s, PD::write(dir, u"flutter_silent_text.psd"_s, { PD::pixelLayer(), text },
                                        PD::mergedImage(), &error));
    QVERIFY2(!m_psds.value(u"text"_s).isEmpty(), qPrintable(error));

    // Pixel layer with a vector mask
    PD::Layer pixel = PD::makeLayer("Silent Pixel", rect, PF::MultiplyColor, {
        { "lyid", PD::layerId(PF::FeatureLayerId) },
        { "vmsk", PD::rectangleVectorMask(rect) },
    });
    m_psds.insert(u"pixel"_s, PD::write(dir, u"flutter_silent_pixel.psd"_s, { PD::pixelLayer(), pixel },
                                         PD::mergedImage(), &error));
    QVERIFY2(!m_psds.value(u"pixel"_s).isEmpty(), qPrintable(error));

    m_psds.insert(u"diamond"_s, PF::writeGradientShape(dir, PF::GradientKind::Diamond, &error));
    QVERIFY2(!m_psds.value(u"diamond"_s).isEmpty(), qPrintable(error));
}

void tst_PsdExporterFlutterSilent::unsupportedAttribute_data()
{
    QTest::addColumn<QString>("fixture");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QString>("attribute");
    QTest::addColumn<QString>("element");       // must stay in the Dart code
    QTest::addColumn<bool>("ownImage");         // the layer's own raster is an image layer

    QTest::newRow("inner shadow") << u"shape"_s << u"Silent Shape"_s << u"inner shadow effect"_s << u"Container("_s << false;
    QTest::newRow("bevel") << u"shape"_s << u"Silent Shape"_s << u"bevel and emboss effect"_s << u"Container("_s << false;
    QTest::newRow("outer glow") << u"shape"_s << u"Silent Shape"_s << u"outer glow effect"_s << u"Container("_s << false;
    QTest::newRow("text satin") << u"text"_s << u"Silent Text"_s << u"satin effect"_s << u"Text"_s << false;
    QTest::newRow("text stroke") << u"text"_s << u"Silent Text"_s << u"stroke effect"_s << u"Text"_s << false;
    QTest::newRow("pixel vector mask") << u"pixel"_s << u"Silent Pixel"_s << u"vector mask"_s << u"Image.asset("_s << true;
    QTest::newRow("diamond fill") << u"diamond"_s << QString::fromLatin1(PF::GradientShapeLayerName)
        << u"diamond gradient fill"_s << u"Container("_s << false;
}

void tst_PsdExporterFlutterSilent::unsupportedAttribute()
{
    QFETCH(QString, fixture);
    QFETCH(QString, layer);
    QFETCH(QString, attribute);
    QFETCH(QString, element);
    QFETCH(bool, ownImage);

    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::Flutter, m_psds.value(fixture), &out);
    QVERIFY2(r.ok, qPrintable(r.error));

    // the element is kept
    QVERIFY2(r.code.contains(element), qPrintable(r.code));
    // the omission is reported with layer name and attribute
    QVERIFY2(PA::isReported(r.unsupported, layer, attribute), qPrintable(u"not reported: "_s + attribute));
    // no image besides the pixel layer (and the layer's own raster, if it is one)
    const QString pixel = QString::fromLatin1(PF::PixelLayerName);
    for (const QString &image : r.images) {
        const QString name = QFileInfo(image).fileName();
        const bool allowed = PA::codeMentionsLayer(name, pixel)
            || (ownImage && PA::codeMentionsLayer(name, layer));
        QVERIFY2(allowed, qPrintable(u"generated image: "_s + image));
    }
}

QTEST_MAIN(tst_PsdExporterFlutterSilent)
#include "tst_psdexporter_flutter_silent.moc"
