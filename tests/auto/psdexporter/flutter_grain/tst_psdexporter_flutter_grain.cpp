// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdAdjustmentLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

#include <memory>
#include <vector>

using namespace Qt::StringLiterals;

// Grain adjustment layers (grnA) in the Flutter export, read from the
// Photoshop-authored psd-zoo adjustment/grain*.psd files (plus the two other
// psd-zoo files with a grain layer).
//
// Photoshop's grain noise cannot be generated in Flutter. Policy (owner,
// 2026-12-23): it stays unsupported. The exporter neither cuts the grain's
// region out of the merged composite nor bakes it otherwise; it reports
// 'adjustment layer Grain' for each visible grain layer, and the layers the
// grain would change stay native. A hidden grain changes nothing and is not
// reported.
//
// The Dart is parsed as text, so no Flutter SDK is needed.
class tst_FlutterGrain : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void decoded_data();
    void decoded();
    void exported_data();
    void exported();

private:
    struct Grain {
        QString name;
        quint32 id = 0;
        bool visible = true;
        bool clipped = false;
        bool topLevel = true;
        QRect baseRect;         // layer rect of the clipping base
        int row = -1;           // row in its parent, 0 = topmost
    };
    struct Export {
        QString dir;
        QString dart;
        QImage merged;          // Photoshop's merged Image Data
        QSize canvas;
        QList<Grain> grains;
        QStringList assetsBelow; // raster assets of visible siblings below the grain
        QList<QPsdExporterPlugin::UnsupportedAttribute> reported;
    };
    bool exportPsd(const QString &file, Export *out);
    void collect(const QPsdGuiLayerTreeItemModel &guiModel, const QPsdExporterTreeItemModel &model,
                 const QModelIndex &parent, Export *out);
    void addFiles();

    QString m_zoo;
    QTemporaryDir m_out;
    std::vector<std::unique_ptr<QPsdGuiLayerTreeItemModel>> m_guiModels;
    std::vector<std::unique_ptr<QPsdExporterTreeItemModel>> m_models;
};

struct FileNames : QPsdExporterPlugin
{
    using QPsdExporterPlugin::imageFileName;
};

void tst_FlutterGrain::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/adjustment/grain.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

void tst_FlutterGrain::addFiles()
{
    // file, grain row in its parent, clipped, visible, reported
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("row");
    QTest::addColumn<bool>("clipped");
    QTest::addColumn<bool>("visible");
    QTest::addColumn<bool>("reported");
    const QDir dir(m_zoo + "/adjustment"_L1);
    for (const QString &file : dir.entryList({ "grain*.psd" }, QDir::Files, QDir::Name)) {
        const QString name = file.chopped(4);
        const bool visible = name != "grain_hidden"_L1;
        QTest::newRow(qPrintable(name)) << u"adjustment/"_s + name << 0
                                        << (name == "grain_clipped"_L1) << visible << true; // hidden is reported too
    }
    // Inside an artboard
    QTest::newRow("artboard_with_text_and_adjustment")
            << u"document/artboard_with_text_and_adjustment"_s << 0 << false << true << true;
    // Below an Invert adjustment the export draws natively
    QTest::newRow("clarity_grain_stacked")
            << u"adjustment/clarity_grain_stacked"_s << 1 << false << true << true;
}

void tst_FlutterGrain::collect(const QPsdGuiLayerTreeItemModel &guiModel, const QPsdExporterTreeItemModel &model,
                               const QModelIndex &parent, Export *out)
{
    int grainRow = -1;
    for (int r = 0; r < model.rowCount(parent); ++r) {
        const QModelIndex ix = model.index(r, 0, parent);
        const auto *item = model.layerItem(ix);
        if (!item)
            continue;
        const auto *adj = dynamic_cast<const QPsdAdjustmentLayerItem *>(item);
        if (adj && adj->adjustmentKey() == "grnA") {
            Grain g;
            g.name = item->name();
            g.id = item->id();
            g.visible = item->isVisible();
            g.row = r;
            g.topLevel = !parent.isValid();
            const QModelIndex base = guiModel.clippingMaskIndex(model.mapToSource(ix));
            if (base.isValid()) {
                g.clipped = true;
                g.baseRect = guiModel.layerItem(base)->rect();
            }
            out->grains << g;
            if (grainRow < 0)
                grainRow = r;
        } else if (grainRow >= 0 && item->isVisible() && item->type() == QPsdAbstractLayerItem::Image) {
            out->assetsBelow << FileNames::imageFileName(item->name(), "PNG");
        }
        if (item->type() == QPsdAbstractLayerItem::Folder)
            collect(guiModel, model, ix, out);
    }
}

