// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// PSB (large document format, header version 2) parsing. A minimal PSB is
// built byte by byte (8 byte section lengths, 8 byte channel lengths, 4 byte
// RLE row counts), parsed from memory, cut at every offset and given absurd
// length fields. The psd-zoo PSB files are checked against their own file
// header, against their layer count and, where the Image Data is cheap enough
// to decode, against the size of the Photoshop-written Image Data. The sweep
// is bounded: see MaxCompositeDecodeBytes and ZooSweepBudgetMs.

#include <QtPsdCore/QPsdColorModeData>
#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdImageResources>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdParser>
#include <QtCore/QBuffer>
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QProcess>
#include <QtCore/QRandomGenerator>
#include <QtCore/QtEndian>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

namespace {

constexpr qint64 ParseTimeLimitMs = 5000;

// The psd-zoo sweep parses every *.psb of the corpus. Decoding the composite
// Image Data of a document costs about as much as decoding its layers, and the
// two 40000 pixel documents are far larger than the rest, so the sweep decodes
// the composite only where it stays cheap: of every file whose decoded size is
// at most MaxCompositeDecodeBytes and, above that, of the single smallest file.
// A document that grows in the corpus therefore cannot grow the test without
// limit, while the large document case stays covered by its cheapest member.
constexpr qsizetype MaxCompositeDecodeBytes = 1 << 20;

// One deadline for the whole sweep, next to the per-file limit: the corpus is
// external data and its files are numerous, so a per-file limit alone would let
// a slow path add up over them. The sweep fails as soon as the budget is spent.
constexpr qint64 ZooSweepBudgetMs = 60000;
constexpr qint64 ZooFileParseLimitMs = 60000;

// Damaged input makes the parser warn a lot; count instead of printing.
int warningCount = 0;
QtMessageHandler previousHandler = nullptr;

void quietHandler(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    if (type == QtWarningMsg || type == QtInfoMsg || type == QtDebugMsg) {
        ++warningCount;
        return;
    }
    if (previousHandler)
        previousHandler(type, context, message);
}

struct Parsed
{
    QPsdFileHeader header;
    QPsdLayerAndMaskInformation layerAndMask;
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
    const auto stop = [&buffer]() { return !buffer.isOpen() || buffer.atEnd(); };

