// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// No-rasterization policy (owner, 2026-12-23) for the SwiftUI and Images
// exporters. Fixtures are written with QPsdWriter (PolicyFixtures), not
// Photoshop files: they are used only to check what the exporters keep,
// report and write.

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;

namespace {

// PolicyAssert::exportWith() does not know the SwiftUI and Images exporters
PA::ExportResult exportPlugin(const QByteArray &key, const QString &psd, QTemporaryDir *out)
{
    PA::ExportResult r;
    if (!out->isValid()) {
        r.error = u"no valid export directory"_s;
        return r;
    }
    r.dir = out->path();
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    auto *exporter = QPsdExporterPlugin::plugin(key);
    if (!exporter) {
        r.error = QString::fromLatin1(key) + u" exporter is not available"_s;
        return r;
    }
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    r.ok = exporter->exportTo(&model, r.dir, config);
    if (!r.ok)
        r.error = u"exportTo() failed"_s;
    r.images = PA::listImageFiles(r.dir);
    r.unsupported = PA::readUnsupportedReport(r.dir);
    r.code = PA::readGeneratedCode(r.dir);
    return r;
}

const QByteArray ButtonName = "Policy Button";
const QByteArray IconName = "Policy Icon";
const QColor IconColor(220, 30, 30);

} // namespace

class tst_PsdExporterPolicySwiftUI : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void unsupportedAttribute_data();
    void unsupportedAttribute();
    void hintMarkedImageStaysImage();
    void imagesReportsWhatItLeavesOut();
    void layersThatProduceNothing_data();
    void layersThatProduceNothing();
    void noLayersWritesMergedImage();

private:
    QTemporaryDir m_psdDir;
    QMap<QString, QString> m_psds;
};

void tst_PsdExporterPolicySwiftUI::initTestCase()
{
    QVERIFY(m_psdDir.isValid());
    QVERIFY(QPsdExporterPlugin::keys().contains("SwiftUI"));
    QVERIFY(QPsdExporterPlugin::keys().contains("images"));
    QString error;
    m_psds = PF::writeAll(m_psdDir.path(), &error);
    QVERIFY2(!m_psds.isEmpty(), qPrintable(error));
}

void tst_PsdExporterPolicySwiftUI::unsupportedAttribute_data()
{
    QTest::addColumn<QString>("fixture");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QString>("attribute");
    // Views (Image / Text / shape) the code must contain for the layers
    QTest::addColumn<int>("elements");
    // The feature layer is itself a pixel layer: its own asset is an image
    // layer, not a stand-in for the unsupported attribute.
    QTest::addColumn<bool>("ownImage");

    // Multiply is native in SwiftUI (.blendMode); Dissolve is not
    QTest::newRow("dissolve blend") << QString::fromLatin1(PF::DissolveId) << QString::fromLatin1(PF::DissolveLayerName)
        << u"blend mode Dissolve"_s << 2 << true;
    QTest::newRow("outer glow effect") << QString::fromLatin1(PF::EffectsShapeId) << QString::fromLatin1(PF::EffectsShapeLayerName)
        << u"outer glow effect"_s << 2 << false;
    QTest::newRow("stroke effect") << QString::fromLatin1(PF::EffectsShapeId) << QString::fromLatin1(PF::EffectsShapeLayerName)
        << u"stroke effect"_s << 2 << false;
    QTest::newRow("gradient diamond") << QString::fromLatin1(PF::GradientDiamondId) << QString::fromLatin1(PF::GradientShapeLayerName)
        << u"diamond gradient fill"_s << 2 << false;
    // The angle gradient is native in SwiftUI (AngularGradient): not an omission
    // An adjustment layer has no view of its own: only the pixel layer stays
    QTest::newRow("adjustment") << QString::fromLatin1(PF::LevelsId) << QString::fromLatin1(PF::LevelsLayerName)
        << u"adjustment layer Levels"_s << 1 << false;
}

void tst_PsdExporterPolicySwiftUI::unsupportedAttribute()
{
    QFETCH(QString, fixture);
    QFETCH(QString, layer);
    QFETCH(QString, attribute);
    QFETCH(int, elements);
    QFETCH(bool, ownImage);

    QTemporaryDir out;
    const PA::ExportResult r = exportPlugin("SwiftUI", m_psds.value(fixture), &out);
    QVERIFY2(r.ok, qPrintable(r.error));

    // 1. the element is kept
    const int views = r.code.count(QRegularExpression(
        u"^\\s*(Image\\(|Text\\(|Rectangle|Ellipse|RoundedRectangle|Capsule|Path|Shape)"_s,
        QRegularExpression::MultilineOption));
    QVERIFY2(views == elements, qPrintable(r.code));
    // 2. the omission is reported with layer name and attribute
    QVERIFY2(PA::isReported(r.unsupported, layer, attribute),
             qPrintable(u"not reported: "_s + layer + u" / "_s + attribute));
    // 3. no image beyond those of image layers: the assets are named by hash,
    //    so count them against the Image views and the pixel layers
    int pngs = 0;
    for (const QString &image : r.images)
        pngs += image.endsWith(u".png") ? 1 : 0;
    QCOMPARE(pngs, r.code.count(u"Image(\""_s));
    QCOMPARE(pngs, ownImage ? 2 : 1);
}

