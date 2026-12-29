// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Owner policy (2026-12-23): what a target cannot express stays unsupported;
// the whole screen is never replaced by an image to imitate Photoshop.
//
// QtQuick in NoGPU mode and Qt for MCUs have no blend shader. They used to
// export the Photoshop merged image as merged.png instead of the layer tree
// as soon as any layer had a non-Normal blend mode. Now the layers are
// exported as usual, the blend mode is left out of the layer (it is drawn
// Normal) and reported as "<layer> / blend mode <Name>". QtQuick with a blend
// shader (EffectMaker) still draws the blend natively and reports nothing.
//
// Attributes the QML exporters used to drop without a report are reported
// too: effects of text layers, a vector mask in NoGPU / Qt for MCUs, a vector
// mask feather without MultiEffect, and the text features the Qt for MCUs
// Text leaves out. The element stays and no image is generated for it.
//
// Fixtures are written with QPsdWriter (../shared/policyfixtures.h); they are
// no ground truth and nothing here compares pixels.

#include "policyfixtures.h"

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDirIterator>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

namespace {

using Unsupported = QPsdExporterPlugin::UnsupportedAttribute;

// The pixel layer with a vector mask written by vectorMaskKeptAndReported()
constexpr char MaskedLayerName[] = "Policy Masked Pixel";

// Every PNG of the export, relative to its root
QStringList pngsIn(const QString &dir)
{
    QStringList found;
    QDirIterator it(dir, { u"*.png"_s, u"*.PNG"_s }, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        found.append(QDir(dir).relativeFilePath(it.next()));
    found.sort();
    return found;
}

// All generated QML of the export, concatenated
QString generatedQml(const QString &dir)
{
    QString code;
    QDirIterator it(dir, { u"*.qml"_s }, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QFile f(it.next());
        if (f.open(QFile::ReadOnly))
            code += QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n")) + u'\n';
    }
    return code;
}

QString readFile(const QString &path)
{
    QFile f(path);
    if (!f.open(QFile::ReadOnly))
        return {};
    return QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
}

} // namespace

class tst_PsdExporterQtQuickUnsupported : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();

    void blendLayerKeptAndReported_data();
    void blendLayerKeptAndReported();
    void blendDrawnNatively();
    void groupBlendKeptAndReported_data();
    void groupBlendKeptAndReported();
    void noLayersKeepsMergedImage_data();
    void noLayersKeepsMergedImage();

    // Attributes that used to be dropped without a report
    void textEffectKeptAndReported_data();
    void textEffectKeptAndReported();
    void vectorMaskKeptAndReported_data();
    void vectorMaskKeptAndReported();
    void vectorMaskFeatherReported();
    void mcuTextFeatureReported_data();
    void mcuTextFeatureReported();

private:
    // Exports psd with the plugin `key` (and, if set, its effectMode);
    // returns the plugin used, nullptr on failure
    QPsdExporterPlugin *exportPsd(const QString &psd, const QByteArray &key,
                                  const QByteArray &effectMode, const QString &outDir);

    QTemporaryDir m_fixtures;
    QString m_multiply;
    QString m_noLayers;
    QString m_textStroke;
};

void tst_PsdExporterQtQuickUnsupported::initTestCase()
{
    QVERIFY(m_fixtures.isValid());
    QString error;
    m_multiply = PolicyFixtures::writeMultiplyBlend(m_fixtures.path(), &error);
    QVERIFY2(!m_multiply.isEmpty(), qPrintable(error));
    m_noLayers = PolicyFixtures::writeNoLayers(m_fixtures.path(), &error);
    QVERIFY2(!m_noLayers.isEmpty(), qPrintable(error));
    m_textStroke = PolicyFixtures::writeTextStroke(m_fixtures.path(), &error);
    QVERIFY2(!m_textStroke.isEmpty(), qPrintable(error));
}

