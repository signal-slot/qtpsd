// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Owner policy (2026-12-23, docs/export_policy.md): an exporter never bakes
// what its target cannot express into an image. The shared helper
// QPsdExporterPlugin::saveLayerImage() used to paint satin, inner glow and
// the gradient overlay into every saved layer image (inventory entries B1
// and B2 in docs/export_unsupported_inventory.md). This test checks that
//  - an image layer with those effects is saved with its own pixels only and
//    each omitted effect is reported (layer name + attribute),
//  - a plain image layer still saves its pixels unchanged,
//  - a layer a person marked as a Native Button's image (export hint) is still
//    saved and keeps its effects (decision D-1 of the inventory),
//  - the explicit opt-in LayerImageEffects::BakeEffects still bakes them.
//
// The PSD is written by QPsdWriter from records built here (see
// ../shared/policyfixtures.h); it is no ground truth and nothing is compared
// against a rendering. Pixels are only compared with the colour the fixture
// gave the layer.

#include "policyfixtures.h"

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

namespace {

const auto effectsLayerName = u"Effects Pixel"_s; // satin + inner glow + gradient overlay
const auto hintLayerName = u"Hint Effects Pixel"_s; // the same, marked as a button image
const auto pixelLayerName = QString::fromLatin1(PolicyFixtures::PixelLayerName);
const QColor effectsColor(200, 60, 40);
const QRect hintRect(QPoint(10, 10), QPoint(39, 39));

using LayerImageEffects = QPsdExporterPlugin::LayerImageEffects;

// Satin, inner glow and gradient overlay as Photoshop stores them in lfx2
QVariant innerEffects()
{
    using namespace PolicyFixtures::detail;
    const QVariant satin = var(descriptor("ChFX", {
        { "enab", true },
        { "present", true },
        { "showInDialog", true },
        { "Md  ", enumValue("BlnM", "Mltp") },
        { "Clr ", rgb(Qt::black) },
        { "AntA", false },
        { "Invr", true },
        { "Opct", unitFloat("#Prc", 50.0) },
        { "lagl", unitFloat("#Ang", 19.0) },
        { "Dstn", unitFloat("#Pxl", 11.0) },
        { "blur", unitFloat("#Pxl", 14.0) },
    }));
    const QVariant innerGlow = var(descriptor("IrGl", {
        { "enab", true },
        { "present", true },
        { "showInDialog", true },
        { "Md  ", enumValue("BlnM", "Scrn") },
        { "Clr ", rgb(QColor(255, 255, 190)) },
        { "Opct", unitFloat("#Prc", 75.0) },
        { "GlwT", enumValue("BETE", "SfBL") },
        { "Ckmt", unitFloat("#Pxl", 0.0) },
        { "blur", unitFloat("#Pxl", 10.0) },
        { "glwS", enumValue("IGSr", "SrcE") },
    }));
    // The black to white gradient of the fixtures' gradient fill
    const QVariant grad = PolicyFixtures::detail::gradientFill(PolicyFixtures::GradientKind::Diamond)
                                  .value<QPsdDescriptor>().data().value("Grad");
    const QVariant gradientOverlay = var(descriptor("GrFl", {
        { "enab", true },
        { "present", true },
        { "showInDialog", true },
        { "Md  ", enumValue("BlnM", "Nrml") },
        { "Opct", unitFloat("#Prc", 100.0) },
        { "Grad", grad },
        { "Angl", unitFloat("#Ang", 90.0) },
        { "Type", enumValue("GrdT", "Lnr ") },
        { "Rvrs", false },
        { "Dthr", false },
        { "Algn", true },
        { "Scl ", unitFloat("#Prc", 100.0) },
        { "Ofst", var(descriptor("Pnt ", {
              { "Hrzn", unitFloat("#Prc", 0.0) },
              { "Vrtc", unitFloat("#Prc", 0.0) },
          })) },
    }));
    return effects({ { "ChFX", satin }, { "IrGl", innerGlow }, { "GrFl", gradientOverlay } });
}

// policy_layerimage.psd, bottom to top: "Policy Pixel" (plain), "Effects
// Pixel" and "Hint Effects Pixel" (opaque effectsColor with innerEffects())
QString writeFixture(const QString &dir, QString *error)
{
    using namespace PolicyFixtures::detail;
    const Layer effectsLayer = makeLayer(effectsLayerName.toUtf8(), PolicyFixtures::FeatureRect,
                                         effectsColor, {
        { "lyid", layerId(2) },
        { "lfx2", innerEffects() },
    });
    const Layer hintLayer = makeLayer(hintLayerName.toUtf8(), hintRect, effectsColor, {
        { "lyid", layerId(3) },
        { "lfx2", innerEffects() },
    });
    return write(dir, u"policy_layerimage.psd"_s, { pixelLayer(), effectsLayer, hintLayer },
                 mergedImage(), error);
}

// Exporter that only saves every top-level image layer through
// saveLayerImage(), the way the exporters' outputImage() does.
class LayerImageExporter : public QPsdExporterPlugin
{
public:
    LayerImageEffects effects = LayerImageEffects::OmitEffects;
    bool useDefaultArgument = true;
    bool viaAbstractOverload = false;
    mutable QHash<QString, QString> savedNames; // layer name -> file name

