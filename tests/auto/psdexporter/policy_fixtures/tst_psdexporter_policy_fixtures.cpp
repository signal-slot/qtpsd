// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Self-test of the shared fixtures of the no-rasterization policy tests
// (../shared/policyfixtures.h): every fixture is written with QPsdWriter,
// read back with QPsdParser and with the exporter tree model, and must
// carry the layers and attributes the header documents. No exporter is
// run here.

#include "policyfixtures.h"

#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdTypeToolObjectSetting>
#include <QtPsdCore/QPsdVectorMaskSetting>
#include <QtPsdCore/QPsdVectorStrokeData>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAdjustmentLayerItem>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
namespace PF = PolicyFixtures;

namespace {

QPsdLayerRecord recordNamed(const QPsdParser &parser, const char *name)
{
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    for (const auto &record : records) {
        if (record.name() == name)
            return record;
    }
    return {};
}

QHash<QByteArray, QVariant> descriptorData(const QVariant &value)
{
    return value.value<QPsdDescriptor>().data();
}

bool effectEnabled(const QPsdLayerRecord &record, const QByteArray &key)
{
    const auto fx = descriptorData(record.additionalLayerInformation().value("lfx2"));
    return fx.value("masterFXSwitch").toBool()
            && descriptorData(fx.value(key)).value("enab").toBool();
}

// Loads `path` into the exporter tree model and returns the layer items by name
struct Tree {
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    QHash<QString, const QPsdAbstractLayerItem *> items;

    explicit Tree(const QString &path)
    {
        model.setSourceModel(&gui);
        model.load(path);
        collect(QModelIndex());
    }
    void collect(const QModelIndex &parent)
    {
        for (int row = 0; row < model.rowCount(parent); ++row) {
            const QModelIndex index = model.index(row, 0, parent);
            if (const auto *item = model.layerItem(index))
                items.insert(item->name(), item);
            collect(index);
        }
    }
};

} // namespace

class tst_PsdExporterPolicyFixtures : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void writeAll();
    void pixelLayer_data();
    void pixelLayer();
    void gradientShape_data();
    void gradientShape();
    void effectsShape();
    void multiplyBlend();
    void dissolve();
    void textStroke();
    void adjustment();
    void noLayers();
    void strokeShape_data();
    void strokeShape();
    void customText_data();
    void customText();

private:
    QTemporaryDir m_dir;
    QMap<QString, QString> m_paths;
};

