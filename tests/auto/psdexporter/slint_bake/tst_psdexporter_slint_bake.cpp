// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "policyfixtures.h"

#include <QtTest/QtTest>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

#include <functional>
#include <memory>

using namespace Qt::StringLiterals;
namespace PF = PolicyFixtures;

// The export policy (owner, 2026-12-23) for the Slint exporter: what Slint
// cannot express natively (blend modes, group blend modes, adjustment layers,
// clipping masks, satin, inner glow, color overlays, ...) stays unsupported.
// Every such layer keeps its native element at its own place, the attribute
// is reported (QPsdExporterPlugin::unsupportedAttributes() and
// unsupported_attributes.txt), and nothing is baked: no <name>_baked.png, no
// merged.png for a layered document, and no image for anything but the image
// layers. An adjustment layer has no element of its own: the layers beneath it
// are written in the adjusted colours, or it is reported.
//
// Inputs: psd-zoo files and the PsdWriter fixtures of ../shared/policyfixtures.h.
// No pixel is compared: these tests check what is kept, reported and written.

using Attribute = QPsdExporterPlugin::UnsupportedAttribute;

namespace {

struct Document {
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
};

std::unique_ptr<Document> load(const QString &path)
{
    auto doc = std::make_unique<Document>();
    doc->model.setSourceModel(&doc->gui);
    doc->model.load(path);
    return doc;
}

QString zooPath(const QString &file)
{
    return QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + file);
}

struct Exported {
    QString slint;
    QStringList images;  // files in images/
    QList<Attribute> reports;
    QStringList reportLines; // unsupported_attributes.txt
};

bool visibleInModel(const QPsdExporterTreeItemModel &model, QModelIndex index)
{
    for (; index.isValid(); index = index.parent()) {
        const auto *item = model.layerItem(index);
        if (!item || !item->isVisible() || !model.layerHint(index).visible)
            return false;
    }
    return true;
}

// Elements that stand for a layer in the generated .slint (path commands,
// layouts and the window itself excluded)
int countElements(const QString &slint)
{
    static const QRegularExpression re(u"^\\s*(?:[\\w-]+ := )?(Rectangle|Text|Image|Path|TouchArea|Button) \\{"_s,
                                       QRegularExpression::MultilineOption);
    int ret = 0;
    for (auto it = re.globalMatch(slint); it.hasNext(); it.next())
        ++ret;
    return ret;
}

QString describe(const QList<Attribute> &reports)
{
    QStringList ret;
    for (const auto &r : reports)
        ret << r.layerName + u": "_s + r.attribute;
    return ret.join(u"; "_s);
}

} // namespace

class tst_PsdExporterSlintBake : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void zoo_data();
    void zoo();
    void multiplyKeepsImageLayer();
    void dissolveKeepsImageLayer();
    void adjustmentRecoloursLayer();
    void diamondGradientShapeKeepsRectangle();
    void angleGradientStaysNative();
    void effectsShapeKeepsRectangle();
    void textEffectKeepsText();

private:
    bool exportTo(const QPsdExporterTreeItemModel &model, QTemporaryDir &dir, Exported *out);
    QPsdExporterPlugin *plugin = nullptr;
    QTemporaryDir fixtureDir;
};

void tst_PsdExporterSlintBake::initTestCase()
{
    plugin = QPsdExporterPlugin::plugin("Slint");
    QVERIFY2(plugin, "Slint exporter plugin not found");
    QVERIFY(fixtureDir.isValid());
}

