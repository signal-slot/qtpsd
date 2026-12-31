// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "policyassert.h"

#include <QtPsdCore/QPsdChannelImageData>
#include <QtPsdCore/QPsdChannelInfo>
#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdLayerInfo>
#include <QtPsdCore/QPsdLayerMaskAdjustmentLayerData>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdWriter/QPsdWriter>

#include <QtCore/QBuffer>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtCore/QtEndian>
#include <QtGui/QColor>
#include <QtGui/QImage>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickView>
#include <QtQuick/QSGRendererInterface>
#include <QtTest/QtTest>

#include <optional>

using namespace Qt::StringLiterals;
namespace PA = PolicyAssert;

// Soft raster masks of shape, text and group layers in the QtQuick export:
// the layer stays native and a ShaderEffect (layermask.frag.qsb) multiplies
// it by the mask value, as Photoshop does. NoGPU runs no shader: there the
// layer is kept and the mask is reported.
//
// psb/layer_mask.psb (a gradient fill layer with an anti-aliased mask) is
// compared with its Photoshop-merged Image Data. No Photoshop file at hand
// has a mask on a text or a group layer. For those a mask is added to
// Photoshop-authored psd-zoo files with QPsdWriter, and the render has to be
//     background + (layer - background) * mask
// of the renders without the mask and without the layer: this checks that the
// mask is linear and at its place, not how Photoshop draws the text.
//
// The offscreen platform has the software scene graph, which runs no
// ShaderEffect: it checks the structure only. The pixels need
//   QT_QPA_PLATFORM=xcb xvfb-run -a tst_psdexporter_qtquick_soft_mask
class tst_QtQuickSoftMask : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void structure();
    void photoshopPixels();
    void noGpuReports_data();
    void noGpuReports();
    void maskedLayer_data();
    void maskedLayer();
    void maskedClipBaseKeepsId_data();
    void maskedClipBaseKeepsId();
    void maskedTextWithOuterGlow();

private:
    struct Mask {
        QRect rect;
        int defaultColor = 0;
        // Ramp from 0 at the left to 255 at the right edge of the rect
        int valueAt(const QPoint &p) const
        {
            return rect.contains(p) ? (p.x() - rect.left()) * 255 / (rect.width() - 1) : defaultColor;
        }
    };
    static QString writeEdited(const QString &psd, const QString &layer, const std::optional<Mask> &mask,
                               bool hidden, const QString &to, const QString &clippedLayer = {});
    static QImage render(const QString &dir, const QSize &size);
    static QImage imageData(const QString &psd);
    static int difference(const QColor &a, const QColor &b)
    {
        return qMax(qAbs(a.red() - b.red()), qMax(qAbs(a.green() - b.green()), qAbs(a.blue() - b.blue())));
    }

    QString m_zoo;
    bool m_software = false;
};

void tst_QtQuickSoftMask::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/psb/layer_mask.psb"_L1))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));

    // The backend is known only once a window renders
    QQuickView probe;
    probe.resize(16, 16);
    probe.show();
    QVERIFY(QTest::qWaitForWindowExposed(&probe));
    const auto *ri = probe.rendererInterface();
    m_software = !ri || ri->graphicsApi() == QSGRendererInterface::Software;
    qInfo() << "software scene graph:" << m_software;
}

QImage tst_QtQuickSoftMask::imageData(const QString &psd)
{
    QPsdParser parser;
    parser.load(psd);
    QImage image = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                              parser.colorModeData(), parser.iccProfile());
    if (!image.isNull() && !parser.layerAndMaskInformation().hasMergedAlpha())
        image = image.convertToFormat(QImage::Format_RGB32);
    return image;
}

QImage tst_QtQuickSoftMask::render(const QString &dir, const QSize &size)
{
    QQuickView view;
    view.setSource(QUrl::fromLocalFile(dir + "/MainWindow.ui.qml"_L1));
    if (view.status() != QQuickView::Ready)
        return {};
    view.setColor(Qt::white);
    view.resize(size);
    view.show();
    if (!QTest::qWaitForWindowExposed(&view))
        return {};
    const QImage grabbed = view.grabWindow();
    return grabbed.size() == size ? grabbed : QImage();
}

