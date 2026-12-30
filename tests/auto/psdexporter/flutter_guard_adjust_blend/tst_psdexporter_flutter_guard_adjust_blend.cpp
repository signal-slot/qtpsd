// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/qpsdblend.h>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdAdjustmentLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guards the Flutter export of the psd-zoo adjustment/ and blend_mode/ files.
// The expectations (blend mode, opacity, visibility, raster layers) are facts
// qtpsd decodes from the Photoshop-authored files; the emitted Dart is parsed
// as text, so no Flutter SDK is needed.
class tst_FlutterGuardAdjustBlend : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void exports_data() { addFiles(); }
    void exports();
    void blendModes_data() { addFiles(); }
    void blendModes();
    void opacity_data() { addFiles(); }
    void opacity();
    void visibility_data() { addFiles(); }
    void visibility();
    void images_data() { addFiles(); }
    void images();

private:
    struct Node {
        QString name;
        QString asset; // empty for folders and non-image layers
        bool folder = false;
        bool shown = true; // own eye and all ancestors
        QPsdBlend::Mode blend = QPsdBlend::Normal;
        std::optional<qreal> opacity;
        // Grain adjustment: unsupported in Flutter (no-rasterization policy,
        // owner 2026-12-23); left out with its blend mode and opacity and
        // reported as 'adjustment layer Grain'
        bool grain = false;
    };
    struct Export {
        bool ok = false;
        QString dir;
        QString dart;
        QList<Node> nodes;
        QList<QPsdExporterPlugin::UnsupportedAttribute> reported;
    };
    void addFiles();
    Export exportPsd(const QString &category, const QString &name);
    void collect(const QPsdExporterTreeItemModel &model, const QModelIndex &parent, bool shown,
                 QList<Node> *nodes);

    QString m_zoo;
    QTemporaryDir m_out;
};

struct FileNames : QPsdExporterPlugin
{
    using QPsdExporterPlugin::imageFileName;
    using QPsdExporterPlugin::displayOpacity;
};

void tst_FlutterGuardAdjustBlend::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/blend_mode/multiply.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

void tst_FlutterGuardAdjustBlend::addFiles()
{
    QTest::addColumn<QString>("category");
    QTest::addColumn<QString>("name");
    for (const char *category : { "adjustment", "blend_mode" }) {
        const QDir dir(QStringLiteral(PSD_ZOO_DIR "/") + QLatin1String(category));
        for (const QString &file : dir.entryList({ "*.psd" }, QDir::Files, QDir::Name)) {
            const QString name = file.chopped(4);
            QTest::newRow(qPrintable(QLatin1String(category) + "/" + name))
                    << QString::fromLatin1(category) << name;
        }
    }
}

void tst_FlutterGuardAdjustBlend::collect(const QPsdExporterTreeItemModel &model, const QModelIndex &parent,
                                          bool shown, QList<Node> *nodes)
{
    for (int row = model.rowCount(parent) - 1; row >= 0; --row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (!item)
            continue;
        Node node;
        node.name = item->name();
        node.folder = item->type() == QPsdAbstractLayerItem::Folder;
        node.shown = shown && item->isVisible();
        node.blend = item->record().blendMode();
        node.opacity = FileNames::displayOpacity(item);
        if (item->type() == QPsdAbstractLayerItem::Image)
            node.asset = FileNames::imageFileName(item->name(), "PNG");
        if (const auto *adj = dynamic_cast<const QPsdAdjustmentLayerItem *>(item); adj && adj->adjustmentKey() == "grnA")
            node.grain = true;
        nodes->append(node);
        if (node.folder)
            collect(model, index, node.shown, nodes);
    }
}

tst_FlutterGuardAdjustBlend::Export tst_FlutterGuardAdjustBlend::exportPsd(const QString &category,
                                                                           const QString &name)
{
    Export result;
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/" + category + "/" + name + ".psd");
    collect(model, QModelIndex(), true, &result.nodes);

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("Flutter");
    result.dir = m_out.filePath(category + "_" + name);
    QDir().mkpath(result.dir);
    result.ok = exporter->exportTo(&model, result.dir, config);
    result.reported = exporter->unsupportedAttributes();
    QFile file(result.dir + "/main_window.dart");
    if (file.open(QIODevice::ReadOnly))
        result.dart = QString::fromUtf8(file.readAll());
    return result;
}

