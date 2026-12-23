// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdExporter/qpsdlayerbake.h>

#include <functional>
#include <memory>

using namespace Qt::StringLiterals;

// Exports psd-zoo files through the Slint plugin and checks the per-layer
// bake: every layer Slint cannot express (blend modes, group blend modes,
// adjustments, clipping, satin, inner glow, overlays with a non-Normal blend
// mode) is an Image showing images/<name>_baked.png at the layer's own
// place, every other layer stays a native element, and no layered document
// falls back to the whole-document merged.png.
//
// Ground truth is only the Photoshop-merged Image Data inside the psd-zoo
// files (QPsdGuiLayerTreeItemModel::mergedImage()).

using Caps = QPsdLayerBake::Capabilities;

namespace {

// What Slint expresses natively, as specified for the exporter: Normal
// blending only, no adjustment layers, no clipping; layer and vector masks
// are native; satin, inner glow and non-Normal overlays are not.
Caps slintCapabilities()
{
    Caps caps;
    caps.layerMasks = true;
    caps.vectorMasks = true;
    caps.effects = Caps::Effects(Caps::AllEffects) & ~Caps::Effects(Caps::Satin | Caps::InnerGlow);
    return caps;
}

struct Document {
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
};

std::unique_ptr<Document> load(const QString &file)
{
    auto doc = std::make_unique<Document>();
    doc->model.setSourceModel(&doc->gui);
    doc->model.load(QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + file));
    return doc;
}

// A minimal reader for the generated .slint: one element or property per line
struct Node {
    QString type;
    QString id;
    QHash<QString, QString> properties;
    QList<Node *> children;
    Node *parent = nullptr;
};

class SlintTree
{
public:
    bool parse(const QString &path)
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
            return false;
        Node *current = nullptr;
        while (!file.atEnd()) {
            const QString line = QString::fromUtf8(file.readLine()).trimmed();
            if (line.endsWith("{"_L1)) {
                QString head = line.chopped(1).trimmed();
                auto node = std::make_unique<Node>();
                const qsizetype assign = head.indexOf(" := "_L1);
                if (assign >= 0) {
                    node->id = head.left(assign).trimmed();
                    head = head.mid(assign + 4).trimmed();
                }
                node->type = head.split(u' ').last();
                node->parent = current;
                if (current)
                    current->children.append(node.get());
                else
                    root = node.get();
                current = node.get();
                nodes.push_back(std::move(node));
            } else if (line == "}"_L1) {
                if (!current)
                    return false;
                current = current->parent;
            } else if (current && line.endsWith(";"_L1)) {
                const qsizetype colon = line.indexOf(u':');
                if (colon > 0)
                    current->properties.insert(line.left(colon).trimmed(), line.mid(colon + 1).chopped(1).trimmed());
            }
        }
        return root && !current;
    }

    static std::optional<int> pixels(const Node *node, const QString &key)
    {
        const QString value = node->properties.value(key);
        if (!value.endsWith("px"_L1))
            return std::nullopt;
        bool ok = false;
        const int ret = value.chopped(2).toInt(&ok);
        return ok ? std::optional<int>(ret) : std::nullopt;
    }

    // Canvas rect of a node, or a null rect when a position is an expression
    static QRect absoluteRect(const Node *node)
    {
        const auto w = pixels(node, u"width"_s);
        const auto h = pixels(node, u"height"_s);
        if (!w || !h)
            return {};
        QPoint pos;
        for (const Node *n = node; n && n->parent; n = n->parent) {
            const auto x = pixels(n, u"x"_s);
            const auto y = pixels(n, u"y"_s);
            if (!x || !y)
                return {};
            pos += QPoint(*x, *y);
        }
        return QRect(pos, QSize(*w, *h));
    }

    static QString imageSource(const Node *node)
    {
        static const QRegularExpression re(u"^@image-url\\(\"images/([^\"]+)\"\\)$"_s);
        const auto match = re.match(node->properties.value(u"source"_s));
        return match.hasMatch() ? match.captured(1) : QString();
    }

    static bool hidden(const Node *node)
    {
        for (const Node *n = node; n; n = n->parent) {
            if (n->properties.value(u"visible"_s) == "false"_L1)
                return true;
        }
        return false;
    }

    Node *root = nullptr;
    std::vector<std::unique_ptr<Node>> nodes;
};

