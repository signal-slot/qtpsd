// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guards the Flutter export of the psd-zoo group/ and mask/ files. The
// expectations (nesting, order, opacity, visibility, mask rectangles) are
// facts qtpsd decodes from the Photoshop-authored files; the emitted Dart is
// parsed as text, so no Flutter SDK is needed.
class tst_FlutterGuardGroups : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void nesting_data() { addFiles("group", { "group", "group_closed", "nested_groups", "nesting_5_levels",
                                              "deep_nesting_10", "siblings", "many_groups", "opacity",
                                              "empty_group", "with_vector_mask" }); }
    void nesting();
    void order_data() { addAllFiles(); }
    void order();
    void opacity_data() { addAllFiles(); }
    void opacity();
    void visibility_data() { addAllFiles(); }
    void visibility();
    void masks_data() { addFiles("mask", { "mask", "mask_inverted", "feather", "density",
                                           "multiple_layer_masks" }); }
    void masks();

private:
    struct Node {
        QString name;
        QString asset; // empty for folders and non-image layers
        bool folder = false;
        bool visible = true;      // own eye
        bool shown = true;        // own eye and all ancestors
        qreal opacity = 1;        // own decoded opacity
        qreal chainOpacity = 1;   // product over self and ancestors
        int depth = 0;            // number of enclosing folders
        QRect rect;
        QRect maskRect;
        QImage mask;
        quint8 maskDefault = 0;
        quint8 maskDensity = 255;
    };
    struct Export {
        QString dir;
        QString dart;
        QList<Node> nodes; // paint order: bottom to top, depth first
    };
    static void addFiles(const char *dir, const QStringList &names);
    void addAllFiles();
    Export exportPsd(const QString &category, const QString &name);
    void collect(const QPsdExporterTreeItemModel &model, const QModelIndex &parent, int depth,
                 bool shown, qreal chain, QList<Node> *nodes);

    QString m_zoo;
    QTemporaryDir m_out;
};

struct FileNames : QPsdExporterPlugin
{
    using QPsdExporterPlugin::imageFileName;
};

static const QStringList groupFiles = {
    "blend_clipped", "blend_mode", "blend_multiply", "blend_normal", "deep_nesting_10", "empty_group",
    "group", "group_closed", "many_groups", "nested_groups", "nested_groups_blend", "nesting_5_levels",
    "opacity", "pass_through_group", "passthrough", "siblings", "with_vector_mask",
};
static const QStringList maskFiles = {
    "clipping_chain", "clipping_mask", "clipping_mask_chain", "density", "disabled", "feather", "mask",
    "mask_disabled", "mask_inverted", "multiple_layer_masks", "multiple_masks", "vector_mask_combined",
    "vector_mask_density", "vector_mask_disabled", "vector_mask_ellipse", "vector_mask_feather",
    "vector_mask_rectangle", "vector_mask_triangle",
};

void tst_FlutterGuardGroups::addFiles(const char *dir, const QStringList &names)
{
    QTest::addColumn<QString>("category");
    QTest::addColumn<QString>("name");
    for (const QString &name : names)
        QTest::newRow(qPrintable(QString::fromLatin1(dir) + "/" + name)) << QString::fromLatin1(dir) << name;
}

void tst_FlutterGuardGroups::addAllFiles()
{
    QTest::addColumn<QString>("category");
    QTest::addColumn<QString>("name");
    for (const QString &name : groupFiles)
        QTest::newRow(qPrintable("group/" + name)) << u"group"_s << name;
    for (const QString &name : maskFiles)
        QTest::newRow(qPrintable("mask/" + name)) << u"mask"_s << name;
}

void tst_FlutterGuardGroups::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/group/group.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

