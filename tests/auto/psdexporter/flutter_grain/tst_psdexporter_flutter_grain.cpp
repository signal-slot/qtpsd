// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdExporter/qpsdlayerbake.h>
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

// Grain adjustment layers (grnA) in the Flutter export, checked against
// Photoshop: the merged Image Data of the Photoshop-authored psd-zoo
// adjustment/grain*.psd files (plus the two other psd-zoo files with a grain
// layer) and the layer facts qtpsd decodes from them.
//
// Photoshop's grain noise cannot be generated in Flutter, so the exporter
// emits the grain layer as its region of the merged composite, positioned in
// canvas coordinates at the grain layer's z-position (above the layers it
// changes, which stay native underneath). Before this the layer was dropped
// and the export showed the content without any grain, blend mode or
// opacity of the grain layer.
//
// When a layer drawn natively above the grain changes the region again (an
// Invert adjustment in clarity_grain_stacked), placing the composite there
// would apply it twice, so the grain is still left out.
//
// The Dart is parsed as text and the assets are compared with the merged
// Image Data, so no Flutter SDK is needed.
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
    // file, grain row in its parent, clipped, visible, exported
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("row");
    QTest::addColumn<bool>("clipped");
    QTest::addColumn<bool>("visible");
    QTest::addColumn<bool>("exported");
    const QDir dir(m_zoo + "/adjustment"_L1);
    for (const QString &file : dir.entryList({ "grain*.psd" }, QDir::Files, QDir::Name)) {
        const QString name = file.chopped(4);
        const bool visible = name != "grain_hidden"_L1;
        QTest::newRow(qPrintable(name)) << u"adjustment/"_s + name << 0
                                        << (name == "grain_clipped"_L1) << visible << visible;
    }
    // Inside an artboard
    QTest::newRow("artboard_with_text_and_adjustment")
            << u"document/artboard_with_text_and_adjustment"_s << 0 << false << true << true;
    // Below an Invert adjustment the export draws natively
    QTest::newRow("clarity_grain_stacked")
            << u"adjustment/clarity_grain_stacked"_s << 1 << false << true << false;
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
    if (!QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, out->dir, config))
        return false;
    QFile dartFile(out->dir + "/main_window.dart");
    if (!dartFile.open(QIODevice::ReadOnly))
        return false;
    out->dart = QString::fromUtf8(dartFile.readAll());
    out->merged = guiModel.mergedImage().convertToFormat(QImage::Format_ARGB32);
    return !out->merged.isNull();
}

void tst_FlutterGrain::decoded_data()
{
    addFiles();
}

// What qtpsd decodes from each Photoshop file: one Grain adjustment layer
// and a merged Image Data of canvas size to cut from.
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

static qreal numberProp(const QString &text, const QString &prop)
{
    static const QRegularExpression re(u"\\b(left|top|width|height):\\s*(-?[0-9.]+)"_s);
    auto it = re.globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        if (m.captured(1) == prop)
            return m.captured(2).toDouble();
    }
    return qQNaN();
}

void tst_FlutterGrain::exported()
{
    QFETCH(QString, file);
    QFETCH(bool, exported);
    Export e;
    QVERIFY(exportPsd(file, &e));
    QCOMPARE(e.grains.size(), 1);
    const Grain &g = e.grains.first();
    const QString asset = QPsdLayerBake::bakedFileName(g.name, g.id);
    const QString ref = u"\"assets/images/%1\""_s.arg(asset);
    const QString path = e.dir + "/assets/images/" + asset;

    if (!exported) {
        // A hidden grain changes nothing in Photoshop's composite; below a
        // native Invert the composite would be inverted twice
        QVERIFY2(!e.dart.contains(ref), qPrintable(e.dart));
        QVERIFY(!QFileInfo::exists(path));
        return;
    }

    // Emitted once, above every layer it changes
    QCOMPARE(e.dart.count(ref), 1);
    const qsizetype pos = e.dart.indexOf(ref);
    for (const QString &below : std::as_const(e.assetsBelow)) {
        const qsizetype b = e.dart.indexOf(u"\"assets/images/%1\""_s.arg(below));
        QVERIFY2(b >= 0, qPrintable(below));
        QVERIFY2(b < pos, qPrintable(u"%1 is painted above the grain"_s.arg(below)));
    }
    // ... with full opacity and Normal blending: both are in the composite
    const qsizetype positioned = e.dart.lastIndexOf("Positioned("_L1, pos);
    QVERIFY(positioned >= 0);
    const QString wrapper = e.dart.mid(positioned, pos - positioned);
    QVERIFY2(!wrapper.contains("Opacity("_L1) && !wrapper.contains("PsdNativeBlend("_L1)
                     && !wrapper.contains("Visibility("_L1),
             qPrintable(wrapper));

    // The asset is Photoshop's merged Image Data, pixel for pixel
    const QImage baked = QImage(path).convertToFormat(QImage::Format_ARGB32);
    QVERIFY2(!baked.isNull(), qPrintable(path));
    const QRect rect(qRound(numberProp(wrapper, "left"_L1)), qRound(numberProp(wrapper, "top"_L1)),
                     qRound(numberProp(wrapper, "width"_L1)), qRound(numberProp(wrapper, "height"_L1)));
    QCOMPARE(rect.size(), baked.size());
    QVERIFY(QRect(QPoint(), e.canvas).contains(rect));
    int covered = 0;
    for (int y = 0; y < baked.height(); ++y) {
        for (int x = 0; x < baked.width(); ++x) {
            const QRgb b = baked.pixel(x, y);
            if (!qAlpha(b))
                continue;
            ++covered;
            const QRgb m = e.merged.pixel(rect.x() + x, rect.y() + y);
            if (b != m)
                QFAIL(qPrintable(u"pixel %1,%2: %3 != merged %4"_s.arg(rect.x() + x).arg(rect.y() + y)
                                         .arg(b, 8, 16, u'0').arg(m, 8, 16, u'0')));
        }
    }

    if (g.clipped) {
        // Only the clipping base is grained
        QVERIFY(covered > 0);
        QVERIFY2(g.baseRect.contains(rect), qPrintable(u"%1,%2 %3x%4"_s.arg(rect.x()).arg(rect.y())
                                                            .arg(rect.width()).arg(rect.height())));
    } else if (g.topLevel) {
        // An unclipped top-level grain changes the whole canvas
        QCOMPARE(rect, QRect(QPoint(), e.canvas));
        QCOMPARE(covered, e.canvas.width() * e.canvas.height());
    } else {
        QVERIFY(covered > 0);
    }
}

QTEST_MAIN(tst_FlutterGrain)
#include "tst_psdexporter_flutter_grain.moc"
