// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// No-rasterization policy (owner, 2026-12-23) for the React Native exporter.
// Fixtures are written with QPsdWriter (PolicyFixtures), not Photoshop files:
// they are used only to check what the exporter keeps, reports and writes.

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;

class tst_PsdExporterPolicyReactNative : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void unsupportedAttribute_data();
    void unsupportedAttribute();
    void noLayersKeepsMergedImage();
    void multiplyBlendIsNative();

private:
    QTemporaryDir m_psdDir;
    QMap<QString, QString> m_psds;
};

void tst_PsdExporterPolicyReactNative::initTestCase()
{
    QVERIFY(m_psdDir.isValid());
    QString error;
    m_psds = PF::writeAll(m_psdDir.path(), &error);
    QVERIFY2(!m_psds.isEmpty(), qPrintable(error));
}

void tst_PsdExporterPolicyReactNative::unsupportedAttribute_data()
{
    QTest::addColumn<QString>("fixture");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QString>("attribute");
    // Elements (View / Text / Image) the code must contain besides the root View.
    // The React Native code carries no layer names, so the element is counted.
    // An adjustment layer has no element of its own: only the pixel layer stays.
    QTest::addColumn<int>("elements");
    // The feature layer is itself a pixel layer: its own PNG is an image layer,
    // not a stand-in for the unsupported attribute.
    QTest::addColumn<bool>("ownImage");

    QTest::newRow("gradient diamond") << QString::fromLatin1(PF::GradientDiamondId) << QString::fromLatin1(PF::GradientShapeLayerName)
        << u"diamond gradient fill"_s << 2 << false;
    QTest::newRow("gradient angle") << QString::fromLatin1(PF::GradientAngleId) << QString::fromLatin1(PF::GradientShapeLayerName)
        << u"angle gradient fill"_s << 2 << false;
    QTest::newRow("outer glow effect") << QString::fromLatin1(PF::EffectsShapeId) << QString::fromLatin1(PF::EffectsShapeLayerName)
        << u"outer glow effect"_s << 2 << false;
    QTest::newRow("stroke effect") << QString::fromLatin1(PF::EffectsShapeId) << QString::fromLatin1(PF::EffectsShapeLayerName)
        << u"stroke effect"_s << 2 << false;
    // Multiply is a native mixBlendMode (multiplyBlendIsNative)
    QTest::newRow("dissolve blend") << QString::fromLatin1(PF::DissolveId) << QString::fromLatin1(PF::DissolveLayerName)
        << u"blend mode Dissolve"_s << 2 << true;
    QTest::newRow("text stroke") << QString::fromLatin1(PF::TextStrokeId) << QString::fromLatin1(PF::TextLayerName)
        << u"stroke effect"_s << 2 << false;
    QTest::newRow("adjustment") << QString::fromLatin1(PF::LevelsId) << QString::fromLatin1(PF::LevelsLayerName)
        << u"adjustment layer Levels"_s << 1 << false;
}

void tst_PsdExporterPolicyReactNative::unsupportedAttribute()
{
    QFETCH(QString, fixture);
    QFETCH(QString, layer);
    QFETCH(QString, attribute);
    QFETCH(int, elements);
    QFETCH(bool, ownImage);

    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::ReactNative, m_psds.value(fixture), &out);
    QVERIFY2(r.ok, qPrintable(r.error));

    // 1. the element is kept (Views, Texts and Images besides the root View)
    const int tags = r.code.count(QRegularExpression(u"<(View|Text|Image)\\b"_s)) - 1;
    QVERIFY2(tags == elements, qPrintable(r.code));
    // 2. the omission is reported with layer name and attribute
    QVERIFY2(PA::isReported(r.unsupported, layer, attribute),
             qPrintable(u"not reported: "_s + layer));
    // 3. no image beyond those of the same fixture without the attribute
    const QString pixel = QString::fromLatin1(PF::PixelLayerName);
    for (const QString &image : r.images) {
        const QString name = QFileInfo(image).fileName();
        const bool allowed = PA::codeMentionsLayer(name, pixel)
            || (ownImage && PA::codeMentionsLayer(name, layer));
        QVERIFY2(allowed, qPrintable(u"generated image: "_s + image));
    }
}

void tst_PsdExporterPolicyReactNative::noLayersKeepsMergedImage()
{
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::ReactNative,
                                              m_psds.value(QString::fromLatin1(PF::NoLayersId)), &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(!r.images.isEmpty(), "merged image of a PSD without layers is missing");
}

// Multiply is React Native's mixBlendMode: the layer keeps its element and
// its blend, nothing is reported and nothing is baked
void tst_PsdExporterPolicyReactNative::multiplyBlendIsNative()
{
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::ReactNative,
                                              m_psds.value(QString::fromLatin1(PF::MultiplyId)), &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(r.code.contains(u"mixBlendMode: 'multiply'"_s), qPrintable(r.code));
    QVERIFY(!PA::isReported(r.unsupported, QString::fromLatin1(PF::MultiplyLayerName)));
    const QString pixel = QString::fromLatin1(PF::PixelLayerName);
    const QString layer = QString::fromLatin1(PF::MultiplyLayerName);
    for (const QString &image : r.images) {
        const QString name = QFileInfo(image).fileName();
        QVERIFY2(PA::codeMentionsLayer(name, pixel) || PA::codeMentionsLayer(name, layer),
                 qPrintable(u"generated image: "_s + image));
    }
}

QTEST_MAIN(tst_PsdExporterPolicyReactNative)
#include "tst_psdexporter_policy_reactnative.moc"