bool tst_PsdExporterSlintBake::exportTo(const QPsdExporterTreeItemModel &model, QTemporaryDir &dir, Exported *out)
{
    if (!dir.isValid())
        return false;
    // Set QTPSD_SLINT_BAKE_KEEP=1 to keep the exports for inspection
    if (qEnvironmentVariableIntValue("QTPSD_SLINT_BAKE_KEEP")) {
        dir.setAutoRemove(false);
        qInfo() << "exported to" << dir.path();
    }
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    if (!plugin->exportTo(&model, dir.path(), config))
        return false;
    QFile slintFile(dir.filePath(u"MainWindow.slint"_s));
    if (!slintFile.open(QIODevice::ReadOnly | QIODevice::Text))
        return false;
    out->slint = QString::fromUtf8(slintFile.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    out->images = QDir(dir.filePath(u"images"_s)).entryList(QDir::Files);
    out->reports = plugin->unsupportedAttributes();
    QFile report(dir.filePath(QPsdExporterPlugin::unsupportedReportFileName()));
    if (report.open(QIODevice::ReadOnly | QIODevice::Text))
        out->reportLines = QString::fromUtf8(report.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n")).split(u'\n', Qt::SkipEmptyParts);
    return true;
}

void tst_PsdExporterSlintBake::zoo_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("attribute");

    const std::pair<const char *, const char *> blendModes[] = {
        { "color", "Color" }, { "colorburn", "Color Burn" }, { "colordodge", "Color Dodge" },
        { "darken", "Darken" }, { "darkercolor", "Darker Color" }, { "difference", "Difference" },
        { "dissolve", "Dissolve" }, { "divide", "Divide" }, { "exclusion", "Exclusion" },
        { "hardlight", "Hard Light" }, { "hardmix", "Hard Mix" }, { "hue", "Hue" },
        { "lighten", "Lighten" }, { "lightercolor", "Lighter Color" }, { "linearburn", "Linear Burn" },
        { "lineardodge", "Linear Dodge" }, { "linearlight", "Linear Light" },
        { "luminosity", "Luminosity" }, { "multiply", "Multiply" }, { "overlay", "Overlay" },
        { "pinlight", "Pin Light" }, { "saturation", "Saturation" }, { "screen", "Screen" },
        { "softlight", "Soft Light" }, { "subtract", "Subtract" }, { "vividlight", "Vivid Light" },
    };
    for (const auto &[file, name] : blendModes) {
        const QString path = u"blend_mode/%1.psd"_s.arg(QLatin1StringView(file));
        // Over the one colour of these files' backdrop every mode but Dissolve
        // is drawn in the blended colour (tst_psdexporter_slint_blend_adjust)
        QTest::newRow(qPrintable(path)) << path
            << (QByteArrayView(file) == "dissolve" ? u"blend mode %1"_s.arg(QLatin1StringView(name)) : QString());
    }
    const std::pair<const char *, const char *> adjustments[] = {
        // Drawn in the colours of the layers beneath
        // (tst_psdexporter_slint_adjustments)
        { "invert", "" }, { "threshold", "" }, { "exposure", "" }, { "brightness_legacy", "" },
        { "posterize", "" }, { "levels_perchannel", "" }, { "gradient_map_custom", "" },
        // Also drawn, but only close to Photoshop
        { "black_white", "Black & White" }, { "brightness", "Brightness/Contrast" },
        { "grain", "Grain" },
    };
    for (const auto &[file, name] : adjustments) {
        const QString path = u"adjustment/%1.psd"_s.arg(QLatin1StringView(file));
        QTest::newRow(qPrintable(path)) << path
            << (*name ? u"adjustment layer %1"_s.arg(QLatin1StringView(name)) : QString());
    }
    QTest::newRow("mask/clipping_mask") << u"mask/clipping_mask.psd"_s << u"clipping mask"_s;
    QTest::newRow("mask/clipping_chain") << u"mask/clipping_chain.psd"_s << u"clipping mask"_s;
    QTest::newRow("mask/clipping_mask_chain") << u"mask/clipping_mask_chain.psd"_s << u"clipping mask"_s;
    QTest::newRow("group/blend_multiply") << u"group/blend_multiply.psd"_s << QString();
    // Satin and centre inner glow are drawn natively on these layers, the
    // satin's corners approximately; nothing is baked
    QTest::newRow("effect/satin") << u"effect/satin.psd"_s << u"satin effect corners"_s;
    QTest::newRow("effect/inner_glow_center") << u"effect/inner_glow_center.psd"_s << QString();
    QTest::newRow("effect/color_overlay_blendmode") << u"effect/color_overlay_blendmode.psd"_s << QString();
    // What Slint draws natively is not reported
    QTest::newRow("mask/vector_mask_density") << u"mask/vector_mask_density.psd"_s << QString();
    QTest::newRow("mask/vector_mask_feather") << u"mask/vector_mask_feather.psd"_s << QString();
    QTest::newRow("effect/color_overlay") << u"effect/color_overlay.psd"_s << QString();
    QTest::newRow("effect/drop_shadow") << u"effect/drop_shadow.psd"_s << QString();
    QTest::newRow("mask/mask") << u"mask/mask.psd"_s << QString();
    QTest::newRow("layer/hidden") << u"layer/hidden.psd"_s << QString();
    QTest::newRow("group/blend_normal") << u"group/blend_normal.psd"_s << QString();
    // A pass-through group is plain; its Multiply layer blends with the
    // background beneath the group
    QTest::newRow("group/passthrough") << u"group/passthrough.psd"_s << QString();
}

void tst_PsdExporterSlintBake::zoo()
{
    QFETCH(QString, file);
    QFETCH(QString, attribute);
    const QString path = zooPath(file);
    if (path.isEmpty())
        QSKIP("psd-zoo submodule is not checked out");

    auto doc = load(path);
    const auto &model = doc->model;
    QVERIFY2(model.rowCount() > 0, "document has no layers");
    QTemporaryDir dir;
    Exported exported;
    QVERIFY(exportTo(model, dir, &exported));

    // Nothing is baked: no layer image cut from the merged composite and no
    // whole-document image for a layered document
    QVERIFY2(!exported.slint.contains("_baked"_L1), qPrintable(exported.slint));
    for (const QString &image : std::as_const(exported.images))
        QVERIFY2(!image.contains("_baked"_L1) && image != "merged.png"_L1, qPrintable(image));

    // Every layer that is not an image layer is native: at most one image
    // per image layer; and every visible layer that is neither a group nor
    // an adjustment keeps an element
    int imageLayers = 0;
    int leaves = 0;
    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int r = 0; r < model.rowCount(parent); ++r) {
            const QModelIndex index = model.index(r, 0, parent);
            const auto *item = model.layerItem(index);
            QVERIFY(item);
            if (item->type() == QPsdAbstractLayerItem::Image)
                ++imageLayers;
            if (visibleInModel(model, index) && !item->rect().isEmpty()
                && item->type() != QPsdAbstractLayerItem::Folder
                && item->type() != QPsdAbstractLayerItem::Adjustment)
                ++leaves;
            walk(index);
        }
    };
    walk({});
    QVERIFY2(exported.images.size() <= imageLayers,
             qPrintable(u"%1 images for %2 image layers: %3"_s.arg(exported.images.size())
                        .arg(imageLayers).arg(exported.images.join(u", "_s))));
    QVERIFY2(countElements(exported.slint) >= leaves,
             qPrintable(u"%1 elements for %2 layers"_s.arg(countElements(exported.slint)).arg(leaves)));

    if (qEnvironmentVariableIntValue("QTPSD_SLINT_BAKE_KEEP"))
        qInfo() << file << describe(exported.reports);

    // The omitted attribute is reported, with the layer name, in the list
    // and in unsupported_attributes.txt
    QCOMPARE(exported.reportLines.size(), exported.reports.size());
    for (const auto &r : std::as_const(exported.reports)) {
        QVERIFY(!r.layerName.isEmpty());
        QVERIFY(exported.reportLines.contains(r.layerName + u'\t' + r.attribute));
    }
    if (attribute == "*"_L1) {
        // not checked
    } else if (attribute.isEmpty()) {
        QVERIFY2(exported.reports.isEmpty(), qPrintable(describe(exported.reports)));
    } else {
        bool found = false;
        for (const auto &r : std::as_const(exported.reports))
            found = found || r.attribute == attribute;
        QVERIFY2(found, qPrintable(attribute + u" not in: "_s + describe(exported.reports)));
    }
}