void tst_PsdExporterPolicyFixtures::initTestCase()
{
    QVERIFY(m_dir.isValid());
    QString error;
    m_paths = PF::writeAll(m_dir.path(), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
}

void tst_PsdExporterPolicyFixtures::writeAll()
{
    const QStringList ids = {
        PF::GradientDiamondId, PF::GradientAngleId, PF::EffectsShapeId, PF::MultiplyId,
        PF::DissolveId, PF::TextStrokeId, PF::LevelsId, PF::NoLayersId,
    };
    for (const QString &id : ids) {
        QVERIFY2(m_paths.contains(id), qPrintable(id));
        const QString path = m_paths.value(id);
        QVERIFY2(QFileInfo(path).size() > 0, qPrintable(path));
        QPsdParser parser;
        parser.load(path);
        QCOMPARE(parser.fileHeader().width(), quint32(PF::CanvasWidth));
        QCOMPARE(parser.fileHeader().height(), quint32(PF::CanvasHeight));
        QCOMPARE(parser.fileHeader().colorMode(), QPsdFileHeader::RGB);
        QCOMPARE(parser.fileHeader().depth(), quint16(8));
    }
    QCOMPARE(m_paths.size(), ids.size());
}

// Every layered fixture: the ordinary pixel layer at the bottom, the
// feature layer above it
void tst_PsdExporterPolicyFixtures::pixelLayer_data()
{
    QTest::addColumn<QString>("id");
    QTest::addColumn<QString>("featureLayer");
    QTest::newRow("gradient_diamond") << QString(PF::GradientDiamondId) << QString(PF::GradientShapeLayerName);
    QTest::newRow("gradient_angle") << QString(PF::GradientAngleId) << QString(PF::GradientShapeLayerName);
    QTest::newRow("effects_shape") << QString(PF::EffectsShapeId) << QString(PF::EffectsShapeLayerName);
    QTest::newRow("multiply") << QString(PF::MultiplyId) << QString(PF::MultiplyLayerName);
    QTest::newRow("dissolve") << QString(PF::DissolveId) << QString(PF::DissolveLayerName);
    QTest::newRow("text_stroke") << QString(PF::TextStrokeId) << QString(PF::TextLayerName);
    QTest::newRow("levels") << QString(PF::LevelsId) << QString(PF::LevelsLayerName);
}

void tst_PsdExporterPolicyFixtures::pixelLayer()
{
    QFETCH(QString, id);
    QFETCH(QString, featureLayer);
    const QString path = m_paths.value(id);

    QPsdParser parser;
    parser.load(path);
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    QCOMPARE(records.size(), 2);
    QCOMPARE(records.at(0).name(), QByteArray(PF::PixelLayerName));
    QCOMPARE(records.at(1).name(), featureLayer.toLatin1());
    QCOMPARE(records.at(0).additionalLayerInformation().value("lyid").value<quint32>(), PF::PixelLayerId);
    QCOMPARE(records.at(1).additionalLayerInformation().value("lyid").value<quint32>(), PF::FeatureLayerId);

    Tree tree(path);
    QCOMPARE(tree.model.size(), QSize(PF::CanvasWidth, PF::CanvasHeight));
    QCOMPARE(tree.items.size(), 2);
    const auto *pixel = tree.items.value(QString::fromLatin1(PF::PixelLayerName));
    QVERIFY(pixel);
    QCOMPARE(pixel->type(), QPsdAbstractLayerItem::Image);
    QCOMPARE(pixel->rect(), QRect(0, 0, PF::CanvasWidth, PF::CanvasHeight));
    const QImage image = pixel->image();
    QCOMPARE(image.size(), QSize(PF::CanvasWidth, PF::CanvasHeight));
    const QColor c = image.pixelColor(100, 100);
    QCOMPARE(c.alpha(), 255);
    QCOMPARE(c.rgb(), PF::PixelLayerColor.rgb());
    QVERIFY(tree.items.contains(featureLayer));
}

void tst_PsdExporterPolicyFixtures::gradientShape_data()
{
    QTest::addColumn<QString>("id");
    QTest::addColumn<QByteArray>("kind");
    QTest::newRow("diamond") << QString(PF::GradientDiamondId) << "Dmnd"_ba;
    QTest::newRow("angle") << QString(PF::GradientAngleId) << "Angl"_ba;
}

void tst_PsdExporterPolicyFixtures::gradientShape()
{
    QFETCH(QString, id);
    QFETCH(QByteArray, kind);
    const QString path = m_paths.value(id);

    QPsdParser parser;
    parser.load(path);
    const auto record = recordNamed(parser, PF::GradientShapeLayerName);
    const auto ali = record.additionalLayerInformation();
    QVERIFY(ali.contains("GdFl"));
    const auto gdfl = descriptorData(ali.value("GdFl"));
    QCOMPARE(gdfl.value("Type").value<QPsdEnum>().value(), kind);
    const auto grad = descriptorData(gdfl.value("Grad"));
    QCOMPARE(grad.value("Clrs").toList().size(), 2);
    QVERIFY(ali.contains("vmsk"));
    const auto vmsk = ali.value("vmsk").value<QPsdVectorMaskSetting>();
    QCOMPARE(vmsk.subPathList().size(), 1);
    QCOMPARE(vmsk.subPathList().first().subPath.size(), 4);

    Tree tree(path);
    const auto *item = tree.items.value(QString::fromLatin1(PF::GradientShapeLayerName));
    QVERIFY(item);
    QCOMPARE(item->type(), QPsdAbstractLayerItem::Shape);
    const auto *shape = static_cast<const QPsdShapeLayerItem *>(item);
    QVERIFY(shape->brush().style() != Qt::NoBrush);
    QVERIFY(shape->pathInfo().type != QPsdAbstractLayerItem::PathInfo::None);
    QCOMPARE(shape->pathInfo().rect.toRect().size(), PF::GradientShapeRect.size());
}

void tst_PsdExporterPolicyFixtures::effectsShape()
{
    const QString path = m_paths.value(PF::EffectsShapeId);
    QPsdParser parser;
    parser.load(path);
    const auto record = recordNamed(parser, PF::EffectsShapeLayerName);
    const auto ali = record.additionalLayerInformation();
    QVERIFY(ali.contains("SoCo"));
    QVERIFY(ali.contains("vmsk"));
    QVERIFY(effectEnabled(record, "OrGl"));
    QVERIFY(effectEnabled(record, "FrFX"));

    Tree tree(path);
    const auto *item = tree.items.value(QString::fromLatin1(PF::EffectsShapeLayerName));
    QVERIFY(item);
    QCOMPARE(item->type(), QPsdAbstractLayerItem::Shape);
    const auto *shape = static_cast<const QPsdShapeLayerItem *>(item);
    QCOMPARE(shape->brush().style(), Qt::SolidPattern);
    QCOMPARE(shape->pathInfo().rect.toRect().size(), PF::FeatureRect.size());
    QVERIFY(item->border());
    QCOMPARE(item->border()->size(), 4);
    QCOMPARE(item->border()->position(), QPsdBorder::Outer);
    QCOMPARE(item->border()->color(), QColor(Qt::red));
}

void tst_PsdExporterPolicyFixtures::multiplyBlend()
{
    const QString path = m_paths.value(PF::MultiplyId);
    QPsdParser parser;
    parser.load(path);
    const auto record = recordNamed(parser, PF::MultiplyLayerName);
    QCOMPARE(record.blendMode(), QPsdBlend::Multiply);
    QCOMPARE(record.rect(), PF::FeatureRect);

    Tree tree(path);
    const auto *item = tree.items.value(QString::fromLatin1(PF::MultiplyLayerName));
    QVERIFY(item);
    QCOMPARE(item->type(), QPsdAbstractLayerItem::Image);
    QCOMPARE(item->record().blendMode(), QPsdBlend::Multiply);
    QCOMPARE(item->image().pixelColor(10, 10).rgb(), PF::MultiplyColor.rgb());
}

void tst_PsdExporterPolicyFixtures::dissolve()
{
    const QString path = m_paths.value(PF::DissolveId);
    QPsdParser parser;
    parser.load(path);
    const auto record = recordNamed(parser, PF::DissolveLayerName);
    QCOMPARE(record.blendMode(), QPsdBlend::Dissolve);
    QCOMPARE(record.opacity(), quint8(128));

    Tree tree(path);
    const auto *item = tree.items.value(QString::fromLatin1(PF::DissolveLayerName));
    QVERIFY(item);
    QCOMPARE(item->type(), QPsdAbstractLayerItem::Image);
    QCOMPARE(item->record().blendMode(), QPsdBlend::Dissolve);
    QCOMPARE(qRound(item->opacity() * 255), 128);
}

void tst_PsdExporterPolicyFixtures::textStroke()
{
    const QString path = m_paths.value(PF::TextStrokeId);
    QPsdParser parser;
    parser.load(path);
    const auto record = recordNamed(parser, PF::TextLayerName);
    const auto ali = record.additionalLayerInformation();
    QVERIFY(ali.contains("TySh"));
    const auto tysh = ali.value("TySh").value<QPsdTypeToolObjectSetting>();
    QCOMPARE(tysh.textData().data().value("Txt ").toString(), QString::fromLatin1(PF::TextContent));
    QVERIFY(!tysh.textData().data().value("EngineData").toByteArray().isEmpty());
    QVERIFY(effectEnabled(record, "FrFX"));

    Tree tree(path);
    const auto *item = tree.items.value(QString::fromLatin1(PF::TextLayerName));
    QVERIFY(item);
    QCOMPARE(item->type(), QPsdAbstractLayerItem::Text);
    const auto *text = static_cast<const QPsdTextLayerItem *>(item);
    QString content;
    for (const auto &run : text->runs())
        content += run.text;
    QCOMPARE(content.trimmed(), QString::fromLatin1(PF::TextContent));
    QCOMPARE(text->runs().first().originalFontName, u"ArialMT"_s);
    QCOMPARE(text->runs().first().color, QColor(20, 60, 220));
    QVERIFY(item->border());
    QCOMPARE(item->border()->size(), 2);
}

void tst_PsdExporterPolicyFixtures::adjustment()
{
    const QString path = m_paths.value(PF::LevelsId);
    QPsdParser parser;
    parser.load(path);
    const auto record = recordNamed(parser, PF::LevelsLayerName);
    const auto ali = record.additionalLayerInformation();
    QVERIFY(ali.contains("levl"));
    const auto rgb = ali.value("levl").toMap().value(u"rgb"_s).toMap();
    QCOMPARE(rgb.value(u"shadowInput"_s).toInt(), 20);
    QCOMPARE(rgb.value(u"highlightInput"_s).toInt(), 235);
    QVERIFY(record.rect().isEmpty());

    Tree tree(path);
    const auto *item = tree.items.value(QString::fromLatin1(PF::LevelsLayerName));
    QVERIFY(item);
    QCOMPARE(item->type(), QPsdAbstractLayerItem::Adjustment);
    QCOMPARE(static_cast<const QPsdAdjustmentLayerItem *>(item)->adjustmentKey(), "levl"_ba);
}

void tst_PsdExporterPolicyFixtures::noLayers()
{
    const QString path = m_paths.value(PF::NoLayersId);
    QPsdParser parser;
    parser.load(path);
    QVERIFY(parser.layerAndMaskInformation().layerInfo().records().isEmpty());
    const QImage merged = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                     parser.colorModeData(), parser.iccProfile());
    QCOMPARE(merged.size(), QSize(PF::CanvasWidth, PF::CanvasHeight));
    QCOMPARE(merged.pixelColor(100, 100).rgb(), PF::NoLayersSquareColor.rgb());
    QCOMPARE(merged.pixelColor(10, 10).rgb(), QColor(Qt::white).rgb());

    Tree tree(path);
    QCOMPARE(tree.model.size(), QSize(PF::CanvasWidth, PF::CanvasHeight));
    QVERIFY(tree.items.isEmpty());
}