bool isBakedSource(const QString &source)
{
    static const QRegularExpression re(u"_baked(_\\d+)?\\.png$"_s);
    return re.match(source).hasMatch();
}

// Does the stored file name belong to the layer (QPsdImageStore appends _N
// to keep names unique)?
bool sourceMatches(const QString &source, const QString &bakedFileName)
{
    const QString stem = bakedFileName.chopped(4);
    const QRegularExpression re(u"^%1(_\\d+)?\\.png$"_s.arg(QRegularExpression::escape(stem)));
    return re.match(source).hasMatch();
}

bool visibleInModel(const QPsdExporterTreeItemModel &model, QModelIndex index)
{
    for (; index.isValid(); index = index.parent()) {
        const auto *item = model.layerItem(index);
        if (!item || !item->isVisible() || !model.layerHint(index).visible)
            return false;
    }
    return true;
}

// The baked PNG equals the merged Image Data inside the coverage and is
// transparent outside it
QString comparePixels(const QImage &png, const QImage &merged, const QPsdLayerBake::Result &result)
{
    if (png.size() != result.rect.size())
        return u"size %1x%2, expected %3x%4"_s.arg(png.width()).arg(png.height())
            .arg(result.rect.width()).arg(result.rect.height());
    const QImage a = png.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < a.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const QRgb *truth = reinterpret_cast<const QRgb *>(merged.constScanLine(result.rect.y() + y)) + result.rect.x();
        const uchar *cov = result.coverage.constScanLine(y);
        for (int x = 0; x < a.width(); ++x) {
            if (!cov[x]) {
                if (qAlpha(line[x]) != 0)
                    return u"pixel (%1, %2) outside the coverage is not transparent"_s.arg(x).arg(y);
                continue;
            }
            if (qAlpha(truth[x]) == 0 && qAlpha(line[x]) == 0)
                continue;
            if (line[x] != truth[x])
                return u"pixel (%1, %2) is #%3, the Image Data is #%4"_s.arg(x).arg(y)
                    .arg(line[x], 8, 16, u'0').arg(truth[x], 8, 16, u'0');
        }
    }
    return {};
}

} // namespace

class tst_PsdExporterSlintBake : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void exportBaked_data();
    void exportBaked();
    void overlayKeepsNativeLayers();
    void bakedFolderSkipsDescendants();

private:
    QPsdExporterPlugin *plugin = nullptr;
};

void tst_PsdExporterSlintBake::initTestCase()
{
    plugin = QPsdExporterPlugin::plugin("Slint");
    QVERIFY2(plugin, "Slint exporter plugin not found");
    if (!QFile::exists(QFINDTESTDATA("../../3rdparty/psd-zoo/blend_mode/overlay.psd"_L1)))
        QSKIP("psd-zoo submodule is not checked out");
}

