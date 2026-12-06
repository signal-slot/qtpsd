// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdTypeToolObjectSetting>
#include <QtPsdCore/QPsdUnitFloat>
#include <QtCore/QBuffer>
#include <QtTest/QtTest>

class tst_QPsdTypeTool : public QObject
{
    Q_OBJECT
private slots:
    void corpus_data();
    void corpus();
    void rectIsFloat();
    void rotatedBounds();
};

static QList<QPsdTypeToolObjectSetting> typeTools(const QString &path)
{
    QPsdParser parser;
    parser.load(path);
    QList<QPsdTypeToolObjectSetting> ret;
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    for (const auto &record : records) {
        const auto v = record.additionalLayerInformation().value("TySh");
        if (v.isValid())
            ret.append(v.value<QPsdTypeToolObjectSetting>());
    }
    return ret;
}

void tst_QPsdTypeTool::corpus_data()
{
    QTest::addColumn<QString>("path");

    const QString ag = QFINDTESTDATA("../../3rdparty/ag-psd/test/");
    const QString tools = QFINDTESTDATA("../../3rdparty/psd-tools/tests/psd_files/");
    if (ag.isEmpty() || tools.isEmpty())
        QSKIP("submodules not initialised");

    // Crash-only smoke inputs; no values from these files are asserted.
    QTest::newRow("ag-psd text-layer") << ag + "read/text-layer/src.psd";
    QTest::newRow("ag-psd alias") << ag + "read/alias/src.psd";
    QTest::newRow("psd-tools masks") << tools + "masks.psd";
}

void tst_QPsdTypeTool::corpus()
{
    QFETCH(QString, path);

    const auto list = typeTools(path);
    QVERIFY(!list.isEmpty());
    for (const auto &tysh : list) {
        QCOMPARE(tysh.transform().size(), 6);
        (void)tysh.bounds();
        (void)tysh.warpData();
        // The trailing rectangle is four float32 values and must be sane
        const auto r = tysh.rectF();
        QVERIFY2(qAbs(r.left()) < 1e6 && qAbs(r.top()) < 1e6 && qAbs(r.right()) < 1e6 && qAbs(r.bottom()) < 1e6,
                 qPrintable(QDebug::toString(r)));
    }
}

void tst_QPsdTypeTool::rectIsFloat()
{
    const QString ag = QFINDTESTDATA("../../3rdparty/ag-psd/test/");
    if (ag.isEmpty())
        QSKIP("submodules not initialised");
    // text-complex stores non-zero float32 values; reading them as S32 gave garbage
    const auto list = typeTools(ag + "read/text-complex/src.psd");
    QVERIFY(!list.isEmpty());
    const auto r = list.first().rectF();
    QVERIFY2(qAbs(r.left()) < 1e5 && qAbs(r.right()) < 1e5 && qAbs(r.top()) < 1e5 && qAbs(r.bottom()) < 1e5,
             qPrintable(QDebug::toString(r)));
}

static void putU16(QByteArray &b, quint16 v) { b.append(char(v >> 8)); b.append(char(v)); }
static void putU32(QByteArray &b, quint32 v) { putU16(b, v >> 16); putU16(b, v & 0xffff); }
static void putDouble(QByteArray &b, double v)
{
    quint64 u;
    memcpy(&u, &v, 8);
    putU32(b, u >> 32);
    putU32(b, u & 0xffffffff);
}
static void putFloat(QByteArray &b, float v)
{
    quint32 u;
    memcpy(&u, &v, 4);
    putU32(b, u);
}
static void putKey(QByteArray &b, const char *key)
{
    putU32(b, 0);
    b.append(key, 4);
}
static void putDescriptorHeader(QByteArray &b, const char *classId, quint32 count)
{
    putU32(b, 0); // empty unicode name
    putKey(b, classId);
    putU32(b, count);
}

void tst_QPsdTypeTool::rotatedBounds()
{
    // Build a TySh block by hand: 90 degree rotation, xx=0 xy=1 yx=-1 yy=0, t=(50,10)
    QByteArray bytes;
    putU16(bytes, 1);
    for (double v : { 0.0, 1.0, -1.0, 0.0, 50.0, 10.0 })
        putDouble(bytes, v);
    putU16(bytes, 50);
    putU32(bytes, 16);
    putDescriptorHeader(bytes, "TxLr", 1);
    putU32(bytes, 6);
    bytes.append("bounds", 6);
    bytes.append("Objc", 4);
    putDescriptorHeader(bytes, "Rct1", 4);
    const std::pair<const char *, double> sides[] = { { "Left", 0 }, { "Top ", 0 }, { "Rght", 100 }, { "Btom", 20 } };
    for (const auto &side : sides) {
        putKey(bytes, side.first);
        bytes.append("UntF", 4);
        bytes.append("#Pxl", 4);
        putDouble(bytes, side.second);
    }
    putU16(bytes, 1);
    putU32(bytes, 16);
    putDescriptorHeader(bytes, "warp", 0);
    for (float v : { 1.5f, 2.5f, 30.25f, 40.75f })
        putFloat(bytes, v);

    QBuffer in(&bytes);
    in.open(QIODevice::ReadOnly);
    quint32 length = bytes.size();
    QPsdTypeToolObjectSetting parsed(&in, &length);
    QCOMPARE(length, 0u);
    // corners map to x in [50-20, 50], y in [10, 110]
    QCOMPARE(parsed.bounds(), QRectF(30, 10, 20, 100));
    QCOMPARE(parsed.rectF(), QRectF(QPointF(1.5, 2.5), QPointF(30.25, 40.75)));

    // write() of a parsed block without raw data reproduces the input
    QByteArray written;
    QBuffer out(&written);
    out.open(QIODevice::WriteOnly);
    QPsdTypeToolObjectSetting copy;
    copy.setRectF(parsed.rectF());
    copy.write(&out);
    QCOMPARE(written.right(16), bytes.right(16));
}

QTEST_MAIN(tst_QPsdTypeTool)
#include "tst_qpsdtypetool.moc"