static bool bracketsBalanced(const QString &text)
{
    QList<QChar> stack;
    bool inString = false;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (inString) {
            if (c == u'\\')
                ++i;
            else if (c == u'"')
                inString = false;
            continue;
        }
        if (c == u'"') {
            inString = true;
        } else if (c == u'(' || c == u'[' || c == u'{') {
            stack.append(c);
        } else if (c == u')' || c == u']' || c == u'}') {
            if (stack.isEmpty())
                return false;
            const QChar open = stack.takeLast();
            if ((c == u')' && open != u'(') || (c == u']' && open != u'[') || (c == u'}' && open != u'{'))
                return false;
        }
    }
    return stack.isEmpty() && !inString;
}

// Flutter BlendMode the exporter maps a Photoshop blend mode to; empty if it
// uses the psd_blend.frag shader or has no counterpart.
static QString nativeBlend(QPsdBlend::Mode mode)
{
    switch (mode) {
    case QPsdBlend::Darken: return u"BlendMode.darken"_s;
    case QPsdBlend::Multiply: return u"BlendMode.multiply"_s;
    case QPsdBlend::ColorBurn: return u"BlendMode.colorBurn"_s;
    case QPsdBlend::Lighten: return u"BlendMode.lighten"_s;
    case QPsdBlend::Screen: return u"BlendMode.screen"_s;
    case QPsdBlend::ColorDodge: return u"BlendMode.colorDodge"_s;
    case QPsdBlend::LinearDodge: return u"BlendMode.plus"_s;
    case QPsdBlend::Overlay: return u"BlendMode.overlay"_s;
    case QPsdBlend::SoftLight: return u"BlendMode.softLight"_s;
    case QPsdBlend::HardLight: return u"BlendMode.hardLight"_s;
    case QPsdBlend::Difference: return u"BlendMode.difference"_s;
    case QPsdBlend::Exclusion: return u"BlendMode.exclusion"_s;
    case QPsdBlend::Hue: return u"BlendMode.hue"_s;
    case QPsdBlend::Saturation: return u"BlendMode.saturation"_s;
    case QPsdBlend::Color: return u"BlendMode.color"_s;
    case QPsdBlend::Luminosity: return u"BlendMode.luminosity"_s;
    default: return {};
    }
}

static bool isShaderBlend(QPsdBlend::Mode mode)
{
    switch (mode) {
    case QPsdBlend::LinearBurn: case QPsdBlend::VividLight: case QPsdBlend::LinearLight:
    case QPsdBlend::PinLight: case QPsdBlend::HardMix: case QPsdBlend::Subtract:
    case QPsdBlend::Divide: case QPsdBlend::DarkerColor: case QPsdBlend::LighterColor:
        return true;
    default:
        return false;
    }
}

void tst_FlutterGuardAdjustBlend::exports()
{
    QFETCH(QString, category);
    QFETCH(QString, name);
    const Export e = exportPsd(category, name);
    QVERIFY2(e.ok, "export failed");
    QVERIFY2(!e.dart.isEmpty(), "main_window.dart is missing or empty");
    QVERIFY(e.dart.contains("class MainWindow extends StatelessWidget"));
    QVERIFY2(bracketsBalanced(e.dart), "unbalanced brackets in main_window.dart");
}

void tst_FlutterGuardAdjustBlend::blendModes()
{
    QFETCH(QString, category);
    QFETCH(QString, name);
    const Export e = exportPsd(category, name);
    QVERIFY(e.ok);

    for (const Node &node : e.nodes) {
        if (node.folder || !node.shown)
            continue;
        const QString native = nativeBlend(node.blend);
        if (node.grain) {
            // The Grain adjustment (Overlay in grain_blend_overlay) is left
            // out with its blend mode, reported and never baked
            QVERIFY2(e.reported.contains(QPsdExporterPlugin::UnsupportedAttribute{ node.name, u"adjustment layer Grain"_s }),
                     qPrintable(u"grain layer %1 is not reported"_s.arg(node.name)));
            QVERIFY2(!e.dart.contains(u"_baked.png"_s), qPrintable(u"grain layer %1 is baked"_s.arg(node.name)));
        } else if (!native.isEmpty()) {
            QVERIFY2(e.dart.contains(u"PsdNativeBlend("_s) && e.dart.contains(native),
                     qPrintable(u"layer %1: %2 is not emitted"_s.arg(node.name, native)));
        } else if (isShaderBlend(node.blend)) {
            QVERIFY2(e.dart.contains(u"PsdBlend("_s) && e.dart.contains(u"psd_blend.dart"_s),
                     qPrintable(u"layer %1: PsdBlend shader is not emitted"_s.arg(node.name)));
            QVERIFY(QFileInfo::exists(e.dir + "/psd_blend.dart"));
        }
    }

    // No stray native blend for a file whose layers are all Normal or
    // pass-through
    bool anyBlend = false;
    for (const Node &node : e.nodes)
        anyBlend |= !node.folder && !node.grain && !nativeBlend(node.blend).isEmpty();
    if (!anyBlend)
        QVERIFY2(!e.dart.contains(u"PsdNativeBlend("_s), "native blend emitted without a blend layer");
}