void tst_PsdExporterSlintBake::exportBaked_data()
{
    QTest::addColumn<QString>("file");
    // Number of layers that must be baked (at least; 0 means none)
    QTest::addColumn<int>("minBaked");

    const char *blendModes[] = {
        "color", "colorburn", "colordodge", "darken", "darkercolor", "difference", "dissolve",
        "divide", "exclusion", "hardlight", "hardmix", "hue", "lighten", "lightercolor",
        "linearburn", "lineardodge", "linearlight", "luminosity", "multiply",
        "opacity_fill_blend_combined", "overlay", "pinlight", "saturation", "screen",
        "softlight", "subtract", "vividlight",
    };
    for (const char *mode : blendModes) {
        const QString file = u"blend_mode/%1.psd"_s.arg(QLatin1StringView(mode));
        QTest::newRow(qPrintable(file)) << file << 1;
    }
    const char *adjustments[] = {
        "invert", "threshold", "exposure", "black_white", "brightness_legacy", "posterize",
        "levels_perchannel", "brightness", "gradient_map_custom",
    };
    for (const char *adjustment : adjustments) {
        const QString file = u"adjustment/%1.psd"_s.arg(QLatin1StringView(adjustment));
        QTest::newRow(qPrintable(file)) << file << 1;
    }
    QTest::newRow("mask/clipping_mask") << u"mask/clipping_mask.psd"_s << 1;
    QTest::newRow("mask/clipping_chain") << u"mask/clipping_chain.psd"_s << 2;
    QTest::newRow("mask/clipping_mask_chain") << u"mask/clipping_mask_chain.psd"_s << 2;
    QTest::newRow("group/blend_mode") << u"group/blend_mode.psd"_s << 1;
    QTest::newRow("group/blend_multiply") << u"group/blend_multiply.psd"_s << 1;
    QTest::newRow("group/nested_groups_blend") << u"group/nested_groups_blend.psd"_s << 1;
    QTest::newRow("group/passthrough") << u"group/passthrough.psd"_s << 1;
    QTest::newRow("effect/satin") << u"effect/satin.psd"_s << 1;
    QTest::newRow("effect/inner_glow_center") << u"effect/inner_glow_center.psd"_s << 1;
    QTest::newRow("effect/color_overlay_blendmode") << u"effect/color_overlay_blendmode.psd"_s << 1;
    // Native features must stay native
    QTest::newRow("mask/mask") << u"mask/mask.psd"_s << 0;
    QTest::newRow("mask/mask_inverted") << u"mask/mask_inverted.psd"_s << 0;
    QTest::newRow("mask/multiple_layer_masks") << u"mask/multiple_layer_masks.psd"_s << 0;
    QTest::newRow("mask/feather") << u"mask/feather.psd"_s << 0;
    QTest::newRow("layer/hidden") << u"layer/hidden.psd"_s << 0;
    QTest::newRow("effect/multiple_effects") << u"effect/multiple_effects.psd"_s << 0;
    QTest::newRow("effect/color_overlay") << u"effect/color_overlay.psd"_s << 0;
    QTest::newRow("effect/drop_shadow") << u"effect/drop_shadow.psd"_s << 0;
    QTest::newRow("blend_mode/normal group") << u"group/blend_normal.psd"_s << 0;
}