// A layer a person marks as image (Button imageSource export hint) stays an
// Image with its own asset
void tst_PsdExporterPolicySwiftUI::hintMarkedImageStaysImage()
{
    using namespace PF::detail;
    QList<Layer> layers;
    layers << makeLayer(ButtonName, QRect(20, 60, 160, 80), QColor(40, 40, 40), { { "lyid", layerId(2) } });
    layers << makeLayer(IconName, QRect(30, 70, 40, 40), IconColor, { { "lyid", layerId(3) } });
    QString error;
    const QString psd = write(m_psdDir.path(), u"hint_image.psd"_s, layers, mergedImage(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    bool marked = false;
    for (int i = 0; i < model.rowCount({}); ++i) {
        const QModelIndex index = model.index(i, 0, {});
        if (model.layerName(index) != QString::fromLatin1(ButtonName))
            continue;
        auto hint = model.layerHint(index);
        hint.type = QPsdExporterTreeItemModel::ExportHint::Native;
        hint.baseElement = QPsdExporterTreeItemModel::ExportHint::Button;
        hint.id = u"pressButton"_s;
        hint.imageSource = QString::fromLatin1(IconName);
        model.setLayerHint(index, hint);
        marked = true;
    }
    QVERIFY(marked);

    QTemporaryDir out;
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(QPsdExporterPlugin::plugin("SwiftUI")->exportTo(&model, out.path(), config));
    const QStringList images = PA::listImageFiles(out.path());
    const QString code = PA::readGeneratedCode(out.path());
    QVERIFY2(code.contains(u"Image(\""_s), qPrintable(code));
    // the icon's own pixels are the one asset, used by the Image view
    QCOMPARE(images.size(), 1);
    QCOMPARE(code.count(u"Image(\""_s), 1);
    QVERIFY2(!PA::isReported(PA::readUnsupportedReport(out.path()), QString::fromLatin1(IconName)),
             "the hint-marked image layer must not be reported");
}

// The Images exporter writes only the image layers' own pixels; what it does
// not paint is reported
void tst_PsdExporterPolicySwiftUI::imagesReportsWhatItLeavesOut()
{
    QTemporaryDir out;
    const PA::ExportResult r = exportPlugin("images", m_psds.value(QString::fromLatin1(PF::MultiplyId)), &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(PA::isReported(r.unsupported, QString::fromLatin1(PF::MultiplyLayerName), u"blend mode Multiply"_s),
             qPrintable(u"report: "_s + QString::number(r.unsupported.size())));
}

// With layers the merged image never stands in for the screen, even when no
// layer produces a view
void tst_PsdExporterPolicySwiftUI::layersThatProduceNothing_data()
{
    QTest::addColumn<bool>("adjustment"); // else a pixel layer
    QTest::addColumn<bool>("hidden");
    QTest::addColumn<int>("hintType");
    // empty: nothing to report
    QTest::addColumn<QString>("attribute");

    const int embed = QPsdExporterTreeItemModel::ExportHint::Embed;
    QTest::newRow("adjustment") << true << false << embed << u"adjustment layer Levels"_s;
    // reported, and no modifier is left without a view
    QTest::newRow("hidden adjustment") << true << true << embed << u"adjustment layer Levels"_s;
    QTest::newRow("skipped pixel") << false << false << int(QPsdExporterTreeItemModel::ExportHint::Skip) << QString();
    QTest::newRow("merged pixel") << false << false << int(QPsdExporterTreeItemModel::ExportHint::Merged)
        << u"merged export hint"_s;
}

void tst_PsdExporterPolicySwiftUI::layersThatProduceNothing()
{
    QFETCH(bool, adjustment);
    QFETCH(bool, hidden);
    QFETCH(int, hintType);
    QFETCH(QString, attribute);

    using namespace PF::detail;
    Layer layer = makeLayer(IconName, QRect(30, 70, 40, 40), IconColor, { { "lyid", layerId(2) } });
    if (adjustment) {
        layer = makeLayer(IconName, QRect(), QColor(),
                          { { "lyid", layerId(2) }, { "levl", QVariantMap() } });
        layer.record.setFlags(0x18);
    }
    if (hidden)
        layer.record.setFlags(layer.record.flags() | 0x02);
    QString error;
    const QString psd = write(m_psdDir.path(), u"nothing.psd"_s, { layer }, mergedImage(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QCOMPARE(model.rowCount({}), 1);
    const QModelIndex index = model.index(0, 0, {});
    auto hint = model.layerHint(index);
    hint.type = QPsdExporterTreeItemModel::ExportHint::Type(hintType);
    hint.visible = !hidden;
    model.setLayerHint(index, hint);

    QTemporaryDir out;
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(QPsdExporterPlugin::plugin("SwiftUI")->exportTo(&model, out.path(), config));
    QCOMPARE(PA::listImageFiles(out.path()), QStringList());
    const QString code = PA::readGeneratedCode(out.path());
    QVERIFY2(code.contains(QRegularExpression(u"var body: some View \\{\\s*ZStack \\{\\s*\\}\\s*\\.frame"_s)),
             qPrintable(code));
    const auto report = PA::readUnsupportedReport(out.path());
    if (attribute.isEmpty())
        QVERIFY(report.isEmpty());
    else
        QVERIFY(PA::isReported(report, QString::fromLatin1(IconName), attribute));
}

void tst_PsdExporterPolicySwiftUI::noLayersWritesMergedImage()
{
    QTemporaryDir out;
    const PA::ExportResult r = exportPlugin("SwiftUI", m_psds.value(QString::fromLatin1(PF::NoLayersId)), &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(r.images.size(), 1);
    QCOMPARE(r.code.count(u"Image(\""_s), 1);
}

QTEST_MAIN(tst_PsdExporterPolicySwiftUI)
#include "tst_psdexporter_policy_swiftui.moc"
