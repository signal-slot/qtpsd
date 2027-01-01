// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// LVGL: a Native Button with an imageSource shows that layer's image instead of
// its own layer. The button is kept, and what its own layer has and the button
// does not draw is reported; no image is written for it. The PSD is generated
// (QPsdWriter, no ground truth, see policyfixtures.h).

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;

namespace {

const auto source = u"Source Shape"_s;
const auto shapeButton = u"Shape Button"_s;
const auto imageButton = u"Image Button"_s;
const auto clippedButton = u"Clipped Button"_s;
const auto plainButton = u"Plain Button"_s;

QString writeFixture(const QString &dir, QString *error)
{
    using namespace PF::detail;
    const QRect sourceRect(20, 20, 60, 60);
    const QRect shapeRect(100, 20, 40, 20);
    const QRect imageRect(100, 60, 40, 20);
    const auto shape = [](const QByteArray &name, const QRect &rect, quint32 id,
                          QPsdBlend::Mode mode) {
        const QVariant soco = var(descriptor("null", { { "Clr ", rgb(QColor(200, 60, 40)) } }));
        return makeLayer(name, rect, QColor(), {
            { "lyid", layerId(id) },
            { "SoCo", soco },
            { "vmsk", rectangleVectorMask(rect) },
        }, mode);
    };
    const Layer image = makeLayer(imageButton.toLatin1(), imageRect, QColor(40, 80, 200), {
        { "lyid", layerId(12) },
        { "vmsk", rectangleVectorMask(imageRect.adjusted(5, 5, -5, -5)) },
        { "iOpa", QVariant::fromValue(quint8(128)) },
        { "lfx2", effects({ { "OrGl", outerGlow() }, { "FrFX", stroke(Qt::green, 3) } }) },
    }, QPsdBlend::Multiply);
    Layer clipped = makeLayer(clippedButton.toLatin1(), imageRect, QColor(255, 255, 255),
                              { { "lyid", layerId(13) } }, QPsdBlend::Overlay);
    clipped.record.setClipping(QPsdLayerRecord::NonBase);
    const Layer plain = makeLayer(plainButton.toLatin1(), QRect(160, 20, 20, 20), QColor(),
                                  { { "lyid", layerId(14) } }, QPsdBlend::Normal, 128);
    // Bottom to top
    return write(dir, u"policy_silent_lvgl.psd"_s, {
        pixelLayer(),
        shape(source.toLatin1(), sourceRect, 10, QPsdBlend::Normal),
        shape(shapeButton.toLatin1(), shapeRect, 11, QPsdBlend::Screen),
        image,
        clipped,
        plain,
    }, mergedImage(), error);
}

} // namespace

class tst_PsdExporterPolicySilentLvgl : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void buttonsAreKept();
    void noImageBeyondTheSource();
    void omissionsAreReported_data();
    void omissionsAreReported();

private:
    QTemporaryDir m_dir;
    QTemporaryDir m_out;
    PA::ExportResult m_result;
};

void tst_PsdExporterPolicySilentLvgl::initTestCase()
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
    int buttons = 0;
    for (int i = 0; i < model.rowCount({}); ++i) {
        const QModelIndex index = model.index(i, 0, {});
        const QString name = model.layerName(index);
        if (!name.endsWith(u" Button"_s))
            continue;
        auto hint = model.layerHint(index);
        hint.type = QPsdExporterTreeItemModel::ExportHint::Native;
        hint.baseElement = QPsdExporterTreeItemModel::ExportHint::Button;
        hint.id = name.section(u' ', 0, 0).toLower() + u"Button"_s;
        hint.imageSource = source;
        model.setLayerHint(index, hint);
        ++buttons;
    }
    QCOMPARE(buttons, 4);

    auto *exporter = QPsdExporterPlugin::plugin(PA::pluginKey(PA::LVGL));
    QVERIFY(exporter);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(exporter->exportTo(&model, m_out.path(), config));
    m_result.images = PA::listImageFiles(m_out.path());
    m_result.unsupported = PA::readUnsupportedReport(m_out.path());
    m_result.code = PA::readGeneratedCode(m_out.path());
}

void tst_PsdExporterPolicySilentLvgl::buttonsAreKept()
{
    QVERIFY2(m_result.code.count(u"lv_button_create("_s) == 4, qPrintable(m_result.code));
}

void tst_PsdExporterPolicySilentLvgl::noImageBeyondTheSource()
{
    const QStringList expected = { u"images/policy_pixel.png"_s, u"images/source_shape.png"_s };
    QCOMPARE(m_result.images, expected);
}

void tst_PsdExporterPolicySilentLvgl::omissionsAreReported_data()
{
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QStringList>("attributes"); // sorted

    QTest::newRow("shape") << shapeButton
        << QStringList { u"blend mode Screen"_s, u"fill"_s };
    QTest::newRow("image") << imageButton
        << QStringList { u"blend mode Multiply"_s, u"layer image"_s, u"outer glow effect"_s,
                         u"stroke effect"_s, u"vector mask"_s };
    QTest::newRow("clipped") << clippedButton
        << QStringList { u"blend mode Overlay"_s, u"clipping mask"_s, u"layer image"_s };
    // Transparent pixels show nothing and the layer opacity is drawn on the button
    QTest::newRow("plain") << plainButton << QStringList {};
}

void tst_PsdExporterPolicySilentLvgl::omissionsAreReported()
{
    QFETCH(QString, layer);
    QFETCH(QStringList, attributes);
    QStringList reported;
    for (const auto &entry : std::as_const(m_result.unsupported)) {
        if (entry.first == layer)
            reported.append(entry.second);
    }
    reported.sort();
    QCOMPARE(reported, attributes);
}

QTEST_MAIN(tst_PsdExporterPolicySilentLvgl)
#include "tst_psdexporter_policy_silent_lvgl.moc"
