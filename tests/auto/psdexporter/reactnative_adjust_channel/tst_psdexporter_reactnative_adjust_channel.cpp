// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "policyassert.h"
#include "policyfixtures.h"
#include "reactnativecapture.h"

#include <QtPsdCore/QPsdLayerMaskAdjustmentLayerData>
#include <QtPsdCore/QPsdSectionDividerSetting>
#include <QtPsdGui/QPsdAdjustmentLayerItem>
#include <QtPsdGui/qpsdadjustments.h>

#include <QtCore/QBuffer>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guard of the React Native exporter's per-channel adjustment layers (Levels,
// Curves, Exposure, Posterize, modern Brightness/Contrast) and of adjustment
// layers with a layer mask, drawn with react-native-svg filters: a gain and
// offset per channel in one FeColorMatrix, or clamped ramps summed with
// arithmetic FeComposites (FeComponentTransfer is a stub on iOS and Android).
// A masked adjustment draws the layers twice, the filtered ones through a Mask
// of the layer mask's own pixels. As for reactnative_adjust_lum the filter is
// not set on iOS and "adjustment layer <Kind> on iOS" is reported.
//
// psdZoo() checks the export of the psd-zoo files; render() scores them
// against the file's Photoshop Image Data (the only ground truth). The floors
// are the measured scores minus two points. Those files hold one or two flat
// colours each, so ramp() also draws generated PSDs with every level of every
// channel. It is no judgement of the look: it checks that the filter computes
// PsdGui's table, which psd-zoo's Image Data verifies, over its whole range.
// Both QSKIP without the capture toolchain.
// QTPSD_REACTNATIVE_REPORT=1 prints the scores instead of asserting.
class tst_ReactNativeAdjustChannel : public QObject
{
    Q_OBJECT
private slots:
    void psdZoo_data();
    void psdZoo();
    void render_data();
    void render();
    void ramp_data();
    void ramp();
    void reported_data();
    void reported();
};

