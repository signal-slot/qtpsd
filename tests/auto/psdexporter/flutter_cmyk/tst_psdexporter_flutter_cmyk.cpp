// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;

// The solid fill of a shape layer in a CMYK document must be the colour
// Photoshop shows (the CMYK values taken through the document ICC profile).
// The truth is the pixel of the Photoshop-merged Image Data, decoded by qtpsd,
// at the centre of the shape; the exported Dart must carry that colour.
class tst_FlutterCmyk : public QObject
{
    Q_OBJECT
private slots:
    void shapeColor_data();
    void shapeColor();
};

void tst_FlutterCmyk::shapeColor_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("psb/cmyk") << u"psb/cmyk.psb"_s;
}

static void collectShapes(const QAbstractItemModel *m, const QModelIndex &parent,
                          const QPsdExporterTreeItemModel *gui, QList<const QPsdShapeLayerItem *> *out)
{
    for (int r = 0; r < m->rowCount(parent); ++r) {
        const QModelIndex i = m->index(r, 0, parent);
        if (auto s = dynamic_cast<const QPsdShapeLayerItem *>(gui->layerItem(i)))
            out->append(s);
        collectShapes(m, i, gui, out);
    }
}

void tst_FlutterCmyk::shapeColor()
{
    QFETCH(QString, file);
    const QString path = QStringLiteral(PSD_ZOO_DIR) + "/" + file;
    if (!QFileInfo::exists(path))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));

    QPsdParser parser;
    parser.load(path);
    const QImage truth = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                    parser.colorModeData(), parser.iccProfile());
    QVERIFY(!truth.isNull());

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(path);

    QList<const QPsdShapeLayerItem *> shapes;
    collectShapes(&model, QModelIndex(), &model, &shapes);
    QVERIFY(!shapes.isEmpty());

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("Flutter");
    QVERIFY(exporter);
    QVERIFY(exporter->exportTo(&model, out.path(), config));
    QFile dart(out.filePath("main_window.dart"));
    QVERIFY(dart.open(QIODevice::ReadOnly));
    const QString code = QString::fromUtf8(dart.readAll());

    // Every Color.fromARGB(a, r, g, b) the Dart code paints
    static const QRegularExpression re(u"Color\\.fromARGB\\(\\s*(\\d+),\\s*(\\d+),\\s*(\\d+),\\s*(\\d+)\\s*\\)"_s);
    QList<QColor> colors;
    for (auto it = re.globalMatch(code); it.hasNext();) {
        const auto m = it.next();
        colors << QColor(m.captured(2).toInt(), m.captured(3).toInt(), m.captured(4).toInt(), m.captured(1).toInt());
    }

    int checked = 0;
    for (const QPsdShapeLayerItem *shape : std::as_const(shapes)) {
        if (shape->brush().style() != Qt::SolidPattern || !shape->rect().isValid())
            continue;
        const QPoint c = shape->rect().center();
        if (!truth.rect().contains(c))
            continue;
        const QColor ps = truth.pixelColor(c);
        if (ps.alpha() == 0)
            continue;
        bool found = false;
        for (const QColor &col : std::as_const(colors)) {
            if (col.alpha() == 255 && qAbs(col.red() - ps.red()) <= 3
                && qAbs(col.green() - ps.green()) <= 3 && qAbs(col.blue() - ps.blue()) <= 3) {
                found = true;
                break;
            }
        }
        QVERIFY2(found, qPrintable(u"%1: no exported colour within 3 levels of Photoshop %2"_s
                                       .arg(shape->name(), ps.name())));
        ++checked;
    }
    QVERIFY2(checked > 0, "no opaque solid shape was checked");
}

QTEST_MAIN(tst_FlutterCmyk)
#include "tst_psdexporter_flutter_cmyk.moc"