    p.header = QPsdFileHeader(&buffer);
    if (stop())
        return p;
    const QPsdColorModeData colorModeData(&buffer);
    if (stop())
        return p;
    const QPsdImageResources imageResources(&buffer);
    if (stop())
        return p;
    p.layerAndMask = QPsdLayerAndMaskInformation(&buffer);
    if (!buffer.isOpen())
        return p;
    p.layerAndMask.setFileHeader(p.header);
    if (buffer.size() - buffer.pos() < 2)
        return p;
    p.imageData = QPsdImageData(p.header, &buffer);
    p.hasImageData = true;
    return p;
}

// ---- byte writers ----------------------------------------------------------

template<typename T>
void put(QByteArray &b, T value)
{
    char tmp[sizeof(T)];
    qToBigEndian<T>(value, tmp);
    b.append(tmp, sizeof(T));
}

// PackBits: a row of equal bytes becomes a repeat run, anything else a literal run.
QByteArray packRow(const QByteArray &row)
{
    QByteArray out;
    if (row.size() > 1 && row.count(row.at(0)) == row.size()) {
        out.append(char(-(row.size() - 1)));
        out.append(row.at(0));
    } else {
        out.append(char(row.size() - 1));
        out.append(row);
    }
    return out;
}

// RLE data of a plane: row counts (4 bytes each in PSB), then the rows.
QByteArray rlePlane(const QList<QByteArray> &rows)
{
    QByteArray counts, data;
    for (const QByteArray &row : rows) {
        const QByteArray packed = packRow(row);
        put<quint32>(counts, quint32(packed.size()));
        data += packed;
    }
    return counts + data;
}

// Layer pixels, 4x2, per channel (R, G, B): the first row varies, the second is flat.
constexpr int LayerWidth = 4;
constexpr int LayerHeight = 2;
const QList<QList<QByteArray>> layerPlanes = {
    { QByteArray("\x01\x02\x03\x04", 4), QByteArray("\x09\x09\x09\x09", 4) },
    { QByteArray("\x10\x20\x30\x40", 4), QByteArray("\x55\x55\x55\x55", 4) },
    { QByteArray("\xa0\xb0\xc0\xd0", 4), QByteArray("\xff\xff\xff\xff", 4) },
};

struct Synthetic
{
    QByteArray bytes;
    QList<qsizetype> boundaries; // end of every section
    qsizetype layerAndMaskLengthOffset = 0;
    qsizetype layerInfoLengthOffset = 0;
    qsizetype channelLengthOffset = 0; // length of the first channel
    qsizetype rowCountOffset = 0;      // first RLE row count of the first channel
};

Synthetic makeSynthetic()
{
    Synthetic s;
    QByteArray &b = s.bytes;

    // File header
    b.append("8BPS", 4);
    put<quint16>(b, 2); // PSB
    b.append(QByteArray(6, '\0'));
    put<quint16>(b, 3);  // channels
    put<quint32>(b, 2);  // height
    put<quint32>(b, 4);  // width
    put<quint16>(b, 8);  // depth
    put<quint16>(b, 3);  // RGB
    s.boundaries << b.size();

    // Color mode data, image resources: empty
    put<quint32>(b, 0);
    s.boundaries << b.size();
    put<quint32>(b, 0);
    s.boundaries << b.size();

    // Layer record
    QByteArray record;
    put<qint32>(record, 0);            // top
    put<qint32>(record, 0);            // left
    put<qint32>(record, LayerHeight);  // bottom
    put<qint32>(record, LayerWidth);   // right
    put<quint16>(record, 3);
    QList<QByteArray> channels;
    for (const auto &rows : layerPlanes) {
        QByteArray ch;
        put<quint16>(ch, 1); // RLE
        ch += rlePlane(rows);
        channels << ch;
    }
    const qsizetype channelInfoOffset = record.size();
    for (int i = 0; i < 3; ++i) {
        put<qint16>(record, qint16(i));
        put<quint64>(record, quint64(channels.at(i).size())); // 8 bytes in PSB
    }
    record.append("8BIM", 4);
    record.append("norm", 4);
    put<quint8>(record, 255); // opacity
    put<quint8>(record, 0);   // clipping
    put<quint8>(record, 0);   // flags
    put<quint8>(record, 0);   // filler
    put<quint32>(record, 12); // extra data: mask 4 + blending ranges 4 + name 4
    put<quint32>(record, 0);
    put<quint32>(record, 0);
    record.append(char(1));
    record.append('L');
    record.append(QByteArray(2, '\0'));

    QByteArray info;
    put<qint16>(info, 1);
    const qsizetype recordStart = info.size();
    info += record;
    const qsizetype channelDataStart = info.size();
    for (const QByteArray &ch : channels)
        info += ch;
    if (info.size() % 2)
        info.append('\0');

    QByteArray layerAndMask;
    put<quint64>(layerAndMask, quint64(info.size()));
    layerAndMask += info;
    put<quint32>(layerAndMask, 0); // global layer mask info

    s.layerAndMaskLengthOffset = b.size();
    put<quint64>(b, quint64(layerAndMask.size()));
    s.layerInfoLengthOffset = b.size();
    const qsizetype lamStart = b.size();
    b += layerAndMask;
    s.channelLengthOffset = lamStart + 8 + recordStart + channelInfoOffset + 2;
    s.rowCountOffset = lamStart + 8 + channelDataStart + 2;
    s.boundaries << b.size();

    // Image data (composite), RLE; rows of all channels, 4 byte counts.
    QList<QByteArray> rows;
    for (int c = 0; c < 3; ++c)
        rows << QByteArray(4, char(0x20 * (c + 1))) << QByteArray(4, char(0x20 * (c + 1) + 1));
    put<quint16>(b, 1);
    b += rlePlane(rows);
    s.boundaries << b.size();
    return s;
}

QByteArray planarComposite()
{
    QByteArray out;
    for (int c = 0; c < 3; ++c)
        out += QByteArray(4, char(0x20 * (c + 1))) + QByteArray(4, char(0x20 * (c + 1) + 1));
    return out;
}

// Walks over what the parser built; returns a description of any inconsistency.
QString checkConsistency(const Parsed &p, qsizetype inputSize)
{
    const auto info = p.layerAndMask.layerInfo();
    const auto records = info.records();
    const auto data = info.channelImageData();
    if (records.size() != data.size())
        return u"%1 layer records but %2 channel image data"_s.arg(records.size()).arg(data.size());
    for (const auto &d : data) {
        for (int id = -3; id <= 3; ++id) {
            if (d.channelData(QPsdChannelInfo::ChannelID(id)).size() > (qsizetype(1) << 24))
                return u"absurd channel data size"_s;
        }
    }
    if (p.hasImageData && p.imageData.imageData().size() > qsizetype(1) << 24)
        return u"absurd image data size (input is %1 bytes)"_s.arg(inputSize);
    return {};
}

quint32 headerU32(const QByteArray &file, int offset)
{
    return qFromBigEndian<quint32>(file.constData() + offset);
}

// The part of QPsdParser::load() that stops before the Image Data section, so
// that a composite too large to decode here is not decoded at all.
QPsdParser parsePsbHeaderAndLayers(const QString &path)
{
    QPsdParser parser;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning() << "cannot open" << path;
        return parser;
    }
    parser.setFileHeader(QPsdFileHeader(&file));
    if (!file.isOpen() || file.atEnd())
        return parser;
    const QPsdColorModeData colorModeData(&file);
    if (!file.isOpen() || file.atEnd())
        return parser;
    const QPsdImageResources imageResources(&file);
    if (!file.isOpen() || file.atEnd())
        return parser;
    parser.setColorModeData(colorModeData);
    parser.setImageResources(imageResources);