namespace {

using namespace PolicyFixtures;
using namespace PolicyFixtures::detail;

constexpr char AdjustmentName[] = "Adjust";

// The exporter writes its sources in text mode: CRLF on Windows
PolicyAssert::ExportResult exportReactNative(const QString &psd, QTemporaryDir *out)
{
    PolicyAssert::ExportResult r = PolicyAssert::exportWith(PolicyAssert::ReactNative, psd, out);
    r.code.replace(u"\r\n"_s, u"\n"_s);
    return r;
}

void setPixels(Layer *layer, QPsdChannelInfo::ChannelID id, const QByteArray &pixels)
{
    layer->channels.setChannelData(id, pixels);
    layer->channels.setChannelCompression(id, QPsdChannelImageData::RawData);
}

// An opaque layer whose channels run through all levels, each in its own way
Layer rampLayer(const QRect &rect)
{
    Layer layer = makeLayer("Ramp", rect, Qt::black, { { "lyid", layerId(2) } });
    QByteArray red, green, blue;
    for (int i = 0; i < rect.width() * rect.height(); ++i) {
        red.append(char(i % 256));
        green.append(char(255 - i % 256));
        blue.append(char(i * 7 % 256));
    }
    setPixels(&layer, QPsdChannelInfo::Red, red);
    setPixels(&layer, QPsdChannelInfo::Green, green);
    setPixels(&layer, QPsdChannelInfo::Blue, blue);
    return layer;
}

// A layer mask with grey columns, white outside its rect
void addMask(Layer *layer, const QRect &rect, quint8 density = 255)
{
    QByteArray data = u32(rect.top()) + u32(rect.left()) + u32(rect.top() + rect.height()) + u32(rect.left() + rect.width());
    data.append(char(255));     // default colour
    data.append(char(0x10));    // flags: parameters
    data.append(char(0x01));    // user mask density
    data.append(char(density));
    QByteArray section = u32(data.size()) + data;
    QBuffer buffer(&section);
    buffer.open(QIODevice::ReadOnly);
    layer->record.setLayerMaskAdjustmentLayerData(QPsdLayerMaskAdjustmentLayerData(&buffer));

    QByteArray pixels;
    for (int y = 0; y < rect.height(); ++y) {
        for (int x = 0; x < rect.width(); ++x)
            pixels.append(char(x < 20 ? 0 : x < 40 ? 128 : 255));
    }
    setPixels(layer, QPsdChannelInfo::UserSuppliedLayerMask, pixels);
    QList<QPsdChannelInfo> infos = layer->record.channelInfo();
    QPsdChannelInfo info;
    info.setId(QPsdChannelInfo::UserSuppliedLayerMask);
    info.setLength(quint32(2 + pixels.size()));
    infos.append(info);
    layer->record.setChannelInfo(infos);
}

QVariantMap level(int shadowIn, int highlightIn, int shadowOut, int highlightOut, int midtone)
{
    return { { u"shadowInput"_s, shadowIn }, { u"highlightInput"_s, highlightIn }, { u"shadowOutput"_s, shadowOut },
             { u"highlightOutput"_s, highlightOut }, { u"midtoneInput"_s, midtone } };
}

QVariantMap levels(const QVariantMap &rgb, const QVariantMap &red, const QVariantMap &green, const QVariantMap &blue)
{
    return { { u"rgb"_s, rgb }, { u"red"_s, red }, { u"green"_s, green }, { u"blue"_s, blue } };
}

QHash<QByteArray, QVariant> adjustmentData(const QString &kind)
{
    const QVariantMap neutral = level(0, 255, 0, 255, 100);
    QHash<QByteArray, QVariant> ali = { { "lyid", layerId(FeatureLayerId) } };
    if (kind == "levels"_L1) {
        ali.insert("levl", levels(neutral, level(20, 235, 0, 255, 100), level(0, 200, 30, 255, 100), level(0, 255, 255, 0, 100)));
    } else if (kind == "levels gamma"_L1) {
        // brighter, darker, and falling
        ali.insert("levl", levels(level(10, 245, 0, 255, 100), level(0, 255, 0, 255, 180), level(0, 255, 0, 255, 50),
                                  level(0, 255, 240, 10, 150)));
    } else if (kind == "composite levels"_L1) {
        ali.insert("levl", levels(level(20, 235, 0, 255, 100), neutral, neutral, neutral));
    } else if (kind == "curves"_L1) {
        const auto point = [](int in, int out) { return QVariantMap { { u"input"_s, in }, { u"output"_s, out } }; };
        ali.insert("curv", QVariantMap {
            { u"rgb"_s, QVariantList { point(0, 0), point(64, 40), point(190, 220), point(255, 255) } },
            { u"red"_s, QVariantList { point(0, 30), point(255, 255) } },
        });
    } else if (kind == "exposure"_L1) {
        ali.insert("expA", QVariantMap { { u"exposure"_s, 0.7 }, { u"offset"_s, 0.01 }, { u"gamma"_s, 1.2 } });
    } else if (kind == "posterize"_L1) {
        ali.insert("post", QVariant::fromValue<quint16>(5));
    } else if (kind == "brightness"_L1) {
        ali.insert("brit", QVariantMap { { u"brightness"_s, 0 }, { u"contrast"_s, 0 }, { u"meanValue"_s, 127 } });
        ali.insert("CgEd", var(descriptor("null", { { "Vrsn", 1 }, { "Brgh", 40 }, { "Cntr", 30 }, { "means", 127 },
                                                    { "Lab ", false }, { "useLegacy", false }, { "Auto", false } })));
    } else if (kind == "threshold"_L1) {
        ali.insert("thrs", QVariant::fromValue<quint16>(128));
    } else if (kind == "invert"_L1) {
        ali.insert("nvrt", QByteArray());
    }
    return ali;
}

const QPsdAdjustmentLayerItem *findAdjustment(const QPsdExporterTreeItemModel &model, const QModelIndex &parent = {})
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        if (const auto *item = dynamic_cast<const QPsdAdjustmentLayerItem *>(model.layerItem(index)))
            return item;
        if (const auto *item = findAdjustment(model, index))
            return item;
    }
    return nullptr;
}

} // namespace