    int priority() const override { return 0; }
    QString name() const override { return u"Test"_s; }
    ExportType exportType() const override { return Directory; }
    bool exportTo(const QPsdExporterTreeItemModel *model, const QString &to,
                  const ExportConfig &config) const override
    {
        savedNames.clear();
        if (!initializeExport(model, to, config, u"images"_s))
            return false;
        for (int r = 0; r < model->rowCount({}); ++r) {
            const auto *item = model->layerItem(model->index(r, 0, {}));
            if (!item || item->type() != QPsdAbstractLayerItem::Image)
                continue;
            const auto *image = static_cast<const QPsdImageLayerItem *>(item);
            QString file;
            if (viaAbstractOverload)
                file = useDefaultArgument ? saveLayerImage(item) : saveLayerImage(item, effects);
            else
                file = useDefaultArgument ? saveLayerImage(image) : saveLayerImage(image, effects);
            savedNames.insert(item->name(), file);
        }
        return true;
    }
};

struct Document {
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
};

// Loads the fixture; with `markHint` the plain pixel layer becomes a Native
// Button whose image is "Hint Effects Pixel" (what a person sets in the UI)
std::unique_ptr<Document> load(const QString &path, bool markHint)
{
    auto doc = std::make_unique<Document>();
    doc->model.setSourceModel(&doc->gui);
    doc->model.load(path);
    if (!markHint)
        return doc;
    for (int r = 0; r < doc->model.rowCount({}); ++r) {
        const QModelIndex index = doc->model.index(r, 0, {});
        if (doc->model.layerItem(index)->name() != pixelLayerName)
            continue;
        auto hint = doc->model.layerHint(index);
        hint.type = QPsdExporterTreeItemModel::ExportHint::Native;
        hint.baseElement = QPsdExporterTreeItemModel::ExportHint::Button;
        hint.id = u"iconButton"_s;
        hint.imageSource = hintLayerName;
        doc->model.setLayerHint(index, hint);
    }
    return doc;
}

void expectReport(const QString &layer, const QString &attribute)
{
    const QString message = u"Test exporter: layer '%1': %2 is not supported and was omitted"_s
                                    .arg(layer, attribute);
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QRegularExpression::anchoredPattern(
                                               QRegularExpression::escape(message))));
}

// The image saved for `layer` by the last export into `dir`
QImage savedImage(const QString &dir, const LayerImageExporter &exporter, const QString &layer)
{
    const QString file = exporter.savedNames.value(layer);
    if (file.isEmpty())
        return {};
    return QImage(QDir(dir).filePath(u"images/"_s + file));
}

