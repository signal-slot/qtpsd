// Copyright (C) 2027 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// What the SwiftUI exporter leaves out is reported: attributes of the layers a
// Native Button draws in its label (textSource / imageSource), and the content
// of Native and Component hint layers that get no view. The PSD is written with
// QPsdWriter (../shared/policyfixtures.h); it is no Photoshop file and is used
// only to check what the exporter keeps, reports and writes.

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtCore/QTemporaryDir>
#include <QtPsdCore/QPsdSectionDividerSetting>
#include <QtPsdCore/QPsdTypeToolObjectSetting>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;
using namespace PolicyFixtures::detail;
using Hint = QPsdExporterTreeItemModel::ExportHint;

namespace {

QStringList *warnings = nullptr;

void collectWarnings(QtMsgType type, const QMessageLogContext &, const QString &message)
{
    if (warnings && type == QtWarningMsg)
        warnings->append(message);
}

// A closed triangle: a shape whose outline is a path
QByteArray triangleMask()
{
    const auto record = [](quint16 type, const QByteArray &body) {
        QByteArray b = u16(type) + body;
        b.append(QByteArray(26 - b.size(), '\0'));
        return b;
    };
    QByteArray out = u32(3) + u32(0);
    out += record(6, {});
    out += record(8, u16(0));
    out += record(0, u16(3) + u16(0xffff) + u16(0));
    for (const QPointF &p : { QPointF(100, 10), QPointF(140, 60), QPointF(60, 60) }) {
        const QByteArray point = pathNumber(p.y() / PF::CanvasHeight) + pathNumber(p.x() / PF::CanvasWidth);
        out += record(1, point + point + point);
    }
    return out;
}

} // namespace

class tst_PsdExporterPolicySilentSwiftUI : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void reported_data();
    void reported();
    void notReported_data();
    void notReported();
    void elementsAndImages();
    void sharedSourceReportedOnce();

private:
    QTemporaryDir m_psdDir;
    QTemporaryDir m_out;
    QList<QPair<QString, QString>> m_report;
    QStringList m_warnings;
};

