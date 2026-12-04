// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include <QtTest/QtTest>
#include <QtCore/QBuffer>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdVectorMaskSetting>
#include <QtPsdGui/QPsdShapeLayerItem>

using namespace Qt::Literals::StringLiterals;

// An ellipse whose width differs from its height must keep its elliptical
// outline instead of becoming a rounded rectangle with one circular radius
// (a stadium shape).
class tst_EllipsePath : public QObject
{
    Q_OBJECT
private slots:
    void nonSquareEllipse();
};

static void put16(QByteArray *b, quint16 v)
{
    b->append(char(v >> 8));
    b->append(char(v & 0xff));
}

static void put32(QByteArray *b, quint32 v)
{
    put16(b, v >> 16);
    put16(b, v & 0xffff);
}

// Path number: signed 8.24 fixed point
static void putNumber(QByteArray *b, double v)
{
    put32(b, quint32(qint32(v * (1 << 24))));
}

static void putKnot(QByteArray *b, QPointF preceding, QPointF anchor, QPointF leaving)
{
    put16(b, 2); // closed subpath, unlinked knot
    for (const QPointF &p : {preceding, anchor, leaving}) {
        putNumber(b, p.y());
        putNumber(b, p.x());
    }
}

// Four-knot bezier ellipse in normalized document coordinates. The values are
// dyadic so that the circle detection's exact comparisons hold.
static QByteArray ellipseVectorMask()
{
    const double l = 0.125, r = 0.625, t = 0.25, b = 0.375;
    const double cx = (l + r) / 2, cy = (t + b) / 2;
    const double kx = 0.140625, ky = 0.03125;
    QByteArray d;
    put32(&d, 3); // version
    put32(&d, 0); // flags
    put16(&d, 0); // closed subpath length record
    put16(&d, 4);
    put16(&d, 1); // operation: or
    put16(&d, 0);
    d.append(QByteArray(18, '\0'));
    putKnot(&d, {cx - kx, t}, {cx, t}, {cx + kx, t});
    putKnot(&d, {r, cy - ky}, {r, cy}, {r, cy + ky});
    putKnot(&d, {cx + kx, b}, {cx, b}, {cx - kx, b});
    putKnot(&d, {l, cy + ky}, {l, cy}, {l, cy - ky});
    return d;
}

class ShapeItem : public QPsdShapeLayerItem
{
public:
    using QPsdShapeLayerItem::QPsdShapeLayerItem;
};

void tst_EllipsePath::nonSquareEllipse()
{
    const QString file = QFINDTESTDATA("../../3rdparty/ag-psd/test/read/blend-if/src.psd");
    if (file.isEmpty())
        QSKIP("ag-psd submodule not available");

    QPsdParser parser;
    parser.load(file);
    auto records = parser.layerAndMaskInformation().layerInfo().records();
    QVERIFY(!records.isEmpty());
    auto record = records.last();

    const QByteArray raw = ellipseVectorMask();
    QBuffer buffer;
    buffer.setData(raw);
    buffer.open(QIODevice::ReadOnly);
    QPsdVectorMaskSetting vms(&buffer, raw.size());
    QCOMPARE(vms.subPathList().size(), 1);
    QCOMPARE(vms.subPathList().first().type, QPsdVectorMaskSetting::PathInfo::Circle);

    auto info = record.additionalLayerInformation();
    info.insert("vmsk", QVariant::fromValue(vms));
    record.setAdditionalLayerInformation(info);

    ShapeItem item(record);
    const auto pi = item.vectorMask();

    const double w = parser.fileHeader().width();
    const double h = parser.fileHeader().height();
    const QRectF expected(0.125 * w, 0.25 * h, 0.5 * w, 0.125 * h);
    QVERIFY(expected.width() > expected.height() * 2);

    // Wherever it is represented, a corner radius cannot exceed half the
    // shorter side, and a stadium is not an ellipse
    if (pi.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle) {
        QVERIFY2(pi.radius * 2 <= qMin(pi.rect.width(), pi.rect.height()) + 0.5,
                 "ellipse became a stadium-shaped rounded rectangle");
    }

    // Build the outline the way the renderers do
    QPainterPath outline;
    if (pi.type == QPsdAbstractLayerItem::PathInfo::Path)
        outline = pi.path;
    else if (pi.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle)
        outline.addRoundedRect(pi.rect, pi.radius, pi.radius);
    else
        QFAIL("unexpected vector mask type");

    const QRectF bounds = outline.boundingRect();
    QCOMPARE(bounds.width(), expected.width());
    QCOMPARE(bounds.height(), expected.height());
    const QPointF c = bounds.center();
    QVERIFY(outline.contains(c));
    // Normalized (0.8, 0.8) lies outside the ellipse but inside a stadium
    QVERIFY(!outline.contains(c + QPointF(0.4 * bounds.width(), 0.4 * bounds.height())));
    // Normalized (0.7, 0.7) lies inside the ellipse
    QVERIFY(outline.contains(c + QPointF(0.35 * bounds.width(), 0.35 * bounds.height())));
}

QTEST_MAIN(tst_EllipsePath)
#include "tst_ellipsepath.moc"
