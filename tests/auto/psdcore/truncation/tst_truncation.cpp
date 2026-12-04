// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// QPsdParser must survive truncated and corrupt input: no crash, no assert,
// no hang, and the objects it built must stay consistent. Corpus files are
// cut at many offsets and a few hand-made files carry absurd lengths/counts.

#include <QtPsdCore/QPsdParser>
#include <QtCore/QBuffer>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QSet>
#include <QtCore/QTemporaryDir>
#include <QtCore/QtEndian>
#include <QtTest/QtTest>

#include <cstdio>
#include <cstdlib>

using namespace Qt::StringLiterals;

namespace {

// One parse of a damaged file may take this long at most.
constexpr qint64 ParseTimeLimitMs = 5000;

struct Parsed
{
    QPsdFileHeader header;
    QPsdColorModeData colorModeData;
    QPsdImageResources imageResources;
    QPsdLayerAndMaskInformation layerAndMaskInformation;
    QPsdImageData imageData;
    bool hasImageData = false;
};

// The sequence of QPsdParser::load(), on a QBuffer.
Parsed parseBuffer(const QByteArray &bytes)
{
    Parsed p;
    QBuffer buffer;
    buffer.setData(bytes);
    if (!buffer.open(QIODevice::ReadOnly))
        return p;

    // Like QPsdParser::load(): a closed device means "stop", and a section
    // is not started at the end of the input.
    const auto stop = [&buffer]() {
        if (!buffer.isOpen())
            return true;
        if (buffer.atEnd()) {
            qWarning("input ends at a section boundary");
            return true;
        }
        return false;
    };

    p.header = QPsdFileHeader(&buffer);
    if (stop())
        return p;
    p.colorModeData = QPsdColorModeData(&buffer);
    if (stop())
        return p;
    p.imageResources = QPsdImageResources(&buffer);
    if (stop())
        return p;
    p.layerAndMaskInformation = QPsdLayerAndMaskInformation(&buffer);
    if (!buffer.isOpen())
        return p;
    p.layerAndMaskInformation.setFileHeader(p.header);
    if (buffer.size() - buffer.pos() < 2) {
        qWarning("input ends before the image data");
        return p;
    }
    p.imageData = QPsdImageData(p.header, &buffer);
    p.hasImageData = true;
    return p;
}

// Walks over everything the parser built. Returns an empty string when the
// objects are consistent, a description of the problem otherwise.
QString checkConsistency(const QPsdFileHeader &header, const QPsdImageResources &imageResources,
                         const QPsdLayerAndMaskInformation &layerAndMaskInformation, qsizetype inputSize)
{
    if (header.hasError() && (header.width() != 0 || header.height() != 0 || header.channels() != 0))
        return u"a refused file header must stay empty"_s;

    qsizetype total = 0;
    const auto blocks = imageResources.imageResourceBlocks();
    for (const auto &block : blocks)
        total += block.data().size() + block.name().size();
    if (total > inputSize)
        return u"image resources hold %1 bytes, the input has %2"_s.arg(total).arg(inputSize);

    const QPsdLayerInfo layerInfo = layerAndMaskInformation.layerInfo();
    const auto records = layerInfo.records();
    const auto channelImageData = layerInfo.channelImageData();
    if (records.size() != channelImageData.size())
        return u"%1 layer records but %2 channel image data"_s.arg(records.size()).arg(channelImageData.size());
    for (const auto &record : records) {
        if (record.hasError())
            return u"layer info kept the broken record %1"_s.arg(QString::fromLatin1(record.name()));
        qsizetype size = record.name().size();
        const auto info = record.additionalLayerInformation();
        if (info.size() != record.aliKeyOrder().size() && info.size() > record.aliKeyOrder().size())
            return u"additional layer information without key order"_s;
        const auto channelInfo = record.channelInfo();
        for (const auto &channel : channelInfo)
            size += channel.length();
        Q_UNUSED(size);
        const QPsdChannelImageData imageData = record.imageData();
        for (const auto &channel : channelInfo) {
            if (imageData.channelData(channel.id()).size() > qsizetype(1) << 30)
                return u"absurd channel data size"_s;
        }
    }
    if (layerAndMaskInformation.globalLayerMaskInfo().length() > quint64(inputSize))
        return u"global layer mask info is longer than the input"_s;
    if (layerAndMaskInformation.globalLayerMaskInfo().rawData().size() > inputSize)
        return u"global layer mask info holds more data than the input"_s;
    return {};
}

QString checkConsistency(const Parsed &p, qsizetype inputSize)
{
    return checkConsistency(p.header, p.imageResources, p.layerAndMaskInformation, inputSize);
}

// Damaged input makes the parser warn, thousands of times over a sweep. The
// warnings are counted instead of logged; a fatal message is shown.
int warningCount = 0;
QtMessageHandler previousHandler = nullptr;

void quietHandler(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    if (type == QtFatalMsg) {
        fprintf(stderr, "FATAL: %s\n", qPrintable(message));
        if (previousHandler)
            previousHandler(type, context, message);
        return;
    }
    if (type == QtWarningMsg || type == QtCriticalMsg)
        ++warningCount;
}

class Quiet
{
public:
    Quiet() { warningCount = 0; previousHandler = qInstallMessageHandler(quietHandler); }
    ~Quiet() { qInstallMessageHandler(previousHandler); previousHandler = nullptr; }
};

// Offsets at which the sections of a PSD/PSB start and end, read with plain
// arithmetic so that the layout does not depend on the code under test.
struct Layout
{
    bool psb = false;
    QList<qint64> boundaries;
    qint64 imageDataStart = -1;
};

quint64 beAt(const QByteArray &bytes, qint64 offset, int size)
{
    if (offset < 0 || offset + size > bytes.size())
        return 0;
    quint64 v = 0;
    for (int i = 0; i < size; ++i)
        v = (v << 8) | quint8(bytes.at(offset + i));
    return v;
}

Layout layoutOf(const QByteArray &bytes)
{
    Layout l;
    l.psb = beAt(bytes, 4, 2) == 2;
    const int lengthSize = l.psb ? 8 : 4;
    qint64 pos = 26;
    l.boundaries << 0 << 4 << 6 << 12 << 14 << 22 << 26;
    // Color mode data
    pos += 4 + qint64(beAt(bytes, pos, 4));
    l.boundaries << pos;
    // Image resources, block by block
    const qint64 resourcesEnd = pos + 4 + qint64(beAt(bytes, pos, 4));
    pos += 4;
    l.boundaries << pos;
    while (pos + 12 <= resourcesEnd && pos + 12 <= bytes.size()) {
        qint64 p = pos + 6;
        const int nameLength = quint8(bytes.at(p));
        p += 1 + nameLength + ((1 + nameLength) % 2);
        const qint64 dataLength = qint64(beAt(bytes, p, 4));
        l.boundaries << p << p + 4;
        pos = p + 4 + dataLength + (dataLength % 2);
        l.boundaries << pos;
    }
    pos = resourcesEnd;
    l.boundaries << pos;
    // Layer and mask information
    const qint64 layerAndMaskEnd = pos + lengthSize + qint64(beAt(bytes, pos, lengthSize));
    pos += lengthSize;
    l.boundaries << pos;
    const qint64 layerInfoEnd = pos + lengthSize + qint64(beAt(bytes, pos, lengthSize));
    pos += lengthSize;
    l.boundaries << pos << pos + 2 << pos + 2 + 16 << pos + 2 + 18 << layerInfoEnd << layerInfoEnd + 4;
    l.boundaries << layerAndMaskEnd << layerAndMaskEnd + 2;
    l.imageDataStart = layerAndMaskEnd;
    l.boundaries << bytes.size();
    return l;
}

QList<qint64> offsetsFor(const QByteArray &bytes, const Layout &layout, int stride)
{
    QSet<qint64> set;
    for (qint64 boundary : layout.boundaries) {
        for (qint64 delta = -3; delta <= 3; ++delta)
            set.insert(boundary + delta);
    }
    // Every length of the fixed part and of the first records, then a stride.
    for (qint64 offset = 0; offset < qMin<qint64>(bytes.size(), 256); ++offset)
        set.insert(offset);
    for (qint64 offset = 0; offset < bytes.size(); offset += stride)
        set.insert(offset);
    // Cuts inside the image data section are left out: decoding it belongs
    // to QPsdImageData/QPsdAbstractImage, which this test does not cover. The
    // section needs 2 bytes to be started at all.
    QList<qint64> offsets;
    for (qint64 offset : std::as_const(set)) {
        if (offset >= 0 && offset < layout.imageDataStart + 2)
            offsets.append(offset);
    }
    std::sort(offsets.begin(), offsets.end());
    return offsets;
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

// --- hand-made files ---------------------------------------------------

void put16(QByteArray &b, quint16 v)
{
    char t[2];
    qToBigEndian(v, t);
    b.append(t, 2);
}

void put32(QByteArray &b, quint32 v)
{
    char t[4];
    qToBigEndian(v, t);
    b.append(t, 4);
}

void put64(QByteArray &b, quint64 v)
{
    char t[8];
    qToBigEndian(v, t);
    b.append(t, 8);
}

QByteArray fileHeader(quint16 version = 1, quint16 channels = 3, quint32 height = 2, quint32 width = 2,
                      quint16 depth = 8, quint16 colorMode = 3)
{
    QByteArray b = "8BPS";
    put16(b, version);
    b.append(QByteArray(6, '\0'));
    put16(b, channels);
    put32(b, height);
    put32(b, width);
    put16(b, depth);
    put16(b, colorMode);
    return b;
}

// Raw image data of the 2x2 RGB document made by fileHeader().
QByteArray imageData()
{
    QByteArray b;
    put16(b, 0);
    b.append(QByteArray(2 * 2 * 3, '\x7f'));
    return b;
}

// A layer record of a 1x1 layer with one raw channel; the caller may damage
// the channel count, the channel length and the extra data length.
QByteArray layerRecord(quint16 channels = 1, quint32 channelLength = 3, quint32 extraLength = 12)
{
    QByteArray b;
    put32(b, 0); put32(b, 0); put32(b, 1); put32(b, 1); // rectangle
    put16(b, channels);
    if (channels == 1) {
        put16(b, 0);
        put32(b, channelLength);
    }
    b.append("8BIMnorm");
    b.append(char(255)); // opacity
    b.append(char(0)); // clipping
    b.append(char(0)); // flags
    b.append(char(0)); // filler
    put32(b, extraLength);
    put32(b, 0); // layer mask data
    put32(b, 0); // layer blending ranges
    b.append("\x01L\0\0", 4); // name, padded to 4
    return b;
}

QByteArray channelData()
{
    QByteArray b;
    put16(b, 0); // raw
    b.append('\x7f');
    return b;
}

// layerInfo is the content after the layer info length, tail what follows
// the layer info inside the section.
QByteArray document(const QByteArray &layerInfo, const QByteArray &tail = QByteArray(4, '\0'))
{
    QByteArray b = fileHeader();
    put32(b, 0); // color mode data
    put32(b, 0); // image resources
    put32(b, 4 + layerInfo.size() + tail.size());
    put32(b, layerInfo.size());
    b.append(layerInfo);
    b.append(tail);
    b.append(imageData());
    return b;
}

QByteArray oneLayer()
{
    QByteArray layerInfo;
    put16(layerInfo, 1);
    layerInfo.append(layerRecord());
    layerInfo.append(channelData());
    layerInfo.append('\0'); // even length
    return layerInfo;
}

} // namespace

class tst_Truncation : public QObject
{
    Q_OBJECT
private slots:
    void validHandMade();
    void truncated_data();
    void truncated();
    void truncatedFile_data();
    void truncatedFile();
    void corrupt_data();
    void corrupt();
};

// The hand-made document is valid: it must parse completely and silently,
// so that the corrupt variants below differ from it only by the damage.
void tst_Truncation::validHandMade()
{
    QTest::failOnWarning();
    const QByteArray bytes = document(oneLayer());
    const Parsed p = parseBuffer(bytes);
    QVERIFY2(!p.header.hasError(), qPrintable(p.header.errorString()));
    QCOMPARE(p.header.width(), 2u);
    QCOMPARE(p.header.height(), 2u);
    QVERIFY(!p.layerAndMaskInformation.hasError());
    const auto records = p.layerAndMaskInformation.layerInfo().records();
    QCOMPARE(records.size(), 1);
    QCOMPARE(records.first().name(), QByteArray("L"));
    QCOMPARE(records.first().imageData().channelData(QPsdChannelInfo::Red), QByteArray("\x7f"));
    QVERIFY(p.hasImageData);
    QCOMPARE(p.imageData.imageData().size(), 12);
    QCOMPARE(checkConsistency(p, bytes.size()), QString());
}

static void addCorpusRows()
{
    QTest::addColumn<QString>("path");
    QTest::addColumn<int>("stride");

    const struct {
        const char *name;
        const char *path;
        int stride;
    } files[] = {
        // a small flat file: every offset
        { "ag-psd/fill-opacity", "../../3rdparty/ag-psd/test/read/fill-opacity/src.psd", 1 },
        // files with layers
        { "ag-psd/layer-offsets", "../../3rdparty/ag-psd/test/write/layer-offsets/expected.psd", 5 },
        { "ag-psd/write-text", "../../3rdparty/ag-psd/test/write/write-text/expected.psd", 3 },
        { "psd-tools/layer_comps", "../../3rdparty/psd-tools/tests/psd_files/layer_comps.psd", 61 },
        // large document format
        { "psd-tools/1layer.psb", "../../3rdparty/psd-tools/tests/psd_files/1layer.psb", 7 },
        { "psd-zoo/blank.psb", "../../3rdparty/psd-zoo/psb/blank.psb", 11 },
    };
    for (const auto &file : files)
        QTest::newRow(file.name) << QFINDTESTDATA(file.path) << file.stride;
}

void tst_Truncation::truncated_data()
{
    addCorpusRows();
}

void tst_Truncation::truncated()
{
    QFETCH(QString, path);
    QFETCH(int, stride);
    if (path.isEmpty())
        QSKIP("corpus file not found (submodule not initialised)");
    const QByteArray bytes = readFile(path);
    QVERIFY(bytes.size() > 26);

    const Layout layout = layoutOf(bytes);
    QVERIFY2(layout.imageDataStart > 26 && layout.imageDataStart < bytes.size(), "unexpected layout");

    qsizetype fullRecords = 0;
    {
        Quiet quiet;
        const Parsed full = parseBuffer(bytes);
        QVERIFY(!full.header.hasError());
        QVERIFY(full.hasImageData);
        QCOMPARE(checkConsistency(full, bytes.size()), QString());
        fullRecords = full.layerAndMaskInformation.layerInfo().records().size();
    }

    const QList<qint64> offsets = offsetsFor(bytes, layout, stride);
    int warned = 0;
    qsizetype previousRecords = 0;
    for (qint64 offset : offsets) {
        const QByteArray cut = bytes.left(offset);
        QElapsedTimer timer;
        timer.start();
        Quiet quiet;
        const Parsed p = parseBuffer(cut);
        const qint64 elapsed = timer.elapsed();
        const QString problem = checkConsistency(p, cut.size());
        const qsizetype records = p.layerAndMaskInformation.layerInfo().records().size();
        const bool gotWarning = warningCount > 0;
        if (gotWarning)
            ++warned;
        QVERIFY2(elapsed < ParseTimeLimitMs, qPrintable(u"cut at %1 took %2 ms"_s.arg(offset).arg(elapsed)));
        QVERIFY2(problem.isEmpty(), qPrintable(u"cut at %1: %2"_s.arg(offset).arg(problem)));
        // Less input never yields more layers, and never more than the file has.
        QVERIFY2(records <= fullRecords, qPrintable(u"cut at %1: %2 records of %3"_s.arg(offset).arg(records).arg(fullRecords)));
        QVERIFY2(records >= previousRecords, qPrintable(u"cut at %1: %2 records after %3"_s.arg(offset).arg(records).arg(previousRecords)));
        previousRecords = records;
        if (offset < 26) {
            QVERIFY2(p.header.hasError(), qPrintable(u"cut at %1: header accepted"_s.arg(offset)));
            QVERIFY2(gotWarning, qPrintable(u"cut at %1: no warning"_s.arg(offset)));
        }
        // Every cut is reported, and the image data is never started.
        QVERIFY2(gotWarning, qPrintable(u"cut at %1: no warning"_s.arg(offset)));
        QVERIFY2(!p.hasImageData, qPrintable(u"cut at %1: image data read"_s.arg(offset)));
        // Everything before the image data is there: all layers must be read.
        if (offset >= layout.imageDataStart)
            QVERIFY2(records == fullRecords, qPrintable(u"cut at %1: %2 records of %3"_s.arg(offset).arg(records).arg(fullRecords)));
    }
    QVERIFY(warned > 0);
    QVERIFY(offsets.size() > 100);
}

void tst_Truncation::truncatedFile_data()
{
    addCorpusRows();
}

// The same through QPsdParser::load(), at the section boundaries.
void tst_Truncation::truncatedFile()
{
    QFETCH(QString, path);
    if (path.isEmpty())
        QSKIP("corpus file not found (submodule not initialised)");
    const QByteArray bytes = readFile(path);
    QVERIFY(bytes.size() > 26);
    const Layout layout = layoutOf(bytes);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString cutPath = dir.filePath(u"cut."_s + (layout.psb ? u"psb"_s : u"psd"_s));

    QSet<qint64> offsets;
    for (qint64 boundary : layout.boundaries) {
        for (qint64 delta = -1; delta <= 1; ++delta) {
            // not inside the image data section, see offsetsFor()
            if (boundary + delta >= 0 && boundary + delta < layout.imageDataStart + 2)
                offsets.insert(boundary + delta);
        }
    }
    for (qint64 offset : std::as_const(offsets)) {
        {
            QFile file(cutPath);
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QCOMPARE(file.write(bytes.constData(), offset), offset);
        }
        QElapsedTimer timer;
        timer.start();
        Quiet quiet;
        QPsdParser parser;
        parser.load(cutPath);
        const qint64 elapsed = timer.elapsed();
        QVERIFY2(elapsed < ParseTimeLimitMs, qPrintable(u"cut at %1 took %2 ms"_s.arg(offset).arg(elapsed)));
        const QString problem = checkConsistency(parser.fileHeader(), parser.imageResources(),
                                                 parser.layerAndMaskInformation(), offset);
        QVERIFY2(problem.isEmpty(), qPrintable(u"cut at %1: %2"_s.arg(offset).arg(problem)));
        QVERIFY2(warningCount > 0, qPrintable(u"cut at %1: no warning"_s.arg(offset)));
        QVERIFY2(parser.imageData().imageData().isEmpty(), qPrintable(u"cut at %1: image data read"_s.arg(offset)));
        if (offset < 26) {
            QCOMPARE(parser.fileHeader().width(), 0u);
            QCOMPARE(parser.fileHeader().height(), 0u);
        } else {
            QCOMPARE(parser.fileHeader().width(), quint32(beAt(bytes, 18, 4)));
            QCOMPARE(parser.fileHeader().height(), quint32(beAt(bytes, 14, 4)));
        }
    }
}

void tst_Truncation::corrupt_data()
{
    QTest::addColumn<QByteArray>("bytes");
    QTest::addColumn<bool>("headerAccepted");
    QTest::addColumn<int>("records");

    const quint32 huge = 0xFFFFFFFFu;

    // File header fields that would size absurd buffers
    QTest::newRow("header: 65535 channels") << fileHeader(1, 0xFFFF) + QByteArray(64, '\0') << false << 0;
    QTest::newRow("header: 0 channels") << fileHeader(1, 0) + QByteArray(64, '\0') << false << 0;
    QTest::newRow("header: huge height") << fileHeader(1, 3, huge, 2) + QByteArray(64, '\0') << false << 0;
    QTest::newRow("header: huge width") << fileHeader(1, 3, 2, huge) + QByteArray(64, '\0') << false << 0;
    QTest::newRow("header: psd wider than 30000") << fileHeader(1, 3, 2, 30001) + QByteArray(64, '\0') << false << 0;
    QTest::newRow("header: depth 7") << fileHeader(1, 3, 2, 2, 7) + QByteArray(64, '\0') << false << 0;
    QTest::newRow("header: color mode 99") << fileHeader(1, 3, 2, 2, 8, 99) + QByteArray(64, '\0') << false << 0;
    QTest::newRow("header: version 3") << fileHeader(3) + QByteArray(64, '\0') << false << 0;
    QTest::newRow("header: bad signature") << QByteArray("8BPX") + fileHeader().mid(4) + QByteArray(64, '\0') << false << 0;

    // Image resources
    {
        QByteArray b = fileHeader();
        put32(b, 0);
        put32(b, huge); // section length
        QTest::newRow("resources: huge section, nothing in it") << b << true << 0;
        b.append(QByteArray(9, '\0'));
        QTest::newRow("resources: huge section, zeros") << b << true << 0;
    }
    {
        QByteArray b = fileHeader();
        put32(b, 0);
        put32(b, huge);
        b.append("8BIM");
        put16(b, 1005);
        put16(b, 0); // name
        put32(b, 0xFFFFFFF0u); // data length
        b.append(QByteArray(32, '\0'));
        QTest::newRow("resources: huge block") << b << true << 0;
    }
    {
        QByteArray b = fileHeader();
        put32(b, 0);
        put32(b, 12);
        b.append("8BIM");
        put16(b, 1005);
        b.append(char(255)); // name length beyond the data
        QTest::newRow("resources: name beyond the end") << b << true << 0;
    }

    // Layer and mask information
    {
        QByteArray b = fileHeader();
        put32(b, 0);
        put32(b, 0);
        put32(b, huge); // section length
        QTest::newRow("layers: huge section, nothing in it") << b << true << 0;
        put32(b, huge); // layer info length
        QTest::newRow("layers: huge layer info, nothing in it") << b << true << 0;
        QByteArray c = b;
        put16(c, 0x7FFF); // layer count
        QTest::newRow("layers: 32767 layers, no records") << c << true << 0;
        c = b;
        put16(c, 0x8000); // -32768
        QTest::newRow("layers: -32768 layers, no records") << c << true << 0;
        c = b;
        put16(c, 0x7FFF);
        c.append(QByteArray(1024, '\0'));
        QTest::newRow("layers: 32767 layers, zeros") << c << true << 0;
        c = b;
        put16(c, 0x7FFF);
        c.append(QByteArray(1024, '\xff'));
        QTest::newRow("layers: 32767 layers, 0xff") << c << true << 0;
    }
    {
        QByteArray b = fileHeader(2); // PSB: 8 byte lengths
        put32(b, 0);
        put32(b, 0);
        put64(b, Q_UINT64_C(0xFFFFFFFFFFFFFFFF));
        QTest::newRow("layers: psb section of 2^64-1 bytes") << b << true << 0;
        put64(b, Q_UINT64_C(0x7FFFFFFFFFFFFFFF));
        put16(b, 2);
        QTest::newRow("layers: psb layer info of 2^63-1 bytes") << b << true << 0;
    }
    {
        QByteArray layerInfo;
        put16(layerInfo, 1);
        layerInfo.append(layerRecord(0xFFFF));
        QTest::newRow("record: 65535 channels") << document(layerInfo) << true << 0;
    }
    {
        QByteArray layerInfo;
        put16(layerInfo, 1);
        layerInfo.append(layerRecord(1, 3, huge));
        layerInfo.append(channelData());
        QTest::newRow("record: huge extra data") << document(layerInfo) << true << 0;
    }
    {
        QByteArray layerInfo;
        put16(layerInfo, 2);
        layerInfo.append(layerRecord());
        layerInfo.append(layerRecord(1, 3, huge));
        QTest::newRow("record: second one has huge extra data") << document(layerInfo) << true << 1;
    }
    {
        QByteArray layerInfo;
        put16(layerInfo, 1);
        layerInfo.append(layerRecord(1, huge));
        layerInfo.append(channelData());
        QTest::newRow("channel: huge length") << document(layerInfo) << true << 1;
    }
    {
        QByteArray layerInfo;
        put16(layerInfo, 1);
        layerInfo.append(layerRecord(1, 0));
        layerInfo.append(channelData());
        QTest::newRow("channel: zero length") << document(layerInfo) << true << 1;
    }
    {
        QByteArray layerInfo;
        put16(layerInfo, 300); // more layers than there are records
        layerInfo.append(layerRecord());
        layerInfo.append(channelData());
        QTest::newRow("layers: 300 layers, one record") << document(layerInfo) << true << 1;
    }
    {
        QByteArray tail;
        put32(tail, huge); // global layer mask info length
        QTest::newRow("global mask: huge length") << document(oneLayer(), tail) << true << 1;
        tail.append(QByteArray(5, '\0'));
        QTest::newRow("global mask: huge length, 5 bytes") << document(oneLayer(), tail) << true << 1;
    }
    {
        QByteArray tail;
        put32(tail, 0); // global layer mask info
        tail.append("8BIMPatt");
        put32(tail, huge);
        tail.append(QByteArray(8, '\0'));
        QTest::newRow("additional info: huge length") << document(oneLayer(), tail) << true << 1;
    }
    {
        QByteArray tail;
        put32(tail, 0); // global layer mask info
        tail.append(QByteArray(24, '\x55')); // no signature
        QTest::newRow("additional info: no signature") << document(oneLayer(), tail) << true << 1;
    }
}

void tst_Truncation::corrupt()
{
    QFETCH(QByteArray, bytes);
    QFETCH(bool, headerAccepted);
    QFETCH(int, records);

    QElapsedTimer timer;
    timer.start();
    Quiet quiet;
    const Parsed p = parseBuffer(bytes);
    const qint64 elapsed = timer.elapsed();
    const int warnings = warningCount;
    QVERIFY2(elapsed < ParseTimeLimitMs, qPrintable(u"took %1 ms"_s.arg(elapsed)));
    QVERIFY2(warnings > 0, "corrupt input must be reported");
    QCOMPARE(!p.header.hasError(), headerAccepted);
    if (!headerAccepted) {
        QCOMPARE(p.header.width(), 0u);
        QCOMPARE(p.header.height(), 0u);
        QCOMPARE(p.header.channels(), quint16(0));
        QVERIFY(p.imageResources.imageResourceBlocks().isEmpty());
        QVERIFY(!p.hasImageData);
    }
    QCOMPARE(checkConsistency(p, bytes.size()), QString());
    const QPsdLayerInfo layerInfo = p.layerAndMaskInformation.layerInfo();
    QCOMPARE(layerInfo.records().size(), records);
    QCOMPARE(layerInfo.channelImageData().size(), records);
    for (const auto &record : layerInfo.records())
        QCOMPARE(record.name(), QByteArray("L"));
}

QTEST_MAIN(tst_Truncation)
#include "tst_truncation.moc"