// The Photoshop file with a mask on the named layer, or with that layer
// hidden; clippedLayer becomes a layer clipped to the one below it
QString tst_QtQuickSoftMask::writeEdited(const QString &psd, const QString &name, const std::optional<Mask> &mask,
                                         bool hidden, const QString &to, const QString &clippedLayer)
{
    QPsdParser parser;
    parser.load(psd);
    auto info = parser.layerAndMaskInformation();
    auto layers = info.layerInfo();
    auto records = layers.records();
    auto channels = layers.channelImageData();
    bool found = false;
    for (qsizetype i = 0; i < records.size() && !found; ++i) {
        auto &record = records[i];
        if (QString::fromUtf8(record.name()) != name)
            continue;
        found = true;
        if (hidden)
            record.setFlags(record.flags() | 0x02);
        if (!mask)
            continue;
        const auto u32 = [](qint32 v) {
            const quint32 be = qToBigEndian(quint32(v));
            return QByteArray(reinterpret_cast<const char *>(&be), 4);
        };
        const QRect r = mask->rect;
        QByteArray data = u32(r.top()) + u32(r.left()) + u32(r.top() + r.height()) + u32(r.left() + r.width());
        data.append(char(mask->defaultColor));
        data.append(char(0)); // flags
        data.append(2, char(0)); // padding
        QByteArray section = u32(data.size()) + data;
        QBuffer buffer(&section);
        buffer.open(QIODevice::ReadOnly);
        record.setLayerMaskAdjustmentLayerData(QPsdLayerMaskAdjustmentLayerData(&buffer));

        QByteArray pixels;
        for (int y = r.top(); y <= r.bottom(); ++y) {
            for (int x = r.left(); x <= r.right(); ++x)
                pixels.append(char(mask->valueAt({ x, y })));
        }
        channels[i].setChannelData(QPsdChannelInfo::UserSuppliedLayerMask, pixels);
        channels[i].setChannelCompression(QPsdChannelInfo::UserSuppliedLayerMask, QPsdChannelImageData::RawData);
        auto infos = record.channelInfo();
        QPsdChannelInfo channel;
        channel.setId(QPsdChannelInfo::UserSuppliedLayerMask);
        channel.setLength(quint32(2 + pixels.size()));
        infos.append(channel);
        record.setChannelInfo(infos);
    }
    if (!found)
        return {};
    if (!clippedLayer.isEmpty()) {
        found = false;
        for (auto &record : records) {
            if (QString::fromUtf8(record.name()) == clippedLayer) {
                record.setClipping(QPsdLayerRecord::NonBase);
                found = true;
            }
        }
        if (!found)
            return {};
    }
    layers.setRecords(records);
    layers.setChannelImageData(channels);
    info.setLayerInfo(layers);
    QPsdWriter writer;
    writer.setFileHeader(parser.fileHeader());
    writer.setColorModeData(parser.colorModeData());
    writer.setImageResources(parser.imageResources());
    writer.setLayerAndMaskInformation(info);
    writer.setImageData(parser.imageData());
    return writer.write(to) ? to : QString();
}

