// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include <QtTest/QtTest>
#include <QtCore/QBuffer>
#include <QtCore/QTemporaryDir>
#include <QtCore/QtEndian>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdChannelImageData>
#include <QtPsdCore/QPsdChannelInfo>
#include <QtPsdCore/QPsdLayerMaskAdjustmentLayerData>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdSectionDividerSetting>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>
#include <QtPsdWriter/QPsdWriter>

using namespace Qt::Literals::StringLiterals;

// Layer effects on groups (folders) in QPsdView, and how they combine with
// the group's own layer mask, opacity and blend mode
class tst_GroupEffects : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void dropShadow();
    void maskedGroup_data();
    void maskedGroup();

private:
    QString m_psd;
    QTemporaryDir m_dir;
};

static QImage renderPsdView(const QString &filePath)
{
    QPsdParser parser;
    parser.load(filePath);
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    const QSize canvasSize = model.size();
    if (canvasSize.isEmpty())
        return QImage();

    QPsdView view;
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvasSize.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvasSize);
    view.setModel(&model);

    QImage rendered(canvasSize, QImage::Format_ARGB32);
    rendered.fill(Qt::white);
    QPainter painter(&rendered);
    view.render(&painter);
    painter.end();
    return rendered;
}

static QString describe(QRgb c)
{
    return u"rgba(%1, %2, %3, %4)"_s.arg(qRed(c)).arg(qGreen(c)).arg(qBlue(c)).arg(qAlpha(c));
}

// In read/group-drop-shadows a group holds a black rectangle (x 314..689,
// y 161..447) and a black circle below it. The group's drop shadow is blue
// and offset to the bottom right.
static const QPoint InsideRectangle(400, 300);
static const QPoint InsideRectangleRight(650, 300);
static const QPoint ShadowRight(720, 480);

static bool isBlueTint(QRgb c)
{
    return qBlue(c) > qRed(c) + 60 && qBlue(c) > qGreen(c) + 40 && qBlue(c) > 150;
}

void tst_GroupEffects::initTestCase()
{
    m_psd = QFINDTESTDATA("../../3rdparty/ag-psd/test/read/group-drop-shadows/src.psd");
    if (m_psd.isEmpty())
        QSKIP("ag-psd submodule not initialized");
    QVERIFY(m_dir.isValid());
}

void tst_GroupEffects::dropShadow()
{
    const QImage image = renderPsdView(m_psd);
    QVERIFY(!image.isNull());
    QCOMPARE(image.size(), QSize(1000, 1000));

    // The shapes themselves
    QVERIFY2(qGray(image.pixel(InsideRectangle)) < 30, qPrintable(describe(image.pixel(InsideRectangle))));
    // The group's shadow shows below and right of the rectangle
    const QRgb shadow = image.pixel(ShadowRight);
    QVERIFY2(isBlueTint(shadow), qPrintable(describe(shadow)));
    // ... and below the circle
    const QRgb circleShadow = image.pixel(540, 920);
    QVERIFY2(isBlueTint(circleShadow), qPrintable(describe(circleShadow)));
    // Not above or left of the shapes
    QVERIFY2(qGray(image.pixel(300, 150)) > 230, qPrintable(describe(image.pixel(300, 150))));
}

enum class Variant { Shadow, Opacity, Multiply };

void tst_GroupEffects::maskedGroup_data()
{
    QTest::addColumn<Variant>("variant");
    QTest::newRow("drop shadow") << Variant::Shadow;
    QTest::newRow("opacity") << Variant::Opacity;
    QTest::newRow("multiply") << Variant::Multiply;
}