// A pixel layer with blend mode Multiply over one colour stays an Image of its
// own pixels, drawn in the multiplied colour
void tst_PsdExporterSlintBake::multiplyKeepsImageLayer()
{
    QString error;
    const QString path = PF::writeMultiplyBlend(fixtureDir.path(), &error);
    QVERIFY2(!path.isEmpty(), qPrintable(error));
    auto doc = load(path);
    QTemporaryDir dir;
    Exported exported;
    QVERIFY(exportTo(doc->model, dir, &exported));
    QVERIFY2(exported.reports.isEmpty(), qPrintable(describe(exported.reports)));
    // 90 160 230 multiplied by 255 160 0
    QVERIFY2(exported.slint.contains("colorize: #5a6400;"_L1), qPrintable(exported.slint));
    QCOMPARE(exported.slint.count(QRegularExpression(u"\\bImage \\{"_s)), 2);
    QCOMPARE(exported.images.size(), 2);
    QVERIFY(!exported.slint.contains("_baked"_L1));
}

void tst_PsdExporterSlintBake::dissolveKeepsImageLayer()
{
    QString error;
    const QString path = PF::writeDissolve(fixtureDir.path(), &error);
    QVERIFY2(!path.isEmpty(), qPrintable(error));
    auto doc = load(path);
    QTemporaryDir dir;
    Exported exported;
    QVERIFY(exportTo(doc->model, dir, &exported));
    QCOMPARE(exported.reports, (QList<Attribute> { { QString::fromLatin1(PF::DissolveLayerName), u"blend mode Dissolve"_s } }));
    QCOMPARE(exported.slint.count(QRegularExpression(u"\\bImage \\{"_s)), 2);
    // The layer keeps its opacity: nothing of it is baked
    QVERIFY2(exported.slint.contains("opacity: 0.5"_L1), qPrintable(exported.slint));
    QCOMPARE(exported.images.size(), 2);
}