// psb/layer_mask.psb: the gradient stays a native Rectangle, the only image
// besides the background is the mask itself, and a shader multiplies them
void tst_QtQuickSoftMask::structure()
{
    const QString psd = m_zoo + "/psb/layer_mask.psb"_L1;
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::QtQuick, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(!r.code.contains("MultiEffect"_L1) && !r.code.contains("QtQuick.Effects"_L1), qPrintable(r.code));
    QCOMPARE(r.code.count("layer.effect: ShaderEffect"_L1), 1);
    QCOMPARE(r.code.count("fragmentShader: \"layermask.frag.qsb\""_L1), 1);
    QCOMPARE(r.code.count("property var maskSource: _rmask_0\n"_L1), 1);
    QCOMPARE(r.code.count("id: _rmask_0\n"_L1), 1);
    QCOMPARE(r.code.count("gradient: Gradient {"_L1), 1);
    QVERIFY(QFileInfo(r.dir + "/layermask.frag.qsb"_L1).size() > 0);
    QVERIFY2(r.unsupported.isEmpty(), "nothing is left out");
    QCOMPARE(r.images, QStringList({ u"images/background.png"_s, u"images/gradient_fill_1_mask.png"_s }));

    QPsdGuiLayerTreeItemModel model;
    model.load(psd);
    const auto *layer = model.layerItem(model.index(0, 0));
    QVERIFY(layer);
    QCOMPARE(layer->type(), QPsdAbstractLayerItem::Shape);
    const QImage mask = layer->layerMask().convertToFormat(QImage::Format_Grayscale8);
    const QImage written = QImage(r.dir + "/images/gradient_fill_1_mask.png"_L1).convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(written.size(), mask.size());
    for (int y = 0; y < mask.height(); ++y) {
        for (int x = 0; x < mask.width(); ++x)
            QCOMPARE(qAlpha(written.pixel(x, y)), int(mask.constScanLine(y)[x]));
    }
}

void tst_QtQuickSoftMask::photoshopPixels()
{
    if (m_software)
        QSKIP("the software scene graph runs no ShaderEffect; use QT_QPA_PLATFORM=xcb under xvfb-run");
    const QString psd = m_zoo + "/psb/layer_mask.psb"_L1;
    const QImage truth = imageData(psd);
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::QtQuick, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    const QImage rendered = render(r.dir, truth.size());
    QVERIFY(!rendered.isNull());

    // A pixel the mask shows by about a tenth
    QCOMPARE(truth.pixelColor(150, 66), QColor(240, 240, 254));
    QVERIFY2(difference(truth.pixelColor(150, 66), rendered.pixelColor(150, 66)) <= 2,
             qPrintable(rendered.pixelColor(150, 66).name()));

    QPsdGuiLayerTreeItemModel model;
    model.load(psd);
    const auto *layer = model.layerItem(model.index(0, 0));
    const QImage mask = layer->layerMask().convertToFormat(QImage::Format_Grayscale8);
    const QPoint origin = layer->layerMaskRect().topLeft();
    int partial = 0, worst = 0, farOff = 0, farOffInside = 0;
    for (int y = 0; y < truth.height(); ++y) {
        for (int x = 0; x < truth.width(); ++x) {
            const QPoint p(x, y);
            const int diff = difference(truth.pixelColor(p), rendered.pixelColor(p));
            const QPoint inMask = p - origin;
            const int value = mask.valid(inMask) ? mask.constScanLine(inMask.y())[inMask.x()] : 0;
            if (value > 0 && value < 255) {
                ++partial;
                worst = qMax(worst, diff);
            }
            if (diff > 2) {
                ++farOff;
                // The ends of the gradient differ by up to 4 levels, masked
                // or not: the fill, not the mask
                if (x > layer->rect().left() + 2 && x < layer->rect().right())
                    ++farOffInside;
            }
        }
    }
    qInfo() << partial << "partly masked pixels, worst difference" << worst << "; off by more than 2 levels:"
            << farOff << ", away from the gradient's ends:" << farOffInside;
    QCOMPARE(partial, 476);
    // The threshold mask was off by up to 232 levels, on 512 pixels
    QVERIFY2(worst <= 4, qPrintable(QString::number(worst)));
    QCOMPARE(farOffInside, 0);
}

void tst_QtQuickSoftMask::noGpuReports_data()
{
    QTest::addColumn<PA::Exporter>("exporter");
    QTest::addColumn<QString>("file");
    QTest::addColumn<bool>("reported");
    QTest::addColumn<QString>("element");
    // The mask of depth_16bit shows the whole layer: nothing is lost
    QTest::newRow("soft mask, NoGPU") << PA::QtQuickNoGPU << u"psb/layer_mask.psb"_s << true << u"Rectangle {"_s;
    QTest::newRow("soft mask, Qt for MCUs") << PA::QtForMCU << u"psb/layer_mask.psb"_s << true << u"Rectangle {"_s;
    QTest::newRow("white mask, NoGPU") << PA::QtQuickNoGPU << u"psb/depth_16bit.psb"_s << false << u"Shape {"_s;
}