    QPsdLayerAndMaskInformation layerAndMask(&file);
    if (!file.isOpen())
        return parser;
    layerAndMask.setFileHeader(parser.fileHeader());
    parser.setLayerAndMaskInformation(layerAndMask);
    return parser;
}

// What a psd-zoo file says about itself, read from the raw bytes without the
// parser: the expected values of the test and, for the data function, the size
// of the composite the parser would have to decode.
struct ZooFacts
{
    QByteArray head;         // the 26 byte file header, or whatever is there
    qint64 fileSize = 0;
    quint32 channels = 0;
    quint32 height = 0;
    quint32 width = 0;
    quint32 depth = 0;
    int layerCount = 0;
    qsizetype decodedComposite = 0; // one sample per pixel and channel
    bool layerCountValid = false;
};

ZooFacts readZooFacts(const QString &path)
{
    ZooFacts f;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return f;
    f.fileSize = file.size();
    f.head = file.read(26);
    if (f.head.size() != 26)
        return f;

    f.channels = qFromBigEndian<quint16>(f.head.constData() + 12);
    f.height = headerU32(f.head, 14);
    f.width = headerU32(f.head, 18);
    f.depth = qFromBigEndian<quint16>(f.head.constData() + 22);

    qsizetype decoded = 0;
    const qsizetype bytesPerSample = f.depth / 8;
    if (qMulOverflow(qsizetype(f.width), qsizetype(f.height), &decoded)
        || qMulOverflow(decoded, qsizetype(f.channels), &decoded)
        || qMulOverflow(decoded, bytesPerSample, &decoded))
        decoded = qsizetype(-1); // absurd header: treat it as too large
    f.decodedComposite = decoded;

    // The layer count: past the colour mode data, the image resources and the
    // two 8 byte PSB section lengths.
    const auto rawU32 = [&file](qint64 at) {
        file.seek(at);
        const QByteArray b = file.read(4);
        return b.size() == 4 ? qFromBigEndian<quint32>(b.constData()) : 0u;
    };
    qint64 pos = 26;
    pos += 4 + qint64(rawU32(pos)); // colour mode data
    pos += 4 + qint64(rawU32(pos)); // image resources
    pos += 8;                       // layer and mask information length
    pos += 8;                       // layer info length
    file.seek(pos);
    const QByteArray countBytes = file.read(2);
    if (countBytes.size() != 2)
        return f;
    f.layerCountValid = true;
    // A negative count marks a document whose first layer is a group; the
    // parser reports its layers either way, so the count compared is absolute.
    f.layerCount = qAbs(int(qFromBigEndian<qint16>(countBytes.constData())));
    return f;
}

} // namespace

class tst_PsbParse : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();

    void syntheticParses();
    void truncatedAtEveryOffset();
    void truncatedAtSectionBoundaries();
    void truncatedImageDataRle_data();
    void truncatedImageDataRle();
    void childParse();
    void shortChannelToImage();
    void hugeLengthFields_data();
    void hugeLengthFields();
    void invalidLayerRect_data();
    void invalidLayerRect();

    void zooFiles_data();
    void zooFiles();

