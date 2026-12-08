// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Exports psd-zoo files through the LVGL plugin and checks the generated C
// code and images. Pixel content is compared with the Photoshop-merged
// Image Data of the same file, which is the only ground truth used here.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtTest/QtTest>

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
    QList<Node> children;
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
            Node *parent = stack.last();
            parent->children.append(Node());
            Node *n = &parent->children.last();
            n->type = m.captured(2) == "lv_image" ? "lv_image" : "lv_obj";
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

void render(const Node &node, const QDir &dir, QPainter *p, QPoint origin)
{
    if (node.hidden)
        return;
    const QRect box(origin + QPoint(node.x, node.y), QSize(node.w, node.h));
    const qreal opacity = qMin(node.opa, node.opaLayered) / 255.0;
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

} // namespace

class tst_PsdExporterLvglNative : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void masksAreBaked_data();
    void masksAreBaked();
    void hiddenLayerIsHidden();
    void groupOpacity();
    void effects_data();
    void effects();

private:
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/" + rel); }
    // Exports into dir and returns the generated C code
    QString exportFile(const QString &rel, const QDir &out, QImage *truth, QSize *size = nullptr) const;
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
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(rel));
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
    return QString::fromUtf8(f.readAll());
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

void tst_PsdExporterLvglNative::effects_data()
{
    QTest::addColumn<QString>("psd");
    QTest::newRow("multiple_effects") << "effect/multiple_effects.psd";
    QTest::newRow("stroke_inside") << "effect/stroke_inside.psd";
}

void tst_PsdExporterLvglNative::effects()
{
    QFETCH(QString, psd);
    QTemporaryDir tmp;
    tmp.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    QImage truth;
    QSize size;
    const QString code = exportFile(psd, QDir(tmp.path()), &truth, &size);
    QVERIFY(code.contains("lv_obj_set_style_border_width("));
    const qreal s = similarity(renderCode(code, QDir(tmp.path()), size), truth);
    qInfo() << psd << "similarity" << s;
    QVERIFY2(s >= 0.9, qPrintable(QString::number(s)));
}

QTEST_MAIN(tst_PsdExporterLvglNative)
#include "tst_psdexporter_lvgl_native.moc"
