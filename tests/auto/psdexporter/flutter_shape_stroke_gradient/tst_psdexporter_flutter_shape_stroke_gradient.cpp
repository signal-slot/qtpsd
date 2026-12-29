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
#include <QtGui/QGradient>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Vector strokes (vstk) painted with a gradient are drawn natively in Flutter:
// QtPsdStroke strokes the outline with a Flutter gradient, with the stroke
// width and the position (outside / inside / centre) of the decoded stroke.
// The perceptual interpolation is in the stops PsdGui decodes. Nothing is
// reported, baked or drawn as a solid Border.
//
// The decoded facts come from the Photoshop-authored psd-zoo files through
// qtpsd; the scores against Photoshop's composite are in
// tst_psdexporter_flutter_fills_score.
class tst_FlutterShapeStrokeGradient : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void gradientStroke_data();
    void gradientStroke();

private:
    QString m_zoo;
    QTemporaryDir m_out;
};

void tst_FlutterShapeStrokeGradient::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/shape/stroke_gradient.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

void tst_FlutterShapeStrokeGradient::gradientStroke_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("stroke_gradient") << u"shape/stroke_gradient.psd"_s;
    QTest::newRow("stroke_gradient_perceptual") << u"shape/stroke_gradient_perceptual.psd"_s;
}

void tst_FlutterShapeStrokeGradient::gradientStroke()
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
    const QGradient *g = shape->pen().brush().gradient();
    QVERIFY(g->stops().size() >= 2);

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const QString dir = m_out.filePath(QString(file).replace(u'/', u'_').replace(u".psd"_s, QString()));
    QVERIFY(QDir().mkpath(dir));
    auto *exporter = QPsdExporterPlugin::plugin("Flutter");
    QVERIFY(exporter->exportTo(&model, dir, config));
    // Nothing is omitted any more: no report for the stroke
    for (const auto &a : exporter->unsupportedAttributes())
        QVERIFY2(!a.attribute.contains(u"stroke"_s), qPrintable(a.layerName + u": "_s + a.attribute));

    QFile f(dir + "/main_window.dart");
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QString dart = QString::fromUtf8(f.readAll());
    QVERIFY(dart.contains("QtPsdStroke("));
    QVERIFY2(!dart.contains("Border.all"), "a solid Border.all was emitted");

    // The stroke width and position of the decoded stroke
    const int at = dart.indexOf("QtPsdStroke(");
    const QString block = dart.mid(at);
    static const QRegularExpression widthRe(uR"(width:\s*([0-9.]+))"_s);
    const auto wm = widthRe.match(block);
    QVERIFY(wm.hasMatch());
    QVERIFY(qAbs(wm.captured(1).toDouble() - shape->pen().widthF()) < 0.01);
    int position = 2;
    if (shape->strokeAlignment() == QPsdShapeLayerItem::StrokeOutside)
        position = 0;
    else if (shape->strokeAlignment() == QPsdShapeLayerItem::StrokeInside)
        position = 1;
    QVERIFY2(block.contains(u"position: %1"_s.arg(position)), qPrintable(block.left(400)));

    // The Dart gradient stops are the decoded stops (perceptual included)
    static const QRegularExpression stopsRe(uR"(stops:\s*\[([^\]]*)\])"_s);
    const auto sm = stopsRe.match(block);
    QVERIFY(sm.hasMatch());
    QStringList positions;
    for (const QString &p : sm.captured(1).split(u','))
        if (!p.trimmed().isEmpty())
            positions.append(p.trimmed());
    const auto stops = g->stops();
    QCOMPARE(positions.size(), stops.size());
    for (int i = 0; i < stops.size(); ++i)
        QVERIFY2(qAbs(positions.at(i).trimmed().toDouble() - stops.at(i).first) < 1e-4,
                 qPrintable(u"stop %1"_s.arg(i)));
    // No baked raster for the stroke
    static const QRegularExpression assetRe(uR"re(Image\.asset\(\s*"assets/images/([^"]+)")re"_s);
    for (auto it = assetRe.globalMatch(dart); it.hasNext();)
        QVERIFY2(it.next().captured(1).startsWith(u"background"_s), "the stroke was rasterized");
}

QTEST_MAIN(tst_FlutterShapeStrokeGradient)
#include "tst_psdexporter_flutter_shape_stroke_gradient.moc"
