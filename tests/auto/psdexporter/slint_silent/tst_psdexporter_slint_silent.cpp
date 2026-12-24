// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtTest/QtTest>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

using namespace Qt::StringLiterals;
namespace PF = PolicyFixtures;
namespace PA = PolicyAssert;

// The export policy (owner, 2026-12-23, docs/export_policy.md): nothing is
// left out silently. Every attribute the Slint exporter does not emit is
// reported with QPsdExporterPlugin::reportUnsupported(): a qWarning naming
// the layer and the attribute, and a "layer<TAB>attribute" line in
// unsupported_attributes.txt. The layer keeps its native element and no
// generated image stands in for the attribute: the only images are those of
// the image layers.
//
// Inputs: the PsdWriter fixtures of ../shared/policyfixtures.h, variants of
// them built here with the same helpers, and psd-zoo files for text
// features. These are no ground truth and no pixel is compared: the test
// checks what is kept, reported and written.

namespace {

// qWarnings of the export
QStringList capturedWarnings;
QtMessageHandler previousHandler = nullptr;

void captureWarnings(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    if (type == QtWarningMsg)
        capturedWarnings.append(message);
    if (previousHandler)
        previousHandler(type, context, message);
}

// Variants of the policy fixtures, written with their helpers

inline constexpr char FadedShapeLayerName[] = "Silent Faded Shape";
inline constexpr char DecoratedTextLayerName[] = "Silent Decorated Text";
inline constexpr char FramedPixelLayerName[] = "Silent Framed Pixel";
inline constexpr char IndentedTextLayerName[] = "Silent Indented Text";

// A solid shape with a drop shadow (spread 20 %), a stroke effect and a
// fill opacity of 50 %
QString writeFadedShape(const QString &dir, QString *error)
{
    using namespace PF::detail;
    const QVariant soco = var(descriptor("null", { { "Clr ", rgb(PF::EffectsShapeFillColor) } }));
    const QVariant curve = var(descriptor("ShpC", {
        { "Nm  ", u"Linear"_s },
        { "Crv ", QVariantList {
              var(descriptor("CrPt", { { "Hrzn", 0.0 }, { "Vrtc", 0.0 } })),
              var(descriptor("CrPt", { { "Hrzn", 255.0 }, { "Vrtc", 255.0 } })),
          } },
    }));
    const QVariant shadow = var(descriptor("DrSh", {
        { "enab", true },
        { "present", true },
        { "showInDialog", true },
        { "Md  ", enumValue("BlnM", "Mltp") },
        { "Clr ", rgb(Qt::black) },
        { "Opct", unitFloat("#Prc", 75.0) },
        { "uglg", false },
        { "lagl", unitFloat("#Ang", 120.0) },
        { "Dstn", unitFloat("#Pxl", 5.0) },
        { "Ckmt", unitFloat("#Pxl", 20.0) },
        { "blur", unitFloat("#Pxl", 5.0) },
        { "Nose", unitFloat("#Prc", 0.0) },
        { "AntA", false },
        { "TrnS", curve },
        { "layerConceals", true },
    }));
    const Layer shape = makeLayer(FadedShapeLayerName, PF::FeatureRect, QColor(), {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "SoCo", soco },
        { "vmsk", rectangleVectorMask(PF::FeatureRect) },
        { "lfx2", effects({ { "DrSh", shadow }, { "FrFX", stroke(Qt::red, 4.0) } }) },
        { "iOpa", QVariant::fromValue<quint8>(128) },
    });
    return write(dir, u"silent_faded_shape.psd"_s, { pixelLayer(), shape }, mergedImage(), error);
}