// An adjustment layer over one colour changes the colour of the layer's element
// and emits nothing of its own: no element, no image
void tst_PsdExporterSlintBake::adjustmentRecoloursLayer()
{
    QString error;
    const QString path = PF::writeAdjustment(fixtureDir.path(), &error);
    QVERIFY2(!path.isEmpty(), qPrintable(error));
    auto doc = load(path);
    QTemporaryDir dir;
    Exported exported;
    QVERIFY(exportTo(doc->model, dir, &exported));
    QVERIFY2(exported.reports.isEmpty(), qPrintable(describe(exported.reports)));
    // 90 160 230 with 20 to 235 stretched to 0 to 255
    QVERIFY2(exported.slint.contains("colorize: #53a6f9;"_L1), qPrintable(exported.slint));
    // Only the pixel layer
    QCOMPARE(countElements(exported.slint), 1);
    QCOMPARE(exported.images.size(), 1);
}

// The diamond gradient has no Slint brush: the shape stays a Rectangle at
// its place, filled by one linear gradient per quadrant, and no image is drawn
// for it (scored in tst_psdexporter_slint_diamond)
void tst_PsdExporterSlintBake::diamondGradientShapeKeepsRectangle()
{
    QString error;
    const QString path = PF::writeGradientShape(fixtureDir.path(), PF::GradientKind::Diamond, &error);
    QVERIFY2(!path.isEmpty(), qPrintable(error));
    auto doc = load(path);
    QTemporaryDir dir;
    Exported exported;
    QVERIFY(exportTo(doc->model, dir, &exported));
    QCOMPARE(exported.reports, QList<Attribute>());
    QCOMPARE(exported.images.size(), 1); // the pixel layer
    QCOMPARE(exported.slint.count(QRegularExpression(u"\\bImage \\{"_s)), 1);
    // A Rectangle at the shape's place
    QVERIFY2(exported.slint.contains("Rectangle {"_L1), qPrintable(exported.slint));
    QCOMPARE(exported.slint.count("background: @linear-gradient("_L1), 4);
    QCOMPARE(exported.slint.count("background:"_L1), 4);
    QVERIFY2(exported.slint.contains(u"x: %1px;"_s.arg(PF::GradientShapeRect.x())), qPrintable(exported.slint));
    QVERIFY2(exported.slint.contains(u"width: %1px;"_s.arg(PF::GradientShapeRect.width())), qPrintable(exported.slint));
}

