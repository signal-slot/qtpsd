// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest>
#include <QtCore/QJsonDocument>

#include "figma_geometry.h"

class tst_FigmaGeometry : public QObject
{
    Q_OBJECT
private slots:
    void arcRing();
    void arcSector();
    void rotatedRect();
    void identity();
    void malformed();
    void fullRing();
};

static QPointF polar(qreal w, qreal f, qreal angle)
{
    const qreal r = w / 2;
    return { r + f * r * std::cos(angle), r + f * r * std::sin(angle) };
}

void tst_FigmaGeometry::arcRing()
{
    const qreal s = 468;
    const QPainterPath p = figmaArcPath(s, s, 2.618, 3.665, 0.975);
    QVERIFY(p.contains(polar(s, 0.99, 3.14)));
    QVERIFY(!p.contains(QPointF(s / 2, s / 2)));
    QVERIFY(!p.contains(polar(s, 0.5, 3.14)));
    QVERIFY(!p.contains(polar(s, 0.99, 0)));
}

void tst_FigmaGeometry::arcSector()
{
    const qreal s = 468;
    const QPainterPath p = figmaArcPath(s, s, -0.5236, 0.5236, 0);
    QVERIFY(p.contains(polar(s, 0.7, 0)));
    QVERIFY(!p.contains(polar(s, 0.7, M_PI)));
}

void tst_FigmaGeometry::fullRing()
{
    const QPainterPath p = figmaArcPath(100, 100, 0, 2 * M_PI, 0.5);
    QVERIFY(p.contains(polar(100, 0.9, 1)));
    QVERIFY(!p.contains(QPointF(50, 50)));
}

void tst_FigmaGeometry::rotatedRect()
{
    const qreal a = qDegreesToRadians(96.0);
    const QJsonArray rt{ QJsonArray{ std::cos(a), -std::sin(a), 10.0 },
                         QJsonArray{ std::sin(a), std::cos(a), 20.0 } };
    const QTransform t = figmaRelativeTransform(rt);
    QVERIFY(!isIdentityLinear(t));
    const QPainterPath p = figmaRotatedRectPath(QSizeF(200, 4), 0, 0, 0, 0, t);
    const QRectF b = p.boundingRect();
    const qreal ca = std::abs(std::cos(a)), sa = std::abs(std::sin(a));
    QCOMPARE_NE(b.width(), 0);
    QVERIFY(qAbs(b.width() - (200 * ca + 4 * sa)) < 1e-6);
    QVERIFY(qAbs(b.height() - (200 * sa + 4 * ca)) < 1e-6);
    QVERIFY(qAbs(b.width() - 24.88) < 0.01);
    QVERIFY(qAbs(b.height() - 199.32) < 0.01);
    QVERIFY(qAbs(b.x()) < 1e-9 && qAbs(b.y()) < 1e-9);
    // Corners = linear image of the rect corners, shifted to the origin.
    const QTransform lin(t.m11(), t.m12(), t.m21(), t.m22(), 0, 0);
    const QPointF corners[] = { {0, 0}, {200, 0}, {200, 4}, {0, 4} };
    QRectF mb;
    QPolygonF poly;
    for (const auto &c : corners) poly << lin.map(c);
    const QPointF off = poly.boundingRect().topLeft();
    for (const auto &c : poly) {
        const QPointF q = c - off;
        bool found = false;
        for (int i = 0; i < p.elementCount(); ++i)
            if (QLineF(QPointF(p.elementAt(i)), q).length() < 1e-6) found = true;
        QVERIFY(found);
    }
}

void tst_FigmaGeometry::identity()
{
    const QJsonArray rt{ QJsonArray{ 1.0, 0.0, 5.0 }, QJsonArray{ 0.0, 1.0, 7.0 } };
    const QTransform t = figmaRelativeTransform(rt);
    QVERIFY(isIdentityLinear(t));
    QCOMPARE(t.dx(), 5.0);
    QCOMPARE(t.dy(), 7.0);
}

void tst_FigmaGeometry::malformed()
{
    QVERIFY(figmaRelativeTransform(QJsonArray{}).isIdentity());
    QVERIFY(figmaRelativeTransform(QJsonArray{ QJsonArray{ 1.0 }, QJsonArray{ 1.0 } }).isIdentity());
}

QTEST_MAIN(tst_FigmaGeometry)
#include "tst_psdimporter_figma_geometry.moc"