QPsdExporterPlugin *tst_PsdExporterQtQuickUnsupported::exportPsd(const QString &psd, const QByteArray &key,
                                                                 const QByteArray &effectMode, const QString &outDir)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);

    auto *exporter = QPsdExporterPlugin::plugin(key);
    if (!exporter) {
        qWarning() << key << "exporter is not available";
        return nullptr;
    }
    // Plugins are shared instances: put the effect mode back afterwards
    const QVariant previousMode = exporter->property("effectMode");
    if (!effectMode.isEmpty() && !exporter->setProperty("effectMode", effectMode.constData())) {
        qWarning() << "cannot set effectMode" << effectMode;
        return nullptr;
    }
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const bool ok = exporter->exportTo(&model, outDir, config);
    if (!effectMode.isEmpty())
        exporter->setProperty("effectMode", previousMode);
    return ok ? exporter : nullptr;
}

void tst_PsdExporterQtQuickUnsupported::blendLayerKeptAndReported_data()
{
    QTest::addColumn<QByteArray>("key");
    QTest::addColumn<QByteArray>("effectMode");

    QTest::newRow("QtQuick NoGPU") << "QtQuick"_ba << "NoGPU"_ba;
    QTest::newRow("Qt for MCUs") << "QtForMCU"_ba << QByteArray();
}

void tst_PsdExporterQtQuickUnsupported::blendLayerKeptAndReported()
{
    QFETCH(QByteArray, key);
    QFETCH(QByteArray, effectMode);

    QTemporaryDir out;
    out.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    auto *exporter = exportPsd(m_multiply, key, effectMode, out.path());
    QVERIFY(exporter);

    // Both layers are exported as their own elements, the blended one above
    const QString qml = generatedQml(out.path());
    const auto multiplyPng = u"images/policy_multiply.png"_s;
    const auto pixelPng = u"images/policy_pixel.png"_s;
    const qsizetype multiplyAt = qml.indexOf(u"\"%1\""_s.arg(multiplyPng));
    const qsizetype pixelAt = qml.indexOf(u"\"%1\""_s.arg(pixelPng));
    QVERIFY2(multiplyAt >= 0, qPrintable(u"no element for the Multiply layer in:\n"_s + qml));
    QVERIFY2(pixelAt >= 0, qPrintable(u"no element for the pixel layer in:\n"_s + qml));
    QVERIFY2(pixelAt < multiplyAt, qPrintable(qml));

    // ... drawn Normal: no blend shader, no blend annotation
    QVERIFY2(!qml.contains(u"blendMode"_s), qPrintable(qml));
    QVERIFY2(!qml.contains(u"ShaderEffect"_s), qPrintable(qml));
    QVERIFY2(!qml.contains(u"GE.Blend"_s), qPrintable(qml));

    // No generated image: only the two image layers' own PNGs, no merged.png
    QCOMPARE(pngsIn(out.path()), QStringList({ multiplyPng, pixelPng }));

    // The blend is reported, by layer name, once
    const QList<Unsupported> expected = {
        { QString::fromLatin1(PolicyFixtures::MultiplyLayerName), u"blend mode Multiply"_s },
    };
    QCOMPARE(exporter->unsupportedAttributes(), expected);
    const QString report = readFile(QDir(out.path()).filePath(QPsdExporterPlugin::unsupportedReportFileName()));
    QCOMPARE(report, u"Policy Multiply\tblend mode Multiply\n"_s);
}

// Control: with a blend shader QtQuick draws Multiply itself and reports nothing
void tst_PsdExporterQtQuickUnsupported::blendDrawnNatively()
{
    QTemporaryDir out;
    out.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    auto *exporter = exportPsd(m_multiply, "QtQuick"_ba, "EffectMaker"_ba, out.path());
    QVERIFY(exporter);

    const QString qml = generatedQml(out.path());
    QVERIFY2(qml.contains(u"property int blendMode: 0"_s), qPrintable(qml));
    QVERIFY(exporter->unsupportedAttributes().isEmpty());
    QVERIFY(!QFileInfo::exists(QDir(out.path()).filePath(QPsdExporterPlugin::unsupportedReportFileName())));
    QVERIFY(!pngsIn(out.path()).contains(u"images/merged.png"_s));
}

void tst_PsdExporterQtQuickUnsupported::groupBlendKeptAndReported_data()
{
    blendLayerKeptAndReported_data();
}