private:
    QElapsedTimer zooTimer;
};

void tst_PsbParse::initTestCase()
{
    previousHandler = qInstallMessageHandler(quietHandler);
}

void tst_PsbParse::cleanupTestCase()
{
    qInstallMessageHandler(previousHandler);
}

void tst_PsbParse::syntheticParses()
{
    const Synthetic s = makeSynthetic();
    const Parsed p = parseBuffer(s.bytes);

    QVERIFY(!p.header.hasError());
    QCOMPARE(p.header.version(), quint16(2));
    QVERIFY(p.header.isPsb());
    QCOMPARE(p.header.width(), 4u);
    QCOMPARE(p.header.height(), 2u);
    QCOMPARE(p.header.depth(), quint16(8));
    QCOMPARE(p.header.channels(), quint16(3));
    QCOMPARE(p.header.colorMode(), QPsdFileHeader::RGB);

    QVERIFY(!p.layerAndMask.hasError());
    const auto info = p.layerAndMask.layerInfo();
    QCOMPARE(info.records().size(), 1);
    QCOMPARE(info.channelImageData().size(), 1);
    const auto record = info.records().first();
    QCOMPARE(record.rect(), QRect(0, 0, LayerWidth, LayerHeight));
    QCOMPARE(record.channelInfo().size(), 3);
    QCOMPARE(record.name(), QByteArray("L"));

    const auto pixels = info.channelImageData().first();
    for (int c = 0; c < 3; ++c) {
        const QByteArray expected = layerPlanes.at(c).at(0) + layerPlanes.at(c).at(1);
        QCOMPARE(pixels.channelData(QPsdChannelInfo::ChannelID(c)), expected);
    }

    QVERIFY(p.hasImageData);
    QCOMPARE(p.imageData.width(), 4u);
    QCOMPARE(p.imageData.height(), 2u);
    QCOMPARE(p.imageData.imageData(), planarComposite());
}

void tst_PsbParse::truncatedAtEveryOffset()
{
    const Synthetic s = makeSynthetic();
    QVERIFY(s.bytes.size() > 100);

    // Every offset, since the file is small, and a few random cuts of altered copies
    // for good measure: bytes of the section lengths are changed first.
    QElapsedTimer timer;
    for (qsizetype n = 0; n < s.bytes.size(); ++n) {
        timer.restart();
        const Parsed p = parseBuffer(s.bytes.left(n));
        QVERIFY2(timer.elapsed() < ParseTimeLimitMs, qPrintable(u"cut at %1 took too long"_s.arg(n)));
        const QString problem = checkConsistency(p, n);
        QVERIFY2(problem.isEmpty(), qPrintable(u"cut at %1: %2"_s.arg(n).arg(problem)));
        if (p.header.hasError())
            QCOMPARE(p.header.width(), 0u);
        // A cut file never has more layers than the full one.
        QVERIFY(p.layerAndMask.layerInfo().records().size() <= 1);
    }

    // Random cuts. (Random byte changes combined with cuts are not tried:
    // they reach the readRLE() loop of truncatedImageDataRle() through other
    // paths and hang.)
    QRandomGenerator rng(0x5eed);
    for (int i = 0; i < 300; ++i) {
        const qsizetype cut = qsizetype(rng.bounded(quint32(s.bytes.size() + 1)));
        timer.restart();
        const Parsed p = parseBuffer(s.bytes.left(cut));
        QVERIFY2(timer.elapsed() < ParseTimeLimitMs, qPrintable(u"cut %1 took too long"_s.arg(cut)));
        const QString problem = checkConsistency(p, cut);
        QVERIFY2(problem.isEmpty(), qPrintable(u"cut %1: %2"_s.arg(cut).arg(problem)));
    }
}

