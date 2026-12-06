// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdParser>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtCore/QVariant>
#include <QtTest/QtTest>

// The channel mixer block ('mixr') holds a version (2 bytes) and the
// monochrome flag (2 bytes), then one 10 byte record per channel: the source
// percentages red, green and blue, an unused 2-byte field and the constant.
// RGB writes four records, a CMYK mixer five. Reading the flag before the
// version takes the version for the flag: every record shifts by two bytes and
// a plain RGB mixer comes out as a monochrome one, which renders grayscale.

namespace {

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

QByteArray be16(quint16 v)
{
    QByteArray b;
    put16(b, v);
    return b;
}

QByteArray zeros(int n)
{
    return QByteArray(n, '\0');
}

// One channel record: the source red, green and blue percentages, the unused
// field and the constant.
QByteArray channel(int red, int green, int blue, int unused, int constant)
{
    QByteArray b;
    put16(b, quint16(red));
    put16(b, quint16(green));
    put16(b, quint16(blue));
    put16(b, quint16(unused));
    put16(b, quint16(constant));
    return b;
}

// The identity mixer of an RGB document: one record per output channel.
QByteArray identityMixr()
{
    return be16(1) + be16(0)
           + channel(100, 0, 0, 0, 0)
           + channel(0, 100, 0, 0, 0)
           + channel(0, 0, 100, 0, 0)
           + channel(0, 0, 0, 100, 0);
}

// A minimal PSD whose single layer record carries the given 'mixr' payload, so
// that the plugin sees exactly those bytes as the block. declaredLength lets a
// row claim a block size the file does not have.
QByteArray buildPsd(const QByteArray &payload, quint32 declaredLength = 0)
{
    QByteArray psd("8BPS");
    put16(psd, 1);
    psd += zeros(6);
    put16(psd, 3);   // channels
    put32(psd, 1);   // height
    put32(psd, 1);   // width
    put16(psd, 8);   // depth
    put16(psd, 3);   // RGB
    put32(psd, 0);   // colour mode data
    put32(psd, 0);   // image resources

    QByteArray ali("8BIM");
    ali += "mixr";
    put32(ali, declaredLength ? declaredLength : quint32(payload.size()));
    ali += payload;

    QByteArray record;
    put32(record, 0); put32(record, 0); put32(record, 1); put32(record, 1); // rect
    put16(record, 0);                                                       // channels
    record += "8BIMnorm";
    record += QByteArray("\xff\x00\x08\x00", 4);                             // opacity, clip, flags, filler
    QByteArray extra;
    put32(extra, 0);                 // layer mask data
    put32(extra, 0);                 // blending ranges
    extra += QByteArray("\x01" "A\0\0", 4);
    extra += ali;
    put32(record, extra.size());
    record += extra;

    QByteArray layerInfo;
    put16(layerInfo, 1);
    layerInfo += record;
    if (layerInfo.size() % 2)
        layerInfo += '\0';

    QByteArray lm;
    put32(lm, layerInfo.size());
    lm += layerInfo;
    put32(lm, 0);                    // global layer mask info
    put32(psd, lm.size());
    psd += lm;

    put16(psd, 0);                   // raw image data
    psd += zeros(3);
    return psd;
}

QStringList *g_warnings = nullptr;
QtMessageHandler g_previous = nullptr;

void handler(QtMsgType type, const QMessageLogContext &context, const QString &msg)
{
    if (g_warnings && type >= QtWarningMsg)
        g_warnings->append(msg);
    else if (g_previous)
        g_previous(type, context, msg);
}

// Parses one minimal PSD and returns the 'mixr' map of its single layer.
QVariantMap parseMixr(const QByteArray &psdBytes, bool *ok = nullptr)
{
    if (ok)
        *ok = false;
    QTemporaryDir dir;
    if (!dir.isValid())
        return {};
    const QString path = dir.filePath(u"mixr.psd"_s);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return {};
    f.write(psdBytes);
    f.close();

    QPsdParser parser;
    parser.load(path);
    if (parser.layerAndMaskInformation().hasError())
        return {};
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    if (records.isEmpty())
        return {};
    const auto info = records.first().additionalLayerInformation();
    if (!info.contains("mixr"))
        return {};
    if (ok)
        *ok = true;
    return info.value("mixr").toMap();
}

void checkChannel(const QVariantMap &map, const char *key, int red, int green, int blue, int constant)
{
    const auto ch = map.value(QLatin1String(key)).toMap();
    QVERIFY2(!ch.isEmpty(), key);
    QCOMPARE(ch.value("red").toInt(), red);
    QCOMPARE(ch.value("green").toInt(), green);
    QCOMPARE(ch.value("blue").toInt(), blue);
    QCOMPARE(ch.value("constant").toInt(), constant);
}

void checkNoMixrWarning()
{
    for (const auto &warning : std::as_const(*g_warnings))
        QVERIFY2(!warning.contains("mixr"), qPrintable(warning));
}

}

