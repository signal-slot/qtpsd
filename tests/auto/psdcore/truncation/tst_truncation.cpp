// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdLayerInfo>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdParser>
#include <QtCore/QProcess>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

// Each case is parsed in a child process (this executable started with
// "--child <file>") so that a crash only fails the row that caused it.

static quint32 be32(const QByteArray &d, qint64 pos)
{
    if (pos < 0 || pos + 4 > d.size())
        return 0;
    return qFromBigEndian<quint32>(d.constData() + pos);
}

static void put32(QByteArray &d, qint64 pos, quint32 v)
{
    if (pos < 0 || pos + 4 > d.size())
        return;
    qToBigEndian(v, d.data() + pos);
}

struct Layout
{
    qint64 colorMode = 26;
    qint64 resources = 0;
    qint64 layerMask = 0;
    qint64 layerInfo = 0;
    qint64 firstRecord = 0;
    qint64 firstExtra = 0; // extra data length field of the first record
    qint64 channelData = 0;
    qint64 imageData = 0;
};

static Layout analyze(const QByteArray &d)
{
    Layout l;
    l.resources = l.colorMode + 4 + be32(d, l.colorMode);
    l.layerMask = l.resources + 4 + be32(d, l.resources);
    const quint32 lmLen = be32(d, l.layerMask);
    l.imageData = l.layerMask + 4 + lmLen;
    l.layerInfo = l.layerMask + 4;
    const quint32 liLen = be32(d, l.layerInfo);
    l.firstRecord = l.layerInfo + 4 + 2;
    if (liLen > 0 && d.size() > l.firstRecord + 18) {
        const int channels = qFromBigEndian<quint16>(d.constData() + l.firstRecord + 16);
        l.firstExtra = l.firstRecord + 18 + channels * 6 + 4 + 4; // blend sig + key
        l.firstExtra += 4; // opacity, clipping, flags, filler
    }
    // channel data: approximate as the middle of the second half of layer info
    l.channelData = l.layerInfo + 4 + liLen - qMin<quint32>(liLen / 3, 64);
    return l;
}

class tst_Truncation : public QObject
{
    Q_OBJECT
private slots:
    void parse_data();
    void parse();
};

static const char *const agPsd[] = {
    "read/nested/src.psd",       "read/section/src.psd",     "read/fill-opacity/src.psd",
    "read/layer-mask/src.psd",   "read/text-alternatives/src.psd", "read/blend-mode/src.psd",
    "read/effects/src.psd",      "read/groups/src.psd",      "read/layers/src.psd",
    "read/vector-layer/src.psd",
};

static const char *const psdTools[] = {
    "16bit5x5.psd", "1layer.psd", "2layers.psd", "group.psd", "mask.psd",
    "note.psd", "text.psd", "2layer_8ele_tblocks.psd", "vector-mask.psd", "layer_params.psd",
};

// Rows that still crash in code owned by other items:
// QPsdAbstractImage::readRLE() (called from the QPsdImageData constructor,
// qpsdimagedata.cpp / qpsdabstractimage.cpp) does Q_ASSERT(length == 0) /
// reads past the end when the RLE merged image data is cut off.
static const QSet<QString> knownImageDataCrashes = {
    "read/section/src.psd:trunc-last",
    "read/layer-mask/src.psd:trunc-last",
    "read/text-alternatives/src.psd:trunc-imagedata",
    "read/text-alternatives/src.psd:trunc-last",
    "read/blend-mode/src.psd:trunc-last",
    "read/effects/src.psd:trunc-last",
    "read/groups/src.psd:trunc-last",
    "read/layers/src.psd:trunc-last",
    "read/vector-layer/src.psd:trunc-imagedata",
    "read/vector-layer/src.psd:trunc-last",
    "1layer.psd:trunc-last",
    "2layers.psd:trunc-last",
    "group.psd:trunc-imagedata",
    "group.psd:trunc-last",
    "mask.psd:trunc-last",
    "note.psd:trunc-last",
    "text.psd:trunc-last",
    "layer_params.psd:trunc-last",
};

static QByteArray mutate(const QByteArray &src, const QString &kind)
{
    const Layout l = analyze(src);
    QByteArray d = src;
    if (kind == "trunc-header")
        return src.left(10);
    if (kind == "trunc-colormode")
        return src.left(l.colorMode + 2);
    if (kind == "trunc-resources")
        return src.left((l.resources + l.layerMask) / 2);
    if (kind == "trunc-layerrecords")
        return src.left(l.firstRecord + 30);
    if (kind == "trunc-channeldata")
        return src.left(l.channelData);
    if (kind == "trunc-imagedata")
        return src.left((l.imageData + src.size()) / 2);
    if (kind == "trunc-last")
        return src.left(src.size() - 1);
    if (kind == "corrupt-colormode")
        put32(d, l.colorMode, 0xFFFFFFFF);
    else if (kind == "corrupt-resources")
        put32(d, l.resources, 0xFFFFFFF0);
    else if (kind == "corrupt-layermask")
        put32(d, l.layerMask, 0xFFFFFFFF);
    else if (kind == "corrupt-layerinfo")
        put32(d, l.layerInfo, 0xFFFFFFFE);
    else if (kind == "corrupt-layercount") {
        if (l.firstRecord - 2 + 2 <= d.size()) {
            d[l.firstRecord - 2] = char(0x7F);
            d[l.firstRecord - 1] = char(0xFF);
        }
    } else if (kind == "corrupt-recordextra")
        put32(d, l.firstExtra, 0xFFFFFFFF);
    else if (kind == "corrupt-recordextra-small")
        put32(d, l.firstExtra, 3);
    return d;
}