void tst_PsdExporterSlintBake::exportBaked()
{
    QFETCH(QString, file);
    QFETCH(int, minBaked);

    auto doc = load(file);
    const auto &model = doc->model;
    QVERIFY2(model.rowCount() > 0, "document has no layers");
    const QImage merged = doc->gui.mergedImage().convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!merged.isNull());

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    // Set QTPSD_SLINT_BAKE_KEEP=1 to keep the exports for inspection
    if (qEnvironmentVariableIntValue("QTPSD_SLINT_BAKE_KEEP")) {
        dir.setAutoRemove(false);
        qInfo() << file << "exported to" << dir.path();
    }
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(plugin->exportTo(&model, dir.path(), config));

    // Layered documents never fall back to the whole-document image
    QVERIFY(!QFile::exists(dir.filePath(u"images/merged.png"_s)));

    SlintTree tree;
    QVERIFY(tree.parse(dir.filePath(u"MainWindow.slint"_s)));

    QList<const Node *> bakedNodes;
    int nativeNodes = 0;
    for (const auto &node : tree.nodes) {
        if (node.get() == tree.root)
            continue;
        if (node->type == "Image"_L1 && isBakedSource(SlintTree::imageSource(node.get()))) {
            bakedNodes.append(node.get());
            // Baked rasters are drawn as they are
            QVERIFY(!node->properties.contains(u"opacity"_s));
        } else if (!SlintTree::hidden(node.get())) {
            ++nativeNodes;
        }
    }

    const Caps caps = slintCapabilities();
    int expectedBaked = 0;
    int nativeLeaves = 0;
    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        constexpr bool underBake = false;
        for (int r = 0; r < model.rowCount(parent); ++r) {
            const QModelIndex index = model.index(r, 0, parent);
            const auto *item = model.layerItem(index);
            QVERIFY(item);
            const auto decision = QPsdLayerBake::decide(&model, index, caps);
            if (qEnvironmentVariableIntValue("QTPSD_SLINT_BAKE_KEEP"))
                qInfo() << item->name() << item->type() << item->rect() << item->isVisible() << decision.why;
            const auto result = decision.bake ? QPsdLayerBake::bake(&model, index, caps)
                                              : QPsdLayerBake::Result();
            if (decision.bake && !result.isNull()) {
                if (qEnvironmentVariableIntValue("QTPSD_SLINT_BAKE_KEEP") && !result.exact)
                    qInfo() << "inexact bake of" << item->name() << result.inexactReason;
                ++expectedBaked;
                const QString name = QPsdLayerBake::bakedFileName(item->name(), item->id());
                QString failure = u"no Image showing %1"_s.arg(name);
                bool found = false;
                for (const Node *node : std::as_const(bakedNodes)) {
                    const QString source = SlintTree::imageSource(node);
                    if (!sourceMatches(source, name))
                        continue;
                    const QRect rect = SlintTree::absoluteRect(node);
                    if (!underBake && rect != result.rect) {
                        failure = u"%1 placed at %2,%3 %4x%5, expected %6,%7 %8x%9"_s.arg(source)
                            .arg(rect.x()).arg(rect.y()).arg(rect.width()).arg(rect.height())
                            .arg(result.rect.x()).arg(result.rect.y())
                            .arg(result.rect.width()).arg(result.rect.height());
                        continue;
                    }
                    const QString pixels = comparePixels(QImage(dir.filePath(u"images/"_s + source)), merged, result);
                    if (!pixels.isEmpty()) {
                        failure = source + u": "_s + pixels;
                        continue;
                    }
                    found = true;
                    break;
                }
                QVERIFY2(found, qPrintable(u"layer '%1' (%2): %3"_s.arg(item->name(), decision.why, failure)));
            } else if (!underBake && visibleInModel(model, index)
                       && item->type() != QPsdAbstractLayerItem::Folder && !item->rect().isEmpty()) {
                ++nativeLeaves;
            }
            // A baked folder's image holds its descendants: they are skipped
            if (!(decision.bake && !result.isNull()))
                walk(index);
        }
    };
    walk({});

    QCOMPARE(bakedNodes.size(), expectedBaked);
    if (minBaked == 0)
        QCOMPARE(expectedBaked, 0);
    else
        QVERIFY2(expectedBaked >= minBaked, qPrintable(u"%1 baked layers"_s.arg(expectedBaked)));
    // Every visible layer that is not baked keeps at least one native element
    QVERIFY2(nativeNodes >= nativeLeaves,
             qPrintable(u"%1 native elements for %2 native layers"_s.arg(nativeNodes).arg(nativeLeaves)));
}

