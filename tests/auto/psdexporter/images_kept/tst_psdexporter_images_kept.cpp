// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Owner policy (2026-12-23): image layers and linked images are kept by the
// Images exporter (inventory entry I1). This test writes small PSDs with
// QPsdWriter (no third-party PSD file or output is used) and checks that
//  (a) every plain pixel layer is written as a PNG whose pixels equal the
//      layer's channel pixels,
//  (b) text and shape layers produce no file,
//  (c) a placed layer (SoLd + lnk2 embedded linked file) without gradient is
//      written byte-for-byte as its raw linked data,
//  (d) nothing is reported as unsupported for these layers.
// Gradient overlays are covered by images_policy, not here.

#include "policyfixtures.h"

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QBuffer>
#include <QtCore/QDir>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;
namespace PF = PolicyFixtures;

namespace {

const QRect PatternRect(10, 20, 64, 48);
const QRect PatternRect2(100, 90, 32, 32);

// Deterministic non-uniform opaque pixel of a pattern layer
QRgb patternPixel(int x, int y, int seed)
{
    return qRgb((x * 4 + seed) & 0xff, (y * 5 + seed * 3) & 0xff, (x + y + seed * 7) & 0xff);
}

PF::detail::Layer patternLayer(const QByteArray &name, const QRect &rect, int seed, quint32 id)
{
    PF::detail::Layer layer = PF::detail::makeLayer(name, rect, Qt::black, { { "lyid", PF::detail::layerId(id) } });
    const int n = rect.width() * rect.height();
    QByteArray r(n, 0), g(n, 0), b(n, 0);
    for (int y = 0; y < rect.height(); ++y) {
        for (int x = 0; x < rect.width(); ++x) {
            const QRgb p = patternPixel(x, y, seed);
            r[y * rect.width() + x] = char(qRed(p));
            g[y * rect.width() + x] = char(qGreen(p));
            b[y * rect.width() + x] = char(qBlue(p));
        }
    }
    layer.channels.setChannelData(QPsdChannelInfo::Red, r);
    layer.channels.setChannelData(QPsdChannelInfo::Green, g);
    layer.channels.setChannelData(QPsdChannelInfo::Blue, b);
    return layer;
}

QImage patternImage(const QRect &rect, int seed)
{
    QImage img(rect.size(), QImage::Format_ARGB32);
    for (int y = 0; y < rect.height(); ++y)
        for (int x = 0; x < rect.width(); ++x)
            img.setPixel(x, y, patternPixel(x, y, seed) | 0xff000000u);
    return img;
}

QByteArray u32be(quint32 v) { return PF::detail::u32(v); }
QByteArray u64be(quint64 v) { return u32be(quint32(v >> 32)) + u32be(quint32(v)); }
QByteArray unicode(const QString &s)
{
    QByteArray out = u32be(quint32(s.size() + 1));
    for (const QChar c : s)
        out += PF::detail::u16(c.unicode());
    return out + PF::detail::u16(0);
}

// lnk2 payload with one embedded file (liFD, version 1)
QByteArray linkedLayerBlock(const QByteArray &uniqueId, const QString &fileName, const QByteArray &data)
{
    QByteArray body = "liFD"_ba;
    body += u32be(1);
    body += char(uniqueId.size()) + uniqueId;
    body += unicode(fileName);
    body += "PNG "_ba + "8BIM"_ba;
    body += u64be(data.size());
    body += char(0); // no file open descriptor
    body += data;
    QByteArray out = u64be(body.size()) + body;
    out += QByteArray((4 - out.size() % 4) % 4, '\0');
    return out;
}

// SoLd payload: only the unique id is needed to link the file
QByteArray placedLayerBlock(const QByteArray &uniqueId)
{
    QBuffer io;
    io.open(QIODevice::WriteOnly);
    io.write("soLD", 4);
    io.write(u32be(4));
    io.write(u32be(16));
    PF::detail::descriptor("null", { { "Idnt", QString::fromLatin1(uniqueId) } }).write(&io);
    return io.data();
}

QString writePsd(const QString &dir, const QString &fileName, const QList<PF::detail::Layer> &layers,
                 const QHash<QByteArray, QVariant> &topLevel = {})
{
    QList<QPsdLayerRecord> records;
    QList<QPsdChannelImageData> channels;
    for (const auto &layer : layers) {
        records.append(layer.record);
        channels.append(layer.channels);
    }
    QPsdLayerInfo layerInfo;
    layerInfo.setRecords(records);
    layerInfo.setChannelImageData(channels);
    layerInfo.setHasMergedAlpha(false);
    QPsdLayerAndMaskInformation info;
    info.setLayerInfo(layerInfo);
    info.setAdditionalLayerInformation(topLevel);

    QPsdWriter writer;
    writer.setFileHeader(PF::detail::header());
    writer.setColorModeData(QPsdColorModeData());
    writer.setImageResources(QPsdImageResources());
    writer.setLayerAndMaskInformation(info);
    writer.setImageData(PF::detail::mergedImage());
    writer.setUseRawBytes(false);
    const QString path = QDir(dir).filePath(fileName);
    return writer.write(path) ? path : QString();
}

QStringList filesOf(const QString &dir)
{
    QStringList files;
    QDirIterator it(dir, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        files.append(QDir(dir).relativeFilePath(it.next()));
    files.sort();
    return files;
}

// Exports with the Images plugin; the unsupported report must stay absent
bool exportImages(const QString &psd, const QString &out)
{
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(psd);
    auto *exporter = QPsdExporterPlugin::plugin("images");
    if (!exporter)
        return false;
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    return exporter->exportTo(&model, out, config);
}

void verifyNoReport(const QString &out)
{
    QVERIFY(!QFileInfo::exists(QDir(out).filePath(QPsdExporterPlugin::unsupportedReportFileName())));
}

} // namespace

class tst_PsdExporterImagesKept : public QObject
{
    Q_OBJECT
private slots:
    void pixelLayersWritten();
    void textAndShapeWriteNothing_data();
    void textAndShapeWriteNothing();
    void linkedImageWrittenRaw();
};

void tst_PsdExporterImagesKept::pixelLayersWritten()
{
    QTemporaryDir src, out;
    QVERIFY(src.isValid() && out.isValid());
    const QString psd = writePsd(src.path(), u"pixels.psd"_s,
                                 { patternLayer("Pixel A", PatternRect, 3, 1),
                                   patternLayer("Pixel B", PatternRect2, 41, 2) });
    QVERIFY(!psd.isEmpty());

    QTest::failOnWarning(QRegularExpression(u"not supported and was omitted"_s));
    QVERIFY(exportImages(psd, out.path()));
    QCOMPARE(filesOf(out.path()), (QStringList{ u"Pixel A.png"_s, u"Pixel B.png"_s }));

    const QImage a(out.filePath(u"Pixel A.png"_s));
    const QImage b(out.filePath(u"Pixel B.png"_s));
    QVERIFY(!a.isNull() && !b.isNull());
    QCOMPARE(a.convertToFormat(QImage::Format_ARGB32), patternImage(PatternRect, 3));
    QCOMPARE(b.convertToFormat(QImage::Format_ARGB32), patternImage(PatternRect2, 41));
    verifyNoReport(out.path());
}

void tst_PsdExporterImagesKept::textAndShapeWriteNothing_data()
{
    QTest::addColumn<QString>("kind");
    QTest::newRow("text") << u"text"_s;
    QTest::newRow("shape") << u"shape"_s;
}

void tst_PsdExporterImagesKept::textAndShapeWriteNothing()
{
    QFETCH(QString, kind);
    QTemporaryDir src, out;
    QVERIFY(src.isValid() && out.isValid());
    QString error;
    const QString psd = kind == u"text"_s ? PF::writeTextStroke(src.path(), &error)
                                           : PF::writeEffectsShape(src.path(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    QTest::failOnWarning(QRegularExpression(u"not supported and was omitted"_s));
    QVERIFY(exportImages(psd, out.path()));
    // Only the ordinary pixel layer is written; the feature layer is not
    const QString pixelName = QString::fromLatin1(PF::PixelLayerName) + u".png"_s;
    QCOMPARE(filesOf(out.path()), QStringList{ pixelName });
    const QImage img(out.filePath(pixelName));
    QVERIFY(!img.isNull());
    QCOMPARE(img.size(), QSize(PF::CanvasWidth, PF::CanvasHeight));
    QCOMPARE(img.pixelColor(100, 100), PF::PixelLayerColor);
    verifyNoReport(out.path());
}

void tst_PsdExporterImagesKept::linkedImageWrittenRaw()
{
    QTemporaryDir src, out;
    QVERIFY(src.isValid() && out.isValid());

    // The linked file is an arbitrary PNG; the layer's own pixels differ from it
    // so that a re-encoded or re-rendered output cannot pass by accident.
    QByteArray linked;
    {
        QBuffer buf(&linked);
        buf.open(QIODevice::WriteOnly);
        QVERIFY(patternImage(QRect(0, 0, 40, 30), 99).save(&buf, "PNG"));
    }
    const QByteArray uid = "11111111-2222-3333-4444-555555555555"_ba;

    PF::detail::Layer placed = patternLayer("Placed", PatternRect, 17, 1);
    auto ali = placed.record.additionalLayerInformation();
    ali.insert("SoLd", placedLayerBlock(uid));
    placed.record.setAdditionalLayerInformation(ali);

    const QString psd = writePsd(src.path(), u"linked.psd"_s, { placed },
                                 { { "lnk2", linkedLayerBlock(uid, u"photo.png"_s, linked) } });
    QVERIFY(!psd.isEmpty());

    QTest::failOnWarning(QRegularExpression(u"not supported and was omitted"_s));
    QVERIFY(exportImages(psd, out.path()));
    const QStringList files = filesOf(out.path());
    QCOMPARE(files, QStringList{ u"photo.png"_s });
    QFile f(out.filePath(files.first()));
    QVERIFY(f.open(QIODevice::ReadOnly));
    QCOMPARE(f.readAll(), linked);
    verifyNoReport(out.path());
}

QTEST_MAIN(tst_PsdExporterImagesKept)
#include "tst_psdexporter_images_kept.moc"