void tst_QtQuickSoftMask::noGpuReports()
{
    QFETCH(PA::Exporter, exporter);
    QFETCH(QString, file);
    QFETCH(bool, reported);
    QFETCH(QString, element);
    if (!QPsdExporterPlugin::keys().contains(PA::pluginKey(exporter)))
        QSKIP("exporter is not built");
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(exporter, m_zoo + u'/' + file, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(PA::isReported(r.unsupported, u"Gradient Fill 1"_s, u"layer mask"_s), reported);
    QVERIFY2(r.code.contains(element), qPrintable(r.code)); // the layer is kept
    QVERIFY2(!r.code.contains("_rmask_"_L1) && !r.code.contains("Effect"_L1), qPrintable(r.code));
    QVERIFY(!QFileInfo::exists(r.dir + "/layermask.frag.qsb"_L1));
    QCOMPARE(r.images, QStringList{ u"images/background.png"_s });
}

void tst_QtQuickSoftMask::maskedLayer_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<int>("type");
    QTest::addColumn<QRect>("maskRect"); // document coordinates
    QTest::addColumn<int>("defaultColor");

    struct { const char *name; const char *file; const char *layer; int type; QRect rect; } rows[] = {
        { "point text", "text/align_center.psd", "Center",
          QPsdAbstractLayerItem::Text, QRect(96, 78, 100, 24) },
        { "rotated text", "text/rotated.psd", "Rotated",
          QPsdAbstractLayerItem::Text, QRect(100, 90, 70, 80) },
        { "multi-line text", "text/multiline.psd", "Multiline",
          QPsdAbstractLayerItem::Text, QRect(60, 70, 90, 80) },
        { "text of several runs", "text/mixed_styles.psd", "MixedStyles",
          QPsdAbstractLayerItem::Text, QRect(40, 78, 150, 26) },
        { "text with a shadow", "text/drop_shadow.psd", "Shadow",
          QPsdAbstractLayerItem::Text, QRect(50, 80, 90, 50) },
        { "paragraph text", "text/paragraph_box.psd", "Paragraph",
          QPsdAbstractLayerItem::Text, QRect(60, 10, 250, 280) },
        { "group", "group/group.psd", "Group 1",
          QPsdAbstractLayerItem::Folder, QRect(20, 30, 150, 120) },
        { "group at 50 %", "group/opacity.psd", "Semi-transparent Group",
          QPsdAbstractLayerItem::Folder, QRect(20, 30, 150, 120) },
        { "group of a small layer", "group/siblings.psd", "Group 4",
          QPsdAbstractLayerItem::Folder, QRect(95, 95, 30, 30) },
        { "shape in an artboard", "psb/artboards.psb", "Ellipse 1",
          QPsdAbstractLayerItem::Shape, QRect(350, 50, 90, 90) },
    };
    for (const auto &row : rows) {
        for (int defaultColor : { 0, 255 }) {
            QTest::addRow("%s, %s outside the mask", row.name, defaultColor ? "shown" : "hidden")
                << QString::fromLatin1(row.file) << QString::fromUtf8(row.layer) << row.type << row.rect << defaultColor;
        }
    }
}