void tst_FlutterGuardGroups::collect(const QPsdExporterTreeItemModel &model, const QModelIndex &parent,
                                     int depth, bool shown, qreal chain, QList<Node> *nodes)
{
    // The exporter walks siblings from the last row (bottom) to the first
    for (int row = model.rowCount(parent) - 1; row >= 0; --row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (!item)
            continue;
        Node node;
        node.name = item->name();
        node.folder = item->type() == QPsdAbstractLayerItem::Folder;
        node.visible = item->isVisible();
        node.shown = shown && node.visible;
        node.opacity = item->opacity();
        node.chainOpacity = chain * node.opacity;
        node.depth = depth;
        node.rect = item->rect();
        node.maskRect = item->layerMaskRect();
        node.mask = item->layerMask();
        node.maskDefault = item->layerMaskDefaultColor();
        node.maskDensity = item->layerMaskDensity();
        if (item->type() == QPsdAbstractLayerItem::Image)
            node.asset = FileNames::imageFileName(item->name(), "PNG");
        nodes->append(node);
        if (node.folder)
            collect(model, index, depth + 1, node.shown, node.chainOpacity, nodes);
    }
}

tst_FlutterGuardGroups::Export tst_FlutterGuardGroups::exportPsd(const QString &category, const QString &name)
{
    Export result;
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/" + category + "/" + name + ".psd");
    collect(model, QModelIndex(), 0, true, 1.0, &result.nodes);

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("Flutter");
    result.dir = m_out.filePath(category + "_" + name);
    QDir().mkpath(result.dir);
    if (!exporter->exportTo(&model, result.dir, config))
        return result;
    QFile file(result.dir + "/main_window.dart");
    if (file.open(QIODevice::ReadOnly))
        result.dart = QString::fromUtf8(file.readAll());
    return result;
}

// Index of the bracket closing the one at open, or -1.
static qsizetype matchingBracket(const QString &text, qsizetype open)
{
    int depth = 0;
    bool inString = false;
    for (qsizetype i = open; i < text.size(); ++i) {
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
            ++depth;
        } else if (c == u')' || c == u']' || c == u'}') {
            if (--depth == 0)
                return i;
        }
    }
    return -1;
}

// Constructor calls named `widget` (not part of a longer identifier) that
// enclose pos: returns their opening-bracket positions, outermost first.
static QList<qsizetype> enclosing(const QString &dart, const QString &widget, qsizetype pos)
{
    QList<qsizetype> result;
    const QString needle = widget + u'(';
    for (qsizetype v = dart.indexOf(needle); v >= 0 && v < pos; v = dart.indexOf(needle, v + 1)) {
        if (v > 0 && (dart.at(v - 1).isLetterOrNumber() || dart.at(v - 1) == u'_' || dart.at(v - 1) == u'.'))
            continue;
        const qsizetype open = v + widget.size();
        if (matchingBracket(dart, open) > pos)
            result.append(open);
    }
    return result;
}

static qsizetype assetPos(const QString &dart, const QString &asset)
{
    return dart.indexOf(u"\"assets/images/%1\""_s.arg(asset));
}

// Value of the named argument that follows open, at the call's own depth.
static std::optional<double> argValue(const QString &dart, qsizetype open, const QString &arg)
{
    const qsizetype close = matchingBracket(dart, open);
    int depth = 0;
    for (qsizetype i = open; i < close; ++i) {
        const QChar c = dart.at(i);
        if (c == u'(' || c == u'[' || c == u'{') {
            ++depth;
        } else if (c == u')' || c == u']' || c == u'}') {
            --depth;
        } else if (depth == 1 && dart.mid(i, arg.size() + 1) == arg + u':'
                   && (dart.at(i - 1).isSpace() || dart.at(i - 1) == u'(')) {
            static const QRegularExpression number(u"^\\s*(-?[0-9.]+)"_s);
            const auto m = number.match(dart.mid(i + arg.size() + 1, 40));
            if (m.hasMatch())
                return m.captured(1).toDouble();
            return std::nullopt;
        }
    }
    return std::nullopt;
}

static bool hiddenByVisibility(const QString &dart, qsizetype pos)
{
    for (qsizetype open : enclosing(dart, u"Visibility"_s, pos)) {
        const qsizetype close = matchingBracket(dart, open);
        int depth = 0;
        for (qsizetype i = open; i < close; ++i) {
            const QChar c = dart.at(i);
            if (c == u'(' || c == u'[' || c == u'{')
                ++depth;
            else if (c == u')' || c == u']' || c == u'}')
                --depth;
            else if (depth == 1 && dart.mid(i, 14) == u"visible: false"_s)
                return true;
        }
    }
    return false;
}