// The done-when case: blend_mode/overlay.psd bakes its Overlay layer and
// keeps every other layer native
void tst_PsdExporterSlintBake::overlayKeepsNativeLayers()
{
    auto doc = load(u"blend_mode/overlay.psd"_s);
    const auto &model = doc->model;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(plugin->exportTo(&model, dir.path(), config));

    QFile file(dir.filePath(u"MainWindow.slint"_s));
    QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString slint = QString::fromUtf8(file.readAll());

    const Caps caps = slintCapabilities();
    int baked = 0;
    int native = 0;
    for (int r = 0; r < model.rowCount(); ++r) {
        const QModelIndex index = model.index(r, 0);
        const auto *item = model.layerItem(index);
        QVERIFY(item);
        if (QPsdLayerBake::decide(&model, index, caps).bake) {
            QCOMPARE(item->record().blendMode(), QPsdBlend::Overlay);
            const QString stem = QPsdLayerBake::bakedFileName(item->name(), item->id()).chopped(4);
            QVERIFY2(slint.contains(u"source: @image-url(\"images/%1"_s.arg(stem)), qPrintable(stem));
            ++baked;
        } else {
            QCOMPARE(item->record().blendMode(), QPsdBlend::Normal);
            ++native;
        }
    }
    QCOMPARE(baked, 1);
    QVERIFY(native >= 1);
    QCOMPARE(slint.count("_baked.png"_L1), 1);
    // The native layers are exported from their own pixels, not baked
    QDir images(dir.filePath(u"images"_s));
    const auto pngs = images.entryList({ u"*.png"_s }, QDir::Files);
    int nonBakedPngs = 0;
    for (const QString &png : pngs) {
        if (!isBakedSource(png)) {
            ++nonBakedPngs;
            QVERIFY2(slint.contains(u"images/%1"_s.arg(png)), qPrintable(png));
        }
    }
    QVERIFY2(nonBakedPngs + slint.count("Rectangle {"_L1) + slint.count("Text {"_L1) >= native,
             "a non-baked layer has no native element");
}

// A baked folder's image already holds its descendants, so none of them gets
// its own element or baked image
void tst_PsdExporterSlintBake::bakedFolderSkipsDescendants()
{
    const QStringList files = { u"group/blend_multiply.psd"_s, u"group/blend_mode.psd"_s,
                                u"group/nested_groups_blend.psd"_s };
    const Caps caps = slintCapabilities();
    int checked = 0;
    for (const QString &file : files) {
        auto doc = load(file);
        const auto &model = doc->model;
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QPsdExporterPlugin::ExportConfig config;
        config.targetSize = model.size();
        QVERIFY(plugin->exportTo(&model, dir.path(), config));
        QFile f(dir.filePath(u"MainWindow.slint"_s));
        QVERIFY(f.open(QIODevice::ReadOnly | QIODevice::Text));
        const QString slint = QString::fromUtf8(f.readAll());

        QStringList expected; // baked file stems, in baked-folder order
        QStringList skipped;  // descendants of baked folders
        std::function<void(const QModelIndex &, bool)> walk = [&](const QModelIndex &parent, bool under) {
            for (int r = 0; r < model.rowCount(parent); ++r) {
                const QModelIndex index = model.index(r, 0, parent);
                const auto *item = model.layerItem(index);
                const bool bake = !under && QPsdLayerBake::decide(&model, index, caps).bake
                    && !QPsdLayerBake::bake(&model, index, caps).isNull();
                const QString stem = QPsdLayerBake::bakedFileName(item->name(), item->id()).chopped(4);
                if (under)
                    skipped << stem;
                else if (bake)
                    expected << stem;
                walk(index, under || (bake && item->type() == QPsdAbstractLayerItem::Folder));
            }
        };
        walk({}, false);

        // Exactly the layers outside baked folders are baked
        QCOMPARE(slint.count("_baked"_L1), int(expected.size()));
        for (const QString &stem : std::as_const(expected))
            QVERIFY2(slint.contains(u"images/%1"_s.arg(stem)), qPrintable(file + u' ' + stem));
        for (const QString &stem : std::as_const(skipped)) {
            QVERIFY2(!slint.contains(u"images/%1"_s.arg(stem)), qPrintable(file + u' ' + stem));
            ++checked;
        }
        // No hidden stand-in for the skipped subtree
        QVERIFY2(!slint.contains("visible: false"_L1) || skipped.isEmpty(), qPrintable(file));
    }
    QVERIFY2(checked > 0, "no descendant of a baked folder was checked");
}

QTEST_MAIN(tst_PsdExporterSlintBake)
#include "tst_psdexporter_slint_bake.moc"