// Give the group a raster layer mask that hides the left part of the canvas
// (x < 500), optionally drop its effects for opacity or blend mode, write
// the document and check that the mask still applies next to the other
// group effect
void tst_GroupEffects::maskedGroup()
{
    QFETCH(Variant, variant);

    QPsdParser parser;
    parser.load(m_psd);
    const QSize canvas(parser.fileHeader().width(), parser.fileHeader().height());
    auto info = parser.layerAndMaskInformation();
    auto layerInfo = info.layerInfo();
    auto records = layerInfo.records();
    auto channelImageData = layerInfo.channelImageData();
    QCOMPARE(channelImageData.size(), records.size());

    int group = -1;
    for (int i = 0; i < records.size(); ++i) {
        const auto ali = records.at(i).additionalLayerInformation();
        const auto lsct = ali.value("lsct").value<QPsdSectionDividerSetting>();
        if (lsct.type() == QPsdSectionDividerSetting::OpenFolder
            || lsct.type() == QPsdSectionDividerSetting::ClosedFolder) {
            QVERIFY2(group < 0, "expected a single group");
            group = i;
        }
    }
    QVERIFY(group >= 0);
    auto &record = records[group];

    // Mask data: rect = canvas, default colour 255 (shown), no flags
    const int split = 500;
    {
        QByteArray bytes;
        QBuffer buf(&bytes);
        buf.open(QIODevice::WriteOnly);
        auto u32 = [&](quint32 v) { const quint32 be = qToBigEndian(v); buf.write(reinterpret_cast<const char *>(&be), 4); };
        u32(20);
        u32(0);
        u32(0);
        u32(quint32(canvas.height()));
        u32(quint32(canvas.width()));
        buf.putChar(char(255));
        buf.putChar(0);
        buf.putChar(0);
        buf.putChar(0);
        buf.close();
        buf.open(QIODevice::ReadOnly);
        record.setLayerMaskAdjustmentLayerData(QPsdLayerMaskAdjustmentLayerData(&buf));
    }
    QByteArray maskPixels(canvas.width() * canvas.height(), char(255));
    for (int y = 0; y < canvas.height(); ++y)
        memset(maskPixels.data() + y * canvas.width(), 0, split);
    auto channels = record.channelInfo();
    QPsdChannelInfo maskChannel;
    maskChannel.setId(QPsdChannelInfo::UserSuppliedLayerMask);
    maskChannel.setLength(quint32(2 + maskPixels.size()));
    channels.append(maskChannel);
    record.setChannelInfo(channels);
    channelImageData[group].setChannelData(QPsdChannelInfo::UserSuppliedLayerMask, maskPixels);
    channelImageData[group].setChannelCompression(QPsdChannelInfo::UserSuppliedLayerMask, QPsdChannelImageData::RawData);

    if (variant != Variant::Shadow) {
        auto ali = record.additionalLayerInformation();
        ali.remove("lfx2");
        ali.remove("lmfx");
        ali.remove("lrFX");
        record.setAdditionalLayerInformation(ali);
        if (variant == Variant::Opacity)
            record.setOpacity(128);
        else
            record.setBlendMode(QPsdBlend::Multiply);
    }

    layerInfo.setRecords(records);
    layerInfo.setChannelImageData(channelImageData);
    info.setLayerInfo(layerInfo);

    QPsdWriter writer;
    writer.setFileHeader(parser.fileHeader());
    writer.setColorModeData(parser.colorModeData());
    writer.setImageResources(parser.imageResources());
    writer.setLayerAndMaskInformation(info);
    writer.setImageData(parser.imageData());
    const QString path = m_dir.filePath(u"masked-group-%1.psd"_s.arg(int(variant)));
    QVERIFY2(writer.write(path), qPrintable(writer.errorString()));

    // The written group carries the mask
    {
        QPsdParser written;
        written.load(path);
        const auto writtenRecords = written.layerAndMaskInformation().layerInfo().records();
        QCOMPARE(writtenRecords.size(), records.size());
        QCOMPARE(writtenRecords.at(group).layerMaskAdjustmentLayerData().rect(), QRect(QPoint(0, 0), canvas));
    }

    const QImage image = renderPsdView(path);
    QVERIFY(!image.isNull());

    // The mask hides the left part of the group
    const QRgb hidden = image.pixel(InsideRectangle);
    QVERIFY2(qGray(hidden) > 230, qPrintable(u"masked out: "_s + describe(hidden)));

    // The right part keeps the group's own effect
    const QRgb shown = image.pixel(InsideRectangleRight);
    switch (variant) {
    case Variant::Shadow:
    case Variant::Multiply:
        QVERIFY2(qGray(shown) < 30, qPrintable(u"shown: "_s + describe(shown)));
        break;
    case Variant::Opacity:
        QVERIFY2(qAbs(qGray(shown) - 127) < 20, qPrintable(u"half opacity: "_s + describe(shown)));
        break;
    }
    if (variant == Variant::Shadow) {
        const QRgb shadow = image.pixel(ShadowRight);
        QVERIFY2(isBlueTint(shadow), qPrintable(u"shadow: "_s + describe(shadow)));
    }
}

QTEST_MAIN(tst_GroupEffects)
#include "tst_groupeffects.moc"
