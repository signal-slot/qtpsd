// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "policyassert.h"
#include "renderdiff.h"

#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QBuffer>
#include <QtCore/QFileInfo>
#include <QtCore/QTemporaryDir>
#include <QtGui/QColor>
#include <QtGui/QImage>
#include <QtGui/QImageWriter>
#include <QtQuick/QQuickView>
#include <QtQuick/QSGRendererInterface>
#include <QtTest/QtTest>

#include <functional>

using namespace Qt::StringLiterals;
namespace PA = PolicyAssert;

// The raster mask of an image layer shows once in the QtQuick export, as in
// Photoshop's merged Image Data of the same file.
//
// The exported PNG has the mask (with its density and default colour) in its
// alpha, and that is the only place: the QML has no runtime mask (a
// MultiEffect with an _rmask_N source, or a clip) and no mask image is
// written, with effects and in NoGPU mode. So the software scene graph, which
// draws nothing of a layer with a MultiEffect, shows these layers too, and a
// drop shadow is not cut off at the mask. The runtime mask stays where the
// saved picture cannot carry the mask.
//
// The similarity score hardly sees errors on soft edges, so this suite
// compares pixel values. The export is rendered as written: by the software
// scene graph on the offscreen platform, by OpenGL with
//   QT_QPA_PLATFORM=xcb xvfb-run -a tst_psdexporter_qtquick_mask_once
class tst_QtQuickMaskOnce : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void partlyMaskedPixels_data();
    void partlyMaskedPixels();
    void dropShadowIsNotMasked_data();
    void dropShadowIsNotMasked();
    void runtimeMaskWhenPictureHasNone_data();
    void runtimeMaskWhenPictureHasNone();

private:
    using Edit = std::function<void(QPsdAbstractLayerItem *)>;
    // Exports the file with its masked layer edited in memory
    static PA::ExportResult exportEdited(const QString &psd, bool noGpu, QTemporaryDir *out, const Edit &edit);
    static const QPsdAbstractLayerItem *maskedLayer(const QPsdGuiLayerTreeItemModel &model,
                                                    const QModelIndex &parent = {});
    static QImage imageData(const QString &psd);

    QString m_zoo;
};

void tst_QtQuickMaskOnce::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/mask/density.psd"_L1))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));

    // Which scene graph the renders below come from
    QQuickView probe;
    probe.resize(16, 16);
    probe.show();
    QVERIFY(QTest::qWaitForWindowExposed(&probe));
    const auto *ri = probe.rendererInterface();
    qInfo() << "software scene graph:" << (!ri || ri->graphicsApi() == QSGRendererInterface::Software);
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
    QTest::addColumn<bool>("noGpu");
    QTest::addColumn<bool>("partial");  // some pixels are neither shown nor hidden
    QTest::addColumn<int>("tolerance"); // per channel

    // Measured against the Image Data: 0, 4 and 0. The 4 levels are rounding
    // in the feather; a mask applied twice is off by 64 and more.
    for (bool noGpu : { false, true }) {
        const char *mode = noGpu ? "NoGPU" : "GPU";
        QTest::addRow("density %s", mode) << u"mask/density.psd"_s << noGpu << true << 1;
        QTest::addRow("feather %s", mode) << u"mask/feather.psd"_s << noGpu << true << 5;
        QTest::addRow("mask_inverted %s", mode) << u"mask/mask_inverted.psd"_s << noGpu << false << 1;
    }
}