bool tst_FlutterGrain::exportPsd(const QString &file, Export *out)
{
    m_guiModels.push_back(std::make_unique<QPsdGuiLayerTreeItemModel>());
    m_models.push_back(std::make_unique<QPsdExporterTreeItemModel>());
    auto &guiModel = *m_guiModels.back();
    auto &model = *m_models.back();
    model.setSourceModel(&guiModel);
    model.load(m_zoo + u'/' + file + ".psd"_L1);
    out->canvas = model.size();
    collect(guiModel, model, QModelIndex(), out);

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    out->dir = m_out.filePath(QString(file).replace(u'/', u'_'));
    if (!QDir().mkpath(out->dir))
        return false;
    auto *exporter = QPsdExporterPlugin::plugin("Flutter");
    if (!exporter->exportTo(&model, out->dir, config))
        return false;
    out->reported = exporter->unsupportedAttributes();
    QFile dartFile(out->dir + "/main_window.dart");
    if (!dartFile.open(QIODevice::ReadOnly))
        return false;
    out->dart = QString::fromUtf8(dartFile.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    out->merged = guiModel.mergedImage().convertToFormat(QImage::Format_ARGB32);
    return !out->merged.isNull();
}

void tst_FlutterGrain::decoded_data()
{
    addFiles();
}

// What qtpsd decodes from each Photoshop file: one Grain adjustment layer
// and a merged Image Data of canvas size.
void tst_FlutterGrain::decoded()
{
    QFETCH(QString, file);
    QFETCH(int, row);
    QFETCH(bool, clipped);
    QFETCH(bool, visible);
    Export e;
    QVERIFY(exportPsd(file, &e));
    QCOMPARE(e.grains.size(), 1);
    QCOMPARE(e.grains.first().row, row);
    QCOMPARE(e.merged.size(), e.canvas);
    QCOMPARE(e.grains.first().clipped, clipped);
    QCOMPARE(e.grains.first().visible, visible);
}

void tst_FlutterGrain::exported_data()
{
    addFiles();
}

void tst_FlutterGrain::exported()
{
    QFETCH(QString, file);
    QFETCH(bool, reported);
    Export e;
    QVERIFY(exportPsd(file, &e));
    QCOMPARE(e.grains.size(), 1);
    const Grain &g = e.grains.first();

    // Reported with the layer name, also for a hidden grain
    const QPsdExporterPlugin::UnsupportedAttribute entry{ g.name, u"adjustment layer Grain"_s };
    QCOMPARE(e.reported.contains(entry), reported);
    QFile report(e.dir + u'/' + QPsdExporterPlugin::unsupportedReportFileName());
    if (reported) {
        QVERIFY(report.open(QIODevice::ReadOnly));
        QVERIFY(QString::fromUtf8(report.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n")).split(u'\n').contains(g.name + "\tadjustment layer Grain"_L1));
    }

    // No generated image: nothing baked, nothing named after the grain
    const QStringList assets = QDir(e.dir + "/assets/images"_L1).entryList(QDir::Files);
    const QString grainAsset = FileNames::imageFileName(g.name, "PNG");
    for (const QString &asset : assets) {
        QVERIFY2(!asset.endsWith("_baked.png"_L1), qPrintable(asset));
        QVERIFY2(asset != grainAsset, qPrintable(asset));
    }
    QVERIFY2(!e.dart.contains("_baked.png"_L1), qPrintable(e.dart));

    // The layers the grain would change stay native, as their own assets
    for (const QString &below : std::as_const(e.assetsBelow)) {
        QVERIFY2(e.dart.contains(u"\"assets/images/%1\""_s.arg(below)), qPrintable(below));
        QVERIFY2(assets.contains(below), qPrintable(below));
    }
}

QTEST_MAIN(tst_FlutterGrain)
#include "tst_psdexporter_flutter_grain.moc"