void tst_QtQuickSoftMask::maskedLayer()
{
    QFETCH(QString, file);
    QFETCH(QString, layer);
    QFETCH(int, type);
    QFETCH(QRect, maskRect);
    QFETCH(int, defaultColor);
    const Mask mask { maskRect, defaultColor };
    const QString psd = m_zoo + u'/' + file;

    QTemporaryDir files;
    const QString full = writeEdited(psd, layer, {}, false, files.filePath(u"full.psd"_s));
    const QString hidden = writeEdited(psd, layer, {}, true, files.filePath(u"hidden.psd"_s));
    const QString masked = writeEdited(psd, layer, mask, false, files.filePath(u"masked.psd"_s));
    QVERIFY(!full.isEmpty() && !hidden.isEmpty() && !masked.isEmpty());

    QTemporaryDir outFull, outHidden, outMasked, outNoGpu;
    const PA::ExportResult rFull = PA::exportWith(PA::QtQuick, full, &outFull);
    const PA::ExportResult rHidden = PA::exportWith(PA::QtQuick, hidden, &outHidden);
    const PA::ExportResult r = PA::exportWith(PA::QtQuick, masked, &outMasked);
    QVERIFY(rFull.ok && rHidden.ok && r.ok);

    QCOMPARE(r.code.count("fragmentShader: \"layermask.frag.qsb\""_L1), 1);
    QVERIFY(QFileInfo::exists(r.dir + "/layermask.frag.qsb"_L1));
    QVERIFY(!PA::isReported(r.unsupported, layer, u"layer mask"_s));
    // The mask is the only image the masked export adds
    QCOMPARE(r.images.size(), rFull.images.size() + 1);
    QCOMPARE(r.images.filter(u"_mask."_s).size(), 1);
    QCOMPARE(r.code.count("    Text {"_L1), rFull.code.count("    Text {"_L1));

    const PA::ExportResult noGpu = PA::exportWith(PA::QtQuickNoGPU, masked, &outNoGpu);
    QVERIFY(noGpu.ok);
    QVERIFY(PA::isReported(noGpu.unsupported, layer, u"layer mask"_s));
    QVERIFY(!noGpu.code.contains("_rmask_"_L1));

    QPsdParser parser;
    parser.load(psd);
    const QSize size(int(parser.fileHeader().width()), int(parser.fileHeader().height()));
    const QImage layerShown = render(rFull.dir, size);
    const QImage background = render(rHidden.dir, size);
    const QImage rendered = render(r.dir, size);
    QVERIFY(!layerShown.isNull() && !background.isNull() && !rendered.isNull());

    int partial = 0, worst = 0, checked = 0;
    QPoint worstAt;
    for (int y = 0; y < size.height(); ++y) {
        for (int x = 0; x < size.width(); ++x) {
            const QPoint p(x, y);
            const QColor on = layerShown.pixelColor(p), off = background.pixelColor(p);
            // The software scene graph shows the layer without its mask
            const int m = m_software ? 255 : mask.valueAt(p);
            const auto mix = [m](int a, int b) { return qRound((a * m + b * (255 - m)) / 255.0); };
            const QColor want(mix(on.red(), off.red()), mix(on.green(), off.green()), mix(on.blue(), off.blue()));
            if (difference(on, off) > 8) {
                ++checked;
                partial += m > 0 && m < 255;
            }
            const int diff = difference(want, rendered.pixelColor(p));
            if (diff > worst) {
                worst = diff;
                worstAt = p;
            }
        }
    }
    qInfo() << "type" << type << checked << "layer pixels," << partial << "partly masked, worst difference" << worst;
    // (the software scene graph draws nothing of a layer with a drop shadow)
    QVERIFY(m_software || (checked > 100 && partial > 50));
    QVERIFY2(worst <= 3, qPrintable(u"off by %1 at %2,%3"_s.arg(worst).arg(worstAt.x()).arg(worstAt.y())));
}

void tst_QtQuickSoftMask::maskedClipBaseKeepsId_data()
{
    QTest::addColumn<QString>("hintId");
    QTest::newRow("export hint id") << u"caption"_s;
    QTest::newRow("generated id") << QString();
}