class tst_MixrParse : public QObject
{
    Q_OBJECT
private slots:
    void init();
    void cleanup();

    void rgb_data();
    void rgb();
    void monochrome();
    void fiveChannels();
    void truncated_data();
    void truncated();
    void oversizeDeclaredLength();
    void corpus_data();
    void corpus();
};

void tst_MixrParse::init()
{
    g_previous = qInstallMessageHandler(handler);
    g_warnings = new QStringList;
}

void tst_MixrParse::cleanup()
{
    qInstallMessageHandler(g_previous);
    delete g_warnings;
    g_warnings = nullptr;
}

void tst_MixrParse::rgb_data()
{
    QTest::addColumn<QByteArray>("payload");
    QTest::newRow("identity") << identityMixr();
    QTest::newRow("custom") << (be16(1) + be16(0)
                                + channel(60, 40, 0, 0, 10)
                                + channel(-20, 120, 0, 0, 0)
                                + channel(0, 0, 100, 0, -5)
                                + channel(30, 59, 11, 0, 0));
    QTest::newRow("padded") << (identityMixr() + zeros(2));
    QTest::newRow("version-0") << (be16(0) + be16(0)
                                  + channel(50, 50, 0, 0, 0)
                                  + channel(0, 50, 50, 0, 0)
                                  + channel(0, 0, 50, 0, 0)
                                  + channel(0, 0, 0, 0, 0));
}

void tst_MixrParse::rgb()
{
    QFETCH(QByteArray, payload);

    const auto map = parseMixr(buildPsd(payload));
    QVERIFY2(!map.isEmpty(), "the mixr block did not reach a plugin");
    QCOMPARE(map.value("version").toInt(), int(quint16(qFromBigEndian<quint16>(payload.constData()))));
    // The flag is the second field, not the version: none of these rows is monochrome.
    QCOMPARE(map.value("monochrome").toBool(), false);

    // Every channel record of the block comes back in order.
    const auto records = payload.mid(4);
    static const char *keys[] = { "red", "green", "blue", "gray" };
    for (int i = 0; i < int(records.size()) / 10; ++i) {
        const auto raw = records.mid(i * 10, 10);
        const auto at = [&](int off) {
            return int(qFromBigEndian<qint16>(raw.constData() + off));
        };
        checkChannel(map, keys[i], at(0), at(2), at(4), at(8));
    }

    // The plugin consumed the block exactly.
    checkNoMixrWarning();
}

void tst_MixrParse::monochrome()
{
    // A monochrome conversion writes its single mixer first and zeroes after
    // it; the flag is not the version field.
    const auto map = parseMixr(buildPsd(be16(1) + be16(1) + channel(0, 100, 0, 0, 0) + zeros(30)));
    QVERIFY2(!map.isEmpty(), "the mixr block did not reach a plugin");
    QCOMPARE(map.value("version").toInt(), 1);
    QCOMPARE(map.value("monochrome").toBool(), true);
    checkChannel(map, "gray", 0, 100, 0, 0);
    QVERIFY(!map.contains("red"));
    checkNoMixrWarning();
}

void tst_MixrParse::fiveChannels()
{
    // A CMYK mixer writes five channel records; the block is still read exactly.
    const QByteArray payload = be16(1) + be16(0)
                               + channel(100, 0, 0, 0, 0)
                               + channel(0, 100, 0, 0, 0)
                               + channel(0, 0, 100, 0, 0)
                               + channel(0, 0, 0, 100, 7)
                               + channel(50, 50, 50, 0, 0);
    const auto map = parseMixr(buildPsd(payload));
    QVERIFY2(!map.isEmpty(), "the mixr block did not reach a plugin");
    QCOMPARE(map.value("monochrome").toBool(), false);
    checkChannel(map, "red", 100, 0, 0, 0);
    checkChannel(map, "gray", 0, 0, 0, 7);
    checkNoMixrWarning();
}

