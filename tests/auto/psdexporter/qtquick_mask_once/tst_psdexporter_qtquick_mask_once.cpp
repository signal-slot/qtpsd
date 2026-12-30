// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "policyassert.h"
#include "renderdiff.h"

#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QColor>
#include <QtGui/QImage>
#include <QtQuick/QQuickView>
#include <QtQuick/QSGRendererInterface>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;
namespace PA = PolicyAssert;

// The raster mask of an image layer shows once in the QtQuick export, as in
// Photoshop's merged Image Data of the same file.
//
// The exported PNG has the mask (with its density and default colour) in its
// alpha, and the layer carries a MultiEffect mask as well. With the default
// thresholds that mask is a step at alpha 0, so partly masked pixels keep the
// PNG's alpha. Were it to scale the alpha too, the 50% area of
// mask/density.psd would come out at 25%: #c0c0ff instead of #8080ff. The
// similarity score hardly sees such errors on soft edges, so this suite
// compares pixel values.
//
// The software scene graph (offscreen platform) runs no MultiEffect and draws
// nothing of a layer that has one; there the effect is stripped and only the
// PNG is checked. For the export as written, run it with an OpenGL backend:
//   QT_QPA_PLATFORM=xcb xvfb-run -a tst_psdexporter_qtquick_mask_once
class tst_QtQuickMaskOnce : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void partlyMaskedPixels_data();
    void partlyMaskedPixels();

private:
    static const QPsdAbstractLayerItem *maskedLayer(const QPsdGuiLayerTreeItemModel &model,
                                                    const QModelIndex &parent = {});
    static QImage imageData(const QString &psd);

    QString m_zoo;
    bool m_software = false;
};

void tst_QtQuickMaskOnce::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/mask/density.psd"_L1))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));

    // The backend is known only once a window renders
    QQuickView probe;
    probe.resize(16, 16);
    probe.show();
    QVERIFY(QTest::qWaitForWindowExposed(&probe));
    const auto *ri = probe.rendererInterface();
    m_software = !ri || ri->graphicsApi() == QSGRendererInterface::Software;
}

const QPsdAbstractLayerItem *tst_QtQuickMaskOnce::maskedLayer(const QPsdGuiLayerTreeItemModel &model,
                                                              const QModelIndex &parent)
{
    for (int r = 0; r < model.rowCount(parent); ++r) {
        const QModelIndex index = model.index(r, 0, parent);
        const auto *item = model.layerItem(index);
        if (item && !item->layerMask().isNull())
            return item;
        if (const auto *child = maskedLayer(model, index))
            return child;
    }
    return nullptr;
}

QImage tst_QtQuickMaskOnce::imageData(const QString &psd)
{
    QPsdParser parser;
    parser.load(psd);
    QImage image = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                              parser.colorModeData(), parser.iccProfile());
    if (!image.isNull() && !parser.layerAndMaskInformation().hasMergedAlpha())
        image = image.convertToFormat(QImage::Format_RGB32);
    return image;
}

void tst_QtQuickMaskOnce::partlyMaskedPixels_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<bool>("partial");  // some pixels are neither shown nor hidden
    QTest::addColumn<int>("tolerance"); // per channel

    // Measured against the Image Data (OpenGL): 0, 4 and 0. The 4 levels are
    // rounding in the feather, the same without the runtime mask; a mask
    // applied twice is off by 64 and more.
    QTest::newRow("density") << u"mask/density.psd"_s << true << 1;
    QTest::newRow("feather") << u"mask/feather.psd"_s << true << 5;
    QTest::newRow("mask_inverted") << u"mask/mask_inverted.psd"_s << false << 1;
}

void tst_QtQuickMaskOnce::partlyMaskedPixels()
{
    QFETCH(QString, file);
    QFETCH(bool, partial);
    QFETCH(int, tolerance);
    const QString psd = m_zoo + u'/' + file;

    QPsdGuiLayerTreeItemModel model;
    model.load(psd);
    const auto *layer = maskedLayer(model);
    QVERIFY(layer);
    QCOMPARE(layer->type(), QPsdAbstractLayerItem::Image);

    const QImage truth = imageData(psd);
    QVERIFY(!truth.isNull());

    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::QtQuick, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    const QString qmlPath = r.dir + "/MainWindow.ui.qml"_L1;
    if (m_software) {
        QFile qmlFile(qmlPath);
        QVERIFY(qmlFile.open(QIODevice::ReadWrite));
        QString qml = QString::fromUtf8(qmlFile.readAll());
        qml.remove(QRegularExpression(u"layer\\.effect: MultiEffect \\{[^}]*\\}"_s));
        qml.remove(u"layer.enabled: true"_s);
        qmlFile.resize(0);
        qmlFile.seek(0);
        qmlFile.write(qml.toUtf8());
    }

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(qmlPath));
    QCOMPARE(view.status(), QQuickView::Ready);
    view.setColor(Qt::white);
    view.resize(truth.size());
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    const QImage rendered = view.grabWindow();
    QCOMPARE(rendered.size(), truth.size());

    // The partly masked pixels, by the mask as decoded from the file
    const QImage mask = layer->layerMask().convertToFormat(QImage::Format_Grayscale8);
    const QPoint maskOrigin = layer->layerMaskRect().topLeft();
    int checked = 0, worst = -1;
    QPoint worstAt;
    for (int y = 0; y < truth.height(); ++y) {
        for (int x = 0; x < truth.width(); ++x) {
            const QPoint p(x, y);
            if (!layer->rect().contains(p))
                continue;
            const QPoint inMask = p - maskOrigin;
            const int value = mask.valid(inMask) ? mask.constScanLine(inMask.y())[inMask.x()]
                                                 : layer->layerMaskDefaultColor();
            const int coverage = 255 - layer->layerMaskDensity() * (255 - value) / 255;
            if (coverage == 0 || coverage == 255)
                continue;
            ++checked;
            const QColor want = truth.pixelColor(p), got = rendered.pixelColor(p);
            const int diff = qMax(qAbs(want.red() - got.red()),
                                  qMax(qAbs(want.green() - got.green()), qAbs(want.blue() - got.blue())));
            if (diff > worst) {
                worst = diff;
                worstAt = p;
            }
        }
    }
    QCOMPARE(checked > 0, partial);
    if (partial) {
        QVERIFY2(worst <= tolerance,
                 qPrintable(u"off by %1 (%2 partly masked pixels), worst at %3,%4: %5, Photoshop %6"_s
                                .arg(worst).arg(checked).arg(worstAt.x()).arg(worstAt.y())
                                .arg(rendered.pixelColor(worstAt).name(), truth.pixelColor(worstAt).name())));
    }

    // Fully shown and fully hidden pixels match as well
    const int diff = RenderDiff::maxChannelDiff(truth, rendered, false);
    QVERIFY2(diff <= tolerance, qPrintable(u"largest difference %1 > %2"_s.arg(diff).arg(tolerance)));
}

QTEST_MAIN(tst_QtQuickMaskOnce)
#include "tst_psdexporter_qtquick_mask_once.moc"