// A masked text that other layers are clipped to: the Item that carries its
// mask must not take the id of the Text, which the property alias of an
// export hint and the clipped layer's ShaderEffectSource refer to
void tst_QtQuickSoftMask::maskedClipBaseKeepsId()
{
    QFETCH(QString, hintId);
    const QString psd = m_zoo + "/text/multiple_text_layers.psd"_L1;
    const QString base = u"Top"_s, clipped = u"Middle"_s;
    const Mask mask { QRect(100, 25, 40, 32), 0 };

    // The export with the hint id on the base layer
    const auto exportFile = [&](const QString &file, QTemporaryDir *out) {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&guiModel);
        model.load(file);
        for (int i = 0; i < model.rowCount({}); ++i) {
            const QModelIndex index = model.index(i, 0, {});
            if (model.layerItem(index)->name() != base)
                continue;
            auto hint = model.layerHint(index);
            hint.id = hintId;
            model.setLayerHint(index, hint);
        }
        auto *exporter = QPsdExporterPlugin::plugin("QtQuick");
        const QVariant previousMode = exporter->property("effectMode");
        exporter->setProperty("effectMode", "EffectMaker");
        QPsdExporterPlugin::ExportConfig config;
        config.targetSize = model.size();
        const bool ok = exporter->exportTo(&model, out->path(), config);
        exporter->setProperty("effectMode", previousMode);
        return ok ? PA::readGeneratedCode(out->path()) : QString();
    };

    QTemporaryDir files, outPlain, outMasked;
    const QString plainFile = writeEdited(psd, base, {}, false, files.filePath(u"plain.psd"_s), clipped);
    const QString maskedFile = writeEdited(psd, base, mask, false, files.filePath(u"masked.psd"_s), clipped);
    QVERIFY(!plainFile.isEmpty() && !maskedFile.isEmpty());
    const QString plain = exportFile(plainFile, &outPlain);
    const QString code = exportFile(maskedFile, &outMasked);
    QVERIFY(!plain.isEmpty() && !code.isEmpty());

    QVERIFY2(!plain.contains("layermask.frag.qsb"_L1), qPrintable(plain));
    QCOMPARE(code.count("fragmentShader: \"layermask.frag.qsb\""_L1), 1);
    const QString id = hintId.isEmpty() ? u"_clipbase_0"_s : hintId;
    QCOMPARE(code.count(u"id: %1\n"_s.arg(id)), 1);
    QCOMPARE(code.count(u"property alias %1: %1\n"_s.arg(id)), hintId.isEmpty() ? 0 : 1);

    // The clipped layer reads the same item over the same area as without the mask
    const auto linesWith = [](const QString &text, QLatin1StringView key) {
        QStringList found;
        for (const QString &line : text.split(u'\n')) {
            if (line.trimmed().startsWith(key))
                found.append(line.trimmed());
        }
        return found;
    };
    QCOMPARE(linesWith(code, "sourceItem:"_L1), QStringList{ u"sourceItem: "_s + id });
    QCOMPARE(linesWith(code, "sourceItem:"_L1), linesWith(plain, "sourceItem:"_L1));
    QCOMPARE(linesWith(code, "sourceRect:"_L1), linesWith(plain, "sourceRect:"_L1));

    // The id is the id of the element it has without the mask
    static const auto elementOf = [](const QString &text, const QString &elementId) {
        const QRegularExpression re(u"(\\w+) \\{\\n\\s*id: %1\\n"_s.arg(elementId));
        return re.match(text).captured(1);
    };
    QCOMPARE(elementOf(plain, id), u"Text"_s);
    QCOMPARE(elementOf(code, id), elementOf(plain, id));

    // The scene loads, and a user of the export reaches the text
    QQuickView view;
    view.setSource(QUrl::fromLocalFile(outMasked.path() + "/MainWindow.ui.qml"_L1));
    QCOMPARE(view.status(), QQuickView::Ready);
    if (!hintId.isEmpty()) {
        const auto *text = view.rootObject()->property(hintId.toLatin1().constData()).value<QObject *>();
        QVERIFY(text);
        QVERIFY2(text->inherits("QQuickText"), text->metaObject()->className());
        QCOMPARE(text->property("text").toString(), u"Top"_s);
    }
}

