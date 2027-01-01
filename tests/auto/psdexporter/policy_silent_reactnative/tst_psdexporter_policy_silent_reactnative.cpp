// Copyright (C) 2027 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Policy (owner, 2026-12-23): nothing is dropped silently. The React Native
// exporter emits no element for
//  - a layer with the Merged export hint that no Native Button consumes, and
//  - a Native Button source that is neither text, image nor shape,
// so each is a line of unsupported_attributes.txt, and no image is written for
// it. The generated PSD (QPsdWriter, see policyfixtures.h) is no ground truth.

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtCore/QTemporaryDir>
#include <QtPsdCore/qpsdsectiondividersetting.h>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;

namespace {

const auto unusedMerged = u"Unused Merged"_s;
const auto hiddenMerged = u"Hidden Merged"_s;
const auto consumedMerged = u"Consumed Merged"_s;
const auto sourceGroup = u"Source Group"_s;
const auto sourceLevels = u"Source Levels"_s;
const auto groupButton = u"Button Of Group"_s;
const auto levelsButton = u"Button Of Levels"_s;
const auto textButton = u"Button Of Merged"_s;

QVariant divider(QPsdSectionDividerSetting::Type type)
{
    QPsdSectionDividerSetting setting;
    setting.setType(type);
    setting.setKey(QPsdBlend::PassThrough);
    return QVariant::fromValue(setting);
}

QString writeFixture(const QString &dir, QString *error)
{
    using namespace PF::detail;
    quint32 id = 10;
    const auto square = [&id](const QString &name, int x, int y) {
        return makeLayer(name.toLatin1(), QRect(x, y, 20, 20), QColor(200, 60, 40),
                         { { "lyid", layerId(id++) } });
    };
    Layer hidden = square(hiddenMerged, 40, 10);
    hidden.record.setFlags(0x0a); // bit 1: not visible

    const auto levels = [](int shadowIn, int highlightIn) {
        return QVariantMap {
            { u"shadowInput"_s, shadowIn },
            { u"highlightInput"_s, highlightIn },
            { u"shadowOutput"_s, 0 },
            { u"highlightOutput"_s, 255 },
            { u"midtoneInput"_s, 100 },
        };
    };
    Layer adjustment = makeLayer(sourceLevels.toLatin1(), QRect(), QColor(), {
        { "lyid", layerId(30) },
        { "levl", QVariantMap { { u"rgb"_s, levels(20, 235) }, { u"red"_s, levels(0, 255) },
                                { u"green"_s, levels(0, 255) }, { u"blue"_s, levels(0, 255) } } },
    });
    adjustment.record.setFlags(0x18);

    return write(dir, u"policy_silent_reactnative.psd"_s, {
        pixelLayer(),
        square(unusedMerged, 10, 10),
        hidden,
        square(consumedMerged, 70, 10),
        makeLayer("</Layer group>", QRect(), QColor(),
                  { { "lyid", layerId(31) },
                    { "lsct", divider(QPsdSectionDividerSetting::BoundingSectionDivider) } }),
        square(u"Group Child"_s, 100, 10),
        makeLayer(sourceGroup.toLatin1(), QRect(), QColor(),
                  { { "lyid", layerId(32) },
                    { "lsct", divider(QPsdSectionDividerSetting::OpenFolder) } }),
        adjustment,
        square(groupButton, 10, 150),
        square(levelsButton, 40, 150),
        square(textButton, 70, 150),
    }, mergedImage(), error);
}

void setHints(QPsdExporterTreeItemModel *model)
{
    for (int i = 0; i < model->rowCount({}); ++i) {
        const QModelIndex index = model->index(i, 0, {});
        const QString name = model->layerName(index);
        auto hint = model->layerHint(index);
        if (name == unusedMerged || name == hiddenMerged || name == consumedMerged) {
            hint.type = QPsdExporterTreeItemModel::ExportHint::Merged;
        } else if (name == groupButton || name == levelsButton || name == textButton) {
            hint.type = QPsdExporterTreeItemModel::ExportHint::Native;
            hint.baseElement = QPsdExporterTreeItemModel::ExportHint::Button;
            if (name == groupButton) {
                hint.id = u"groupButton"_s;
                hint.imageSource = sourceGroup;
            } else if (name == levelsButton) {
                hint.id = u"levelsButton"_s;
                hint.imageSource = sourceLevels;
            } else {
                hint.id = u"mergedButton"_s;
                hint.imageSource = consumedMerged;
            }
        } else {
            continue;
        }
        model->setLayerHint(index, hint);
    }
}

} // namespace

class tst_PsdExporterPolicySilentReactNative : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void omissionIsReported_data();
    void omissionIsReported();
    void consumedMergedLayerIsNotReported();

private:
    QTemporaryDir m_dir;
    QTemporaryDir m_out;
    PA::ExportResult m_result;
};

void tst_PsdExporterPolicySilentReactNative::initTestCase()
{
    QVERIFY(m_dir.isValid());
    QVERIFY(m_out.isValid());
    QString error;
    const QString psd = writeFixture(m_dir.path(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    setHints(&model);

    auto *exporter = QPsdExporterPlugin::plugin(PA::pluginKey(PA::ReactNative));
    QVERIFY(exporter);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(exporter->exportTo(&model, m_out.path(), config));
    m_result.images = PA::listImageFiles(m_out.path());
    m_result.unsupported = PA::readUnsupportedReport(m_out.path());
    m_result.code = PA::readGeneratedCode(m_out.path());
}

void tst_PsdExporterPolicySilentReactNative::omissionIsReported_data()
{
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QString>("attribute");

    QTest::newRow("merged hint, no button") << unusedMerged << u"merged export hint"_s;
    QTest::newRow("merged hint, hidden layer") << hiddenMerged << u"merged export hint"_s;
    QTest::newRow("button source is a group") << sourceGroup << u"native button content layer"_s;
    QTest::newRow("button source is an adjustment") << sourceLevels << u"native button content layer"_s;
}

void tst_PsdExporterPolicySilentReactNative::omissionIsReported()
{
    QFETCH(QString, layer);
    QFETCH(QString, attribute);

    QStringList attributes;
    for (const auto &entry : std::as_const(m_result.unsupported)) {
        if (entry.first == layer)
            attributes.append(entry.second);
    }
    QCOMPARE(attributes, QStringList { attribute });

    // The only images are the ordinary pixel layer's and the one a button
    // names as its imageSource (export hint): none for an omitted layer
    QCOMPARE(m_result.images, (QStringList { u"assets/images/consumed_merged.png"_s,
                                             u"assets/images/policy_pixel.png"_s }));
    // The buttons are kept
    for (const QString &press : { u"onGroupButtonPress"_s, u"onLevelsButtonPress"_s })
        QVERIFY2(m_result.code.contains(press), qPrintable(m_result.code));
}

void tst_PsdExporterPolicySilentReactNative::consumedMergedLayerIsNotReported()
{
    QVERIFY(!PA::isReported(m_result.unsupported, consumedMerged));
}

QTEST_MAIN(tst_PsdExporterPolicySilentReactNative)
#include "tst_psdexporter_policy_silent_reactnative.moc"