void tst_ReactNativeAdjustChannel::psdZoo_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QString>("kind");
    // how it is drawn: "ramps", or "mask" (one gain and offset through a Mask)
    QTest::addColumn<QString>("how");
    const auto row = [](const char *file, const char *layer, const char *kind, const char *how) {
        QTest::newRow(file) << QString::fromLatin1(file) << QString::fromLatin1(layer) << QString::fromLatin1(kind) << QString::fromLatin1(how);
    };
    row("adjustment/levels_perchannel.psd", "Levels 1", "Levels", "ramps");
    row("adjustment/posterize.psd", "Posterize 1", "Posterize", "ramps");
    row("adjustment/exposure.psd", "Exposure 1", "Exposure", "ramps");
    // (the contrast clamps before the brightness is added: no single matrix)
    row("adjustment/brightness.psd", "Brightness/Contrast 1", "Brightness/Contrast", "ramps");
    row("adjustment/curves_perchannel.psd", "Curves 1", "Curves", "ramps");
    row("adjustment/with_mask.psd", "Brightness/Contrast 1", "Brightness/Contrast", "mask");
}

void tst_ReactNativeAdjustChannel::psdZoo()
{
    QFETCH(QString, file);
    QFETCH(QString, layer);
    QFETCH(QString, kind);
    QFETCH(QString, how);
    const QString path = QStringLiteral(PSD_ZOO_DIR) + u'/' + file;
    if (!QFileInfo::exists(path))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QTemporaryDir out;
    const PolicyAssert::ExportResult r = exportReactNative(path, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    const bool masked = how == "mask"_L1;
    // Nothing is rasterized: the image layers' own PNGs and the layer mask's
    QCOMPARE(r.images.size(), masked ? 3 : 2);
    QCOMPARE(r.images.filter(u"_mask.png"_s).size(), masked ? 1 : 0);
    for (const QString &image : r.images)
        QVERIFY2(!image.contains(u"_baked."_s) && !image.endsWith(u"merged.png"_s), qPrintable(image));
    QCOMPARE(r.unsupported.size(), 1);
    QVERIFY(PolicyAssert::isReported(r.unsupported, layer, u"adjustment layer %1 on iOS"_s.arg(kind)));

    QCOMPARE(r.code.count(u"<Filter "_s), 1);
    QCOMPARE(r.code.count(u"result=\"adjusted\""_s), 1);
    QVERIFY2(r.code.contains(u"filter={Platform.OS === 'ios' ? undefined : 'url(#adjustment"_s), qPrintable(r.code));
    // (a stub on iOS and Android)
    QVERIFY2(!r.code.contains(u"FeComponentTransfer"_s), qPrintable(r.code));
    QCOMPARE(r.code.contains(u"operator=\"arithmetic\""_s), how == "ramps"_L1);
    QCOMPARE(r.code.count(u"<Mask "_s), masked ? 1 : 0);
    QCOMPARE(r.code.count(u"<G mask=\"url(#layerMask"_s), masked ? 1 : 0);
    // the layers below, twice and the mask's pixels when masked
    QCOMPARE(r.code.count(u"<SvgImage "_s), masked ? 5 : 2);
    QVERIFY2(!r.code.contains(u"<Image\n"_s), "a backdrop layer stayed outside the Svg");
}

void tst_ReactNativeAdjustChannel::render_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floorScore");
    const auto row = [](const char *file, double floorScore) {
        QTest::newRow(file) << QString::fromLatin1(file) << floorScore;
    };
    // measured with the filter (before: the adjustment left out)
    row("adjustment/levels_perchannel.psd", 98.0);  // 100.00 (38.32)
    row("adjustment/posterize.psd", 98.0);          // 100.00 (38.32)
    row("adjustment/exposure.psd", 98.0);           // 100.00 (0.00)
    row("adjustment/brightness.psd", 98.0);         // 100.00 (49.02)
    row("adjustment/curves_perchannel.psd", 98.0);  // 100.00 (90.02)
    row("adjustment/with_mask.psd", 98.0);          // 100.00 (69.47)
}