// An angle gradient is a Slint @conic-gradient: native, nothing reported
void tst_PsdExporterSlintBake::angleGradientStaysNative()
{
    QString error;
    const QString path = PF::writeGradientShape(fixtureDir.path(), PF::GradientKind::Angle, &error);
    QVERIFY2(!path.isEmpty(), qPrintable(error));
    auto doc = load(path);
    QTemporaryDir dir;
    Exported exported;
    QVERIFY(exportTo(doc->model, dir, &exported));
    QVERIFY2(exported.reports.isEmpty(), qPrintable(describe(exported.reports)));
    QVERIFY2(exported.slint.contains("@conic-gradient("_L1), qPrintable(exported.slint));
    QCOMPARE(exported.images.size(), 1);
}

// The outer glow of a shape is drawn, its stroke effect is reported; the shape
// stays a Rectangle with its fill
void tst_PsdExporterSlintBake::effectsShapeKeepsRectangle()
{
    QString error;
    const QString path = PF::writeEffectsShape(fixtureDir.path(), &error);
    QVERIFY2(!path.isEmpty(), qPrintable(error));
    auto doc = load(path);
    QTemporaryDir dir;
    Exported exported;
    QVERIFY(exportTo(doc->model, dir, &exported));
    const QString layer = QString::fromLatin1(PF::EffectsShapeLayerName);
    QVERIFY2(!exported.reports.contains(Attribute { layer, u"outer glow effect"_s }), qPrintable(describe(exported.reports)));
    QVERIFY2(exported.slint.contains("drop-shadow-color:"_L1), qPrintable(exported.slint));
    QVERIFY2(exported.reports.contains(Attribute { layer, u"stroke effect"_s }), qPrintable(describe(exported.reports)));
    QVERIFY2(exported.slint.contains(u"background: %1;"_s.arg(PF::EffectsShapeFillColor.name())), qPrintable(exported.slint));
    QCOMPARE(exported.images.size(), 1);
}

// A stroke effect on a text layer is reported; the text stays a Text
void tst_PsdExporterSlintBake::textEffectKeepsText()
{
    QString error;
    const QString path = PF::writeTextStroke(fixtureDir.path(), &error);
    QVERIFY2(!path.isEmpty(), qPrintable(error));
    auto doc = load(path);
    QTemporaryDir dir;
    Exported exported;
    QVERIFY(exportTo(doc->model, dir, &exported));
    QVERIFY2(exported.reports.contains(Attribute { QString::fromLatin1(PF::TextLayerName), u"stroke effect"_s }),
             qPrintable(describe(exported.reports)));
    QVERIFY2(exported.slint.contains(u"text: \"%1\";"_s.arg(QLatin1StringView(PF::TextContent))), qPrintable(exported.slint));
    QCOMPARE(exported.images.size(), 1);
}

QTEST_MAIN(tst_PsdExporterSlintBake)
#include "tst_psdexporter_slint_bake.moc"
