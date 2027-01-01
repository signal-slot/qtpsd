// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// QML targets (QtQuick, QtQuick NoGPU, Qt for MCUs): every attribute the
// exporter leaves out is reported, for
//  (1) layers with a Native hint: effects, blend mode, layer mask, clipping,
//  (2) layers with a Component hint: blend mode, layer mask, clipping,
//  (3) a layer with a Merged hint that no button names as its source,
//  (4) a pattern overlay on an image, text or group layer,
//  (5) a group or adjustment layer a Native Button names as its source.
// The elements are kept and no image is written for what is left out. The PSD
// is generated (QPsdWriter, no ground truth, see policyfixtures.h).

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtPsdCore/QPsdLayerMaskAdjustmentLayerData>
#include <QtPsdCore/QPsdSectionDividerSetting>

#include <QtCore/QBuffer>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <map>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;
using Hint = QPsdExporterTreeItemModel::ExportHint;

Q_DECLARE_METATYPE(PA::Exporter)

namespace {

const QRect LayerRect(40, 40, 60, 40);

// A raster mask over the layer rect that hides its left half
void setMask(PF::detail::Layer *layer)
{
    using namespace PF::detail;
    const QRect rect = LayerRect;
    QByteArray payload = u32(rect.top()) + u32(rect.left()) + u32(rect.bottom() + 1) + u32(rect.right() + 1);
    payload.append(4, '\0'); // default colour 0, flags 0, padding
    QByteArray section = u32(quint32(payload.size())) + payload;
    QBuffer buffer(&section);
    buffer.open(QIODevice::ReadOnly);
    layer->record.setLayerMaskAdjustmentLayerData(QPsdLayerMaskAdjustmentLayerData(&buffer));

    QByteArray pixels;
    for (int y = 0; y < rect.height(); ++y)
        pixels += QByteArray(rect.width() / 2, '\0') + QByteArray(rect.width() / 2, char(255));
    QPsdChannelInfo info;
    info.setId(QPsdChannelInfo::UserSuppliedLayerMask);
    info.setLength(quint32(2 + pixels.size()));
    auto infos = layer->record.channelInfo();
    infos.append(info);
    layer->record.setChannelInfo(infos);
    layer->channels.setChannelData(QPsdChannelInfo::UserSuppliedLayerMask, pixels);
    layer->channels.setChannelCompression(QPsdChannelInfo::UserSuppliedLayerMask, QPsdChannelImageData::RawData);
}

QVariant patternOverlay()
{
    using namespace PF::detail;
    return var(descriptor("patternFill", {
        { "enab", true },
        { "present", true },
        { "showInDialog", true },
        { "Md  ", enumValue("BlnM", "Nrml") },
        { "Opct", unitFloat("#Prc", 100.0) },
        { "Ptrn", var(descriptor("Ptrn", { { "Nm  ", u"Dots"_s }, { "Idnt", u"policy-dots"_s } })) },
        { "Angl", unitFloat("#Ang", 0.0) },
        { "Scl ", unitFloat("#Prc", 100.0) },
        { "Algn", true },
    }));
}

QVariant dropShadow()
{
    using namespace PF::detail;
    return var(descriptor("DrSh", {
        { "enab", true },
        { "present", true },
        { "showInDialog", true },
        { "Md  ", enumValue("BlnM", "Mltp") },
        { "Clr ", rgb(Qt::black) },
        { "Opct", unitFloat("#Prc", 75.0) },
        { "uglg", false },
        { "lagl", unitFloat("#Ang", 120.0) },
        { "Dstn", unitFloat("#Pxl", 4.0) },
        { "Ckmt", unitFloat("#Pxl", 0.0) },
        { "blur", unitFloat("#Pxl", 4.0) },
        { "Nose", unitFloat("#Prc", 0.0) },
        { "AntA", false },
        { "layerConceals", true },
    }));
}

QVariant gradientOverlay()
{
    using namespace PF::detail;
    QPsdDescriptor fill = gradientFill(PF::GradientKind::Angle).value<QPsdDescriptor>();
    auto data = fill.data();
    Items items = {
        { "enab", true },
        { "Md  ", enumValue("BlnM", "Nrml") },
        { "Opct", unitFloat("#Prc", 100.0) },
    };
    for (const QByteArray &key : { "Grad"_ba, "Angl"_ba, "Type"_ba, "Algn"_ba, "Scl "_ba, "Ofst"_ba })
        items.append({ key, data.value(key) });
    return var(descriptor("GrFl", items));
}

QString writeFixture(const QString &dir, QString *error)
{
    using namespace PF::detail;
    quint32 id = 10;
    const auto pixels = [&](const QByteArray &name, QPsdBlend::Mode mode = QPsdBlend::Normal, const Items &fx = {}) {
        QHash<QByteArray, QVariant> info { { "lyid", layerId(id++) } };
        if (!fx.isEmpty())
            info.insert("lfx2", effects(fx));
        return makeLayer(name, LayerRect, QColor(40, 80, 200), info, mode);
    };
    const auto shape = [&](const QByteArray &name, QPsdBlend::Mode mode = QPsdBlend::Normal, const Items &fx = {}) {
        QHash<QByteArray, QVariant> info {
            { "lyid", layerId(id++) },
            { "SoCo", var(descriptor("null", { { "Clr ", rgb(QColor(200, 60, 40)) } })) },
            { "vmsk", rectangleVectorMask(LayerRect) },
        };
        if (!fx.isEmpty())
            info.insert("lfx2", effects(fx));
        return makeLayer(name, LayerRect, QColor(), info, mode);
    };
    // The records of a group with one child, bottom to top
    const auto group = [&](const QByteArray &name, const QByteArray &child, QPsdBlend::Mode mode, const Items &fx = {}) {
        const auto divider = [](QPsdSectionDividerSetting::Type type, QPsdBlend::Mode key) {
            QPsdSectionDividerSetting s;
            s.setType(type);
            s.setKey(key);
            return QVariant::fromValue(s);
        };
        QHash<QByteArray, QVariant> info {
            { "lyid", layerId(id++) },
            { "lsct", divider(QPsdSectionDividerSetting::OpenFolder, mode) },
        };
        if (!fx.isEmpty())
            info.insert("lfx2", effects(fx));
        return QList<Layer> {
            makeLayer("</Layer group>", QRect(), QColor(), {
                { "lyid", layerId(id++) },
                { "lsct", divider(QPsdSectionDividerSetting::BoundingSectionDivider, QPsdBlend::Normal) } }),
            pixels(child),
            makeLayer(name, QRect(), QColor(), info, mode),
        };
    };
    const auto masked = [](Layer layer) {
        setMask(&layer);
        return layer;
    };
    const auto clipped = [](Layer layer) {
        layer.record.setClipping(QPsdLayerRecord::NonBase);
        return layer;
    };
    const Items pattern { { "patternFill", patternOverlay() } };

    QList<Layer> layers { pixelLayer() };
    // (1)
    layers << masked(shape("Native Shape", QPsdBlend::Screen,
                           { { "DrSh", dropShadow() }, { "OrGl", outerGlow() }, { "GrFl", gradientOverlay() },
                             { "patternFill", patternOverlay() }, { "FrFX", stroke(Qt::green, 3) } }));
    layers << clipped(pixels("Native Image", QPsdBlend::Dissolve, { { "FrFX", stroke(Qt::green, 3) } }));
    layers << group("Native Group", "Native Group Child", QPsdBlend::Multiply);
    layers << shape("Native Plain");
    // (2)
    layers << masked(shape("Component Shape", QPsdBlend::Overlay));
    layers << clipped(masked(pixels("Component Image", QPsdBlend::Multiply)));
    layers << group("Component Group", "Component Group Child", QPsdBlend::Multiply);
    layers << shape("Component Plain");
    // (3)
    layers << pixels("Merged Alone") << pixels("Merged Hidden") << shape("Merged Source") << shape("Image Button");
    // (4)
    layers << pixels("Pattern Image", QPsdBlend::Normal, pattern);
    const QRectF bounds(QPointF(0, -24), QPointF(120, 6));
    layers << makeLayer("Pattern Text", bounds.translated(40, 100).toAlignedRect(), QColor(), {
        { "lyid", layerId(id++) },
        { "TySh", typeTool(u"Policy"_s, QPointF(40, 100), bounds) },
        { "lfx2", effects(pattern) },
    });
    layers << group("Pattern Group", "Pattern Group Child", QPsdBlend::PassThrough, pattern);
    // (5)
    layers << group("Source Group", "Source Group Child", QPsdBlend::PassThrough);
    const auto levels = [](int in, int high) {
        return QVariantMap { { u"shadowInput"_s, in }, { u"highlightInput"_s, high },
                             { u"shadowOutput"_s, 0 }, { u"highlightOutput"_s, 255 },
                             { u"midtoneInput"_s, 100 } };
    };
    Layer adjustment = makeLayer("Source Levels", QRect(), QColor(), {
        { "lyid", layerId(id++) },
        { "levl", QVariantMap { { u"rgb"_s, levels(20, 235) }, { u"red"_s, levels(0, 255) },
                                { u"green"_s, levels(0, 255) }, { u"blue"_s, levels(0, 255) } } },
    });
    adjustment.record.setFlags(0x18);
    layers << adjustment << shape("Group Button") << shape("Levels Button");
    return write(dir, u"policy_silent_qml.psd"_s, layers, mergedImage(), error);
}

// "Native Shape" -> "nativeShape"
QString idOf(const QString &name)
{
    QString id = name;
    id.remove(u' ');
    id[0] = id[0].toLower();
    return id;
}

void setHints(QPsdExporterTreeItemModel *model, const QModelIndex &parent = {})
{
    static const QHash<QString, QString> sources {
        { u"Image Button"_s, u"Merged Source"_s },
        { u"Group Button"_s, u"Source Group"_s },
        { u"Levels Button"_s, u"Source Levels"_s },
    };
    for (int row = 0; row < model->rowCount(parent); ++row) {
        const QModelIndex index = model->index(row, 0, parent);
        setHints(model, index);
        const QString name = model->layerName(index);
        if (name.endsWith(u" Child"_s))
            continue;
        Hint hint = model->layerHint(index);
        if (name.startsWith(u"Native "_s)) {
            hint.type = Hint::Native;
            hint.baseElement = Hint::Container;
            hint.id = idOf(name);
        } else if (name.startsWith(u"Component "_s)) {
            hint.type = Hint::Component;
            hint.componentName = QString(name).remove(u' ');
            hint.id = idOf(name);
        } else if (name.startsWith(u"Merged "_s)) {
            hint.type = Hint::Merged;
            hint.visible = name != u"Merged Hidden"_s;
        } else if (sources.contains(name)) {
            hint.type = Hint::Native;
            hint.baseElement = Hint::Button;
            hint.id = idOf(name);
            hint.imageSource = sources.value(name);
        } else if (name.startsWith(u"Pattern "_s)) {
            hint.id = idOf(name);
        } else {
            continue;
        }
        model->setLayerHint(index, hint);
    }
}

const QList<PA::Exporter> Targets { PA::QtQuick, PA::QtQuickNoGPU, PA::QtForMCU };

} // namespace

