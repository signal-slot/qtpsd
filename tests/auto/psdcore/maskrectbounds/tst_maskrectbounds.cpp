// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdLayerMaskAdjustmentLayerData>
#include <QtCore/QBuffer>
#include <QtCore/qendian.h>
#include <QtTest/QtTest>

namespace {

void be32(QByteArray &b, qint32 v)
{
    char t[4];
    qToBigEndian(v, t);
    b.append(t, 4);
}

// Builds the 36-byte form: mask rect, default color, flags, real flags,
// real background and the real user mask rect.
QByteArray block(const qint32 mask[4], const qint32 real[4])
{
    QByteArray body;
    for (int i = 0; i < 4; ++i)
        be32(body, mask[i]);
    body.append(char(0)); // default color
    body.append(char(0)); // flags
    body.append(char(0)); // real flags
    body.append(char(255)); // real background
    for (int i = 0; i < 4; ++i)
        be32(body, real[i]);
    QByteArray all;
    be32(all, body.size());
    return all + body;
}

QPsdLayerMaskAdjustmentLayerData parse(QByteArray data)
{
    QBuffer buf(&data);
    buf.open(QIODevice::ReadOnly);
    return QPsdLayerMaskAdjustmentLayerData(&buf);
}

void checkSane(const QRect &r)
{
    QVERIFY(r.width() >= 0);
    QVERIFY(r.height() >= 0);
    QVERIFY(r.width() <= 30000);
    QVERIFY(r.height() <= 30000);
}

} // namespace

class tst_MaskRectBounds : public QObject
{
    Q_OBJECT
private slots:
    void valid();
    void inverted();
    void oversize();
    void extremes();
};

void tst_MaskRectBounds::valid()
{
    const qint32 m[4] = {10, 20, 110, 120}; // top, left, bottom, right
    const qint32 r[4] = {0, 0, 5, 6};
    const auto d = parse(block(m, r));
    QCOMPARE(d.rect(), QRect(20, 10, 100, 100));
    QVERIFY(d.hasRealUserMask());
    QCOMPARE(d.realUserMaskRect(), QRect(0, 0, 6, 5));
}

void tst_MaskRectBounds::inverted()
{
    const qint32 m[4] = {100, 100, 10, 10};
    const qint32 r[4] = {50, 50, 49, 49};
    const auto d = parse(block(m, r));
    checkSane(d.rect());
    checkSane(d.realUserMaskRect());
    QVERIFY(d.rect().isEmpty());
}

void tst_MaskRectBounds::oversize()
{
    const qint32 m[4] = {0, 0, 1000000, 1000000};
    const qint32 r[4] = {0, 0, 30001, 30001};
    const auto d = parse(block(m, r));
    checkSane(d.rect());
    checkSane(d.realUserMaskRect());
    QVERIFY(d.rect().isEmpty());
}

void tst_MaskRectBounds::extremes()
{
    const qint32 m[4] = {INT32_MIN, INT32_MIN, INT32_MAX, INT32_MAX};
    const qint32 r[4] = {INT32_MAX, INT32_MAX, INT32_MIN, INT32_MIN};
    const auto d = parse(block(m, r));
    checkSane(d.rect());
    checkSane(d.realUserMaskRect());
}

QTEST_APPLESS_MAIN(tst_MaskRectBounds)
#include "tst_maskrectbounds.moc"