void tst_FlutterGuardAdjustBlend::opacity()
{
    QFETCH(QString, category);
    QFETCH(QString, name);
    const Export e = exportPsd(category, name);
    QVERIFY(e.ok);

    bool any = false;
    for (const Node &node : e.nodes)
        any |= node.shown && node.opacity.has_value() && !node.grain;
    if (any) {
        // a blending layer carries its opacity in PsdNativeBlend's paint, a
        // layer below PsdBlend or an adjustment in a PsdLayerEffect
        QVERIFY2(e.dart.contains(u"Opacity("_s) || e.dart.contains(u"PsdNativeBlend("_s)
                     || e.dart.contains(u"PsdLayerEffect("_s),
                 "layer opacity is not emitted");
    } else {
        QVERIFY2(!e.dart.contains(u"Opacity("_s), "Opacity emitted for fully opaque layers");
    }
    static const QRegularExpression re(u"opacity:\\s*([0-9.]+)"_s);
    for (const Node &node : e.nodes) {
        if (!node.shown || !node.opacity)
            continue;
        if (node.grain)
            continue; // left out with the grain (see blendModes)
        bool found = false;
        auto it = re.globalMatch(e.dart);
        while (it.hasNext())
            found |= qAbs(it.next().captured(1).toDouble() - *node.opacity) < 0.01;
        QVERIFY2(found, qPrintable(u"layer %1: opacity %2 is not emitted"_s.arg(node.name).arg(*node.opacity)));
    }
}

void tst_FlutterGuardAdjustBlend::visibility()
{
    QFETCH(QString, category);
    QFETCH(QString, name);
    const Export e = exportPsd(category, name);
    QVERIFY(e.ok);

    // The wrapper is "Visibility(visible: false, child: ...)": the first
    // argument decides, and a hidden layer must sit inside one.
    for (const Node &node : e.nodes) {
        if (node.asset.isEmpty() || node.shown)
            continue;
        const QString ref = u"\"assets/images/%1\""_s.arg(node.asset);
        const qsizetype pos = e.dart.indexOf(ref);
        if (pos < 0)
            continue; // not drawn at all is fine
        const qsizetype v = e.dart.lastIndexOf(u"Visibility("_s, pos);
        QVERIFY2(v >= 0, qPrintable(u"hidden layer %1 is drawn"_s.arg(node.name)));
        QVERIFY2(e.dart.indexOf(u"visible: false"_s, v) >= 0 && e.dart.indexOf(u"visible: false"_s, v) < pos,
                 qPrintable(u"hidden layer %1 is drawn"_s.arg(node.name)));
    }
}

void tst_FlutterGuardAdjustBlend::images()
{
    QFETCH(QString, category);
    QFETCH(QString, name);
    const Export e = exportPsd(category, name);
    QVERIFY(e.ok);

    for (const Node &node : e.nodes) {
        if (node.asset.isEmpty() || !node.shown)
            continue;
        QVERIFY2(e.dart.contains(u"\"assets/images/%1\""_s.arg(node.asset)),
                 qPrintable(u"visible raster layer %1 is not drawn"_s.arg(node.name)));
        QVERIFY2(QFileInfo(e.dir + "/assets/images/" + node.asset).size() > 0, qPrintable(node.asset));
    }
}

QTEST_MAIN(tst_FlutterGuardAdjustBlend)
#include "tst_psdexporter_flutter_guard_adjust_blend.moc"