// Number of pixels of `image` that differ from opaque `color`
int pixelsOtherThan(const QImage &image, const QColor &color)
{
    const QImage argb = image.convertToFormat(QImage::Format_ARGB32);
    const QRgb expected = qRgba(color.red(), color.green(), color.blue(), 255);
    int count = 0;
    for (int y = 0; y < argb.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
        for (int x = 0; x < argb.width(); ++x) {
            if (line[x] != expected)
                ++count;
        }
    }
    return count;
}

} // namespace

using Entry = QPsdExporterPlugin::UnsupportedAttribute;

class tst_PsdExporterSharedLayerImage : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void fixtureHasEffects();
    void omitsAndReports_data();
    void omitsAndReports();
    void hintLayerKeepsEffects();
    void explicitBakeOptIn();

private:
    QTemporaryDir m_fixtureDir;
    QString m_psd;
};

void tst_PsdExporterSharedLayerImage::initTestCase()
{
    QVERIFY(m_fixtureDir.isValid());
    QString error;
    m_psd = writeFixture(m_fixtureDir.path(), &error);
    QVERIFY2(!m_psd.isEmpty(), qPrintable(error));
}

void tst_PsdExporterSharedLayerImage::fixtureHasEffects()
{
    // Guards the fixture: without parsed effects the other tests prove nothing
    auto doc = load(m_psd, false);
    QCOMPARE(doc->model.rowCount({}), 3);
    for (int r = 0; r < doc->model.rowCount({}); ++r) {
        const auto *item = doc->model.layerItem(doc->model.index(r, 0, {}));
        QVERIFY(item);
        QCOMPARE(item->type(), QPsdAbstractLayerItem::Image);
        const bool withEffects = item->name() != pixelLayerName;
        QCOMPARE(!item->satin().isEmpty(), withEffects);
        QCOMPARE(!item->innerGlow().isEmpty(), withEffects);
        QCOMPARE(item->hasGradientOverlay(), withEffects);
    }
}

void tst_PsdExporterSharedLayerImage::omitsAndReports_data()
{
    QTest::addColumn<bool>("viaAbstractOverload");
    QTest::addColumn<bool>("useDefaultArgument");
    QTest::newRow("image overload, default") << false << true;
    QTest::newRow("image overload, OmitEffects") << false << false;
    QTest::newRow("abstract overload, default") << true << true;
    QTest::newRow("abstract overload, OmitEffects") << true << false;
}

void tst_PsdExporterSharedLayerImage::omitsAndReports()
{
    QFETCH(bool, viaAbstractOverload);
    QFETCH(bool, useDefaultArgument);
    QTemporaryDir out;
    QVERIFY(out.isValid());

    // No hint: "Hint Effects Pixel" is an ordinary layer here
    auto doc = load(m_psd, false);
    LayerImageExporter exporter;
    exporter.viaAbstractOverload = viaAbstractOverload;
    exporter.useDefaultArgument = useDefaultArgument;
    exporter.effects = LayerImageEffects::OmitEffects;
    for (const QString &layer : { effectsLayerName, hintLayerName }) {
        expectReport(layer, u"satin effect"_s);
        expectReport(layer, u"inner glow effect"_s);
        expectReport(layer, u"gradient overlay effect"_s);
    }
    QVERIFY(exporter.exportTo(&doc->model, out.path(), {}));

    // Each omitted effect is reported once, with its layer (layers in model
    // order, top-most first)
    const QList<Entry> expected {
        { hintLayerName, u"satin effect"_s },
        { hintLayerName, u"inner glow effect"_s },
        { hintLayerName, u"gradient overlay effect"_s },
        { effectsLayerName, u"satin effect"_s },
        { effectsLayerName, u"inner glow effect"_s },
        { effectsLayerName, u"gradient overlay effect"_s },
    };
    QCOMPARE(exporter.unsupportedAttributes(), expected);
    QFile report(QDir(out.path()).filePath(QPsdExporterPlugin::unsupportedReportFileName()));
    QVERIFY(report.open(QIODevice::ReadOnly));
    const QByteArray reportText = report.readAll().replace("\r\n", "\n");
    QVERIFY(reportText.contains("Effects Pixel\tsatin effect\n"));
    QVERIFY(reportText.contains("Effects Pixel\tinner glow effect\n"));
    QVERIFY(reportText.contains("Effects Pixel\tgradient overlay effect\n"));

    // The layers keep their images, which hold the layer's own pixels only:
    // no effect is baked in
    const QImage effects = savedImage(out.path(), exporter, effectsLayerName);
    QVERIFY(!effects.isNull());
    QCOMPARE(effects.size(), PolicyFixtures::FeatureRect.size());
    QCOMPARE(pixelsOtherThan(effects, effectsColor), 0);
    const QImage hint = savedImage(out.path(), exporter, hintLayerName);
    QVERIFY(!hint.isNull());
    QCOMPARE(pixelsOtherThan(hint, effectsColor), 0);

    // A plain image layer still saves its pixels unchanged
    const QImage plain = savedImage(out.path(), exporter, pixelLayerName);
    QVERIFY(!plain.isNull());
    QCOMPARE(plain.size(), QSize(PolicyFixtures::CanvasWidth, PolicyFixtures::CanvasHeight));
    QCOMPARE(pixelsOtherThan(plain, PolicyFixtures::PixelLayerColor), 0);

    // No generated image beyond the three layer images
    const QStringList files = QDir(QDir(out.path()).filePath(u"images"_s))
                                      .entryList(QDir::Files);
    for (const QString &file : files)
        QVERIFY2(exporter.savedNames.values().contains(file), qPrintable(file));
}

