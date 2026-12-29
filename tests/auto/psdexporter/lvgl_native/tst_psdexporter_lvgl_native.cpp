// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Exports psd-zoo files through the LVGL plugin and checks the generated C
// code and images. Pixel content is compared with the Photoshop-merged
// Image Data of the same file, which is the only ground truth used here.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdFolderLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtTest/QtTest>

#include <list>
#include <functional>

namespace {

struct Node {
    QString type; // lv_obj or lv_image
    int x = 0, y = 0, w = 0, h = 0;
    QString src;
    bool hidden = false;
    int opa = 255;       // style_opa
    int opaLayered = 255;
    int borderWidth = 0;
    QColor borderColor;
    int borderOpa = 255;
    // A list keeps references to its elements valid when it grows, which the
    // parser below relies on: it holds Node pointers across appends.
    std::list<Node> children;
};

// Minimal reader of the C code the exporter writes: one block per object.
Node parseC(const QString &code)
{
    Node root;
    root.type = "root";
    QList<Node *> stack { &root };
    QHash<QString, Node *> byVar;
    static const QRegularExpression create("lv_obj_t \\* (\\w+) = (lv_obj|lv_image|lv_label|lv_button)_create\\(");
    static const QRegularExpression pos(R"(lv_obj_set_pos\((\w+), (-?\d+), (-?\d+)\))");
    static const QRegularExpression size(R"(lv_obj_set_size\((\w+), (\d+), (\d+)\))");
    static const QRegularExpression src("lv_image_set_src\\((\\w+), \"A:([^\"]+)\"\\)");
    static const QRegularExpression style(R"(lv_obj_set_style_(\w+)\((\w+), (.+), 0\))");
    for (const QString &line : code.split('\n')) {
        const QString t = line.trimmed();
        if (t == "}") {
            if (stack.size() > 1)
                stack.removeLast();
            continue;
        }
        if (t == "{") {
            // A block starts at the node's create line; nodes are appended there
            continue;
        }
        if (auto m = create.match(t); m.hasMatch()) {
            if (t.contains("create(parent)")) {
                // The screen root main_screen_create hands to its caller is
                // not a node of its own: everything below it is a child of it.
                byVar.insert(m.captured(1), &root);
                stack.append(&root);
                continue;
            }
            Node *parent = stack.last();
            parent->children.push_back(Node());
            Node *n = &parent->children.back();
            n->type = m.captured(2); // lv_obj, lv_image, lv_label or lv_button
            byVar.insert(m.captured(1), n);
            stack.append(n);
            // the closing brace pops the block opened before the create line
            // so push a dummy marker: the "{" line did not push
            continue;
        }
        Node *n = nullptr;
        if (auto m = pos.match(t); m.hasMatch() && (n = byVar.value(m.captured(1)))) {
            n->x = m.captured(2).toInt();
            n->y = m.captured(3).toInt();
        } else if (auto m2 = size.match(t); m2.hasMatch() && (n = byVar.value(m2.captured(1)))) {
            n->w = m2.captured(2).toInt();
            n->h = m2.captured(3).toInt();
        } else if (auto m3 = src.match(t); m3.hasMatch() && (n = byVar.value(m3.captured(1)))) {
            n->src = m3.captured(2);
        } else if (t.contains("LV_OBJ_FLAG_HIDDEN")) {
            static const QRegularExpression add(R"(lv_obj_add_flag\((\w+), LV_OBJ_FLAG_HIDDEN\))");
            if (auto m4 = add.match(t); m4.hasMatch() && byVar.contains(m4.captured(1)))
                byVar.value(m4.captured(1))->hidden = true;
        } else if (auto m5 = style.match(t); m5.hasMatch() && (n = byVar.value(m5.captured(2)))) {
            const QString key = m5.captured(1);
            const QString v = m5.captured(3);
            if (key == "opa")
                n->opa = v.toInt();
            else if (key == "opa_layered")
                n->opaLayered = v.toInt();
            else if (key == "border_width")
                n->borderWidth = v.toInt();
            else if (key == "border_opa")
                n->borderOpa = v.toInt();
            else if (key == "border_color")
                n->borderColor = QColor::fromRgb(v.mid(v.indexOf("0x") + 2, 6).toUInt(nullptr, 16));
        }
    }
    return root;
}

// `inLayer` marks the subtree drawn into the layer of a style_opa_layered
// object, whose opacity is applied once by the caller.
void render(const Node &node, const QDir &dir, QPainter *p, QPoint origin, bool inLayer = false)
{
    if (node.hidden)
        return;
    const QRect box(origin + QPoint(node.x, node.y), QSize(node.w, node.h));
    if (node.opaLayered < 255 && !inLayer) {
        // style_opa_layered renders the group into a layer of its own and
        // composites that once, so overlapping children blend a single time
        QImage layer(box.size(), QImage::Format_ARGB32_Premultiplied);
        layer.fill(Qt::transparent);
        QPainter lp(&layer);
        render(node, dir, &lp, QPoint(), true);
        lp.end();
        p->save();
        p->setOpacity(p->opacity() * node.opaLayered / 255.0);
        p->drawImage(box.topLeft(), layer);
        p->restore();
        return;
    }
    const qreal opacity = (inLayer ? node.opa : qMin(node.opa, node.opaLayered)) / 255.0;
    p->save();
    p->setOpacity(p->opacity() * opacity);
    if (node.type == "lv_image") {
        QImage img(dir.filePath(node.src));
        if (!img.isNull())
            p->drawImage(box, img);
    }
    for (const Node &c : node.children)
        render(c, dir, p, box.topLeft() + QPoint(node.borderWidth, node.borderWidth));
    if (node.borderWidth > 0) {
        p->setOpacity(p->opacity() * node.borderOpa / 255.0 / opacity * opacity);
        p->setPen(Qt::NoPen);
        p->setBrush(node.borderColor);
        const int bw = node.borderWidth;
        p->drawRect(QRect(box.left(), box.top(), box.width(), bw));
        p->drawRect(QRect(box.left(), box.bottom() + 1 - bw, box.width(), bw));
        p->drawRect(QRect(box.left(), box.top() + bw, bw, box.height() - 2 * bw));
        p->drawRect(QRect(box.right() + 1 - bw, box.top() + bw, bw, box.height() - 2 * bw));
    }
    p->restore();
}

// The first node that has children: the container a group is emitted as.
// Touch areas are skipped: they wrap the group container, they are not it.
const Node *findGroup(const Node &node)
{
    for (const Node &c : node.children) {
        if (!c.children.empty() && c.type != "lv_button"_L1)
            return &c;
        if (const Node *g = findGroup(c))
            return g;
    }
    return nullptr;
}

// Collects the style_opa values of a node and everything below it
void collectOpa(const Node &node, QList<int> *opa)
{
    opa->append(node.opa);
    for (const Node &c : node.children)
        collectOpa(c, opa);
}

// Applies `hint` to every folder of the tree
void hintFolders(QPsdExporterTreeItemModel &model, const QModelIndex &parent,
                 const QPsdExporterTreeItemModel::ExportHint &hint)
{
    for (int i = 0; i < model.rowCount(parent); ++i) {
        const QModelIndex child = model.index(i, 0, parent);
        if (dynamic_cast<const QPsdFolderLayerItem *>(model.layerItem(child)))
            model.setLayerHint(child, hint);
        hintFolders(model, child, hint);
    }
}

} // namespace

