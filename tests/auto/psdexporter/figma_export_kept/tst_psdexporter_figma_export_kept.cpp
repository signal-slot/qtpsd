// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// What the Figma exporter keeps under the no-rasterization policy (G1 of
// docs/export_unsupported_inventory.md section 7). The PSDs are written with
// QPsdWriter (shared/policyfixtures.h); none is Photoshop-authored, so only
// what the exporter keeps is asserted, never an appearance.
//  - an image layer is a node with an IMAGE fill whose base64 PNG holds the
//    layer's own pixels
//  - text and shape layers are TEXT / VECTOR / RECTANGLE nodes without an
//    image fill, and no image is generated for them
//  - a layer with the Skip export hint produces no node
//  - a group with children stays a FRAME / GROUP with those children

#include "policyfixtures.h"

#include <QtPsdCore/QPsdSectionDividerSetting>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

class tst_PsdExporterFigmaExportKept : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void imageLayerKeptAsBase64();
    void textAndShapeAreNativeNodes();
    void skipHintProducesNoNode();
    void groupKeepsChildren();

private:
    struct Result {
        QJsonObject root;
        QList<QJsonObject> nodes; // every node below the canvas, depth first
    };
    bool exportPsd(const QString &psd, Result &result,
                   const QString &skipLayer = {}) const;
    static void collect(const QJsonObject &node, QList<QJsonObject> &out);
    static QJsonObject byName(const Result &r, const QString &name);
    static bool hasImageFill(const QJsonObject &node);

    QTemporaryDir m_dir;
};

void tst_PsdExporterFigmaExportKept::initTestCase()
{
    QVERIFY(m_dir.isValid());
    QVERIFY(QPsdExporterPlugin::keys().contains("figma"));
}

void tst_PsdExporterFigmaExportKept::collect(const QJsonObject &node, QList<QJsonObject> &out)
{
    out.append(node);
    for (const auto &child : node.value("children"_L1).toArray())
        collect(child.toObject(), out);
}

QJsonObject tst_PsdExporterFigmaExportKept::byName(const Result &r, const QString &name)
{
    for (const auto &node : r.nodes) {
        if (node.value("name"_L1).toString() == name)
            return node;
    }
    return {};
}

bool tst_PsdExporterFigmaExportKept::hasImageFill(const QJsonObject &node)
{
    for (const auto &fill : node.value("fills"_L1).toArray()) {
        if (fill.toObject().value("type"_L1).toString() == "IMAGE"_L1)
            return true;
    }
    return false;
}

bool tst_PsdExporterFigmaExportKept::exportPsd(const QString &psd, Result &result,
                                               const QString &skipLayer) const
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    if (!model.rowCount())
        return false;

    if (!skipLayer.isEmpty()) {
        bool found = false;
        std::function<void(const QModelIndex &)> visit = [&](const QModelIndex &parent) {
            for (int row = 0; row < model.rowCount(parent); ++row) {
                const QModelIndex index = model.index(row, 0, parent);
                if (model.layerName(index) == skipLayer) {
                    QPsdExporterTreeItemModel::ExportHint hint;
                    hint.id = u"skipped"_s;
                    hint.type = QPsdExporterTreeItemModel::ExportHint::Skip;
                    model.setLayerHint(index, hint);
                    found = true;
                }
                visit(index);
            }
        };
        visit({});
        if (!found)
            return false;
    }

    const QString out = m_dir.filePath(QFileInfo(psd).completeBaseName() + ".figma.json"_L1);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    if (!QPsdExporterPlugin::plugin("figma")->exportTo(&model, out, config))
        return false;

    QFile file(out);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    result.root = QJsonDocument::fromJson(file.readAll()).object();
    const auto canvas = result.root.value("document"_L1).toObject()
                            .value("children"_L1).toArray().first().toObject();
    result.nodes.clear();
    for (const auto &child : canvas.value("children"_L1).toArray())
        collect(child.toObject(), result.nodes);
    return true;
}

void tst_PsdExporterFigmaExportKept::imageLayerKeptAsBase64()
{
    const QString psd = PolicyFixtures::writeEffectsShape(m_dir.path());
    QVERIFY(!psd.isEmpty());
    Result r;
    QVERIFY(exportPsd(psd, r));

    const QJsonObject pixel = byName(r, QString::fromLatin1(PolicyFixtures::PixelLayerName));
    QVERIFY(!pixel.isEmpty());
    QVERIFY(hasImageFill(pixel));
    const QJsonObject fill = pixel.value("fills"_L1).toArray().first().toObject();
    const QString ref = fill.value("imageRef"_L1).toString();
    QVERIFY(!ref.isEmpty());

    const QString b64 = r.root.value("images"_L1).toObject().value(ref).toString();
    QVERIFY2(!b64.isEmpty(), "imageRef has no entry in images");
    QImage decoded;
    QVERIFY(decoded.loadFromData(QByteArray::fromBase64(b64.toLatin1()), "PNG"));
    QCOMPARE(decoded.size(), QSize(PolicyFixtures::CanvasWidth, PolicyFixtures::CanvasHeight));
    decoded = decoded.convertToFormat(QImage::Format_ARGB32);

    // the layer's own pixels as the fixture wrote them
    const QRgb expected = PolicyFixtures::PixelLayerColor.rgba();
    for (const QPoint p : { QPoint(0, 0), QPoint(100, 100), QPoint(199, 199), QPoint(10, 190) })
        QCOMPARE(decoded.pixel(p), expected);
    QImage solid(decoded.size(), QImage::Format_ARGB32);
    solid.fill(expected);
    QCOMPARE(decoded, solid);

    // the pixel layer is the only image
    QCOMPARE(r.root.value("images"_L1).toObject().size(), 1);
}

