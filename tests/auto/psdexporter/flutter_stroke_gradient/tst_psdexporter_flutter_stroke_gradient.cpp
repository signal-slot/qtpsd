// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guards the Flutter export of vector strokes painted with a gradient
// (shape/stroke_gradient, stroke_gradient_perceptual). A Border is one solid
// colour, so Flutter cannot express the stroke. The exporter keeps the shape,
// omits the stroke, reports it, and neither emits a solid (black) Border.all
// nor bakes the layer into an Image.asset. The lower similarity score is the
// correct outcome.
//
// The decoded facts (a visible shape whose pen brush is a gradient) come from
// the Photoshop-authored psd-zoo files through qtpsd.
class tst_FlutterStrokeGradient : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void gradientStrokeExport_data();
    void gradientStrokeExport();

private:
    QString m_zoo;
    QTemporaryDir m_out;
};

void tst_FlutterStrokeGradient::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/shape/stroke_gradient.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

void tst_FlutterStrokeGradient::gradientStrokeExport_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("stroke_gradient") << u"shape/stroke_gradient.psd"_s;
    QTest::newRow("stroke_gradient_perceptual") << u"shape/stroke_gradient_perceptual.psd"_s;
}

void tst_FlutterStrokeGradient::gradientStrokeExport()
{
    QFETCH(QString, file);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/" + file);
    QVERIFY(model.rowCount() > 0);

    const QPsdShapeLayerItem *shape = nullptr;
    for (int row = 0; row < model.rowCount(); ++row) {
        const auto *item = dynamic_cast<const QPsdShapeLayerItem *>(model.layerItem(model.index(row, 0)));
        if (item && item->isVisible() && item->pen().style() != Qt::NoPen && item->pen().brush().gradient())
            shape = item;
    }
    QVERIFY2(shape, "no visible shape with a gradient stroke");
    const QString name = shape->name();

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const QString dir = m_out.filePath(QString(file).replace(u'/', u'_').replace(u".psd"_s, QString()));
    QVERIFY(QDir().mkpath(dir));
    // The omission is reported with the layer name and the attribute
    QTest::ignoreMessage(QtWarningMsg,
        QRegularExpression(u"Flutter exporter: layer '%1': gradient stroke is not supported and was omitted"_s
                               .arg(QRegularExpression::escape(name))));
    auto *exporter = QPsdExporterPlugin::plugin("Flutter");
    QVERIFY(exporter->exportTo(&model, dir, config));
    QVERIFY(exporter->unsupportedAttributes().contains(
        QPsdExporterPlugin::UnsupportedAttribute{ name, u"gradient stroke"_s }));

    QFile f(dir + "/main_window.dart");
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QString dart = QString::fromUtf8(f.readAll());
    QVERIFY(!dart.isEmpty());
    // Not the old solid black Border.all
    QVERIFY2(!dart.contains("Border.all"), "a solid Border.all was emitted");
    // The shape is kept, but the stroke is not baked into a raster
    // (the only raster is the file's Photoshop-authored background layer)
    static const QRegularExpression assetRe(uR"re(Image\.asset\(\s*"assets/images/([^"]+)")re"_s);
    for (auto it = assetRe.globalMatch(dart); it.hasNext();) {
        const QString asset = it.next().captured(1);
        QVERIFY2(asset.startsWith(u"background"_s), qPrintable(u"the stroke was rasterized: "_s + asset));
    }
    QVERIFY2(dart.contains("BoxDecoration") || dart.contains("ShapeDecoration"),
             "the shape element was dropped");
}

QTEST_MAIN(tst_FlutterStrokeGradient)
#include "tst_psdexporter_flutter_stroke_gradient.moc"