void tst_ReactNativeAdjustChannel::render()
{
    QFETCH(QString, file);
    QFETCH(double, floorScore);
    QString reason;
    if (!ReactNativeCapture::toolchainAvailable(&reason))
        QSKIP(qPrintable(reason));

    const QImage imageData = ReactNativeCapture::decodeImageData(QStringLiteral(PSD_ZOO_DIR) + u'/' + file);
    QVERIFY2(!imageData.isNull(), "no Photoshop Image Data in the file");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString error;
    const QImage captured = ReactNativeCapture::exportAndCapture(file, out.path(), &error);
    QVERIFY2(!captured.isNull(), qPrintable(error));
    QCOMPARE(captured.size(), imageData.size());

    const double score = ReactNativeCapture::compareImages(imageData, captured);
    if (ReactNativeCapture::reportOnly()) {
        qInfo("%s: %.2f", qPrintable(file), score);
        return;
    }
    QVERIFY2(score >= floorScore, qPrintable(u"%1: %2% < floor %3%"_s.arg(file).arg(score, 0, 'f', 2).arg(floorScore)));
}

void tst_ReactNativeAdjustChannel::ramp_data()
{
    QTest::addColumn<QString>("kind");
    QTest::addColumn<int>("opacity");
    QTest::addColumn<int>("maskDensity");   // -1: no layer mask
    QTest::addColumn<bool>("grouped");      // in an isolated group off the origin
    QTest::newRow("levels without gamma") << u"levels"_s << 255 << -1 << false;
    QTest::newRow("levels with gamma") << u"levels gamma"_s << 255 << -1 << false;
    QTest::newRow("curves") << u"curves"_s << 255 << -1 << false;
    QTest::newRow("exposure") << u"exposure"_s << 255 << -1 << false;
    QTest::newRow("brightness") << u"brightness"_s << 255 << -1 << false;
    // steps up over falling slopes
    QTest::newRow("posterize at 50 % opacity") << u"posterize"_s << 128 << -1 << false;
    QTest::newRow("masked composite levels") << u"composite levels"_s << 255 << 255 << false;
    QTest::newRow("masked threshold at 50 % mask density") << u"threshold"_s << 255 << 128 << false;
    QTest::newRow("masked invert in a group") << u"invert"_s << 255 << 255 << true;
}