// The Photoshop-authored psd-zoo file group/nested_groups_blend.psd: groups
// with blend modes. Every group and layer is exported, each blend is
// reported on the layer or group that carries it, and nothing is rasterized.
void tst_PsdExporterQtQuickUnsupported::groupBlendKeptAndReported()
{
    QFETCH(QByteArray, key);
    QFETCH(QByteArray, effectMode);

    const QString psd = QStringLiteral(PSD_ZOO_DIR) + u"/group/nested_groups_blend.psd"_s;
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");

    // What the file carries: (name, attribute) for each blended layer
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QList<Unsupported> blended;
    QStringList imageLayers;
    std::function<void(const QModelIndex &)> scan = [&](const QModelIndex &parent) {
        for (int r = 0; r < model.rowCount(parent); ++r) {
            const QModelIndex index = model.index(r, 0, parent);
            const auto *item = model.layerItem(index);
            QVERIFY(item);
            QVERIFY2(item->isVisible(), qPrintable(item->name()));
            const auto mode = item->record().blendMode();
            const bool folder = item->type() == QPsdAbstractLayerItem::Folder;
            if (mode != QPsdBlend::Normal && mode != QPsdBlend::PassThrough && mode != QPsdBlend::Invalid)
                blended.append({ item->name(), folder ? u"group blend mode"_s : u"blend mode"_s });
            if (item->type() == QPsdAbstractLayerItem::Image)
                imageLayers.append(item->name());
            scan(index);
        }
    };
    scan({});
    QVERIFY(!blended.isEmpty());
    QVERIFY(std::any_of(blended.cbegin(), blended.cend(), [](const Unsupported &u) {
        return u.attribute.startsWith(u"group "_s);
    }));

    QTemporaryDir out;
    out.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    auto *exporter = exportPsd(psd, key, effectMode, out.path());
    QVERIFY(exporter);

    // Each blend is reported once, on its own layer or group, by name
    const auto reported = exporter->unsupportedAttributes();
    QCOMPARE(reported.size(), blended.size());
    for (qsizetype i = 0; i < reported.size(); ++i) {
        QCOMPARE(reported.at(i).layerName, blended.at(i).layerName);
        QVERIFY2(reported.at(i).attribute.startsWith(blended.at(i).attribute + u' '),
                 qPrintable(reported.at(i).attribute));
    }

    // Drawn Normal, nothing rasterized: one PNG per image layer, no merged.png
    const QString qml = generatedQml(out.path());
    QVERIFY2(!qml.contains(u"blendMode"_s), qPrintable(qml));
    const QStringList pngs = pngsIn(out.path());
    QVERIFY2(!pngs.contains(u"images/merged.png"_s), qPrintable(pngs.join(u", "_s)));
    QCOMPARE(pngs.size(), imageLayers.size());
}

void tst_PsdExporterQtQuickUnsupported::noLayersKeepsMergedImage_data()
{
    QTest::addColumn<QByteArray>("key");
    QTest::addColumn<QByteArray>("effectMode");

    QTest::newRow("QtQuick NoGPU") << "QtQuick"_ba << "NoGPU"_ba;
    QTest::newRow("QtQuick EffectMaker") << "QtQuick"_ba << "EffectMaker"_ba;
    QTest::newRow("Qt for MCUs") << "QtForMCU"_ba << QByteArray();
}

// A PSD without layers: its merged image is the document and stays
void tst_PsdExporterQtQuickUnsupported::noLayersKeepsMergedImage()
{
    QFETCH(QByteArray, key);
    QFETCH(QByteArray, effectMode);

    QTemporaryDir out;
    out.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    auto *exporter = exportPsd(m_noLayers, key, effectMode, out.path());
    QVERIFY(exporter);

    QCOMPARE(pngsIn(out.path()), QStringList({ u"images/merged.png"_s }));
    const QString qml = generatedQml(out.path());
    QVERIFY2(qml.contains(u"source: \"images/merged.png\""_s), qPrintable(qml));
    QVERIFY(exporter->unsupportedAttributes().isEmpty());
}

void tst_PsdExporterQtQuickUnsupported::textEffectKeptAndReported_data()
{
    QTest::addColumn<QByteArray>("key");
    QTest::addColumn<QByteArray>("effectMode");

    QTest::newRow("QtQuick EffectMaker") << "QtQuick"_ba << "EffectMaker"_ba;
    QTest::newRow("QtQuick Qt5Effects") << "QtQuick"_ba << "Qt5Effects"_ba;
    QTest::newRow("QtQuick NoGPU") << "QtQuick"_ba << "NoGPU"_ba;
    QTest::newRow("Qt for MCUs") << "QtForMCU"_ba << QByteArray();
}

