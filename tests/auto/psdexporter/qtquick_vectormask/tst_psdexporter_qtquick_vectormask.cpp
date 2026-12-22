// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// mask/vector_mask_density.psd: the vector mask has a density below 100 %,
// so Photoshop shows the layer outside the vector mask at (1 - density)
// opacity instead of hiding it. The QtQuick export must emit that outside
// part, with the opacity decoded by qtpsd, and keep the inside at full
// strength.
class tst_QtQuickVectorMask : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void densityOutside();

private:
    QString m_zoo;
};

void tst_QtQuickVectorMask::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/mask/vector_mask_density.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

void tst_QtQuickVectorMask::densityOutside()
{
    // Photoshop's merged composite and the density qtpsd decodes
    QPsdParser parser;
    parser.load(m_zoo + "/mask/vector_mask_density.psd");
    const QImage truth = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                    parser.colorModeData(), parser.iccProfile())
                             .convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!truth.isNull());

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/mask/vector_mask_density.psd");

    const QPsdAbstractLayerItem *shape = nullptr;
    for (int i = 0; i < model.rowCount(); ++i) {
        const auto *item = model.layerItem(model.index(i, 0));
        if (item && item->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None)
            shape = item;
    }
    QVERIFY(shape);
    const int density = shape->vectorMaskDensity();
    QVERIFY(density > 0 && density < 255);
    const QRectF maskRect = shape->vectorMask().rect.translated(shape->rect().topLeft());

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QPsdExporterPlugin::plugin("QtQuick")->exportTo(&model, out.path(), config);
    QFile file(out.filePath("MainWindow.ui.qml"));
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString qml = QString::fromUtf8(file.readAll());

    // The emitted Rectangles, in paint order: (colour, rect in canvas pixels).
    // Every Rectangle here sits directly in the layer Item at its rect.
    const QRegularExpression itemRe(R"(Item \{\s*height: (\d+)\s*width: (\d+)\s*x: (-?\d+)\s*y: (-?\d+))");
    const auto itemMatch = itemRe.match(qml);
    QVERIFY(itemMatch.hasMatch());
    const QPointF origin(itemMatch.captured(3).toDouble(), itemMatch.captured(4).toDouble());
    const QRegularExpression rectRe(R"re(Rectangle \{\s*color: "(#[0-9a-fA-F]{8})"\s*height: (\d+)\s*width: (\d+)\s*x: (-?\d+)\s*y: (-?\d+))re");
    QImage rendered(truth.size(), QImage::Format_ARGB32);
    rendered.fill(Qt::white);
    int rectangles = 0;
    {
        QPainter painter(&rendered);
        for (const auto &m : rectRe.globalMatch(qml)) {
            ++rectangles;
            painter.fillRect(QRectF(origin + QPointF(m.captured(4).toDouble(), m.captured(5).toDouble()),
                                    QSizeF(m.captured(3).toDouble(), m.captured(2).toDouble())),
                             QColor::fromString(m.captured(1)));
        }
    }
    // The fill under the whole canvas and the fill clipped to the mask
    QVERIFY2(rectangles >= 2, qPrintable(qml));

    const QPoint inside = maskRect.center().toPoint();
    const QPoint outside(5, 5);
    QVERIFY(!maskRect.contains(outside));
    for (const QPoint &p : { inside, outside }) {
        const QColor expected = truth.pixelColor(p);
        const QColor actual = rendered.pixelColor(p);
        QVERIFY2(qAbs(expected.red() - actual.red()) <= 3
                     && qAbs(expected.green() - actual.green()) <= 3
                     && qAbs(expected.blue() - actual.blue()) <= 3,
                 qPrintable(u"%1,%2 expected %3 got %4"_s.arg(p.x()).arg(p.y())
                                .arg(expected.name(), actual.name())));
    }
    // Outside the mask the fill must show, i.e. differ from the background
    QVERIFY(truth.pixelColor(outside) != QColor(Qt::white));
}

QTEST_MAIN(tst_QtQuickVectorMask)
#include "tst_psdexporter_qtquick_vectormask.moc"