void tst_PsdExporterPolicyFixtures::strokeShape_data()
{
    QTest::addColumn<bool>("vstk");
    QTest::addColumn<bool>("dashed");
    QTest::addColumn<bool>("overlay");
    QTest::addColumn<int>("fillOpacity");
    QTest::newRow("plain") << false << false << false << 255;
    QTest::newRow("solid_stroke") << true << false << false << 255;
    QTest::newRow("dashed_stroke") << true << true << false << 255;
    QTest::newRow("fill_opacity") << false << false << true << 128;
    QTest::newRow("all") << true << true << true << 100;
}

void tst_PsdExporterPolicyFixtures::strokeShape()
{
    QFETCH(bool, vstk);
    QFETCH(bool, dashed);
    QFETCH(bool, overlay);
    QFETCH(int, fillOpacity);
    PF::StrokeShapeOptions options;
    options.vectorStroke = vstk;
    options.dashed = dashed;
    options.colorOverlay = overlay;
    options.fillOpacity = quint8(fillOpacity);
    QString error;
    const QString path = PF::writeStrokeShape(m_dir.path(), u"stroke_shape.psd"_s, options, &error);
    QVERIFY2(!path.isEmpty(), qPrintable(error));

    QPsdParser parser;
    parser.load(path);
    const auto record = recordNamed(parser, PF::StrokeShapeLayerName);
    const auto ali = record.additionalLayerInformation();
    QCOMPARE(ali.contains("vstk"), vstk);
    QCOMPARE(ali.contains("iOpa"), fillOpacity != 255);
    QCOMPARE(effectEnabled(record, "SoFi"), overlay);
    if (fillOpacity != 255)
        QCOMPARE(ali.value("iOpa").value<quint8>(), quint8(fillOpacity));
    if (vstk) {
        const auto stroke = ali.value("vstk").value<QPsdVectorStrokeData>();
        QVERIFY(stroke.strokeEnabled());
        QCOMPARE(stroke.strokeStyleLineWidth().value(), 4.0);
        QCOMPARE(stroke.strokeStyleLineDashSet().size(), dashed ? 2 : 0);
    }

    Tree tree(path);
    const auto *item = tree.items.value(QString::fromLatin1(PF::StrokeShapeLayerName));
    QVERIFY(item);
    QCOMPARE(item->type(), QPsdAbstractLayerItem::Shape);
    if (fillOpacity != 255 && overlay)
        QCOMPARE(qRound(item->fillOpacity() * 255), fillOpacity);
}

