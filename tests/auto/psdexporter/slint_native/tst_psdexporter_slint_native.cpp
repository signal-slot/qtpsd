// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

#include <memory>

using namespace Qt::StringLiterals;

// Shape layers whose fill has no Slint brush (a texture brush: the diamond
// gradient, drawn as four linear gradients) or that carry a raster layer mask
// stay native shapes (export policy, owner 2026-12-23): a mask that is a hard
// rectangle clips, and no image is drawn for the shape.

namespace {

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

// Slint source split into the blocks of its elements: { type, text } where
// text runs up to the matching closing brace
struct Block {
    QString head;
    QString body;
};

QList<Block> blocks(const QString &slint)
{
    QList<Block> ret;
    const QStringList lines = slint.split(u'\n');
    for (int i = 0; i < lines.size(); ++i) {
        const QString line = lines.at(i).trimmed();
        if (!line.endsWith(u'{'))
            continue;
        int depth = 1;
        QString body;
        int j = i + 1;
        for (; j < lines.size() && depth > 0; ++j) {
            const QString l = lines.at(j).trimmed();
            if (l.endsWith(u'{'))
                ++depth;
            else if (l == u"}"_s)
                --depth;
            if (depth > 0)
                body += l + u'\n';
        }
        ret.append({ line, body });
    }
    return ret;
}

QString slintProperty(const QString &body, const QString &key)
{
    // First occurrence at the element's own level is good enough: properties
    // are listed before children
    const QRegularExpression re(u"(?:^|\\n)%1: ([^;]*);"_s.arg(key));
    const auto m = re.match(body);
    return m.hasMatch() ? m.captured(1) : QString();
}

} // namespace

class tst_PsdExporterSlintNative : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void gradientDiamond();
    void multipleMasks();

private:
    QString exportFile(const QString &file, QTemporaryDir &dir, std::unique_ptr<Document> &doc);
    QPsdExporterPlugin *plugin = nullptr;
};

void tst_PsdExporterSlintNative::initTestCase()
{
    plugin = QPsdExporterPlugin::plugin("Slint");
    QVERIFY(plugin);
}

QString tst_PsdExporterSlintNative::exportFile(const QString &file, QTemporaryDir &dir, std::unique_ptr<Document> &doc)
{
    doc = load(file);
    if (!dir.isValid() || doc->model.rowCount() == 0)
        return {};
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = doc->model.size();
    if (!plugin->exportTo(&doc->model, dir.path(), config))
        return {};
    QFile f(dir.filePath(u"MainWindow.slint"_s));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    return QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
}

// Image layers of the document (top level)
static int imageLayers(const QPsdExporterTreeItemModel &model)
{
    int ret = 0;
    for (int r = 0; r < model.rowCount(); ++r) {
        if (model.layerItem(model.index(r, 0))->type() == QPsdAbstractLayerItem::Image)
            ++ret;
    }
    return ret;
}

static bool reported(const QList<QPsdExporterPlugin::UnsupportedAttribute> &reports,
                     const QString &layer, const QString &attribute)
{
    return reports.contains(QPsdExporterPlugin::UnsupportedAttribute { layer, attribute });
}

void tst_PsdExporterSlintNative::gradientDiamond()
{
    QTemporaryDir dir;
    std::unique_ptr<Document> doc;
    const QString slint = exportFile(u"fill/gradient_diamond.psd"_s, dir, doc);
    if (slint.isEmpty() && !QFile::exists(QFINDTESTDATA("../../3rdparty/psd-zoo/fill/gradient_diamond.psd"_L1)))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(!slint.isEmpty());
    const auto &model = doc->model;
    const auto reports = plugin->unsupportedAttributes();

    int checked = 0;
    for (int r = 0; r < model.rowCount(); ++r) {
        const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model.layerItem(model.index(r, 0)));
        if (!shape || shape->gradient() || shape->brush().style() != Qt::TexturePattern)
            continue;
        ++checked;
        QVERIFY2(!reported(reports, shape->name(), u"diamond gradient fill"_s), qPrintable(shape->name()));
    }
    QVERIFY2(checked > 0, "no texture-brush shape layer in the file");
    // No Image and no image file stand for a shape
    QVERIFY(slint.count(QRegularExpression(u"\\bImage \\{"_s)) <= imageLayers(model));
    QVERIFY(QDir(dir.filePath(u"images"_s)).entryList(QDir::Files).size() <= imageLayers(model));
    // The shape stays a Rectangle, and its fill is one linear gradient per
    // quadrant rather than a black rectangle
    QCOMPARE(slint.count(u"background: @linear-gradient("_s), 4);
    QVERIFY(slint.contains(u"Rectangle {"_s));
    for (const Block &b : blocks(slint)) {
        QVERIFY2(!(b.head.contains(u"Rectangle"_s) && slintProperty(b.body, u"background"_s) == u"#000000"_s),
                 "black Rectangle fill left in the output");
    }
}

void tst_PsdExporterSlintNative::multipleMasks()
{
    QTemporaryDir dir;
    std::unique_ptr<Document> doc;
    const QString slint = exportFile(u"mask/multiple_masks.psd"_s, dir, doc);
    if (slint.isEmpty() && !QFile::exists(QFINDTESTDATA("../../3rdparty/psd-zoo/mask/multiple_masks.psd"_L1)))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(!slint.isEmpty());
    const auto &model = doc->model;
    const auto reports = plugin->unsupportedAttributes();

    int checked = 0;
    int shapes = 0;
    for (int r = 0; r < model.rowCount(); ++r) {
        const auto *item = model.layerItem(model.index(r, 0));
        const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(item);
        if (!shape)
            continue;
        ++shapes;
        if (shape->layerMask().isNull())
            continue;
        ++checked;
        // A hard rectangle: a native clip (tst_psdexporter_slint_layer_masks)
        QVERIFY2(!reported(reports, shape->name(), u"layer mask"_s), qPrintable(shape->name()));
        QVERIFY(slint.contains("clip: true"_L1));
    }
    QVERIFY2(checked > 0, "no masked shape layer in the file");
    // Every shape keeps a native element; images only for image layers
    QVERIFY(slint.count(QRegularExpression(u"\\b(Rectangle|Path) \\{"_s)) >= shapes);
    QVERIFY(slint.count(QRegularExpression(u"\\bImage \\{"_s)) <= imageLayers(model));
    QVERIFY(QDir(dir.filePath(u"images"_s)).entryList(QDir::Files).size() <= imageLayers(model));
}

QTEST_MAIN(tst_PsdExporterSlintNative)
#include "tst_psdexporter_slint_native.moc"