// A stroke effect on a text layer: no Text draws it. The Text is kept, the
// stroke is reported by layer name and nothing is rasterized.
void tst_PsdExporterQtQuickUnsupported::textEffectKeptAndReported()
{
    QFETCH(QByteArray, key);
    QFETCH(QByteArray, effectMode);

    QTemporaryDir out;
    out.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    auto *exporter = exportPsd(m_textStroke, key, effectMode, out.path());
    QVERIFY(exporter);

    const QString qml = generatedQml(out.path());
    QVERIFY2(qml.contains(u"Text {"_s), qPrintable(qml));
    QVERIFY2(qml.contains(u"text: \"%1\""_s.arg(QString::fromLatin1(PolicyFixtures::TextContent))), qPrintable(qml));
    // Only the pixel layer's own PNG
    QCOMPARE(pngsIn(out.path()), QStringList({ u"images/policy_pixel.png"_s }));

    const Unsupported stroke{ QString::fromLatin1(PolicyFixtures::TextLayerName), u"stroke effect"_s };
    QVERIFY2(exporter->unsupportedAttributes().contains(stroke),
             qPrintable(readFile(QDir(out.path()).filePath(QPsdExporterPlugin::unsupportedReportFileName()))));
    const QString report = readFile(QDir(out.path()).filePath(QPsdExporterPlugin::unsupportedReportFileName()));
    QVERIFY2(report.contains(u"Policy Stroked Text\tstroke effect\n"_s), qPrintable(report));
}

void tst_PsdExporterQtQuickUnsupported::vectorMaskKeptAndReported_data()
{
    blendLayerKeptAndReported_data();
}

// A pixel layer with a vector mask (a rectangle inside the layer), written
// like the shared fixtures (../shared/policyfixtures.h: no ground truth).
// NoGPU and Qt for MCUs draw no mask: the layer is kept unmasked, the mask
// is reported by layer name and nothing is rasterized.
void tst_PsdExporterQtQuickUnsupported::vectorMaskKeptAndReported()
{
    QFETCH(QByteArray, key);
    QFETCH(QByteArray, effectMode);

    using namespace PolicyFixtures;
    using namespace PolicyFixtures::detail;
    const QRect maskRect(QPoint(70, 70), QPoint(129, 129));
    const Layer masked = makeLayer(MaskedLayerName, FeatureRect, MultiplyColor, {
        { "lyid", layerId(FeatureLayerId) },
        { "vmsk", rectangleVectorMask(maskRect) },
    });
    QString error;
    const QString psd = write(m_fixtures.path(), u"policy_masked_pixel.psd"_s,
                              { pixelLayer(), masked }, mergedImage(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    // The fixture is read as a pixel layer with a vector mask
    {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&guiModel);
        model.load(psd);
        QCOMPARE(model.rowCount({}), 2);
        const auto *item = model.layerItem(model.index(0, 0, {}));
        QVERIFY(item);
        QCOMPARE(item->name(), QString::fromLatin1(MaskedLayerName));
        QCOMPARE(item->type(), QPsdAbstractLayerItem::Image);
        QVERIFY(item->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None);
    }

    QTemporaryDir out;
    out.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    auto *exporter = exportPsd(psd, key, effectMode, out.path());
    QVERIFY(exporter);

    // The layer is kept as its own image, unmasked, and nothing else is written
    const QString qml = generatedQml(out.path());
    QVERIFY2(qml.contains(u"\"images/policy_masked_pixel.png\""_s), qPrintable(qml));
    QVERIFY2(!qml.contains(u"maskSource"_s), qPrintable(qml));
    QVERIFY2(!qml.contains(u"clip: true"_s), qPrintable(qml));
    QCOMPARE(pngsIn(out.path()), QStringList({ u"images/policy_masked_pixel.png"_s, u"images/policy_pixel.png"_s }));

    const QList<Unsupported> expected = {
        { QString::fromLatin1(MaskedLayerName), u"vector mask"_s },
    };
    QCOMPARE(exporter->unsupportedAttributes(), expected);
    const QString report = readFile(QDir(out.path()).filePath(QPsdExporterPlugin::unsupportedReportFileName()));
    QCOMPARE(report, u"Policy Masked Pixel\tvector mask\n"_s);
}

// The Photoshop-authored psd-zoo file mask/vector_mask_feather.psd: a shape
// with a feathered vector mask. Qt5Compat has no blur for it: the shape is
// kept with a hard edge and the feather is reported.
void tst_PsdExporterQtQuickUnsupported::vectorMaskFeatherReported()
{
    const QString psd = QStringLiteral(PSD_ZOO_DIR) + u"/mask/vector_mask_feather.psd"_s;
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");

    QTemporaryDir out;
    out.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    auto *exporter = exportPsd(psd, "QtQuick"_ba, "Qt5Effects"_ba, out.path());
    QVERIFY(exporter);

    const QString qml = generatedQml(out.path());
    QVERIFY2(qml.contains(u"Shape {"_s) || qml.contains(u"Rectangle {"_s), qPrintable(qml));
    const QString report = readFile(QDir(out.path()).filePath(QPsdExporterPlugin::unsupportedReportFileName()));
    QVERIFY2(exporter->unsupportedAttributes().contains(Unsupported{ u"Feathered Vector"_s, u"vector mask feather"_s }),
             qPrintable(report));
    QVERIFY2(report.contains(u"Feathered Vector\tvector mask feather\n"_s), qPrintable(report));
    // Only the background image layer is written
    QCOMPARE(pngsIn(out.path()).size(), 1);
}

void tst_PsdExporterQtQuickUnsupported::mcuTextFeatureReported_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("attribute");

    QTest::newRow("vertical") << u"text/vertical.psd"_s << u"vertical text"_s;
    QTest::newRow("baseline shift") << u"text/baseline_shift.psd"_s << u"baseline shift"_s;
    QTest::newRow("horizontal scale") << u"text/horizontal_scale.psd"_s << u"glyph scale"_s;
    QTest::newRow("rotated") << u"text/rotated.psd"_s << u"text transform"_s;
    QTest::newRow("list") << u"text/list_bullet.psd"_s << u"list marker"_s;
}