class tst_PsdExporterLvglNative : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void masksAreBaked_data();
    void masksAreBaked();
    void hiddenLayerIsHidden();
    void groupOpacity();
    void groupOpacityKinds_data();
    void groupOpacityKinds();
    void hiddenGroupIsHidden();
    void interactiveGroupIsButton();
    void effects_data();
    void effects();

private:
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/" + rel); }
    // Exports into dir and returns the generated C code
    QString exportFile(const QString &rel, const QDir &out, QImage *truth, QSize *size = nullptr) const;
    QString exportFile(const QString &rel, const QDir &out, QImage *truth, QSize *size,
                       const std::function<void(QPsdExporterTreeItemModel &)> &hint) const;
    // Fraction of pixels whose composite over white is within a tolerance
    static qreal similarity(const QImage &a, const QImage &b);
};

void tst_PsdExporterLvglNative::initTestCase()
{
    if (zoo("mask/mask.psd").isEmpty())
        QSKIP("psd-zoo submodule is not available");
}

QString tst_PsdExporterLvglNative::exportFile(const QString &rel, const QDir &out, QImage *truth, QSize *size) const
{
    return exportFile(rel, out, truth, size, {});
}

QString tst_PsdExporterLvglNative::exportFile(const QString &rel, const QDir &out, QImage *truth, QSize *size,
                                              const std::function<void(QPsdExporterTreeItemModel &)> &hint) const
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(rel));
    if (hint)
        hint(model);
    if (truth)
        *truth = model.guiLayerTreeItemModel()->mergedImage();
    if (size)
        *size = model.size();
    auto exporter = QPsdExporterPlugin::plugin("LVGL");
    Q_ASSERT(exporter);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    exporter->exportTo(&model, out.absolutePath(), config);
    QFile f(out.filePath("main_screen.c"));
    if (!f.open(QFile::ReadOnly))
        return {};
    return QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
}