// The Item that carries the mask of a text has the Text, with its opacity and
// drop shadow, as a child. An outer glow has to find both there, or it would
// follow the shadow and the faded pixels: under a mask that hides nothing of
// the layer the export looks as without the mask.
void tst_QtQuickSoftMask::maskedTextWithOuterGlow()
{
    const auto effectsOf = [](const QPsdLayerRecord &record) {
        return record.additionalLayerInformation().value("lfx2").value<QPsdDescriptor>();
    };
    QVariant glow;
    QPsdParser glowParser;
    glowParser.load(m_zoo + "/effect/outer_glow.psd"_L1);
    for (const auto &record : glowParser.layerAndMaskInformation().layerInfo().records()) {
        const auto data = effectsOf(record).data();
        if (data.contains("OrGl"))
            glow = data.value("OrGl");
    }
    QVERIFY(glow.isValid());
    // Normal and red, to be seen on any backdrop
    auto glowDescriptor = glow.value<QPsdDescriptor>();
    auto glowData = glowDescriptor.data();
    auto mode = glowData.value("Md  ").value<QPsdEnum>();
    mode.setValue("Nrml");
    glowData.insert("Md  ", QVariant::fromValue(mode));
    auto color = glowData.value("Clr ").value<QPsdDescriptor>();
    QVERIFY(!color.data().isEmpty());
    color.setData({ { "Rd  ", 255.0 }, { "Grn ", 0.0 }, { "Bl  ", 0.0 } });
    glowData.insert("Clr ", QVariant::fromValue(color));
    glowDescriptor.setData(glowData);
    glow = QVariant::fromValue(glowDescriptor);

    // The shadowed text of the Photoshop file with that glow, at 50 %
    const QString layer = u"Shadow"_s;
    QPsdParser parser;
    parser.load(m_zoo + "/text/drop_shadow.psd"_L1);
    auto info = parser.layerAndMaskInformation();
    auto layers = info.layerInfo();
    auto records = layers.records();
    bool found = false;
    for (auto &record : records) {
        if (QString::fromUtf8(record.name()) != layer)
            continue;
        found = true;
        auto effects = effectsOf(record);
        auto data = effects.data();
        QVERIFY(data.contains("DrSh"));
        data.insert("OrGl", glow);
        effects.setData(data);
        auto additional = record.additionalLayerInformation();
        additional.insert("lfx2", QVariant::fromValue(effects));
        record.setAdditionalLayerInformation(additional);
        record.setOpacity(128);
    }
    QVERIFY(found);
    layers.setRecords(records);
    info.setLayerInfo(layers);
    QPsdWriter writer;
    writer.setFileHeader(parser.fileHeader());
    writer.setColorModeData(parser.colorModeData());
    writer.setImageResources(parser.imageResources());
    writer.setLayerAndMaskInformation(info);
    writer.setImageData(parser.imageData());
    QTemporaryDir files, outPlain, outMasked;
    const QString plain = files.filePath(u"plain.psd"_s);
    QVERIFY(writer.write(plain));
    // The mask hides two pixels in the corner of the canvas, off the text
    const QString masked = writeEdited(plain, layer, Mask { QRect(0, 0, 2, 2), 255 }, false,
                                       files.filePath(u"masked.psd"_s));
    QVERIFY(!masked.isEmpty());

    const PA::ExportResult rPlain = PA::exportWith(PA::QtQuick, plain, &outPlain);
    const PA::ExportResult r = PA::exportWith(PA::QtQuick, masked, &outMasked);
    QVERIFY(rPlain.ok && r.ok);
    QVERIFY(rPlain.code.contains("outerglow.frag.qsb"_L1));
    QCOMPARE(r.code.count("outerglow.frag.qsb"_L1), rPlain.code.count("outerglow.frag.qsb"_L1));
    QCOMPARE(r.code.count("layermask.frag.qsb"_L1), 1);
    // The glow passes draw the shadow; the text has no second one
    QVERIFY(!rPlain.code.contains("shadowEnabled"_L1));
    QVERIFY2(!r.code.contains("shadowEnabled"_L1), qPrintable(r.code));

    const QSize size(int(parser.fileHeader().width()), int(parser.fileHeader().height()));
    const QImage want = render(rPlain.dir, size);
    const QImage rendered = render(r.dir, size);
    QVERIFY(!want.isNull() && !rendered.isNull());
    int worst = 0;
    for (int y = 0; y < size.height(); ++y) {
        for (int x = 0; x < size.width(); ++x)
            worst = qMax(worst, difference(want.pixelColor(x, y), rendered.pixelColor(x, y)));
    }
    qInfo() << "worst difference" << worst;
    QVERIFY2(worst <= 3, qPrintable(QString::number(worst)));
}

QTEST_MAIN(tst_QtQuickSoftMask)
#include "tst_psdexporter_qtquick_soft_mask.moc"