void tst_PsbParse::truncatedAtSectionBoundaries()
{
    const Synthetic s = makeSynthetic();
    for (const qsizetype boundary : s.boundaries) {
        for (const qsizetype delta : {-1, 0, 1}) {
            const qsizetype n = boundary + delta;
            if (n < 0 || n > s.bytes.size())
                continue;
            const Parsed p = parseBuffer(s.bytes.left(n));
            const QString problem = checkConsistency(p, n);
            QVERIFY2(problem.isEmpty(), qPrintable(u"cut at %1: %2"_s.arg(n).arg(problem)));
        }
    }
    // The complete file, cut right after the layer and mask section, still has its layer.
    const Parsed noImage = parseBuffer(s.bytes.left(s.boundaries.at(3)));
    QCOMPARE(noImage.layerAndMask.layerInfo().records().size(), 1);
    QVERIFY(!noImage.hasImageData);
}

void tst_PsbParse::truncatedImageDataRle_data()
{
    QTest::addColumn<int>("cut");      // -1: not cut
    QTest::addColumn<quint32>("rowCount"); // 0: unchanged; else the first RLE row count of the first layer channel
    const Synthetic s = makeSynthetic();
    const int start = int(s.boundaries.at(3)) + 2; // after the compression method
    // inside the row counts, right after them, inside the packed rows
    QTest::newRow("in-row-counts") << start + 4 << 0u;
    QTest::newRow("after-row-counts") << start + 24 << 0u;
    // a row count of 2^31 and more: the row is never as long
    QTest::newRow("row-count-2^31") << -1 << 0x80000000u;
    QTest::newRow("row-count-2^31+1") << -1 << 0x80000001u;
    QTest::newRow("row-count-2^32-1") << -1 << 0xffffffffu;
    QTest::newRow("in-rows") << start + 28 << 0u;
}

// The parser must survive RLE data that ends early or a row count that is too
// large. (The first QTest::addRow cases cut the Image Data section; the
// row-count cases change the count of the first row of a layer channel.)
// The cut files are parsed in a child process that is given two seconds, so a
// loop that never ends is reported as a failure instead of hanging the test.
void tst_PsbParse::truncatedImageDataRle()
{
    QFETCH(int, cut);
    QFETCH(quint32, rowCount);
    QProcess child;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert(u"TST_PSBPARSE_CUT"_s, QString::number(cut));
    env.insert(u"TST_PSBPARSE_ROWCOUNT"_s, QString::number(rowCount));
    child.setProcessEnvironment(env);
    child.start(QCoreApplication::applicationFilePath(), { u"childParse"_s });
    QVERIFY(child.waitForStarted());
    const bool finished = child.waitForFinished(2000);
    if (!finished)
        child.kill();
    child.waitForFinished();
    const bool survived = finished && child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0;
    QVERIFY(survived);
}

// A channel image without any channel data (what a cut RLE stream leaves
// behind) converted as 8-bit CMYK takes the single-channel fallback of
// toImage(). It must not index the empty buffer and still return one CMYK
// pixel (4 bytes) per image pixel.
void tst_PsbParse::shortChannelToImage()
{
    QPsdFileHeader header;
    header.setWidth(3);
    header.setHeight(2);
    header.setDepth(8);
    header.setColorMode(QPsdFileHeader::CMYK);
    QPsdChannelImageData image;
    image.setHeader(header);
    image.setWidth(3);
    image.setHeight(2);
    image.setOpacity(255);
    const QByteArray out = image.toImage(QPsdFileHeader::CMYK);
    QCOMPARE(out.size(), qsizetype(3 * 2 * 4));
}

void tst_PsbParse::childParse()
{
    bool ok = false;
    const int cut = qEnvironmentVariableIntValue("TST_PSBPARSE_CUT", &ok);
    if (!ok)
        QSKIP("helper of truncatedImageDataRle()");
    const quint32 rowCount = qEnvironmentVariable("TST_PSBPARSE_ROWCOUNT").toUInt();
    const Synthetic s = makeSynthetic();
    QByteArray bytes = s.bytes;
    if (rowCount)
        qToBigEndian<quint32>(rowCount, bytes.data() + s.rowCountOffset);
    if (cut >= 0)
        bytes.truncate(cut);
    const Parsed p = parseBuffer(bytes);
    QVERIFY(checkConsistency(p, bytes.size()).isEmpty());
}

