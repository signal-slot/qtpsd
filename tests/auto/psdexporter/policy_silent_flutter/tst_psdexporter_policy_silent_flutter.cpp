// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Policy (owner, 2026-12-23): nothing is dropped silently. A layer with the
// Component export hint goes into a class of its own, which the Flutter
// exporter draws with less than an ordinary layer; every attribute left out
// must be in unsupported_attributes.txt. A generated PSD (QPsdWriter, no
// ground truth, see policyfixtures.h) has a shape, two pixel and a text layer,
// all with the Component hint.

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;

namespace {

const auto shapeName = u"Component Shape"_s;
const auto imageName = u"Component Image"_s;
const auto textName = u"Component Text"_s;
// A stroke is its only effect; saveLayerImage() puts Fill into its pixels
const auto strokedName = u"Component Stroked"_s;

QString writeFixture(const QString &dir, QString *error)
{
    using namespace PF::detail;
    const auto effect = [](const QByteArray &key, const Items &more = {}) {
        Items items = {
            { "enab", true },
            { "present", true },
            { "Md  ", enumValue("BlnM", "Nrml") },
            { "Clr ", rgb(Qt::black) },
            { "Opct", unitFloat("#Prc", 75.0) },
        };
        items.append(more);
        return var(descriptor(key, items));
    };
    const QVariant dropShadow = effect("DrSh", {
        { "uglg", false },
        { "lagl", unitFloat("#Ang", 120.0) },
        { "Dstn", unitFloat("#Pxl", 5.0) },
        { "Ckmt", unitFloat("#Pxl", 0.0) },
        { "blur", unitFloat("#Pxl", 5.0) },
        { "Nose", unitFloat("#Prc", 0.0) },
    });
    const QVariant bevel = effect("ebbl", {
        { "bvlS", enumValue("BESl", "InrB") },
        { "bvlT", enumValue("bvlT", "SfBL") },
        { "blur", unitFloat("#Pxl", 5.0) },
    });

    const QRect shapeRect(QPoint(20, 20), QPoint(79, 79));
    Layer shape = makeLayer(shapeName.toLatin1(), shapeRect, QColor(), {
        { "lyid", layerId(10) },
        { "SoCo", var(descriptor("null", { { "Clr ", rgb(QColor(40, 80, 200)) } })) },
        { "vmsk", rectangleVectorMask(shapeRect) },
        { "iOpa", QByteArray("\x80\0\0\0", 4) },
        { "lfx2", effects({ { "DrSh", dropShadow }, { "OrGl", outerGlow() }, { "ebbl", bevel },
                            { "SoFi", effect("SoFi") }, { "ChFX", effect("ChFX") } }) },
    }, QPsdBlend::Multiply, 128);

    const QRect imageRect(QPoint(100, 20), QPoint(159, 79));
    Layer image = makeLayer(imageName.toLatin1(), imageRect, QColor(200, 60, 40), {
        { "lyid", layerId(11) },
        { "vmsk", rectangleVectorMask(imageRect) },
        { "lfx2", effects({ { "DrSh", dropShadow }, { "OrGl", outerGlow() }, { "ebbl", bevel },
                            { "SoFi", effect("SoFi") } }) },
    });
    image.record.setClipping(QPsdLayerRecord::NonBase);

    const QPointF origin(20, 150);
    const QRectF bounds(QPointF(0, -24), QPointF(120, 6));
    const Layer text = makeLayer(textName.toLatin1(), bounds.translated(origin).toAlignedRect(), QColor(), {
        { "lyid", layerId(12) },
        { "TySh", typeTool(QString::fromLatin1(PF::TextContent), origin, bounds) },
        { "lfx2", effects({ { "ebbl", bevel }, { "OrGl", outerGlow() },
                            { "FrFX", stroke(Qt::red, 2.0) } }) },
    });

    const QRect strokedRect(QPoint(100, 100), QPoint(159, 119));
    const Layer stroked = makeLayer(strokedName.toLatin1(), strokedRect, QColor(40, 160, 60), {
        { "lyid", layerId(13) },
        { "iOpa", QByteArray("\x80\0\0\0", 4) },
        { "lfx2", effects({ { "FrFX", stroke(Qt::red, 2.0) } }) },
    }, QPsdBlend::Normal, 128);

    return write(dir, u"policy_silent_flutter.psd"_s, { pixelLayer(), shape, image, text, stroked },
                 mergedImage(), error);
}

QString className(const QString &layer)
{
    return QString(layer).remove(u' ');
}

} // namespace

