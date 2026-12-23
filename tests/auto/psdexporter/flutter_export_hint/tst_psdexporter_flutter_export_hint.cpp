// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The Flutter export-hint image path (row F10 of
// docs/export_unsupported_inventory.md): an Image layer that a person marks
// as the imageSource of a Native Button is saved as an image asset and
// emitted as the button's Image.asset child. misc/mixed_text_shape_raster.psd
// is a Photoshop-authored file with a text layer, a shape layer and two
// raster layers. The Background layer carries the Native Button hint and
// "Raster Circle" is its imageSource. The facts asserted are the ones qtpsd
// decodes from the file: the asset must carry the raster layer's own pixels,
// and the unhinted text and shape layers must not write any image. The test
// checks the export only, so it needs no Flutter SDK.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

class tst_PsdExporterFlutterExportHint : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void buttonImageSource();

private:
    QModelIndex find(const QPsdExporterTreeItemModel &model, QPsdAbstractLayerItem::Type type,
                     const QRect &rect) const;
    QString m_zoo;
};

void tst_PsdExporterFlutterExportHint::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/misc/mixed_text_shape_raster.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
}

QModelIndex tst_PsdExporterFlutterExportHint::find(const QPsdExporterTreeItemModel &model,
                                                   QPsdAbstractLayerItem::Type type,
                                                   const QRect &rect) const
{
    for (int row = 0; row < model.rowCount(); ++row) {
        const QModelIndex index = model.index(row, 0);
        const auto *item = model.layerItem(index);
        if (item->type() == type && item->rect() == rect)
            return index;
    }
    return {};
}

void tst_PsdExporterFlutterExportHint::buttonImageSource()
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/misc/mixed_text_shape_raster.psd");
    QVERIFY(model.rowCount());

    // Layers as decoded by qtpsd from the Photoshop file
    const QModelIndex shape = find(model, QPsdAbstractLayerItem::Shape, QRect(199, 49, 172, 152));
    const QModelIndex text = find(model, QPsdAbstractLayerItem::Text, QRect(51, 229, 182, 22));
    const QModelIndex raster = find(model, QPsdAbstractLayerItem::Image, QRect(50, 50, 100, 100));
    const QModelIndex background = find(model, QPsdAbstractLayerItem::Image, QRect(0, 0, 400, 300));
    QVERIFY(shape.isValid() && text.isValid() && raster.isValid() && background.isValid());
    const QImage expected = model.layerItem(raster)->image().convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(expected.size(), QSize(100, 100));
    QVERIFY(model.layerItem(raster)->layerMask().isNull());
    QVERIFY(model.layerItem(raster)->effects().isEmpty());

    QPsdExporterTreeItemModel::ExportHint hint;
    hint.id = u"circleButton"_s;
    hint.type = QPsdExporterTreeItemModel::ExportHint::Native;
    hint.baseElement = QPsdExporterTreeItemModel::ExportHint::Button;
    hint.imageSource = model.layerName(raster);
    model.setLayerHint(background, hint);

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, out.path(), config));

    QFile dartFile(out.filePath("main_window.dart"));
    QVERIFY(dartFile.open(QIODevice::ReadOnly));
    const QString dart = QString::fromUtf8(dartFile.readAll());

    // The hinted layer is emitted once, as the child of the button
    const QRegularExpression re(u"Image\\.asset\\(\\s*\"([^\"]*)\""_s);
    QStringList refs;
    for (auto m = re.globalMatch(dart); m.hasNext();)
        refs << m.next().captured(1);
    QCOMPARE(refs.size(), 1);
    QVERIFY2(dart.contains("ElevatedButton"), qPrintable(dart));
    QVERIFY(dart.indexOf("ElevatedButton") < dart.indexOf("Image.asset"));
    QVERIFY(refs.first().startsWith("assets/images/"_L1));

    // ... and the referenced file is the only image written
    const QDir images(out.filePath("assets/images"));
    const QStringList files = images.entryList(QDir::Files);
    QCOMPARE(files.size(), 1);
    QCOMPARE(QFileInfo(refs.first()).fileName(), files.first());

    // The asset equals the layer's own pixels as qtpsd decodes them
    QImage asset(images.filePath(files.first()));
    QVERIFY(!asset.isNull());
    QCOMPARE(asset.size(), expected.size());
    asset = asset.convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(asset.pixel(50, 50), expected.pixel(50, 50));
    QVERIFY(qAlpha(expected.pixel(50, 50)) > 0);
    QCOMPARE(asset.pixel(0, 0), expected.pixel(0, 0));
    QCOMPARE(asset, expected);
}

QTEST_MAIN(tst_PsdExporterFlutterExportHint)
#include "tst_psdexporter_flutter_export_hint.moc"