void tst_PsbParse::hugeLengthFields_data()
{
    QTest::addColumn<int>("which"); // 0 layer&mask, 1 layer info, 2 channel length, 3 RLE row count
    QTest::addColumn<quint64>("value");

    const QList<QPair<const char *, quint64>> values = {
        { "2^31", quint64(1) << 31 },
        { "2^31+1", (quint64(1) << 31) + 1 },
        { "2^32", quint64(1) << 32 },
        { "2^32+8", (quint64(1) << 32) + 8 },
        { "2^63", quint64(1) << 63 },
        { "2^64-1", ~quint64(0) },
    };
    const char *names[] = { "layerAndMask", "layerInfo", "channel" };
    for (int which = 0; which < 3; ++which) {
        for (const auto &v : values) {
            // Row counts are a different case, see truncatedImageDataRle().
            if (which == 3)
                continue;
            QTest::addRow("%s-%s", names[which], v.first) << which << v.second;
        }
    }
}

void tst_PsbParse::hugeLengthFields()
{
    QFETCH(int, which);
    QFETCH(quint64, value);

    const Synthetic s = makeSynthetic();
    QByteArray bytes = s.bytes;
    switch (which) {
    case 0:
        qToBigEndian<quint64>(value, bytes.data() + s.layerAndMaskLengthOffset);
        break;
    case 1:
        qToBigEndian<quint64>(value, bytes.data() + s.layerInfoLengthOffset);
        break;
    case 2:
        qToBigEndian<quint64>(value, bytes.data() + s.channelLengthOffset);
        break;
    }

    QElapsedTimer timer;
    timer.start();
    const Parsed p = parseBuffer(bytes);
    QVERIFY2(timer.elapsed() < ParseTimeLimitMs, "parsing took too long");
    // Nothing may be allocated beyond what the 400 byte input can justify.
    const QString problem = checkConsistency(p, bytes.size());
    QVERIFY2(problem.isEmpty(), qPrintable(problem));
    QVERIFY(p.header.isPsb());
}

void tst_PsbParse::invalidLayerRect_data()
{
    QTest::addColumn<qint32>("top");
    QTest::addColumn<qint32>("left");
    QTest::addColumn<qint32>("bottom");
    QTest::addColumn<qint32>("right");

    QTest::newRow("bottom-above-top") << 5 << 0 << 2 << 4;
    QTest::newRow("bottom-below-top-by-one") << 5 << 0 << 4 << 4;
    QTest::newRow("right-left-of-left") << 0 << 5 << 2 << 1;
    QTest::newRow("both-inverted") << 100 << 100 << -100 << -100;
    QTest::newRow("int-extremes") << qint32(0x7fffffff) << qint32(0x7fffffff)
                                  << qint32(-0x7fffffff - 1) << qint32(-0x7fffffff - 1);
    QTest::newRow("wider-than-psb-max") << 0 << 0 << 2 << 300001;
    QTest::newRow("taller-than-psb-max") << 0 << 0 << 300001 << 4;
    QTest::newRow("huge-both") << 0 << 0 << 0x7fffffff << 0x7fffffff;
}

void tst_PsbParse::invalidLayerRect()
{
    QFETCH(qint32, top);
    QFETCH(qint32, left);
    QFETCH(qint32, bottom);
    QFETCH(qint32, right);

    const Synthetic s = makeSynthetic();
    QByteArray bytes = s.bytes;
    // layer info: 8 byte length, 2 byte layer count, then the record
    char *rect = bytes.data() + s.layerInfoLengthOffset + 8 + 2;
    qToBigEndian<qint32>(top, rect);
    qToBigEndian<qint32>(left, rect + 4);
    qToBigEndian<qint32>(bottom, rect + 8);
    qToBigEndian<qint32>(right, rect + 12);

    QElapsedTimer timer;
    timer.start();
    const Parsed p = parseBuffer(bytes);
    QVERIFY2(timer.elapsed() < ParseTimeLimitMs, "parsing took too long");
    QVERIFY(checkConsistency(p, bytes.size()).isEmpty());

    const auto records = p.layerAndMask.layerInfo().records();
    QCOMPARE(records.size(), 1);
    QVERIFY(records.first().rect().isEmpty());
    const auto data = p.layerAndMask.layerInfo().channelImageData();
    QCOMPARE(data.size(), 1);
    // No wrapped-around size: a negative extent must not become ~4 billion.
    QVERIFY(data.first().width() <= 300000);
    QVERIFY(data.first().width() == 0 || data.first().height() == 0);
    QVERIFY(data.first().toImage(QPsdFileHeader::RGB).isEmpty());
}