class tst_PsdExporterPolicySilentFlutter : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void omissionsAreReported_data();
    void omissionsAreReported();
    void componentsAreKept();
    void fillOpacityIsInThePixels();
    void noImageIsGenerated();

private:
    QTemporaryDir m_dir;
    QTemporaryDir m_out;
    PA::ExportResult m_result;
};

void tst_PsdExporterPolicySilentFlutter::initTestCase()
{
    QVERIFY(m_dir.isValid());
    QVERIFY(m_out.isValid());
    if (qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS")) {
        m_out.setAutoRemove(false);
        qInfo() << "export kept in" << m_out.path();
    }
    QString error;
    const QString psd = writeFixture(m_dir.path(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    int hinted = 0;
    for (int i = 0; i < model.rowCount({}); ++i) {
        const QModelIndex index = model.index(i, 0, {});
        const QString name = model.layerName(index);
        if (name != shapeName && name != imageName && name != textName
            && name != strokedName)
            continue;
        auto hint = model.layerHint(index);
        hint.type = QPsdExporterTreeItemModel::ExportHint::Component;
        hint.baseElement = QPsdExporterTreeItemModel::ExportHint::Container;
        hint.componentName = className(name);
        model.setLayerHint(index, hint);
        ++hinted;
    }
    QCOMPARE(hinted, 4);

    auto *exporter = QPsdExporterPlugin::plugin(PA::pluginKey(PA::Flutter));
    QVERIFY(exporter);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(exporter->exportTo(&model, m_out.path(), config));

    m_result.images = PA::listImageFiles(m_out.path());
    m_result.unsupported = PA::readUnsupportedReport(m_out.path());
    m_result.code = PA::readGeneratedCode(m_out.path());
}

// Everything the component leaves out, and nothing it draws (the bevel of the
// shape and the image, the shape's drop shadow)
void tst_PsdExporterPolicySilentFlutter::omissionsAreReported_data()
{
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QStringList>("attributes");

    QTest::newRow("shape") << shapeName << QStringList {
        u"bevel and emboss effect under fill opacity"_s,    // the bevel itself is drawn
        u"blend mode Multiply"_s, u"color overlay effect"_s, u"fill opacity"_s,
        u"opacity"_s, u"outer glow effect"_s, u"satin effect"_s,
    };
    QTest::newRow("image") << imageName << QStringList {
        u"clipping mask"_s, u"color overlay effect"_s, u"drop shadow effect"_s,
        u"outer glow effect"_s, u"vector mask"_s,
    };
    QTest::newRow("text") << textName << QStringList {
        u"bevel and emboss effect"_s, u"outer glow effect"_s, u"stroke effect"_s,
    };
    // No "fill opacity": fillOpacityIsInThePixels()
    QTest::newRow("stroked image") << strokedName << QStringList { u"opacity"_s };
}

void tst_PsdExporterPolicySilentFlutter::omissionsAreReported()
{
    QFETCH(QString, layer);
    QFETCH(QStringList, attributes);
    QStringList reported;
    for (const auto &entry : std::as_const(m_result.unsupported)) {
        if (entry.first == layer)
            reported.append(entry.second);
    }
    reported.sort();
    QCOMPARE(reported, attributes);
}

void tst_PsdExporterPolicySilentFlutter::componentsAreKept()
{
    for (const QString &layer : { shapeName, imageName, textName, strokedName }) {
        const QString name = className(layer);
        QVERIFY2(m_result.code.contains(u"class "_s + name), qPrintable(name));
        QVERIFY2(m_result.code.contains(name + u"("_s), qPrintable(name));
    }
}

void tst_PsdExporterPolicySilentFlutter::fillOpacityIsInThePixels()
{
    const QImage image(m_out.filePath(u"assets/images/component_stroked.png"_s));
    QVERIFY(!image.isNull());
    QCOMPARE(image.pixelColor(image.rect().center()).alpha(), 128);
}

// The pixel layers keep their own pixels; no other image
void tst_PsdExporterPolicySilentFlutter::noImageIsGenerated()
{
    const QStringList expected = {
        u"assets/images/component_image.png"_s,
        u"assets/images/component_stroked.png"_s,
        u"assets/images/policy_pixel.png"_s,
    };
    QCOMPARE(m_result.images, expected);
}

QTEST_MAIN(tst_PsdExporterPolicySilentFlutter)
#include "tst_psdexporter_policy_silent_flutter.moc"
