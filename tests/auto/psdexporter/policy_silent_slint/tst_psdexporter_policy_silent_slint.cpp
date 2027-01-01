// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Policy (owner, 2026-12-23): nothing is dropped silently. What the Slint
// exporter leaves out because of an export hint is reported:
//  - a Native hint element carries the layer's box only,
//  - a Native Button takes nothing from a group or adjustment layer source,
//  - a layer with the Merged hint that no button consumes has no element.
// A generated PSD (QPsdWriter, no ground truth, see policyfixtures.h).

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtPsdCore/QPsdSectionDividerSetting>

#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <algorithm>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;
using Hint = QPsdExporterTreeItemModel::ExportHint;

namespace {

QString writeFixture(const QString &dir, QString *error)
{
    using namespace PF::detail;
    quint32 id = 10;
    const auto shape = [&id](const QByteArray &name, const QHash<QByteArray, QVariant> &extra = {},
                             QPsdBlend::Mode mode = QPsdBlend::Normal) {
        const QRect rect(20, 20, 60, 60);
        QHash<QByteArray, QVariant> ali = extra;
        ali.insert("lyid", layerId(id++));
        ali.insert("SoCo", var(descriptor("null", { { "Clr ", rgb(QColor(200, 60, 40)) } })));
        ali.insert("vmsk", rectangleVectorMask(rect));
        return makeLayer(name, rect, QColor(), ali, mode);
    };
    const auto divider = [&id](const QByteArray &name, QPsdSectionDividerSetting::Type type) {
        QPsdSectionDividerSetting s;
        s.setType(type);
        s.setKey(QPsdBlend::PassThrough);
        return makeLayer(name, QRect(), QColor(),
                         { { "lyid", layerId(id++) }, { "lsct", QVariant::fromValue(s) } });
    };
    const auto end = [&divider] {
        return divider("</Layer group>", QPsdSectionDividerSetting::BoundingSectionDivider);
    };
    const auto pixel = [&id](const QByteArray &name, QPsdBlend::Mode mode = QPsdBlend::Normal) {
        return makeLayer(name, QRect(100, 20, 10, 10), QColor(255, 160, 0),
                         { { "lyid", layerId(id++) } }, mode);
    };

    const QPointF origin(20, 150);
    const QRectF bounds(QPointF(0, -24), QPointF(120, 6));
    const Layer text = makeLayer("Native Text", bounds.translated(origin).toAlignedRect(), QColor(), {
        { "lyid", layerId(id++) },
        { "TySh", typeTool(QString::fromLatin1(PF::TextContent), origin, bounds) },
    });
    Layer levels = makeLayer("Levels Source", QRect(), QColor(), {
        { "lyid", layerId(id++) },
        { "levl", QVariantMap() },
    });
    levels.record.setFlags(0x18);

    // A gradient fill, and a solid fill under a gradient overlay
    const QRect fillRect(120, 60, 60, 60);
    const Layer gradientShape = makeLayer("Native Gradient Fill", fillRect, QColor(), {
        { "lyid", layerId(id++) },
        { "GdFl", gradientFill(PF::GradientKind::Angle) },
        { "vmsk", rectangleVectorMask(fillRect) },
    });
    const QHash<QByteArray, QVariant> fill
        = gradientFill(PF::GradientKind::Angle).value<QPsdDescriptor>().data();
    const QVariant overlay = var(descriptor("GrFl", {
        { "enab", true },
        { "Md  ", enumValue("BlnM", "Nrml") },
        { "Opct", unitFloat("#Prc", 100.0) },
        { "Grad", fill.value("Grad") },
        { "Angl", fill.value("Angl") },
        { "Type", enumValue("GrdT", "Lnr ") },
        { "Algn", true },
        { "Scl ", fill.value("Scl ") },
        { "Ofst", fill.value("Ofst") },
    }));

    QList<Layer> layers {
        pixelLayer(),
        gradientShape,
        shape("Native Overlaid Fill", { { "lfx2", effects({ { "GrFl", overlay } }) } }),
        shape("Native Shape", { { "lfx2", effects({ { "OrGl", outerGlow() },
                                                    { "FrFX", stroke(Qt::red, 4.0) } }) } },
              QPsdBlend::Multiply),
        pixel("Native Image", QPsdBlend::Multiply),
        text,
        end(), shape("Group Child"), divider("Native Group", QPsdSectionDividerSetting::OpenFolder),
        end(), shape("Source Child"), divider("Folder Source", QPsdSectionDividerSetting::OpenFolder),
        levels,
        shape("Source Button"),
        pixel("Lonely Merged"),
        shape("Lonely Merged Shape"),
    };
    return write(dir, u"policy_silent_slint.psd"_s, layers, mergedImage(), error);
}

void setHints(QPsdExporterTreeItemModel *model)
{
    for (int i = 0; i < model->rowCount({}); ++i) {
        const QModelIndex index = model->index(i, 0, {});
        const QString name = model->layerName(index);
        auto hint = model->layerHint(index);
        if (name.startsWith(u"Native "_s)) {
            hint.type = Hint::Native;
            hint.baseElement = Hint::Container;
            hint.id = name;
        } else if (name == u"Source Button"_s) {
            hint.type = Hint::Native;
            hint.baseElement = Hint::Button;
            hint.id = name;
            hint.imageSource = u"Folder Source"_s;
            hint.textSource = u"Levels Source"_s;
        } else if (name.startsWith(u"Lonely Merged"_s)) {
            hint.type = Hint::Merged;
        } else {
            continue;
        }
        model->setLayerHint(index, hint);
    }
}

} // namespace