void tst_PsdExporterPolicySilentSwiftUI::initTestCase()
{
    QVERIFY(m_psdDir.isValid() && m_out.isValid());

    quint32 id = 1;
    const QColor color(255, 160, 0);
    const QRect rect(10, 10, 40, 40);
    const auto pixel = [&](const QByteArray &name, const QHash<QByteArray, QVariant> &extra = {},
                           QPsdBlend::Mode mode = QPsdBlend::Normal) {
        QHash<QByteArray, QVariant> ali = extra;
        ali.insert("lyid", layerId(id++));
        return makeLayer(name, rect, color, ali, mode);
    };
    const auto shape = [&](const QByteArray &name, QHash<QByteArray, QVariant> ali) {
        ali.insert("lyid", layerId(id++));
        if (!ali.contains("vmsk"))
            ali.insert("vmsk", rectangleVectorMask(rect));
        return makeLayer(name, rect, QColor(), ali);
    };
    const QVariant soco = var(descriptor("null", { { "Clr ", rgb(color) } }));
    const auto text = [&](const QByteArray &name, const QByteArray &warp = "warpNone",
                          const QHash<QByteArray, QVariant> &extra = {},
                          QPsdBlend::Mode mode = QPsdBlend::Normal) {
        const QPointF origin(40, 100);
        const QRectF bounds(QPointF(0, -24), QPointF(60, 6));
        auto tysh = typeTool(u"Tap"_s, origin, bounds).value<QPsdTypeToolObjectSetting>();
        tysh.setWarpData(descriptor("warp", {
            { "warpStyle", enumValue("warpStyle", warp) },
            { "warpValue", warp == "warpNone" ? 0.0 : 30.0 },
            { "warpPerspective", 0.0 },
            { "warpPerspectiveOther", 0.0 },
            { "warpRotate", enumValue("Ornt", "Hrzn") },
        }));
        QHash<QByteArray, QVariant> ali = extra;
        ali.insert("lyid", layerId(id++));
        ali.insert("TySh", QVariant::fromValue(tysh));
        return makeLayer(name, bounds.translated(origin).toAlignedRect(), QColor(), ali, mode);
    };
    const auto divider = [&](const QByteArray &name, QPsdSectionDividerSetting::Type type) {
        QPsdSectionDividerSetting setting;
        setting.setType(type);
        return makeLayer(name, QRect(), QColor(),
                         { { "lyid", layerId(id++) }, { "lsct", QVariant::fromValue(setting) } });
    };
    const auto open = [&](const QByteArray &name) {
        return divider(name, QPsdSectionDividerSetting::OpenFolder);
    };
    const auto end = [&] {
        return divider("</Layer group>", QPsdSectionDividerSetting::BoundingSectionDivider);
    };
    const QVariant glowEffects = effects({ { "OrGl", outerGlow() } });
    const QVariant overlayAndStroke = effects({
        { "GrFl", var(descriptor("GrFl", { { "enab", true } })) },
        { "FrFX", stroke(Qt::red, 2.0) },
    });

    const QVariant shadowOverlayAndStroke = effects({
        { "DrSh", outerGlow() },
        { "GrFl", var(descriptor("GrFl", { { "enab", true } })) },
        { "FrFX", stroke(Qt::red, 2.0) },
    });
    PF::StrokeShapeOptions strokeOptions;
    strokeOptions.vectorStroke = true;

    auto hidden = shape("NativeHidden", { { "SoCo", soco }, { "lfx2", glowEffects } });
    hidden.record.setFlags(hidden.record.flags() | 0x02);
    auto hiddenChild = pixel("HiddenChild");
    hiddenChild.record.setFlags(hiddenChild.record.flags() | 0x02);

    // bottom to top
    const QList<Layer> layers {
        // Button sources
        text("SrcText", "warpArc", { { "lfx2", glowEffects } }, QPsdBlend::Dissolve),
        pixel("SrcImage", { { "lfx2", glowEffects } }),
        shape("SrcShape", { { "SoCo", soco }, { "lfx2", glowEffects } }),
        end(), pixel("SrcGroupChild"), open("SrcGroup"),
        pixel("ButtonA"), pixel("ButtonB"), pixel("ButtonC"), pixel("ButtonD"),
        // Native hint
        pixel("NativeImage", { { "lfx2", shadowOverlayAndStroke }, { "iOpa", QVariant::fromValue<quint8>(128) } }),
        shape("NativeSolid", { { "SoCo", soco }, { "vstk", vectorStroke(strokeOptions) } }),
        shape("NativeGradient", { { "GdFl", gradientFill(PF::GradientKind::Angle) } }),
        shape("NativePath", { { "SoCo", soco }, { "vmsk", triangleMask() } }),
        text("NativeText", "warpArc"),
        end(), pixel("GroupChild"), hiddenChild, pixel("MergedChild"), open("NativeGroup"),
        hidden,
        // Component hint
        text("CompText", "warpArc"),
        shape("CompShape", { { "SoCo", soco }, { "lfx2", glowEffects } }),
        pixel("CompImage", { { "lfx2", overlayAndStroke } }),
        end(), pixel("CompChild"), open("CompGroup"),
    };
    QString error;
    const QString psd = write(m_psdDir.path(), u"silent.psd"_s, layers, mergedImage(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);

    QStringList found;
    const std::function<void(const QModelIndex &)> setHints = [&](const QModelIndex &parent) {
        for (int i = 0; i < model.rowCount(parent); ++i) {
            const QModelIndex index = model.index(i, 0, parent);
            setHints(index);
            const QString name = model.layerName(index);
            auto hint = model.layerHint(index);
            if (name.startsWith(u"Button"_s)) {
                hint.type = Hint::Native;
                hint.baseElement = Hint::Button;
                hint.textSource = name == u"ButtonC"_s ? u"SrcShape"_s : u"SrcText"_s;
                hint.imageSource = name == u"ButtonD"_s ? u"SrcGroup"_s : u"SrcImage"_s;
                if (name == u"ButtonB"_s || name == u"ButtonC"_s)
                    hint.imageSource.clear();
                if (name == u"ButtonD"_s)
                    hint.textSource.clear();
            } else if (name.startsWith(u"Native"_s)) {
                hint.type = Hint::Native;
                hint.baseElement = Hint::Container;
                hint.visible = name != u"NativeHidden"_s;
            } else if (name.startsWith(u"Comp"_s) && name != u"CompChild"_s) {
                hint.type = Hint::Component;
                hint.componentName = name;
            } else if (name == u"MergedChild"_s) {
                hint.type = Hint::Merged;
            } else {
                continue;
            }
            hint.id = name;
            model.setLayerHint(index, hint);
            found.append(name);
        }
    };
    setHints({});
    QCOMPARE(found.size(), 16);

    auto *exporter = QPsdExporterPlugin::plugin("SwiftUI");
    QVERIFY(exporter);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    warnings = &m_warnings;
    const auto previous = qInstallMessageHandler(collectWarnings);
    const bool ok = exporter->exportTo(&model, m_out.path(), config);
    qInstallMessageHandler(previous);
    warnings = nullptr;
    QVERIFY(ok);
    m_report = PA::readUnsupportedReport(m_out.path());
}

void tst_PsdExporterPolicySilentSwiftUI::reported_data()
{
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QString>("attribute");
    const auto row = [](const char *layer, const char *attribute) {
        QTest::addRow("%s: %s", layer, attribute) << QString::fromLatin1(layer) << QString::fromLatin1(attribute);
    };
    // Button label sources
    row("SrcText", "text warp");
    row("SrcText", "blend mode Dissolve");
    row("SrcText", "outer glow effect");
    row("SrcImage", "outer glow effect");
    row("SrcShape", "outer glow effect");
    row("SrcGroup", "button label");
    // Native hint
    row("NativeImage", "layer image");
    row("NativeImage", "gradient overlay effect");
    row("NativeImage", "stroke effect");
    row("NativeImage", "drop shadow effect");
    row("NativeImage", "fill opacity");
    row("NativeSolid", "fill");
    row("NativeSolid", "stroke");
    row("NativeGradient", "angle gradient fill");
    row("NativePath", "fill");
    row("NativePath", "vector mask");
    row("NativeText", "text");
    row("GroupChild", "layer");
    row("MergedChild", "merged export hint");
    row("NativeHidden", "outer glow effect");
    row("ButtonA", "layer image");
    // Component hint
    row("CompText", "text");
    row("CompShape", "fill");
    row("CompShape", "outer glow effect");
    row("CompImage", "layer image");
    row("CompImage", "gradient overlay effect");
    row("CompImage", "stroke effect");
}

void tst_PsdExporterPolicySilentSwiftUI::reported()
{
    QFETCH(QString, layer);
    QFETCH(QString, attribute);
    QCOMPARE(m_report.count({ layer, attribute }), 1);
}

void tst_PsdExporterPolicySilentSwiftUI::notReported_data()
{
    QTest::addColumn<QString>("layer");
    // empty: nothing at all
    QTest::addColumn<QString>("attribute");
    // Content that is not drawn has no attributes of its own to report
    QTest::newRow("native text warp") << u"NativeText"_s << u"text warp"_s;
    QTest::newRow("component text warp") << u"CompText"_s << u"text warp"_s;
    // A folder source only as 'button label', and not its children
    QTest::newRow("source group child") << u"SrcGroupChild"_s << QString();
    QTest::newRow("hidden child") << u"HiddenChild"_s << QString();
    QTest::newRow("hidden native fill") << u"NativeHidden"_s << u"fill"_s;
    // A component group's layers are drawn
    QTest::newRow("component group") << u"CompGroup"_s << QString();
    QTest::newRow("component group child") << u"CompChild"_s << QString();
}

void tst_PsdExporterPolicySilentSwiftUI::notReported()
{
    QFETCH(QString, layer);
    QFETCH(QString, attribute);
    QVERIFY(!PA::isReported(m_report, layer, attribute));
}

void tst_PsdExporterPolicySilentSwiftUI::elementsAndImages()
{
    const QString code = PA::readGeneratedCode(m_out.path());
    QCOMPARE(code.count(u"Button(action: {})"_s), 4);
    // NativeImage, NativeSolid, NativeGradient, NativePath, NativeText,
    // NativeGroup, NativeHidden, and the body of the CompGroup component
    QVERIFY2(code.count(QRegularExpression(u"\\bGroup \\{"_s)) >= 7, qPrintable(code));
    for (const char *view : { "CompText", "CompShape", "CompImage", "CompGroup" }) {
        const QString name = QString::fromLatin1(view);
        QVERIFY2(QFile::exists(m_out.filePath(u"Views/%1.swift"_s.arg(name))), view);
        QVERIFY2(code.contains(QRegularExpression(u"^\\s*%1$"_s.arg(name), QRegularExpression::MultilineOption)), view);
    }
    // Only image layers' own pixels: a button's image source, an image
    // Component and the image layer inside the component group
    QStringList assets;
    for (const QString &image : PA::listImageFiles(m_out.path()))
        assets.append(QFileInfo(image).fileName());
    assets.sort();
    QCOMPARE(assets, QStringList({ u"CompChild.png"_s, u"CompImage.png"_s, u"SrcImage.png"_s }));
}

// SrcText is drawn by ButtonA and ButtonB
void tst_PsdExporterPolicySilentSwiftUI::sharedSourceReportedOnce()
{
    QCOMPARE(m_warnings.filter(u"layer 'SrcText': text warp "_s).size(), 1);
    QCOMPARE(m_warnings.filter(u"layer 'SrcText': outer glow effect "_s).size(), 1);
}

QTEST_MAIN(tst_PsdExporterPolicySilentSwiftUI)
#include "tst_psdexporter_policy_silent_swiftui.moc"