void tst_PsdExporterSharedLayerImage::hintLayerKeepsEffects()
{
    QTemporaryDir out;
    QVERIFY(out.isValid());
    // Marked by export hint: the person asked for "Hint Effects Pixel" as the
    // button's image, so it keeps its effects and nothing is reported for it.
    // The unmarked "Effects Pixel" is still reported and saved without them.
    auto doc = load(m_psd, true);
    LayerImageExporter exporter;
    expectReport(effectsLayerName, u"satin effect"_s);
    expectReport(effectsLayerName, u"inner glow effect"_s);
    expectReport(effectsLayerName, u"gradient overlay effect"_s);
    QVERIFY(exporter.exportTo(&doc->model, out.path(), {}));

    for (const Entry &entry : exporter.unsupportedAttributes())
        QCOMPARE_NE(entry.layerName, hintLayerName);
    QCOMPARE(exporter.unsupportedAttributes().size(), 3);

    const auto imageOf = [&](const QString &layer) {
        return savedImage(out.path(), exporter, layer);
    };
    const QImage hint = imageOf(hintLayerName);
    QVERIFY(!hint.isNull());
    QCOMPARE(hint.size(), hintRect.size());
    QVERIFY(pixelsOtherThan(hint, effectsColor) > 0);
    QCOMPARE(pixelsOtherThan(imageOf(effectsLayerName), effectsColor), 0);
    QCOMPARE(pixelsOtherThan(imageOf(pixelLayerName), PolicyFixtures::PixelLayerColor), 0);
}

void tst_PsdExporterSharedLayerImage::explicitBakeOptIn()
{
    QTemporaryDir out;
    QVERIFY(out.isValid());
    auto doc = load(m_psd, false);
    LayerImageExporter exporter;
    exporter.useDefaultArgument = false;
    exporter.effects = LayerImageEffects::BakeEffects;
    QTest::failOnWarning(QRegularExpression(u"is not supported and was omitted"_s));
    QVERIFY(exporter.exportTo(&doc->model, out.path(), {}));
    QVERIFY(exporter.unsupportedAttributes().isEmpty());

    const QImage effects = savedImage(out.path(), exporter, effectsLayerName);
    QVERIFY(!effects.isNull());
    QVERIFY(pixelsOtherThan(effects, effectsColor) > 0);
}

QTEST_MAIN(tst_PsdExporterSharedLayerImage)

#include "tst_psdexporter_shared_layerimage.moc"