void tst_MixrParse::truncated_data()
{
    QTest::addColumn<QByteArray>("payload");
    QTest::newRow("empty") << QByteArray();
    QTest::newRow("header-only") << be16(1);
    QTest::newRow("three-bytes") << QByteArray(3, '\0');
    QTest::newRow("full-header") << (be16(1) + be16(0));
    QTest::newRow("partial-record") << (be16(1) + be16(0) + QByteArray(12, '\0'));
    QTest::newRow("odd-tail") << (be16(1) + be16(0) + channel(1, 2, 3, 4, 5) + QByteArray(3, '\0'));
}

void tst_MixrParse::truncated()
{
    QFETCH(QByteArray, payload);

    // Never reads past the block: a short block yields what it has, and no more.
    bool ok = false;
    const auto map = parseMixr(buildPsd(payload), &ok);
    QVERIFY2(ok, "the mixr block did not reach a plugin");
    if (payload.size() > 4) {
        QVERIFY(!map.isEmpty());
        QCOMPARE(map.value("version").toInt(), 1);
        QCOMPARE(map.value("monochrome").toBool(), false);
    }
    checkNoMixrWarning();
}

void tst_MixrParse::oversizeDeclaredLength()
{
    // A crafted block declares almost 4 GiB while the file is tiny. Nothing may
    // be sized from the declared length: the plugin skips the block and reports
    // it, instead of reading hundreds of millions of records past the end.
    const auto map = parseMixr(buildPsd(identityMixr(), 0xFFFFFFF0));
    QVERIFY2(map.isEmpty(), "the plugin must not trust an oversize block length");
    bool reported = false;
    for (const auto &warning : std::as_const(*g_warnings))
        reported |= warning.contains("mixr");
    QVERIFY2(reported, "the skipped block is not reported");
}

void tst_MixrParse::corpus_data()
{
    QTest::addColumn<QString>("psd");
    // Both files carry one 44 byte block: version 1, no monochrome flag and an
    // identity mixer, as the bytes at the 'mixr' key of the file spell it out.
    QTest::newRow("channel-mixer") << QString(PSD_TOOLS_ROOT "/layers/channel-mixer.psd");
    QTest::newRow("fill_adjustments") << QString(PSD_TOOLS_ROOT "/fill_adjustments.psd");
}

void tst_MixrParse::corpus()
{
    QFETCH(QString, psd);
    QVERIFY2(QFile::exists(psd), qPrintable(psd + u" missing (submodule not initialised?)"));

    g_warnings->clear();
    QPsdParser parser;
    parser.load(psd);
    QVERIFY2(!parser.layerAndMaskInformation().hasError(),
             qPrintable(parser.layerAndMaskInformation().errorString()));

    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    QVERIFY2(!records.isEmpty(), "no layer record parsed");

    int found = 0;
    for (const auto &record : records) {
        const auto info = record.additionalLayerInformation();
        if (!info.contains("mixr"))
            continue;
        ++found;

        const auto map = info.value("mixr").toMap();
        QCOMPARE(map.value("version").toInt(), 1);
        QCOMPARE(map.value("monochrome").toBool(), false);
        checkChannel(map, "red", 100, 0, 0, 0);
        checkChannel(map, "green", 0, 100, 0, 0);
        checkChannel(map, "blue", 0, 0, 100, 0);
        checkChannel(map, "gray", 0, 0, 0, 0);

        // The block that follows the channel mixer still parses, so the layer
        // record did not lose its position in the additional layer information.
        const auto order = record.aliKeyOrder();
        const int at = order.indexOf("mixr");
        QVERIFY2(at >= 0 && at + 1 < order.size(), "the channel mixer is the last block");
        QVERIFY(info.contains(order.at(at + 1)));
    }
    QVERIFY2(found > 0, "no layer record carries a 'mixr' block");
    checkNoMixrWarning();
}

QTEST_MAIN(tst_MixrParse)
#include "tst_mixrparse.moc"