class tst_PsdExporterPolicySilentQml : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void omissionsAreReported_data();
    void omissionsAreReported();
    void elementsAreKept_data();
    void elementsAreKept();
    void noImageForOmissions_data();
    void noImageForOmissions();

private:
    QTemporaryDir m_dir;
    std::map<PA::Exporter, PA::ExportResult> m_results;
};

void tst_PsdExporterPolicySilentQml::initTestCase()
{
    QVERIFY(m_dir.isValid());
    QString error;
    const QString psd = writeFixture(m_dir.path(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    for (const PA::Exporter target : Targets) {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&guiModel);
        model.load(psd);
        setHints(&model);

        auto *exporter = QPsdExporterPlugin::plugin(PA::pluginKey(target));
        QVERIFY(exporter);
        // The plugin is a shared instance: put its effect mode back
        const QVariant previousMode = exporter->property("effectMode");
        if (target != PA::QtForMCU)
            QVERIFY(exporter->setProperty("effectMode", target == PA::QtQuickNoGPU ? "NoGPU" : "EffectMaker"));
        QPsdExporterPlugin::ExportConfig config;
        config.targetSize = model.size();
        const QString out = m_dir.filePath(QString::number(target));
        QVERIFY(QDir().mkpath(out));
        const bool exported = exporter->exportTo(&model, out, config);
        if (target != PA::QtForMCU)
            exporter->setProperty("effectMode", previousMode);
        QVERIFY(exported);

        PA::ExportResult &result = m_results[target];
        result.dir = out;
        result.images = PA::listImageFiles(out);
        result.unsupported = PA::readUnsupportedReport(out);
        result.code = PA::readGeneratedCode(out);
    }
}

void tst_PsdExporterPolicySilentQml::omissionsAreReported_data()
{
    QTest::addColumn<PA::Exporter>("target");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QStringList>("attributes"); // all of the layer's, sorted

    for (const PA::Exporter target : Targets) {
        const auto row = [&](const QString &layer, QStringList attributes, const QStringList &noGpuOnly = {}) {
            if (target != PA::QtQuick)
                attributes += noGpuOnly;
            attributes.sort();
            QTest::addRow("%s: %s", PA::label(target), qPrintable(layer)) << target << layer << attributes;
        };
        // (1) outputBase() draws the drop shadow outside NoGPU
        row(u"Native Shape"_s,
            { u"blend mode Screen"_s, u"gradient overlay effect"_s, u"layer mask"_s, u"outer glow effect"_s,
              u"pattern overlay effect"_s, u"stroke effect"_s },
            { u"drop shadow effect"_s });
        row(u"Native Image"_s, { u"blend mode Dissolve"_s, u"clipping mask"_s, u"stroke effect"_s });
        row(u"Native Group"_s, { u"group blend mode Multiply"_s });
        row(u"Native Plain"_s, {});
        // (2) the picture of an image layer has the mask in its alpha
        row(u"Component Shape"_s, { u"blend mode Overlay"_s, u"layer mask"_s });
        row(u"Component Image"_s, { u"blend mode Multiply"_s, u"clipping mask"_s });
        row(u"Component Group"_s, { u"group blend mode Multiply"_s });
        row(u"Component Plain"_s, {});
        // (3)
        row(u"Merged Alone"_s, { u"merged export hint"_s });
        row(u"Merged Hidden"_s, {});
        row(u"Merged Source"_s, {});
        // (4)
        row(u"Pattern Image"_s, { u"pattern overlay effect"_s });
        row(u"Pattern Text"_s, { u"pattern overlay effect"_s });
        row(u"Pattern Group"_s, { u"pattern overlay effect"_s });
        // (5)
        row(u"Source Group"_s, { u"native button content layer"_s });
        row(u"Source Levels"_s, { u"native button content layer"_s });
    }
}

void tst_PsdExporterPolicySilentQml::omissionsAreReported()
{
    QFETCH(PA::Exporter, target);
    QFETCH(QString, layer);
    QFETCH(QStringList, attributes);
    QStringList reported;
    for (const auto &entry : std::as_const(m_results[target].unsupported)) {
        if (entry.first == layer)
            reported.append(entry.second);
    }
    reported.sort();
    QCOMPARE(reported, attributes);
}

void tst_PsdExporterPolicySilentQml::elementsAreKept_data()
{
    QTest::addColumn<PA::Exporter>("target");
    for (const PA::Exporter target : Targets)
        QTest::addRow("%s", PA::label(target)) << target;
}

void tst_PsdExporterPolicySilentQml::elementsAreKept()
{
    QFETCH(PA::Exporter, target);
    const PA::ExportResult &result = m_results[target];
    for (const QString &id : { u"nativeShape"_s, u"nativeImage"_s, u"nativeGroup"_s, u"nativePlain"_s,
                               u"componentShape"_s, u"componentImage"_s, u"componentGroup"_s, u"componentPlain"_s,
                               u"patternImage"_s, u"patternText"_s, u"patternGroup"_s,
                               u"imageButton"_s, u"groupButton"_s, u"levelsButton"_s }) {
        const QRegularExpression element(u"\\bid: %1\\b"_s.arg(id));
        QVERIFY2(result.code.contains(element), qPrintable(id + u'\n' + result.code));
    }
    for (const QString &component : { u"ComponentShape"_s, u"ComponentImage"_s, u"ComponentGroup"_s })
        QVERIFY2(QFile::exists(result.dir + u'/' + component + u".ui.qml"_s), qPrintable(component));
}

void tst_PsdExporterPolicySilentQml::noImageForOmissions_data()
{
    elementsAreKept_data();
}

// Only the image layers that are drawn, and the shape a person marked as the
// image of a button
void tst_PsdExporterPolicySilentQml::noImageForOmissions()
{
    QFETCH(PA::Exporter, target);
    const QStringList expected {
        u"images/component_group_child.png"_s,
        u"images/component_image.png"_s,
        u"images/merged_source.png"_s,
        u"images/pattern_group_child.png"_s,
        u"images/pattern_image.png"_s,
        u"images/policy_pixel.png"_s,
    };
    QCOMPARE(m_results[target].images, expected);
}

QTEST_MAIN(tst_PsdExporterPolicySilentQml)
#include "tst_psdexporter_policy_silent_qml.moc"