class tst_PsdExporterPolicySilentSlint : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void reported_data();
    void reported();
    void elementsKept_data();
    void elementsKept();
    void noImageGenerated();

private:
    QTemporaryDir m_dir;
    QTemporaryDir m_out;
    PA::ExportResult m_result;
};

void tst_PsdExporterPolicySilentSlint::initTestCase()
{
    QVERIFY(m_dir.isValid() && m_out.isValid());
    QString error;
    const QString psd = writeFixture(m_dir.path(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    setHints(&model);
    auto *exporter = QPsdExporterPlugin::plugin(PA::pluginKey(PA::Slint));
    QVERIFY(exporter);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(exporter->exportTo(&model, m_out.path(), config));
    m_result.images = PA::listImageFiles(m_out.path());
    m_result.unsupported = PA::readUnsupportedReport(m_out.path());
    m_result.code = PA::readGeneratedCode(m_out.path());
}

// The whole report of each layer: nothing missing, extra or twice
void tst_PsdExporterPolicySilentSlint::reported_data()
{
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QStringList>("attributes");

    QTest::newRow("native shape") << u"Native Shape"_s << QStringList {
        u"blend mode Multiply"_s, u"fill"_s, u"outer glow effect"_s, u"stroke effect"_s };
    QTest::newRow("native gradient fill") << u"Native Gradient Fill"_s
        << QStringList { u"angle gradient fill"_s };
    QTest::newRow("native fill under gradient overlay") << u"Native Overlaid Fill"_s
        << QStringList { u"fill"_s, u"gradient overlay effect"_s };
    QTest::newRow("native image") << u"Native Image"_s
        << QStringList { u"blend mode Multiply"_s, u"layer image"_s };
    QTest::newRow("native text") << u"Native Text"_s << QStringList { u"text"_s };
    QTest::newRow("native group") << u"Native Group"_s << QStringList {};
    QTest::newRow("native group child") << u"Group Child"_s << QStringList { u"layer"_s };
    QTest::newRow("button folder source") << u"Folder Source"_s
        << QStringList { u"button image source"_s };
    QTest::newRow("button adjustment source") << u"Levels Source"_s
        << QStringList { u"button text source"_s };
    QTest::newRow("lonely merged image") << u"Lonely Merged"_s
        << QStringList { u"merged export hint"_s };
    QTest::newRow("lonely merged shape") << u"Lonely Merged Shape"_s
        << QStringList { u"merged export hint"_s };
}

void tst_PsdExporterPolicySilentSlint::reported()
{
    QFETCH(QString, layer);
    QFETCH(QStringList, attributes);
    QStringList found;
    for (const auto &entry : std::as_const(m_result.unsupported)) {
        if (entry.first == layer)
            found.append(entry.second);
    }
    found.sort();
    QCOMPARE(found, attributes);
}

void tst_PsdExporterPolicySilentSlint::elementsKept_data()
{
    QTest::addColumn<QString>("element");

    QTest::newRow("native shape") << u"native-shape := Rectangle"_s;
    QTest::newRow("native gradient fill") << u"native-gradient-fill := Rectangle"_s;
    QTest::newRow("native fill under gradient overlay") << u"native-overlaid-fill := Rectangle"_s;
    QTest::newRow("native image") << u"native-image := Rectangle"_s;
    QTest::newRow("native text") << u"native-text := Rectangle"_s;
    QTest::newRow("native group") << u"native-group := Rectangle"_s;
    QTest::newRow("button") << u"source-button := Button"_s;
}

void tst_PsdExporterPolicySilentSlint::elementsKept()
{
    QFETCH(QString, element);
    QVERIFY2(m_result.code.contains(element), qPrintable(m_result.code));
}

// Only the ordinary pixel layer has an image file
void tst_PsdExporterPolicySilentSlint::noImageGenerated()
{
    QCOMPARE(m_result.images, QStringList { u"images/policy_pixel.png"_s });
}

QTEST_MAIN(tst_PsdExporterPolicySilentSlint)
#include "tst_psdexporter_policy_silent_slint.moc"
