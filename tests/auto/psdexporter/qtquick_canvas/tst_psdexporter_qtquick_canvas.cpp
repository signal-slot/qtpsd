// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Guard for the QtQuick exporter on the canvas and resolution files of
// psd-zoo: the root item has the canvas size of the Photoshop file, text
// layers keep the rectangle decoded from the file, and the pixel size of the
// font is not scaled by the document resolution. The render is compared with
// the Photoshop-merged Image Data of the same file.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickView>
#include <QtTest/QtTest>

#include "../../shared/textface.h"

using namespace Qt::StringLiterals;

namespace {

struct TextLayer {
    QString text;
    QRectF bounds;
    int pixelSize = 0; // largest run, in pixels at 72 dpi
};

void collectTextLayers(const QPsdExporterTreeItemModel &model, const QModelIndex &parent, QList<TextLayer> *out)
{
    for (int i = 0; i < model.rowCount(parent); ++i) {
        const QModelIndex index = model.index(i, 0, parent);
        const auto *item = model.layerItem(index);
        if (const auto *text = dynamic_cast<const QPsdTextLayerItem *>(item)) {
            TextLayer layer;
            layer.bounds = text->bounds();
            for (const auto &run : text->runs()) {
                layer.text += run.text;
                layer.pixelSize = qMax(layer.pixelSize, qRound(run.font.pointSizeF()));
            }
            out->append(layer);
        }
        collectTextLayers(model, index, out);
    }
}

QList<QQuickItem *> textItems(QQuickItem *root)
{
    QList<QQuickItem *> out;
    for (QQuickItem *item : root->findChildren<QQuickItem *>()) {
        if (QByteArrayView(item->metaObject()->className()).startsWith("QQuickText"))
            out.append(item);
    }
    return out;
}

// Fraction of the pixels within a small tolerance, both flattened over white
double similarity(const QImage &a, const QImage &b)
{
    auto flat = [](const QImage &i) {
        QImage out(i.size(), QImage::Format_RGB32);
        out.fill(Qt::white);
        QPainter p(&out);
        p.drawImage(0, 0, i);
        return out;
    };
    const QImage x = flat(a), y = flat(b);
    if (x.size() != y.size())
        return 0;
    qint64 good = 0;
    for (int j = 0; j < x.height(); ++j) {
        const QRgb *l1 = reinterpret_cast<const QRgb *>(x.constScanLine(j));
        const QRgb *l2 = reinterpret_cast<const QRgb *>(y.constScanLine(j));
        for (int i = 0; i < x.width(); ++i) {
            if (qAbs(qRed(l1[i]) - qRed(l2[i])) <= 24 && qAbs(qGreen(l1[i]) - qGreen(l2[i])) <= 24
                && qAbs(qBlue(l1[i]) - qBlue(l2[i])) <= 24)
                ++good;
        }
    }
    return double(good) / qMax(1, x.width() * x.height());
}

} // namespace

class tst_PsdExporterQtQuickCanvas : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void canvas_data();
    void canvas();
};

void tst_PsdExporterQtQuickCanvas::initTestCase()
{
    if (QFINDTESTDATA("../../3rdparty/psd-zoo/canvas/landscape.psd").isEmpty())
        QSKIP("psd-zoo submodule is not available");
    QVERIFY(QPsdExporterPlugin::plugin("QtQuick"));
}

void tst_PsdExporterQtQuickCanvas::canvas_data()
{
    QTest::addColumn<QString>("psd");
    QTest::addColumn<double>("minimum"); // similarity to the Image Data
    QTest::newRow("canvas/landscape") << "canvas/landscape.psd" << 0.99;
    QTest::newRow("canvas/portrait") << "canvas/portrait.psd" << 0.99;
    QTest::newRow("document/dpi_300") << "document/dpi_300.psd" << 0.99;
    QTest::newRow("document/resolution_150dpi") << "document/resolution_150dpi.psd" << 0.97;
}

void tst_PsdExporterQtQuickCanvas::canvas()
{
    QFETCH(QString, psd);
    QFETCH(double, minimum);

    const QString path = QFINDTESTDATA("../../3rdparty/psd-zoo/" + psd);
    QVERIFY(!path.isEmpty());

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(path);
    const QSize size = model.size();
    QVERIFY(!size.isEmpty());
    const QImage truth = model.guiLayerTreeItemModel()->mergedImage();
    QCOMPARE(truth.size(), size);
    QList<TextLayer> texts;
    collectTextLayers(model, {}, &texts);

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = size;
    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    QVERIFY(exporter->exportTo(&model, tmp.path(), config));
    // The text boxes and the similarity floor were measured with the faces
    // of TextFace::measuredFaces
    QPSD_REQUIRE_FACES(TextFace::qmlMismatch(tmp.path(), guiModel, TextFace::measuredFaces(true)));

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(tmp.filePath("MainWindow.ui.qml")));
    if (view.status() != QQuickView::Ready)
        QSKIP("QML cannot be loaded in this environment");
    QQuickItem *root = view.rootObject();
    QVERIFY(root);
    QCOMPARE(qRound(root->width()), size.width());
    QCOMPARE(qRound(root->height()), size.height());

    // Each text layer is emitted once, on the layer rectangle, at the
    // pixel size of the file (no resolution scaling on top)
    const QList<QQuickItem *> items = textItems(root);
    qInfo() << psd << "text layers" << texts.size() << "text items" << items.size();
    for (const TextLayer &layer : texts) {
        bool found = false;
        for (QQuickItem *item : items) {
            if (item->property("text").toString().simplified() != layer.text.simplified())
                continue;
            const QPointF pos = item->mapToItem(root, QPointF(0, 0));
            qInfo() << layer.bounds << pos << item->width() << item->height();
            QVERIFY2(qAbs(pos.x() - layer.bounds.x()) <= 1, "x");
            QVERIFY2(qAbs(item->width() - layer.bounds.width()) <= 1, "width");
            // The item box is taller than the Photoshop text bounds (it is the
            // Qt line box), so the vertical placement is only guarded loosely:
            // the box stays on the layer and is not scaled by the resolution.
            // The text placement work tightens this.
            QVERIFY2(qAbs(pos.y() - layer.bounds.y()) <= 12, "y");
            QVERIFY2(qAbs(item->height() - layer.bounds.height()) <= 12, "height");
            QVERIFY2(qAbs((pos.y() + item->height() / 2) - layer.bounds.center().y()) <= 6, "center y");
            QCOMPARE(item->property("font").value<QFont>().pixelSize(), layer.pixelSize);
            found = true;
        }
        QVERIFY2(found, qPrintable(layer.text));
    }

    view.setColor(Qt::white);
    view.resize(size);
    view.show();
    QTRY_VERIFY(view.isExposed());
    const QImage grabbed = view.grabWindow();
    if (grabbed.isNull())
        QSKIP("Cannot grab the QML window in this environment");
    const double s = similarity(grabbed.convertToFormat(QImage::Format_ARGB32), truth);
    qInfo() << psd << "similarity to Image Data" << s;
    QVERIFY2(s >= minimum, qPrintable(QString::number(s)));
}

QTEST_MAIN(tst_PsdExporterQtQuickCanvas)
#include "tst_psdexporter_qtquick_canvas.moc"