qreal tst_PsdExporterLvglNative::similarity(const QImage &a, const QImage &b)
{
    auto flat = [](const QImage &i) {
        QImage out(i.size(), QImage::Format_ARGB32_Premultiplied);
        out.fill(Qt::white);
        QPainter p(&out);
        p.drawImage(0, 0, i);
        return out.convertToFormat(QImage::Format_RGB32);
    };
    const QImage x = flat(a), y = flat(b);
    if (x.size() != y.size())
        return 0;
    qint64 good = 0;
    for (int j = 0; j < x.height(); ++j) {
        const QRgb *l1 = reinterpret_cast<const QRgb *>(x.constScanLine(j));
        const QRgb *l2 = reinterpret_cast<const QRgb *>(y.constScanLine(j));
        for (int i = 0; i < x.width(); ++i) {
            if (qAbs(qRed(l1[i]) - qRed(l2[i])) <= 24 && qAbs(qGreen(l1[i]) - qGreen(l2[i])) <= 24
                && qAbs(qBlue(l1[i]) - qBlue(l2[i])) <= 24)
                ++good;
        }
    }
    return qreal(good) / (x.width() * x.height());
}

static QImage renderCode(const QString &code, const QDir &dir, QSize size)
{
    const Node root = parseC(code);
    QImage img(size, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    // root is the container created by main_screen_create
    for (const Node &top : root.children)
        render(top, dir, &p, QPoint());
    return img;
}

void tst_PsdExporterLvglNative::masksAreBaked_data()
{
    QTest::addColumn<QString>("psd");
    QTest::newRow("mask") << "mask/mask.psd";
    QTest::newRow("mask_inverted") << "mask/mask_inverted.psd";
    QTest::newRow("multiple_layer_masks") << "mask/multiple_layer_masks.psd";
    QTest::newRow("feather") << "mask/feather.psd";
    QTest::newRow("density") << "mask/density.psd";
}

void tst_PsdExporterLvglNative::masksAreBaked()
{
    QFETCH(QString, psd);
    QTemporaryDir tmp;
    tmp.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    QImage truth;
    QSize size;
    const QString code = exportFile(psd, QDir(tmp.path()), &truth, &size);
    QVERIFY(!code.isEmpty());
    // The mask is part of the exported layer image: no layer is left opaque
    // over the area the mask hides.
    const QImage img = renderCode(code, QDir(tmp.path()), size);
    const qreal s = similarity(img, truth);
    qInfo() << psd << "similarity to Image Data" << s;
    QVERIFY2(s >= 0.9, qPrintable(QString::number(s)));

    // Some exported image must carry alpha from the mask
    bool translucent = false;
    const auto files = QDir(tmp.filePath("images")).entryList({ "*.png" });
    for (const QString &f : files) {
        const QImage i(tmp.filePath("images/" + f));
        if (i.hasAlphaChannel() && i.pixelFormat().alphaUsage() == QPixelFormat::UsesAlpha) {
            for (int y = 0; y < i.height() && !translucent; ++y)
                for (int x = 0; x < i.width(); ++x)
                    if (qAlpha(i.pixel(x, y)) < 255) { translucent = true; break; }
        }
    }
    QVERIFY(translucent);
}

void tst_PsdExporterLvglNative::hiddenLayerIsHidden()
{
    QTemporaryDir tmp;
    tmp.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    QImage truth;
    QSize size;
    const QString code = exportFile("layer/hidden.psd", QDir(tmp.path()), &truth, &size);
    QVERIFY(code.contains("hidden_layer.png"));
    QVERIFY(code.contains("LV_OBJ_FLAG_HIDDEN"));
    const qreal s = similarity(renderCode(code, QDir(tmp.path()), size), truth);
    qInfo() << "hidden similarity" << s;
    QVERIFY(s >= 0.9);
}

void tst_PsdExporterLvglNative::groupOpacity()
{
    QTemporaryDir tmp;
    tmp.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    QImage truth;
    QSize size;
    const QString code = exportFile("group/opacity.psd", QDir(tmp.path()), &truth, &size);
    QVERIFY2(code.contains("lv_obj_set_style_opa_layered("), "group opacity must be set on the group container");
    const qreal s = similarity(renderCode(code, QDir(tmp.path()), size), truth);
    qInfo() << "group opacity similarity" << s;
    QVERIFY(s >= 0.9);
}

// The group's opacity has to reach the generated code the same way for every
// kind of group: plain, id-bearing, Native and Component.
void tst_PsdExporterLvglNative::groupOpacityKinds_data()
{
    QTest::addColumn<QString>("psd");
    QTest::addColumn<int>("hintType");
    QTest::addColumn<int>("opaLayered");

    // group/opacity.psd: "Semi-transparent Group" at 50%
    QTest::newRow("opacity_embed_id") << "group/opacity.psd" << 0 << 128;
    QTest::newRow("opacity_native_id") << "group/opacity.psd" << 3 << 128;
    QTest::newRow("opacity_component_id") << "group/opacity.psd" << 2 << 128;
    // A group whose blend mode LVGL cannot draw keeps its container; the
    // blend mode is left out and reported (tst_psdexporter_lvgl_bake).
}

void tst_PsdExporterLvglNative::groupOpacityKinds()
{
    QFETCH(QString, psd);
    QFETCH(int, hintType);
    QFETCH(int, opaLayered);
    QTemporaryDir tmp;
    tmp.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    QImage truth;
    QSize size;
    const QString code = exportFile(psd, QDir(tmp.path()), &truth, &size,
                                    [hintType](QPsdExporterTreeItemModel &model) {
        QPsdExporterTreeItemModel::ExportHint hint;
        hint.type = static_cast<QPsdExporterTreeItemModel::ExportHint::Type>(hintType);
        hint.id = "group"_L1;
        hintFolders(model, QModelIndex {}, hint);
    });
    QVERIFY(!code.isEmpty());

    const Node root = parseC(code);
    const Node *group = findGroup(root);
    QVERIFY2(group != nullptr, qPrintable(psd + ": the group is not emitted as a container"));
    QVERIFY2(!group->hidden, "the group must be visible");
    // The opacity sits on the container, as one layer ...
    QCOMPARE(group->opaLayered, opaLayered);
    // ... and not on the container itself or on any child of it
    QCOMPARE(group->opa, 255);
    QList<int> opa;
    collectOpa(*group, &opa);
    for (const int v : std::as_const(opa))
        QCOMPARE(v, 255);

    const qreal s = similarity(renderCode(code, QDir(tmp.path()), size), truth);
    qInfo() << psd << "hint" << hintType << "similarity to Image Data" << s;
    QVERIFY2(s >= 0.9, qPrintable(QString::number(s)));
}

// A hidden group takes its children with it: the container is the object that
// carries the flag, not just its background.
void tst_PsdExporterLvglNative::hiddenGroupIsHidden()
{
    QTemporaryDir tmp;
    tmp.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    QSize size;
    const QString code = exportFile("group/opacity.psd", QDir(tmp.path()), nullptr, &size,
                                    [](QPsdExporterTreeItemModel &model) {
        QPsdExporterTreeItemModel::ExportHint hint;
        hint.type = QPsdExporterTreeItemModel::ExportHint::Native;
        hint.id = "group"_L1;
        hint.visible = false;
        hintFolders(model, QModelIndex {}, hint);
    });
    QVERIFY(!code.isEmpty());

    const Node root = parseC(code);
    const Node *group = findGroup(root);
    QVERIFY2(group != nullptr, "the group is not emitted as a container");
    QVERIFY2(!group->children.empty(), "the hidden group must own its children");
    QVERIFY2(group->hidden, "the group container has to be hidden");

    // Nothing outside the group is hidden, so the composite is left with the
    // background alone: the flag really removed the whole group.
    const Node *background = nullptr;
    for (const Node &c : std::as_const(root.children)) {
        if (&c == group)
            continue;
        QVERIFY2(!c.hidden, "a sibling of the group was hidden as well");
        QVERIFY2(c.type == "lv_image"_L1, "a sibling of the group is not a plain image");
        background = &c;
    }
    QVERIFY2(background != nullptr, "the background is missing");
    QImage expected(size, QImage::Format_ARGB32_Premultiplied);
    expected.fill(Qt::transparent);
    QPainter p(&expected);
    render(*background, QDir(tmp.path()), &p, QPoint());
    p.end();
    QCOMPARE(renderCode(code, QDir(tmp.path()), size), expected);
}

// An id-bearing group that is also a touch area: the button covers the group
// container instead of the (empty) rect of the folder.
void tst_PsdExporterLvglNative::interactiveGroupIsButton()
{
    QTemporaryDir tmp;
    tmp.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    QImage truth;
    QSize size;
    const QString code = exportFile("group/opacity.psd", QDir(tmp.path()), &truth, &size,
                                    [](QPsdExporterTreeItemModel &model) {
        QPsdExporterTreeItemModel::ExportHint hint;
        hint.type = QPsdExporterTreeItemModel::ExportHint::Embed;
        hint.id = "group"_L1;
        hint.interactive = true;
        hint.properties.insert("visible");
        hintFolders(model, QModelIndex {}, hint);
    });
    QVERIFY(!code.isEmpty());
    QVERIFY2(code.contains("lv_button_create"), "the group is not a touch area");
    QVERIFY(code.contains("main_screen_set_group_visible"));

    const Node root = parseC(code);
    const Node *group = findGroup(root);
    QVERIFY2(group != nullptr, "the group is not emitted as a container");
    QCOMPARE(group->opaLayered, 128);
    QCOMPARE(group->opa, 255);
    QCOMPARE(group->x, 0); // relative to the button
    QCOMPARE(group->y, 0);

    const qreal s = similarity(renderCode(code, QDir(tmp.path()), size), truth);
    qInfo() << "interactive group similarity" << s;
    QVERIFY2(s >= 0.9, qPrintable(QString::number(s)));
}

void tst_PsdExporterLvglNative::effects_data()
{
    QTest::addColumn<QString>("psd");
    // Effects LVGL does not draw are left out and reported, never baked, so
    // the floor of such a file is only a sanity check (owner, 2026-12-23: a
    // lower similarity from this is correct)
    QTest::addColumn<qreal>("minSimilarity");
    QTest::addColumn<bool>("reported");
    // Drawn completely, but renderCode() here does not paint box shadows (the
    // LVGL render is scored by tst_psdexporter_lvgl_guard_effects)
    QTest::newRow("multiple_effects") << "effect/multiple_effects.psd" << 0.5 << false;
    QTest::newRow("stroke_inside") << "effect/stroke_inside.psd" << 0.9 << false;
}

void tst_PsdExporterLvglNative::effects()
{
    QFETCH(QString, psd);
    QFETCH(qreal, minSimilarity);
    QFETCH(bool, reported);
    QTemporaryDir tmp;
    tmp.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    QImage truth;
    QSize size;
    const QString code = exportFile(psd, QDir(tmp.path()), &truth, &size);
    QVERIFY(code.contains("lv_obj_set_style_border_width("));
    QVERIFY(!code.contains("_baked"));
    const auto omitted = QPsdExporterPlugin::plugin("LVGL")->unsupportedAttributes();
    QCOMPARE(!omitted.isEmpty(), reported);
    for (const auto &u : omitted)
        QVERIFY2(u.attribute.endsWith(" effect"_L1), qPrintable(u.layerName + u": "_s + u.attribute));
    const qreal s = similarity(renderCode(code, QDir(tmp.path()), size), truth);
    qInfo() << psd << "similarity" << s;
    QVERIFY2(s >= minSimilarity, qPrintable(QString::number(s)));
}

QTEST_MAIN(tst_PsdExporterLvglNative)
#include "tst_psdexporter_lvgl_native.moc"