static const QStringList kinds = {
    "trunc-header", "trunc-colormode", "trunc-resources", "trunc-layerrecords",
    "trunc-channeldata", "trunc-imagedata", "trunc-last",
    "corrupt-colormode", "corrupt-resources", "corrupt-layermask", "corrupt-layerinfo",
    "corrupt-layercount", "corrupt-recordextra", "corrupt-recordextra-small",
};

void tst_Truncation::parse_data()
{
    QTest::addColumn<QString>("path");
    QTest::addColumn<QString>("kind");

    const QString ag = QFINDTESTDATA("../../3rdparty/ag-psd/test/");
    const QString pt = QFINDTESTDATA("../../3rdparty/psd-tools/tests/psd_files/");
    QVERIFY2(!ag.isEmpty() && !pt.isEmpty(), "submodules not initialised");
    auto add = [](const QString &root, const char *rel) {
        const QString path = root + QLatin1String(rel);
        for (const QString &kind : kinds)
            QTest::newRow(qPrintable(QStringLiteral("%1:%2").arg(QLatin1String(rel), kind)))
                << path << kind;
    };
    for (const char *f : agPsd)
        add(ag, f);
    for (const char *f : psdTools)
        add(pt, f);
}

void tst_Truncation::parse()
{
    QFETCH(QString, path);
    QFETCH(QString, kind);

    QFile in(path);
    QVERIFY2(in.open(QIODevice::ReadOnly), qPrintable(path));
    const QByteArray src = in.readAll();
    QVERIFY(src.startsWith("8BPS"));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    // TRUNCATION_KEEP_DIR=<dir> keeps the generated files for debugging
    const QString keep = qEnvironmentVariable("TRUNCATION_KEEP_DIR");
    QString out = dir.filePath("case.psd");
    if (!keep.isEmpty())
        out = QStringLiteral("%1/%2").arg(keep, QString(QLatin1String(QTest::currentDataTag())).replace(u'/', u'_'));
    QFile f(out);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(mutate(src, kind));
    f.close();

    QProcess child;
    child.setProcessChannelMode(QProcess::MergedChannels);
    child.start(QCoreApplication::applicationFilePath(), { "--child", out });
    QVERIFY(child.waitForStarted());
    if (!child.waitForFinished(10000)) {
        child.kill();
        child.waitForFinished();
        QFAIL("child timed out (possible endless loop)");
    }
    if (knownImageDataCrashes.contains(QLatin1String(QTest::currentDataTag())))
        QEXPECT_FAIL("", "QPsdAbstractImage::readRLE (qpsdimagedata.cpp/qpsdabstractimage.cpp) asserts on truncated RLE image data", Abort);
    const bool ok = child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0;
    QVERIFY2(ok, qPrintable(QStringLiteral("child crashed or failed (status %1, code %2)\n%3")
                                .arg(child.exitStatus()).arg(child.exitCode())
                                .arg(QString::fromLocal8Bit(child.readAll().right(2000)))));
}

static int childMain(const QString &file)
{
    QPsdParser parser;
    parser.load(file);

    const auto header = parser.fileHeader();
    quint64 sink = header.width() + header.height();

    const auto layerInfo = parser.layerAndMaskInformation().layerInfo();
    const auto records = layerInfo.records();
    const auto channels = layerInfo.channelImageData();
    for (const auto &record : records) {
        sink += record.name().size() + record.rect().width();
        sink += record.additionalLayerInformation().size();
        const auto info = record.channelInfo();
        const auto data = record.imageData();
        for (const auto &ci : info)
            sink += data.channelData(ci.id()).size();
        sink += data.width() + data.height();
    }
    sink += channels.size();
    sink += parser.imageData().rawImageBytes().size();
    sink += parser.imageResources().imageResourceBlocks().size();
    return sink == quint64(-1) ? 2 : 0;
}

int main(int argc, char **argv)
{
    if (argc == 3 && QByteArray(argv[1]) == "--child") {
        QCoreApplication app(argc, argv);
        return childMain(QString::fromLocal8Bit(argv[2]));
    }
    QCoreApplication app(argc, argv);
    QTEST_SET_MAIN_SOURCE_PATH
    tst_Truncation tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "tst_truncation.moc"
