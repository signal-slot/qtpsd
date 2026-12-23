// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;

// The solid fill of a shape layer in a CMYK document must be the colour
// Photoshop shows, i.e. the CMYK values taken through the document ICC
// profile, not a naive CMYK->RGB formula. The truth is the pixel of the
// Photoshop-merged Image Data (decoded by qtpsd) at the centre of the shape,
// and the exported QML must carry that colour.
class tst_QtQuickCmyk : public QObject
{
    Q_OBJECT
private slots:
    void shapeColor_data();
    void shapeColor();
};

void tst_QtQuickCmyk::shapeColor_data()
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

void tst_QtQuickCmyk::shapeColor()
{
    QFETCH(QString, file);
    const QString path = QStringLiteral(PSD_ZOO_DIR) + "/" + file;
    if (!QFileInfo::exists(path))
        QSKIP("psd-zoo submodule is not checked out");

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
    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    QVERIFY(exporter);
    exporter->exportTo(&model, out.path(), config);
    QFile qmlFile(out.filePath("MainWindow.ui.qml"));
    QVERIFY(qmlFile.open(QIODevice::ReadOnly));
    const QString qml = QString::fromUtf8(qmlFile.readAll()).toLower();

    int checked = 0;
    for (const QPsdShapeLayerItem *shape : shapes) {
        const QBrush brush = shape->brush();
        if (brush.style() != Qt::SolidPattern || !shape->rect().isValid())
            continue;
        const QPoint c = shape->rect().center();
        if (!truth.rect().contains(c))
            continue;
        const QColor ps = truth.pixelColor(c);
        if (ps.alpha() == 0)
            continue;
        // The brush is the colour Photoshop composited (a few levels of
        // rounding slack for the 8-bit profile conversion)
        QVERIFY2(qAbs(brush.color().red() - ps.red()) <= 3
                     && qAbs(brush.color().green() - ps.green()) <= 3
                     && qAbs(brush.color().blue() - ps.blue()) <= 3,
                 qPrintable(u"%1: brush %2 vs Photoshop %3"_s.arg(shape->name(), brush.color().name(), ps.name())));
        QVERIFY2(qml.contains(u"\"%1\""_s.arg(brush.color().name(QColor::HexArgb))),
                 qPrintable(u"%1: %2 is not in the exported QML"_s.arg(shape->name(), brush.color().name(QColor::HexArgb))));
        ++checked;
    }
    QVERIFY2(checked > 0, "no opaque solid shape was checked");
}

QTEST_MAIN(tst_QtQuickCmyk)
#include "tst_psdexporter_qtquick_cmyk.moc"
