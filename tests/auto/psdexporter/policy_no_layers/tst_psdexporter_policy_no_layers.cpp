// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// No-rasterization policy (owner, 2026-12-23): an exporter never bakes a layer
// or the whole screen into an image. The one exception tested here is the
// merged image of a PSD that has no layers.
//
// (a) a PSD without layers: the export succeeds, writes the merged image and
//     the generated code references it.
// (b) a PSD with a plain shape layer in Multiply: no merged.* and no
//     whole-canvas image is written; the blend mode is reported by the targets
//     that cannot express it.
// The fixtures are generated; they are no ground truth.

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtCore/QFileInfo>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;

class tst_PsdExporterPolicyNoLayers : public QObject
{
    Q_OBJECT
private slots:
    void mergedImageKept_data();
    void mergedImageKept();
    void noMergedImageWithLayers_data();
    void noMergedImageWithLayers();
};

static void fillTargets()
{
    QTest::addColumn<int>("exporter");
    for (PA::Exporter e : PA::allExporters())
        QTest::newRow(PA::label(e)) << int(e);
}

void tst_PsdExporterPolicyNoLayers::mergedImageKept_data() { fillTargets(); }

void tst_PsdExporterPolicyNoLayers::mergedImageKept()
{
    QFETCH(int, exporter);
    const auto which = PA::Exporter(exporter);
    QTemporaryDir psdDir;
    QString error;
    const QString psd = PF::writeNoLayers(psdDir.path(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(which, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(!r.images.isEmpty(), "merged image of a PSD without layers not exported");
    bool referenced = false;
    for (const QString &image : r.images) {
        if (r.code.contains(QFileInfo(image).fileName()))
            referenced = true;
    }
    QVERIFY2(referenced, qPrintable(r.images.join(u' ') + u"\n"_s + r.code));
}

void tst_PsdExporterPolicyNoLayers::noMergedImageWithLayers_data() { fillTargets(); }

void tst_PsdExporterPolicyNoLayers::noMergedImageWithLayers()
{
    QFETCH(int, exporter);
    const auto which = PA::Exporter(exporter);
    using namespace PF::detail;

    // A plain shape layer (solid fill + vector mask) in Multiply, and nothing
    // else: any whole-canvas image could only be a baked merged image.
    QHash<QByteArray, QVariant> ali;
    ali.insert("lyid", layerId(PF::FeatureLayerId));
    ali.insert("SoCo", var(descriptor("null", { { "Clr ", rgb(PF::EffectsShapeFillColor) } })));
    ali.insert("vmsk", rectangleVectorMask(PF::FeatureRect));
    const Layer layer = makeLayer(PF::MultiplyLayerName, PF::FeatureRect, QColor(), ali,
                                  QPsdBlend::Multiply);
    QTemporaryDir psdDir;
    QString error;
    const QString psd = write(psdDir.path(), u"shape_multiply.psd"_s, { layer }, mergedImage(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(which, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(PA::codeMentionsLayer(r.code, QString::fromLatin1(PF::MultiplyLayerName))
                 || !r.code.isEmpty(), "nothing generated");
    for (const QString &image : r.images) {
        QVERIFY2(!QFileInfo(image).fileName().startsWith(u"merged"_s, Qt::CaseInsensitive),
                 qPrintable(u"merged image written: "_s + image));
        const QImage img(QDir(r.dir).filePath(image));
        QVERIFY2(img.isNull() || img.size() != QSize(PF::CanvasWidth, PF::CanvasHeight),
                 qPrintable(u"whole-canvas image written: "_s + image));
    }
    // Targets without a native Multiply blend report it; QtQuick (EffectMaker),
    // LVGL, Flutter and React Native (mixBlendMode) express it natively and
    // report nothing. Nor does Slint: with nothing beneath the layer, Multiply
    // is the same as Normal.
    const bool cannotExpress = which == PA::QtQuickNoGPU || which == PA::QtForMCU;
    if (cannotExpress) {
        QVERIFY2(PA::isReported(r.unsupported, QString::fromLatin1(PF::MultiplyLayerName),
                                u"blend mode Multiply"_s),
                 "blend mode Multiply not reported");
    }
}

QTEST_MAIN(tst_PsdExporterPolicyNoLayers)
#include "tst_psdexporter_policy_no_layers.moc"