// Photoshop-authored psd-zoo text files: Qt for MCUs' Text sets font,
// colour and decorations only. The text stays a Text and what it leaves
// out is reported on the text layer.
void tst_PsdExporterQtQuickUnsupported::mcuTextFeatureReported()
{
    QFETCH(QString, file);
    QFETCH(QString, attribute);

    const QString psd = QStringLiteral(PSD_ZOO_DIR) + u'/' + file;
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QStringList texts;
    qsizetype imageLayers = 0;
    std::function<void(const QModelIndex &)> scan = [&](const QModelIndex &parent) {
        for (int r = 0; r < model.rowCount(parent); ++r) {
            const QModelIndex index = model.index(r, 0, parent);
            const auto *item = model.layerItem(index);
            QVERIFY(item);
            if (item->type() == QPsdAbstractLayerItem::Text)
                texts.append(item->name());
            else if (item->type() == QPsdAbstractLayerItem::Image)
                ++imageLayers;
            scan(index);
        }
    };
    scan({});
    QVERIFY(!texts.isEmpty());

    QTemporaryDir out;
    out.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    auto *exporter = exportPsd(psd, "QtForMCU"_ba, QByteArray(), out.path());
    QVERIFY(exporter);

    const auto reported = exporter->unsupportedAttributes();
    const QString report = readFile(QDir(out.path()).filePath(QPsdExporterPlugin::unsupportedReportFileName()));
    const bool onText = std::any_of(reported.cbegin(), reported.cend(), [&](const Unsupported &u) {
        return u.attribute == attribute && texts.contains(u.layerName);
    });
    QVERIFY2(onText, qPrintable(report));

    // The text is not rasterized: a Text, and PNGs for image layers only
    const QString qml = generatedQml(out.path());
    QVERIFY2(qml.contains(u"Text {"_s), qPrintable(qml));
    QCOMPARE(pngsIn(out.path()).size(), imageLayers);
}

QTEST_MAIN(tst_PsdExporterQtQuickUnsupported)
#include "tst_psdexporter_qtquick_unsupported.moc"
