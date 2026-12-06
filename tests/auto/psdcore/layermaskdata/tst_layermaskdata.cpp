// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdLayerMaskAdjustmentLayerData>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdParser>
#include <QtCore/QBuffer>
#include <QtCore/qendian.h>
#include <QtTest/QtTest>

#include <cstring>

namespace {

void be32(QByteArray &b, qint32 v)
{
    char t[4];
    qToBigEndian(v, t);
    b.append(t, 4);
}

void bef64(QByteArray &b, double d)
{
    quint64 u;
    std::memcpy(&u, &d, 8);
    char t[8];
    qToBigEndian(u, t);
    b.append(t, 8);
}

QPsdLayerMaskAdjustmentLayerData parseBlock(const QByteArray &body, quint32 declaredSize)
{
    QByteArray all;
    be32(all, qint32(declaredSize));
    all += body;
    QBuffer buf(&all);
    buf.open(QIODevice::ReadOnly);
    return QPsdLayerMaskAdjustmentLayerData(&buf);
}

QByteArray header(quint8 defaultColor, quint8 flags)
{
    QByteArray b;
    be32(b, 10); be32(b, 20); be32(b, 110); be32(b, 120);
    b.append(char(defaultColor));
    b.append(char(flags));
    return b;
}

} // namespace

class tst_LayerMaskData : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void agPsdLayerMask();
    void psdToolsMaskParameters();
    void psdToolsLayerMaskData();
    void shortFormAllParameters();
    void truncated();
};

void tst_LayerMaskData::initTestCase()
{
    if (QFINDTESTDATA("../../3rdparty/ag-psd/test/read/layer-mask/src.psd").isEmpty())
        QSKIP("ag-psd submodule not checked out");
}

static QList<QPsdLayerRecord> records(const QString &relPath)
{
    QPsdParser p;
    p.load(QFINDTESTDATA(relPath));
    return p.layerAndMaskInformation().layerInfo().records();
}

// The corpus files are crash-only smoke inputs: they must parse and the mask
// accessors must be callable. No values are compared.
static void smoke(const QString &relPath)
{
    const auto recs = records(relPath);
    QVERIFY(!recs.isEmpty());
    for (const auto &r : recs) {
        const auto m = r.layerMaskAdjustmentLayerData();
        if (m.isNull())
            continue;
        (void)m.rect();
        (void)m.defaultColor();
        (void)m.hasMaskParameters();
        (void)m.hasRealUserMask();
        (void)m.rawData();
    }
}

void tst_LayerMaskData::agPsdLayerMask()
{
    smoke("../../3rdparty/ag-psd/test/read/layer-mask/src.psd");
}

void tst_LayerMaskData::psdToolsMaskParameters()
{
    smoke("../../3rdparty/psd-tools/tests/psd_files/mask_parameters.psd");
}

void tst_LayerMaskData::psdToolsLayerMaskData()
{
    smoke("../../3rdparty/psd-tools/tests/psd_files/layer_mask_data.psd");
}

void tst_LayerMaskData::shortFormAllParameters()
{
    // rect + default + flags + all four parameters, without a real mask block:
    // 18 + 19 = 37 bytes, which a size-only heuristic mistakes for the long form.
    QByteArray body = header(255, 0x10);
    body.append(char(0x0f));
    body.append(char(11));
    bef64(body, 1.5);
    body.append(char(22));
    bef64(body, 2.5);
    QCOMPARE(body.size(), 37);

    const auto m = parseBlock(body, body.size());
    QVERIFY(!m.hasRealUserMask());
    QCOMPARE(m.defaultColor(), quint8(255));
    QCOMPARE(m.maskParameters(), quint8(0x0f));
    QCOMPARE(m.userMaskDensity(), quint8(11));
    QCOMPARE(m.userMaskFeather(), 1.5);
    QCOMPARE(m.vectorMaskDensity(), quint8(22));
    QCOMPARE(m.vectorMaskFeather(), 2.5);
}

void tst_LayerMaskData::truncated()
{
    // Declared sizes smaller than the fields they should hold must not
    // underflow or read beyond the record.
    for (int size : {1, 5, 17, 18, 19}) {
        QByteArray body = header(255, 0x10).left(size);
        const auto m = parseBlock(body + QByteArray(8, '\x7f'), size);
        QCOMPARE(m.rawData().size(), size);
        QCOMPARE(m.userMaskDensity(), quint8(0));
        QCOMPARE(m.userMaskFeather(), 0.0);
        QVERIFY(!m.hasRealUserMask());
    }
    // Parameters byte promising more than the record holds
    QByteArray body = header(0, 0x10);
    body.append(char(0x0f));
    body.append(char(9));
    const auto m = parseBlock(body, body.size());
    QCOMPARE(m.userMaskDensity(), quint8(9));
    QCOMPARE(m.userMaskFeather(), 0.0);
    QCOMPARE(m.vectorMaskFeather(), 0.0);
}

QTEST_MAIN(tst_LayerMaskData)
#include "tst_layermaskdata.moc"