void tst_PsdExporterFigmaExportKept::textAndShapeAreNativeNodes()
{
    // shape
    {
        const QString psd = PolicyFixtures::writeEffectsShape(m_dir.path());
        Result r;
        QVERIFY(exportPsd(psd, r));
        const QJsonObject shape =
            byName(r, QString::fromLatin1(PolicyFixtures::EffectsShapeLayerName));
        QVERIFY(!shape.isEmpty());
        const QString type = shape.value("type"_L1).toString();
        QVERIFY2(type == "VECTOR"_L1 || type == "RECTANGLE"_L1, qPrintable(type));
        QVERIFY(!hasImageFill(shape));
        QVERIFY(r.root.value("images"_L1).toObject().size() == 1); // "Policy Pixel" only
    }
    // gradient shape: stays a shape, the gradient is not baked into an image
    {
        const QString psd = PolicyFixtures::writeGradientShape(m_dir.path());
        Result r;
        QVERIFY(exportPsd(psd, r));
        const QJsonObject shape =
            byName(r, QString::fromLatin1(PolicyFixtures::GradientShapeLayerName));
        QVERIFY(!shape.isEmpty());
        QVERIFY(!hasImageFill(shape));
        QCOMPARE(r.root.value("images"_L1).toObject().size(), 1);
    }
    // text
    {
        const QString psd = PolicyFixtures::writeTextStroke(m_dir.path());
        Result r;
        QVERIFY(exportPsd(psd, r));
        const QJsonObject text =
            byName(r, QString::fromLatin1(PolicyFixtures::TextLayerName));
        QVERIFY(!text.isEmpty());
        QCOMPARE(text.value("type"_L1).toString(), u"TEXT"_s);
        QCOMPARE(text.value("characters"_L1).toString().trimmed(),
                 QString::fromLatin1(PolicyFixtures::TextContent));
        QVERIFY(!hasImageFill(text));
        QCOMPARE(r.root.value("images"_L1).toObject().size(), 1);
    }
}

void tst_PsdExporterFigmaExportKept::skipHintProducesNoNode()
{
    const QString psd = PolicyFixtures::writeEffectsShape(m_dir.path());
    const QString shapeName = QString::fromLatin1(PolicyFixtures::EffectsShapeLayerName);
    const QString pixelName = QString::fromLatin1(PolicyFixtures::PixelLayerName);

    Result plain;
    QVERIFY(exportPsd(psd, plain));
    QVERIFY(!byName(plain, shapeName).isEmpty());

    Result skipShape;
    QVERIFY(exportPsd(psd, skipShape, shapeName));
    QVERIFY(byName(skipShape, shapeName).isEmpty());
    QVERIFY(!byName(skipShape, pixelName).isEmpty());

    // a skipped image layer writes no node and no image either
    Result skipPixel;
    QVERIFY(exportPsd(psd, skipPixel, pixelName));
    QVERIFY(byName(skipPixel, pixelName).isEmpty());
    QVERIFY(!byName(skipPixel, shapeName).isEmpty());
    QVERIFY(skipPixel.root.value("images"_L1).toObject().isEmpty());
}

void tst_PsdExporterFigmaExportKept::groupKeepsChildren()
{
    using namespace PolicyFixtures;
    using detail::Layer;
    using detail::pixelLayer;
    // bottom-most first: the group's closing divider, its children, the group
    auto divider = [](QPsdSectionDividerSetting::Type type) {
        QPsdSectionDividerSetting s;
        s.setType(type);
        s.setKey(QPsdBlend::PassThrough);
        return QVariant::fromValue(s);
    };
    Layer bounding = detail::makeLayer("</Layer group>", QRect(), QColor(), {
        { "lyid", detail::layerId(10) },
        { "lsct", divider(QPsdSectionDividerSetting::BoundingSectionDivider) },
    });
    bounding.record.setFlags(0x18);
    const Layer childA = detail::makeLayer("Group Child A", FeatureRect, MultiplyColor,
                                           { { "lyid", detail::layerId(11) } });
    const Layer childB = detail::makeLayer("Group Child B", GradientShapeRect, DissolveColor,
                                           { { "lyid", detail::layerId(12) } });
    Layer group = detail::makeLayer("Policy Group", QRect(), QColor(), {
        { "lyid", detail::layerId(13) },
        { "lsct", divider(QPsdSectionDividerSetting::OpenFolder) },
    });
    group.record.setFlags(0x18);

    QString error;
    const QString psd = detail::write(m_dir.path(), u"figma_kept_group.psd"_s,
                                      { pixelLayer(), bounding, childA, childB, group },
                                      detail::mergedImage(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    Result r;
    QVERIFY(exportPsd(psd, r));
    const QJsonObject node = byName(r, u"Policy Group"_s);
    QVERIFY(!node.isEmpty());
    const QString type = node.value("type"_L1).toString();
    QVERIFY2(type == "FRAME"_L1 || type == "GROUP"_L1, qPrintable(type));

    const QJsonArray children = node.value("children"_L1).toArray();
    QCOMPARE(children.size(), 2);
    QStringList names;
    for (const auto &c : children)
        names << c.toObject().value("name"_L1).toString();
    names.sort();
    QCOMPARE(names, QStringList({ u"Group Child A"_s, u"Group Child B"_s }));
    // the children are image layers: each keeps its base64 image
    for (const auto &c : children)
        QVERIFY(hasImageFill(c.toObject()));
    QCOMPARE(r.root.value("images"_L1).toObject().size(), 3); // pixel + 2 children

    // the pixel layer stays outside the group
    QVERIFY(!byName(r, QString::fromLatin1(PixelLayerName)).isEmpty());
}

QTEST_MAIN(tst_PsdExporterFigmaExportKept)
#include "tst_psdexporter_figma_export_kept.moc"