// A text with underline, strikethrough and no anti-aliasing
QString writeDecoratedText(const QString &dir, QString *error)
{
    using namespace PF::detail;
    const QPointF origin(40, 100);
    const QRectF bounds(QPointF(0, -24), QPointF(120, 6));
    QPsdTypeToolObjectSetting tysh = typeTool(QString::fromLatin1(PF::TextContent), origin, bounds)
            .value<QPsdTypeToolObjectSetting>();
    QPsdDescriptor textData = tysh.textData();
    auto data = textData.data();
    QByteArray engine = data.value("EngineData").toByteArray();
    engine.replace("/FontSize", "/Underline true /Strikethrough true /FontSize");
    data.insert("EngineData", engine);
    data.insert("AntA", enumValue("Annt", "Anno"));
    textData.setData(data);
    tysh.setTextData(textData);
    const QRect rect = bounds.translated(origin).toAlignedRect();
    const Layer text = makeLayer(DecoratedTextLayerName, rect, QColor(), {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "TySh", QVariant::fromValue(tysh) },
    });
    return write(dir, u"silent_decorated_text.psd"_s, { pixelLayer(), text }, mergedImage(), error);
}

// A text of two paragraphs with a first line indent, a start indent and
// space before
QString writeIndentedText(const QString &dir, QString *error)
{
    using namespace PF::detail;
    const QPointF origin(40, 100);
    const QRectF bounds(QPointF(0, -24), QPointF(120, 36));
    QPsdTypeToolObjectSetting tysh = typeTool(u"Policy\rIndent"_s, origin, bounds)
            .value<QPsdTypeToolObjectSetting>();
    QPsdDescriptor textData = tysh.textData();
    auto data = textData.data();
    QByteArray engine = data.value("EngineData").toByteArray();
    engine.replace("/Justification", "/FirstLineIndent 12.0 /StartIndent 4.0 /SpaceBefore 6.0 /Justification");
    data.insert("EngineData", engine);
    textData.setData(data);
    tysh.setTextData(textData);
    const QRect rect = bounds.translated(origin).toAlignedRect();
    const Layer text = makeLayer(IndentedTextLayerName, rect, QColor(), {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "TySh", QVariant::fromValue(tysh) },
    });
    return write(dir, u"silent_indented_text.psd"_s, { pixelLayer(), text }, mergedImage(), error);
}

// A pixel layer whose stroke effect is half transparent and in Multiply
QString writeFramedPixel(const QString &dir, QString *error)
{
    using namespace PF::detail;
    const QVariant frame = var(descriptor("FrFX", {
        { "enab", true },
        { "present", true },
        { "showInDialog", true },
        { "Styl", enumValue("FStl", "OutF") },
        { "PntT", enumValue("FrFl", "SClr") },
        { "Md  ", enumValue("BlnM", "Mltp") },
        { "Opct", unitFloat("#Prc", 50.0) },
        { "Sz  ", unitFloat("#Pxl", 3.0) },
        { "Clr ", rgb(Qt::red) },
        { "overprint", false },
    }));
    const Layer framed = makeLayer(FramedPixelLayerName, PF::FeatureRect, PF::MultiplyColor, {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "lfx2", effects({ { "FrFX", frame } }) },
    });
    return write(dir, u"silent_framed_pixel.psd"_s, { pixelLayer(), framed }, mergedImage(), error);
}

struct ModelInfo {
    int imageLayers = 0;
    QHash<QString, int> types;     // layer name -> type
};

ModelInfo inspect(const QString &psdPath)
{
    ModelInfo info;
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(psdPath);
    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int i = 0; i < model.rowCount(parent); ++i) {
            const QModelIndex index = model.index(i, 0, parent);
            if (const auto *item = model.layerItem(index)) {
                info.types.insert(item->name(), item->type());
                if (item->type() == QPsdAbstractLayerItem::Image)
                    ++info.imageLayers;
            }
            walk(index);
        }
    };
    walk({});
    return info;
}

QString describe(const QList<PA::UnsupportedEntry> &entries)
{
    QStringList ret;
    for (const auto &e : entries)
        ret << e.first + u": "_s + e.second;
    return ret.join(u"; "_s);
}

} // namespace

class tst_PsdExporterSlintSilent : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void cleanup();
    void reported_data();
    void reported();

private:
    QTemporaryDir fixtureDir;
    QHash<QString, QString> fixtures; // id -> path
};

