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
    void agPsdLayerMask();
    void psdToolsMaskParameters();
    void psdToolsLayerMaskData();
    void shortFormAllParameters();
    void truncated();
};

static QList<QPsdLayerRecord> records(const QString &relPath)
{
    QPsdParser p;
    p.load(QFINDTESTDATA(relPath));
    return p.layerAndMaskInformation().layerInfo().records();
}

void tst_LayerMaskData::agPsdLayerMask()
{
    // read/layer-mask/data.json: top 7, left 12, bottom 172, right 189
    const auto recs = records("../../3rdparty/ag-psd/test/read/layer-mask/src.psd");
    QVERIFY(!recs.isEmpty());
    const auto m = recs.first().layerMaskAdjustmentLayerData();
    QVERIFY(!m.isNull());
    QCOMPARE(m.rect(), QRect(QPoint(12, 7), QPoint(188, 171)));
    QCOMPARE(m.defaultColor(), quint8(0));
    QVERIFY(!m.isPositionRelativeToLayer());
    QVERIFY(!m.isLayerMaskDisabled());
    QVERIFY(!m.hasMaskParameters());
    QVERIFY(!m.hasRealUserMask());
}

void tst_LayerMaskData::psdToolsMaskParameters()
{
    const auto recs = records("../../3rdparty/psd-tools/tests/psd_files/mask_parameters.psd");
    bool found = false;
    for (const auto &r : recs) {
        const auto m = r.layerMaskAdjustmentLayerData();
        if (m.isNull() || !m.hasMaskParameters())
            continue;
        found = true;
        QCOMPARE(m.maskParameters(), quint8(0x0f));
        QCOMPARE(m.userMaskDensity(), quint8(204));
        QCOMPARE(m.userMaskFeather(), 2.6);
        QCOMPARE(m.vectorMaskDensity(), quint8(250));
        QCOMPARE(m.vectorMaskFeather(), 0.3);
        QVERIFY(m.hasRealUserMask());
        QCOMPARE(m.realDefaultColor(), quint8(255));
    }
    QVERIFY(found);
}

void tst_LayerMaskData::psdToolsLayerMaskData()
{
    const auto recs = records("../../3rdparty/psd-tools/tests/psd_files/layer_mask_data.psd");
    int checked = 0;
    for (const auto &r : recs) {
        const auto m = r.layerMaskAdjustmentLayerData();
        if (m.isNull() || !m.hasMaskParameters())
            continue;
        ++checked;
        switch (m.rawData().size()) {
        case 20: // parameters only, vector density
            QCOMPARE(m.maskParameters(), quint8(0x04));
            QCOMPARE(m.vectorMaskDensity(), quint8(204));
            QVERIFY(!m.hasRealUserMask());
            break;
        case 28: // user density and feather
            QCOMPARE(m.maskParameters(), quint8(0x03));
            QCOMPARE(m.userMaskDensity(), quint8(230));
            QCOMPARE(m.userMaskFeather(), 6.0);
            QVERIFY(!m.hasRealUserMask());
            break;
        case 56:
            QCOMPARE(m.maskParameters(), quint8(0x0b));
            QCOMPARE(m.userMaskDensity(), quint8(191));
            QCOMPARE(m.userMaskFeather(), 3.0);
            QCOMPARE(m.vectorMaskFeather(), 2.0);
            QVERIFY(m.hasRealUserMask());
            break;
        default:
            QFAIL("unexpected mask record size");
        }
    }
    QCOMPARE(checked, 3);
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