void tst_ReactNativeAdjustChannel::ramp()
{
    QFETCH(QString, kind);
    QFETCH(int, opacity);
    QFETCH(int, maskDensity);
    QFETCH(bool, grouped);
    QString reason;
    if (!ReactNativeCapture::toolchainAvailable(&reason))
        QSKIP(qPrintable(reason));

    const QRect rect = grouped ? QRect(30, 40, 150, 140) : QRect(0, 0, CanvasWidth, CanvasHeight);
    Layer adjustment = makeLayer(AdjustmentName, QRect(), QColor(), adjustmentData(kind), QPsdBlend::Normal, quint8(opacity));
    adjustment.record.setFlags(0x18);
    if (maskDensity >= 0)
        addMask(&adjustment, QRect(50, 60, 80, 70), quint8(maskDensity));
    QList<Layer> layers = { rampLayer(rect), adjustment };
    if (grouped) {
        const auto divider = [](QPsdSectionDividerSetting::Type type) {
            QPsdSectionDividerSetting s;
            s.setType(type);
            s.setKey(QPsdBlend::Normal);
            return QVariant::fromValue(s);
        };
        layers.prepend(makeLayer("</Layer group>", QRect(), QColor(),
                                 { { "lyid", layerId(10) }, { "lsct", divider(QPsdSectionDividerSetting::BoundingSectionDivider) } }));
        layers.prepend(pixelLayer());
        layers.append(makeLayer("Group", QRect(), QColor(),
                                { { "lyid", layerId(11) }, { "lsct", divider(QPsdSectionDividerSetting::OpenFolder) } }));
    }

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString error;
    const QString psd = write(out.path(), u"ramp.psd"_s, layers, mergedImage(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    // What PsdGui makes of the ramp
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    const auto *item = findAdjustment(model);
    QVERIFY(item);
    QImage before(rect.size(), QImage::Format_ARGB32);
    for (int i = 0; i < rect.width() * rect.height(); ++i)
        before.setPixel(i % rect.width(), i / rect.width(), qRgb(i % 256, 255 - i % 256, i * 7 % 256));
    QImage expected = before;
    const QImage mask = QtPsdGui::adjustmentWeightMask(item, nullptr, QSize(CanvasWidth, CanvasHeight));
    QCOMPARE(mask.isNull(), maskDensity < 0);
    QVERIFY(QtPsdGui::applyAdjustmentToImage(expected, item, mask.isNull() ? mask : mask.copy(rect)));
    QVERIFY(expected != before);

    // (exportAndCapture() takes a path below psd-zoo)
    QTemporaryDir work;
    const QImage captured = ReactNativeCapture::exportAndCapture(QDir(QStringLiteral(PSD_ZOO_DIR)).relativeFilePath(psd), work.path(), &error);
    QVERIFY2(!captured.isNull(), qPrintable(error));
    QCOMPARE(captured.size(), QSize(CanvasWidth, CanvasHeight));
    // a segment is at most one level off its table, and the primitives round
    int worst = 0;
    for (int y = 0; y < rect.height(); ++y) {
        for (int x = 0; x < rect.width(); ++x) {
            const QRgb a = captured.pixel(rect.topLeft() + QPoint(x, y));
            const QRgb b = expected.pixel(x, y);
            worst = std::max({ worst, qAbs(qRed(a) - qRed(b)), qAbs(qGreen(a) - qGreen(b)), qAbs(qBlue(a) - qBlue(b)) });
        }
    }
    if (ReactNativeCapture::reportOnly()) {
        qInfo("%s: at most %d levels off", QTest::currentDataTag(), worst);
        return;
    }
    QVERIFY2(worst <= 2, qPrintable(u"%1 levels off"_s.arg(worst)));
}

// What stays reported, with no filter in the export
void tst_ReactNativeAdjustChannel::reported_data()
{
    QTest::addColumn<QString>("kind");
    QTest::addColumn<QString>("attribute");
    QTest::addColumn<bool>("masked");
    QTest::addColumn<bool>("opaque");
    // policy_reactnative's example of an omitted adjustment
    QTest::newRow("composite levels") << u"composite levels"_s << u"adjustment layer Levels"_s << false << true;
    // the filtered copy over the plain one would add coverage
    QTest::newRow("mask over a layer that leaves canvas free") << u"posterize"_s << u"adjustment layer Posterize"_s << true << false;
}

void tst_ReactNativeAdjustChannel::reported()
{
    QFETCH(QString, kind);
    QFETCH(QString, attribute);
    QFETCH(bool, masked);
    QFETCH(bool, opaque);
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    Layer adjustment = makeLayer(AdjustmentName, QRect(), QColor(), adjustmentData(kind));
    adjustment.record.setFlags(0x18);
    if (masked)
        addMask(&adjustment, QRect(50, 60, 80, 70));
    QList<Layer> layers = { opaque ? pixelLayer() : rampLayer(QRect(0, 0, 60, 60)) };
    if (!opaque)
        layers.append(makeLayer("Second", QRect(100, 100, 60, 60), Qt::red, { { "lyid", layerId(3) } }));
    layers.append(adjustment);
    QTemporaryDir dir;
    QString error;
    const QString psd = write(dir.path(), u"reported.psd"_s, layers, mergedImage(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));
    QTemporaryDir out;
    const PolicyAssert::ExportResult r = exportReactNative(psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(r.unsupported.size(), 1);
    QVERIFY(PolicyAssert::isReported(r.unsupported, QString::fromLatin1(AdjustmentName), attribute));
    QVERIFY2(!r.code.contains(u"<Filter "_s), qPrintable(r.code));
    QCOMPARE(r.images.filter(u"_mask"_s).size(), 0);
}

QTEST_MAIN(tst_ReactNativeAdjustChannel)
#include "tst_psdexporter_reactnative_adjust_channel.moc"