void tst_PsdExporterSlintSilent::initTestCase()
{
    QVERIFY(QPsdExporterPlugin::plugin("Slint"));
    QVERIFY(fixtureDir.isValid());
    QString error;
    const QString dir = fixtureDir.path();
    const QList<std::pair<QString, QString>> written = {
        { u"effects_shape"_s, PF::writeEffectsShape(dir, &error) },
        { u"text_stroke"_s, PF::writeTextStroke(dir, &error) },
        { u"multiply"_s, PF::writeMultiplyBlend(dir, &error) },
        { u"dissolve"_s, PF::writeDissolve(dir, &error) },
        { u"levels"_s, PF::writeAdjustment(dir, &error) },
        { u"gradient_diamond"_s, PF::writeGradientShape(dir, PF::GradientKind::Diamond, &error) },
        { u"faded_shape"_s, writeFadedShape(dir, &error) },
        { u"decorated_text"_s, writeDecoratedText(dir, &error) },
        { u"framed_pixel"_s, writeFramedPixel(dir, &error) },
        { u"indented_text"_s, writeIndentedText(dir, &error) },
    };
    for (const auto &[id, path] : written) {
        QVERIFY2(!path.isEmpty(), qPrintable(id + u": "_s + error));
        fixtures.insert(id, path);
    }
}

void tst_PsdExporterSlintSilent::cleanup()
{
    if (previousHandler) {
        qInstallMessageHandler(previousHandler);
        previousHandler = nullptr;
    }
}

void tst_PsdExporterSlintSilent::reported_data()
{
    QTest::addColumn<QString>("psd");      // fixture id, or a psd-zoo path
    QTest::addColumn<QString>("layer");    // empty: a layer of type `type`
    QTest::addColumn<int>("type");         // QPsdAbstractLayerItem::Type of that layer
    QTest::addColumn<QStringList>("attributes");
    QTest::addColumn<QString>("kept");     // text the kept element puts into the .slint

    const int shape = QPsdAbstractLayerItem::Shape;
    const int text = QPsdAbstractLayerItem::Text;
    const int image = QPsdAbstractLayerItem::Image;
    const int adjustment = QPsdAbstractLayerItem::Adjustment;
    const QString policyText = u"text: \"%1\""_s.arg(QLatin1StringView(PF::TextContent));

    // The policy fixtures
    QTest::newRow("effects_shape") << u"effects_shape"_s << QString::fromLatin1(PF::EffectsShapeLayerName)
                                   << shape << QStringList { u"outer glow effect"_s, u"stroke effect"_s }
                                   << u"Rectangle {"_s;
    QTest::newRow("text_stroke") << u"text_stroke"_s << QString::fromLatin1(PF::TextLayerName)
                                 << text << QStringList { u"stroke effect"_s } << policyText;
    QTest::newRow("multiply") << u"multiply"_s << QString::fromLatin1(PF::MultiplyLayerName)
                              << image << QStringList { u"blend mode Multiply"_s } << u"Image {"_s;
    QTest::newRow("dissolve") << u"dissolve"_s << QString::fromLatin1(PF::DissolveLayerName)
                              << image << QStringList { u"blend mode Dissolve"_s } << u"Image {"_s;
    // An adjustment layer has no element of its own
    QTest::newRow("levels") << u"levels"_s << QString::fromLatin1(PF::LevelsLayerName)
                            << adjustment << QStringList { u"adjustment layer Levels"_s } << QString();
    QTest::newRow("gradient_diamond") << u"gradient_diamond"_s << QString::fromLatin1(PF::GradientShapeLayerName)
                                      << shape << QStringList { u"diamond gradient fill"_s }
                                      << u"Rectangle {"_s;

    // Variants: attributes that used to be left out without a report
    QTest::newRow("faded_shape") << u"faded_shape"_s << QString::fromLatin1(FadedShapeLayerName)
                                 << shape
                                 << QStringList { u"fill opacity"_s, u"stroke effect"_s, u"drop shadow spread"_s }
                                 << u"Rectangle {"_s;
    QTest::newRow("decorated_text") << u"decorated_text"_s << QString::fromLatin1(DecoratedTextLayerName)
                                    << text
                                    << QStringList { u"underline"_s, u"strikethrough"_s, u"anti-aliasing None"_s }
                                    << policyText;
    // The image's stroke is drawn as a solid, opaque, normally blended border
    QTest::newRow("framed_pixel") << u"framed_pixel"_s << QString::fromLatin1(FramedPixelLayerName)
                                  << image
                                  << QStringList { u"stroke effect opacity"_s, u"stroke effect blend mode Multiply"_s }
                                  << u"border-width"_s;

    QTest::newRow("indented_text") << u"indented_text"_s << QString::fromLatin1(IndentedTextLayerName)
                                   << text << QStringList { u"paragraph indent"_s, u"paragraph spacing"_s }
                                   << u"Text {"_s;

    // Text features a Slint Text cannot draw (psd-zoo)
    const std::pair<const char *, const char *> zoo[] = {
        { "text/underline.psd", "underline" },
        { "text/strikethrough.psd", "strikethrough" },
        { "text/vertical.psd", "vertical text" },
        { "text/leading.psd", "leading" },
        { "text/align_justify.psd", "text justification" },
        { "text/anti_alias_none.psd", "anti-aliasing None" },
        { "text/anti_alias_strong.psd", "anti-aliasing Strong" },
        { "text/drop_shadow.psd", "drop shadow blur" },
    };
    for (const auto &[file, attribute] : zoo) {
        QTest::newRow(file) << QString::fromLatin1(file) << QString() << text
                            << QStringList { QString::fromLatin1(attribute) } << u"Text {"_s;
    }
}