void tst_FlutterGuardGroups::nesting()
{
    QFETCH(QString, category);
    QFETCH(QString, name);
    const Export e = exportPsd(category, name);
    QVERIFY2(!e.dart.isEmpty(), "export failed");
    QVERIFY(!e.nodes.isEmpty());

    int folders = 0;
    for (const Node &node : e.nodes) {
        folders += node.folder ? 1 : 0;
        if (node.asset.isEmpty())
            continue;
        const qsizetype pos = assetPos(e.dart, node.asset);
        QVERIFY2(pos >= 0, qPrintable(u"%1: layer %2 is not drawn"_s.arg(name, node.name)));
        // Every group is a Stack; the root Stack is the document itself
        QCOMPARE_EQ(enclosing(e.dart, u"Stack"_s, pos).size(), node.depth + 1);
    }
    // Each decoded group is a Stack in the Dart (plus the document's Stack)
    if (folders > 0)
        QVERIFY(e.dart.count(u"Stack("_s) >= folders + 1);
}

void tst_FlutterGuardGroups::order()
{
    QFETCH(QString, category);
    QFETCH(QString, name);
    const Export e = exportPsd(category, name);
    QVERIFY2(!e.dart.isEmpty(), "export failed");

    // Raster layers appear bottom to top, as in the decoded tree
    QSet<QString> seen;
    qsizetype last = -1;
    for (const Node &node : e.nodes) {
        if (node.asset.isEmpty() || seen.contains(node.asset))
            continue;
        seen.insert(node.asset);
        const qsizetype pos = assetPos(e.dart, node.asset);
        if (pos < 0)
            continue; // not drawn at all; covered by nesting/visibility
        QVERIFY2(pos > last, qPrintable(u"%1: layer %2 is out of order"_s.arg(name, node.name)));
        last = pos;
    }
}

void tst_FlutterGuardGroups::opacity()
{
    QFETCH(QString, category);
    QFETCH(QString, name);
    const Export e = exportPsd(category, name);
    QVERIFY2(!e.dart.isEmpty(), "export failed");

    // Only folders carry an opacity of their own that is not folded into an
    // effect; check the product of the Opacity wrappers around each layer
    // against the product of the decoded group opacities.
    QHash<QString, int> counts;
    for (const Node &node : e.nodes)
        if (!node.asset.isEmpty())
            ++counts[node.asset];
    qreal folderChain = 1;
    QList<qreal> stack; // folder opacity per depth
    for (const Node &node : e.nodes) {
        stack.resize(node.depth);
        if (node.folder) {
            stack.append(node.opacity);
            continue;
        }
        if (node.asset.isEmpty() || counts.value(node.asset) != 1)
            continue;
        const qsizetype pos = assetPos(e.dart, node.asset);
        if (pos < 0)
            continue;
        folderChain = 1;
        for (qreal o : std::as_const(stack))
            folderChain *= o;
        qreal emitted = 1;
        for (qsizetype open : enclosing(e.dart, u"Opacity"_s, pos))
            emitted *= argValue(e.dart, open, u"opacity"_s).value_or(1.0);
        // a blending layer carries its opacity in PsdNativeBlend itself
        for (qsizetype open : enclosing(e.dart, u"PsdNativeBlend"_s, pos))
            emitted *= argValue(e.dart, open, u"opacity"_s).value_or(1.0);
        // and a clipped layer in PsdClipped (an Opacity widget would escape
        // the clip's saveLayer)
        for (qsizetype open : enclosing(e.dart, u"PsdClipped"_s, pos))
            emitted *= argValue(e.dart, open, u"opacity"_s).value_or(1.0);
        QVERIFY2(qAbs(emitted - folderChain * node.opacity) < 0.01,
                 qPrintable(u"%1: layer %2 opacity %3, expected %4"_s
                                .arg(name, node.name).arg(emitted).arg(folderChain * node.opacity)));
    }
}