void tst_QtQuickMaskOnce::partlyMaskedPixels()
{
    QFETCH(QString, file);
    QFETCH(bool, noGpu);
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
    const PA::ExportResult r = PA::exportWith(noGpu ? PA::QtQuickNoGPU : PA::QtQuick, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    // No runtime mask, and no image but those of the two image layers
    QVERIFY2(!r.code.contains(u"_rmask_"_s) && !r.code.contains(u"maskSource"_s)
                 && !r.code.contains(u"MultiEffect"_s) && !r.code.contains(u"clip: true"_s),
             qPrintable(r.code));
    QCOMPARE(model.rowCount(), 2);
    QVERIFY2(r.images.size() == 2, qPrintable(r.images.join(u", "_s)));

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(r.dir + "/MainWindow.ui.qml"_L1));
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

PA::ExportResult tst_QtQuickMaskOnce::exportEdited(const QString &psd, bool noGpu, QTemporaryDir *out,
                                                   const Edit &edit)
{
    PA::ExportResult r;
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    auto *layer = const_cast<QPsdAbstractLayerItem *>(maskedLayer(guiModel));
    auto *exporter = QPsdExporterPlugin::plugin("QtQuick");
    if (!layer || !exporter || !out->isValid()) {
        r.error = u"no masked layer, exporter or directory"_s;
        return r;
    }
    edit(layer);
    const QVariant previousMode = exporter->property("effectMode");
    exporter->setProperty("effectMode", noGpu ? "NoGPU" : "EffectMaker");
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    r.dir = out->path();
    r.ok = exporter->exportTo(&model, r.dir, config);
    exporter->setProperty("effectMode", previousMode);
    r.images = PA::listImageFiles(r.dir);
    r.unsupported = PA::readUnsupportedReport(r.dir);
    r.code = PA::readGeneratedCode(r.dir);
    return r;
}

void tst_QtQuickMaskOnce::dropShadowIsNotMasked_data()
{
    QTest::addColumn<bool>("noGpu");
    QTest::newRow("GPU") << false;
    QTest::newRow("NoGPU") << true;
}

// A masked image layer with a drop shadow: the shadow is the layer's only
// effect, no mask after it cuts it off. The shadow is added in memory (no
// Photoshop file at hand has this), so only the structure of the export is
// checked, not how it looks.
void tst_QtQuickMaskOnce::dropShadowIsNotMasked()
{
    QFETCH(bool, noGpu);
    QTemporaryDir out;
    QString name;
    const PA::ExportResult r = exportEdited(m_zoo + u"/mask/feather.psd"_s, noGpu, &out,
                                            [&](QPsdAbstractLayerItem *layer) {
        name = layer->name();
        layer->setDropShadow({ { u"color"_s, u"#000000"_s }, { u"opacity"_s, 1.0 }, { u"angle"_s, 90.0 },
                               { u"distance"_s, 5.0 }, { u"spread"_s, 0.0 }, { u"size"_s, 5.0 } });
    });
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(r.code.count(u"shadowEnabled: true"_s), noGpu ? 0 : 1);
    QCOMPARE(r.code.count(u"MultiEffect {"_s), noGpu ? 0 : 1);
    QCOMPARE(PA::isReported(r.unsupported, name, u"drop shadow effect"_s), noGpu);
    QVERIFY2(!r.code.contains(u"_rmask_"_s) && !r.code.contains(u"maskSource"_s)
                 && !r.code.contains(u"clip: true"_s), qPrintable(r.code));
    QVERIFY2(r.images.size() == 2, qPrintable(r.images.join(u", "_s)));
}

void tst_QtQuickMaskOnce::runtimeMaskWhenPictureHasNone_data()
{
    QTest::addColumn<QByteArray>("format");
    QTest::addColumn<int>("divisor"); // of the layer size, for the linked picture
    QTest::addColumn<bool>("runtimeMask");
    QTest::newRow("PNG") << "PNG"_ba << 1 << false;
    QTest::newRow("JPEG has no alpha") << "JPEG"_ba << 1 << true;
    QTest::newRow("PNG of another size") << "PNG"_ba << 2 << true;
}

// The picture of a layer with a linked file is saved in that file's format
// and size: the runtime mask is left out only if the mask is in it.
void tst_QtQuickMaskOnce::runtimeMaskWhenPictureHasNone()
{
    QFETCH(QByteArray, format);
    QFETCH(int, divisor);
    QFETCH(bool, runtimeMask);
    if (!QImageWriter::supportedImageFormats().contains(format.toLower()))
        QSKIP("Qt has no plugin for this image format");
    QTemporaryDir out;
    const PA::ExportResult r = exportEdited(m_zoo + u"/mask/feather.psd"_s, false, &out,
                                            [&](QPsdAbstractLayerItem *layer) {
        QImage picture(layer->rect().size() / divisor, QImage::Format_RGB32);
        picture.fill(Qt::red);
        QPsdLinkedLayer::LinkedFile file;
        file.name = u"linked."_s + QString::fromLatin1(format.toLower());
        file.uniqueId = "linked";
        file.type = format;
        QBuffer buffer(&file.data);
        buffer.open(QIODevice::WriteOnly);
        picture.save(&buffer, format.constData());
        layer->setLinkedFile(file);
    });
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(r.images.filter(u"linked."_s).size(), 1);
    QCOMPARE(r.code.count(u"maskSource: _rmask_"_s), runtimeMask ? 1 : 0);
    QCOMPARE(r.images.size(), runtimeMask ? 3 : 2);
}

QTEST_MAIN(tst_QtQuickMaskOnce)
#include "tst_psdexporter_qtquick_mask_once.moc"