void tst_PsdExporterSlintSilent::reported()
{
    QFETCH(QString, psd);
    QFETCH(QString, layer);
    QFETCH(int, type);
    QFETCH(QStringList, attributes);
    QFETCH(QString, kept);

    QString path = fixtures.value(psd);
    if (path.isEmpty()) {
        path = QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + psd);
        if (path.isEmpty())
            QSKIP("psd-zoo submodule not checked out");
    }
    const ModelInfo info = inspect(path);

    capturedWarnings.clear();
    previousHandler = qInstallMessageHandler(captureWarnings);
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::Slint, path, &out);
    qInstallMessageHandler(previousHandler);
    previousHandler = nullptr;
    QVERIFY2(r.ok, qPrintable(r.error));

    const QString reports = describe(r.unsupported);
    for (const QString &attribute : std::as_const(attributes)) {
        // The layer named in the row, or the first reported layer of the
        // row's type
        QString name = layer;
        if (name.isEmpty()) {
            for (const auto &e : r.unsupported) {
                if (e.second == attribute && info.types.value(e.first, -1) == type) {
                    name = e.first;
                    break;
                }
            }
        }
        QVERIFY2(!name.isEmpty() && PA::isReported(r.unsupported, name, attribute),
                 qPrintable(u"'%1' not reported for a layer; reports: %2"_s.arg(attribute, reports)));
        QCOMPARE(info.types.value(name, -1), type);

        // The warning names the layer and the attribute
        const QString warning = u"layer '%1': %2 is not supported and was omitted"_s.arg(name, attribute);
        bool warned = false;
        for (const QString &w : std::as_const(capturedWarnings)) {
            if (w.contains(warning)) {
                warned = true;
                break;
            }
        }
        QVERIFY2(warned, qPrintable(u"no warning \"%1\"; warnings: %2"_s.arg(warning, capturedWarnings.join(u" | "_s))));
    }

    // The element is kept
    if (!kept.isEmpty())
        QVERIFY2(r.code.contains(kept), qPrintable(u"no \"%1\" in the .slint:\n%2"_s.arg(kept, r.code)));

    // No generated image: at most one image per image layer, nothing baked
    // or merged
    for (const QString &file : r.images) {
        QVERIFY2(!file.contains(u"_baked"_s) && !file.endsWith(u"merged.png"_s), qPrintable(file));
    }
    QVERIFY2(r.images.size() <= info.imageLayers,
             qPrintable(u"%1 images for %2 image layers: %3"_s
                        .arg(r.images.size()).arg(info.imageLayers).arg(r.images.join(u", "_s))));
}

QTEST_MAIN(tst_PsdExporterSlintSilent)
#include "tst_psdexporter_slint_silent.moc"