void tst_PsdExporterPolicyFixtures::customText_data()
{
    QTest::addColumn<double>("tracking");
    QTest::addColumn<double>("leading");
    QTest::addColumn<bool>("paragraph");
    QTest::newRow("plain") << 0.0 << 0.0 << false;
    QTest::newRow("tracking") << 100.0 << 0.0 << false;
    QTest::newRow("leading") << 0.0 << 40.0 << false;
    QTest::newRow("paragraph") << 0.0 << 0.0 << true;
}

void tst_PsdExporterPolicyFixtures::customText()
{
    QFETCH(double, tracking);
    QFETCH(double, leading);
    QFETCH(bool, paragraph);
    PF::CustomTextOptions options;
    options.tracking = tracking;
    options.leading = leading;
    options.paragraph = paragraph;
    QString error;
    const QString path = PF::writeCustomText(m_dir.path(), u"custom_text.psd"_s, options, &error);
    QVERIFY2(!path.isEmpty(), qPrintable(error));

    QPsdParser parser;
    parser.load(path);
    const auto record = recordNamed(parser, PF::CustomTextLayerName);
    const auto tysh = record.additionalLayerInformation().value("TySh").value<QPsdTypeToolObjectSetting>();
    QCOMPARE(tysh.textData().data().value("Txt ").toString(), QString::fromLatin1(PF::TextContent));

    Tree tree(path);
    const auto *item = tree.items.value(QString::fromLatin1(PF::CustomTextLayerName));
    QVERIFY(item);
    QCOMPARE(item->type(), QPsdAbstractLayerItem::Text);
    const auto *text = static_cast<const QPsdTextLayerItem *>(item);
    QString content;
    for (const auto &run : text->runs())
        content += run.text;
    QCOMPARE(content.trimmed(), QString::fromLatin1(PF::TextContent));
    if (leading > 0.0)
        QVERIFY(text->runs().first().lineHeight > 0);
}

QTEST_MAIN(tst_PsdExporterPolicyFixtures)
#include "tst_psdexporter_policy_fixtures.moc"