void tst_FlutterGuardGroups::visibility()
{
    QFETCH(QString, category);
    QFETCH(QString, name);
    const Export e = exportPsd(category, name);
    QVERIFY2(!e.dart.isEmpty(), "export failed");

    for (const Node &node : e.nodes) {
        if (node.asset.isEmpty())
            continue;
        const qsizetype pos = assetPos(e.dart, node.asset);
        // Clipped layers are merged into their clipping base's raster
        if (pos < 0 && name.startsWith(u"clipping"))
            continue;
        if (node.shown) {
            QVERIFY2(pos >= 0, qPrintable(u"%1: visible layer %2 is not drawn"_s.arg(name, node.name)));
            QVERIFY2(QFileInfo::exists(e.dir + "/assets/images/" + node.asset), qPrintable(node.asset));
            QVERIFY2(!hiddenByVisibility(e.dart, pos),
                     qPrintable(u"%1: visible layer %2 is hidden"_s.arg(name, node.name)));
        } else if (pos >= 0) {
            QVERIFY2(hiddenByVisibility(e.dart, pos),
                     qPrintable(u"%1: hidden layer %2 is drawn"_s.arg(name, node.name)));
        }
    }
}

void tst_FlutterGuardGroups::masks()
{
    QFETCH(QString, category);
    QFETCH(QString, name);
    const Export e = exportPsd(category, name);
    QVERIFY2(!e.dart.isEmpty(), "export failed");

    int masked = 0;
    for (const Node &node : e.nodes) {
        if (node.asset.isEmpty() || node.mask.isNull() || node.maskRect.isEmpty())
            continue;
        ++masked;

        // The layer keeps its decoded bounds in the Dart
        const qsizetype pos = assetPos(e.dart, node.asset);
        QVERIFY2(pos >= 0, qPrintable(u"%1: masked layer %2 is not drawn"_s.arg(name, node.name)));
        const auto positioned = enclosing(e.dart, u"Positioned"_s, pos);
        QVERIFY(!positioned.isEmpty());
        const qsizetype open = positioned.last();
        QCOMPARE(argValue(e.dart, open, u"left"_s).value_or(-1), double(node.rect.left()));
        QCOMPARE(argValue(e.dart, open, u"top"_s).value_or(-1), double(node.rect.top()));
        QCOMPARE(argValue(e.dart, open, u"width"_s).value_or(-1), double(node.rect.width()));
        QCOMPARE(argValue(e.dart, open, u"height"_s).value_or(-1), double(node.rect.height()));

        // The Flutter export applies layer masks by baking them into the
        // layer asset: outside the decoded mask rectangle the mask is its
        // default colour, inside it is the decoded mask. Wherever the
        // decoded mask is 0 the asset must be transparent, and where it is
        // 255 something must be painted. (A density below 255 lets the
        // masked-out area show through, so only the 255 side is checked.)
        QImage asset(e.dir + "/assets/images/" + node.asset);
        QVERIFY2(!asset.isNull(), qPrintable(node.asset));
        QCOMPARE(asset.size(), node.rect.size());
        asset = asset.convertToFormat(QImage::Format_ARGB32);
        const QImage mask = node.mask.convertToFormat(QImage::Format_Grayscale8);
        int opaqueWhereVisible = 0;
        int visibleCount = 0;
        for (int y = 0; y < asset.height(); ++y) {
            for (int x = 0; x < asset.width(); ++x) {
                const QPoint canvas = node.rect.topLeft() + QPoint(x, y);
                const int value = node.maskRect.contains(canvas)
                    ? qGray(mask.pixel(canvas - node.maskRect.topLeft()))
                    : node.maskDefault;
                const int alpha = qAlpha(asset.pixel(x, y));
                if (value == 0 && node.maskDensity == 255)
                    QVERIFY2(alpha == 0, qPrintable(u"%1: pixel %2,%3 is masked out but has alpha %4"_s
                                                        .arg(name).arg(x).arg(y).arg(alpha)));
                if (value == 255) {
                    ++visibleCount;
                    opaqueWhereVisible += alpha > 0 ? 1 : 0;
                }
            }
        }
        if (visibleCount > 0)
            QVERIFY2(opaqueWhereVisible > 0, qPrintable(name + ": nothing painted inside the mask"));
    }
    QVERIFY(masked > 0);
}

QTEST_MAIN(tst_FlutterGuardGroups)
#include "tst_psdexporter_flutter_guard_groups.moc"