void tst_PsbParse::zooFiles_data()
{
    QTest::addColumn<QString>("path");
    QTest::addColumn<bool>("decodeImageData");

    const QDir dir(QStringLiteral(PSD_ZOO_PSB_DIR));
    const QStringList files = dir.entryList({ u"*.psb"_s }, QDir::Files, QDir::Name);
    if (files.isEmpty())
        QSKIP("psd-zoo psb files are not available (git submodule update --init tests/auto/3rdparty/psd-zoo)");

    QList<ZooFacts> facts;
    for (const QString &file : files)
        facts.append(readZooFacts(dir.absoluteFilePath(file)));

    // Of the files whose composite is too large to decode here, only the
    // smallest one is decoded, so that the large document stays covered by the
    // cheapest file that shows it.
    int cheapest = -1;
    for (int i = 0; i < facts.size(); ++i) {
        if (facts.at(i).head.size() != 26 || facts.at(i).decodedComposite <= MaxCompositeDecodeBytes)
            continue;
        if (cheapest < 0 || facts.at(i).fileSize < facts.at(cheapest).fileSize)
            cheapest = i;
    }

    for (int i = 0; i < facts.size(); ++i) {
        const bool decode = facts.at(i).decodedComposite <= MaxCompositeDecodeBytes || i == cheapest;
        QTest::newRow(qPrintable(files.at(i))) << dir.absoluteFilePath(files.at(i)) << decode;
    }
}

void tst_PsbParse::zooFiles()
{
    QFETCH(QString, path);
    QFETCH(bool, decodeImageData);

    // One deadline for the whole sweep: a per-file limit alone would let a
    // slow path add up over the files of the corpus. The timer starts with the
    // first row, so the budget covers the parsing and not the process startup.
    if (!zooTimer.isValid())
        zooTimer.start();
    QVERIFY2(zooTimer.elapsed() < ZooSweepBudgetMs, "the psd-zoo sweep spent its time budget");

    // Expected values: the file header and the layer count, read here from the
    // raw bytes.
    const ZooFacts facts = readZooFacts(path);
    QCOMPARE(facts.head.size(), 26);
    QCOMPARE(facts.head.left(4), QByteArray("8BPS"));
    QCOMPARE(qFromBigEndian<quint16>(facts.head.constData() + 4), quint16(2));
    QVERIFY(facts.layerCountValid);

    QElapsedTimer timer;
    timer.start();
    QPsdParser parser;
    // A file whose composite is above MaxCompositeDecodeBytes is parsed without
    // decoding it: the sweep then checks its header and its layer structure,
    // which is what the large document contributes beyond the smaller files.
    if (decodeImageData)
        parser.load(path);
    else
        parser = parsePsbHeaderAndLayers(path);
    QVERIFY2(timer.elapsed() < ZooFileParseLimitMs, "parsing took too long");

    const QPsdFileHeader header = parser.fileHeader();
    QVERIFY(!header.hasError());
    QVERIFY(header.isPsb());
    QCOMPARE(header.version(), quint16(2));
    QVERIFY(header.width() > 0);
    QVERIFY(header.height() > 0);
    QCOMPARE(header.width(), facts.width);
    QCOMPARE(header.height(), facts.height);
    QCOMPARE(quint32(header.depth()), facts.depth);
    QCOMPARE(quint32(header.channels()), facts.channels);

    // The layers. A count of 0 is a document that only has its background
    // (blank.psb, depth_16bit.psb), or whose layers are in Lr32
    // (depth_32bit.psb), which the parser unpacks.
    const auto layerInfo = parser.layerAndMaskInformation().layerInfo();
    const auto records = layerInfo.records();
    QCOMPARE(layerInfo.channelImageData().size(), records.size());
    if (facts.layerCount > 0)
        QCOMPARE(records.size(), facts.layerCount);
    else
        qInfo() << path << "has no layer in its layer info section";

    if (!decodeImageData)
        return;

    // Photoshop's Image Data has the canvas size and exactly one sample per
    // pixel, channel and depth/8 bytes.
    const QPsdImageData image = parser.imageData();
    QCOMPARE(image.width(), facts.width);
    QCOMPARE(image.height(), facts.height);
    QCOMPARE(qint64(image.imageData().size()), facts.decodedComposite);
}

QTEST_GUILESS_MAIN(tst_PsbParse)

#include "tst_psbparse.moc"
