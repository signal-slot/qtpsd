// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/qpsdlistmarker.h>

using namespace QtPsdGui;

class tst_ListMarker : public QObject
{
    Q_OBJECT

private slots:
    void bulletKind();
    void bulletKind_data();
    void decimal_data();
    void decimal();
    void alpha_data();
    void alpha();
    void alphaOverflow_data();
    void alphaOverflow();
    void roman_data();
    void roman();
    void prefixAndSuffix_data();
    void prefixAndSuffix();
    void negativeIndex();
    void defaults();
    void bulletShapeGeometry_data();
    void bulletShapeGeometry();
    void bulletShapeScalesWithEm();
};

void tst_ListMarker::bulletKind_data()
{
    QTest::addColumn<ListMarkerKind>("kind");
    QTest::addColumn<QChar>("bullet");
    QTest::addColumn<int>("index");
    QTest::addColumn<QString>("expected");

    QTest::newRow("default") << ListMarkerKind::Bullet << QChar() << 0 << QString(QChar(u'•'));
    QTest::newRow("dash") << ListMarkerKind::Bullet << QChar(u'-') << 0 << QStringLiteral("-");
    QTest::newRow("filled square")
        << ListMarkerKind::Bullet << QChar(u'■') << 4 << QString(QChar(u'■'));
    // Index and start must not change a bullet marker.
    QTest::newRow("index ignored")
        << ListMarkerKind::Bullet << QChar(u'•') << 17 << QString(QChar(u'•'));
}

void tst_ListMarker::bulletKind()
{
    QFETCH(ListMarkerKind, kind);
    QFETCH(QChar, bullet);
    QFETCH(int, index);
    QFETCH(QString, expected);

    ListMarkerStyle style;
    style.kind = kind;
    if (!bullet.isNull())
        style.bullet = bullet;
    style.start = 42; // irrelevant for bullets

    QCOMPARE(markerText(style, index), expected);
}

void tst_ListMarker::decimal_data()
{
    QTest::addColumn<int>("start");
    QTest::addColumn<int>("index");
    QTest::addColumn<int>("minDigits");
    QTest::addColumn<QString>("expected");

    QTest::newRow("first") << 1 << 0 << 0 << QStringLiteral("1");
    QTest::newRow("tenth") << 1 << 9 << 0 << QStringLiteral("10");
    QTest::newRow("offset start 5") << 5 << 2 << 0 << QStringLiteral("7");
    QTest::newRow("start 0") << 0 << 0 << 0 << QStringLiteral("0");
    QTest::newRow("negative start") << -2 << 0 << 0 << QStringLiteral("-2");
    QTest::newRow("through zero") << -1 << 2 << 0 << QStringLiteral("1");
    // Photoshop's zero-prefixed numeric styles: "01.", "001."
    QTest::newRow("pad 2: one") << 1 << 0 << 2 << QStringLiteral("01");
    QTest::newRow("pad 2: nine") << 1 << 8 << 2 << QStringLiteral("09");
    QTest::newRow("pad 2: ten (no truncation)") << 1 << 9 << 2 << QStringLiteral("10");
    QTest::newRow("pad 2: hundred") << 1 << 99 << 2 << QStringLiteral("100");
    QTest::newRow("pad 3: one") << 1 << 0 << 3 << QStringLiteral("001");
    QTest::newRow("pad 3: twelve") << 1 << 11 << 3 << QStringLiteral("012");
    QTest::newRow("pad 2: negative") << -1 << 0 << 2 << QStringLiteral("-01");
}

void tst_ListMarker::decimal()
{
    QFETCH(int, start);
    QFETCH(int, index);
    QFETCH(int, minDigits);
    QFETCH(QString, expected);

    ListMarkerStyle style;
    style.kind = ListMarkerKind::Decimal;
    style.start = start;
    style.minDigits = minDigits;

    QCOMPARE(markerText(style, index), expected);
}

void tst_ListMarker::alpha_data()
{
    QTest::addColumn<ListMarkerKind>("kind");
    QTest::addColumn<int>("start");
    QTest::addColumn<int>("index");
    QTest::addColumn<QString>("expected");

    QTest::newRow("lower a") << ListMarkerKind::LowerAlpha << 1 << 0 << QStringLiteral("a");
    QTest::newRow("lower k") << ListMarkerKind::LowerAlpha << 1 << 10 << QStringLiteral("k");
    QTest::newRow("lower z") << ListMarkerKind::LowerAlpha << 1 << 25 << QStringLiteral("z");
    QTest::newRow("upper A") << ListMarkerKind::UpperAlpha << 1 << 0 << QStringLiteral("A");
    QTest::newRow("upper Z") << ListMarkerKind::UpperAlpha << 1 << 25 << QStringLiteral("Z");
    QTest::newRow("upper offset start C") << ListMarkerKind::UpperAlpha << 3 << 0 << QStringLiteral("C");
    QTest::newRow("lower offset start c") << ListMarkerKind::LowerAlpha << 3 << 1 << QStringLiteral("d");
    // Values below "a" fall back to decimal digits.
    QTest::newRow("lower start 0") << ListMarkerKind::LowerAlpha << 0 << 0 << QStringLiteral("0");
    QTest::newRow("upper start -1") << ListMarkerKind::UpperAlpha << -1 << 0 << QStringLiteral("-1");
}

void tst_ListMarker::alpha()
{
    QFETCH(ListMarkerKind, kind);
    QFETCH(int, start);
    QFETCH(int, index);
    QFETCH(QString, expected);

    ListMarkerStyle style;
    style.kind = kind;
    style.start = start;

    QCOMPARE(markerText(style, index), expected);
}

void tst_ListMarker::alphaOverflow_data()
{
    QTest::addColumn<ListMarkerKind>("kind");
    QTest::addColumn<int>("value"); // absolute number to format (1-based)
    QTest::addColumn<QString>("lower");

    // Photoshop overflow: z -> aa, az -> ba, zz -> aaa.
    QTest::newRow("26 z") << ListMarkerKind::LowerAlpha << 26 << QStringLiteral("z");
    QTest::newRow("27 aa") << ListMarkerKind::LowerAlpha << 27 << QStringLiteral("aa");
    QTest::newRow("28 ab") << ListMarkerKind::LowerAlpha << 28 << QStringLiteral("ab");
    QTest::newRow("52 az") << ListMarkerKind::LowerAlpha << 52 << QStringLiteral("az");
    QTest::newRow("53 ba") << ListMarkerKind::LowerAlpha << 53 << QStringLiteral("ba");
    QTest::newRow("702 zz") << ListMarkerKind::LowerAlpha << 702 << QStringLiteral("zz");
    QTest::newRow("703 aaa") << ListMarkerKind::LowerAlpha << 703 << QStringLiteral("aaa");
    QTest::newRow("704 aab") << ListMarkerKind::LowerAlpha << 704 << QStringLiteral("aab");
    QTest::newRow("26 Z") << ListMarkerKind::UpperAlpha << 26 << QStringLiteral("z");
    QTest::newRow("27 AA") << ListMarkerKind::UpperAlpha << 27 << QStringLiteral("aa");
    QTest::newRow("705 AAC") << ListMarkerKind::UpperAlpha << 705 << QStringLiteral("aac");
}

void tst_ListMarker::alphaOverflow()
{
    QFETCH(ListMarkerKind, kind);
    QFETCH(int, value);
    QFETCH(QString, lower);

    ListMarkerStyle style;
    style.kind = kind;
    style.start = value;

    const QString text = markerText(style, 0);
    QCOMPARE(text, kind == ListMarkerKind::UpperAlpha ? lower.toUpper() : lower);
}

void tst_ListMarker::roman_data()
{
    QTest::addColumn<ListMarkerKind>("kind");
    QTest::addColumn<int>("start");
    QTest::addColumn<int>("index");
    QTest::addColumn<QString>("expected");

    QTest::newRow("upper i") << ListMarkerKind::UpperRoman << 1 << 0 << QStringLiteral("I");
    QTest::newRow("upper ii") << ListMarkerKind::UpperRoman << 1 << 1 << QStringLiteral("II");
    QTest::newRow("upper iii") << ListMarkerKind::UpperRoman << 1 << 2 << QStringLiteral("III");
    QTest::newRow("upper iv") << ListMarkerKind::UpperRoman << 1 << 3 << QStringLiteral("IV");
    QTest::newRow("upper ix") << ListMarkerKind::UpperRoman << 1 << 8 << QStringLiteral("IX");
    QTest::newRow("upper xiv") << ListMarkerKind::UpperRoman << 1 << 13 << QStringLiteral("XIV");
    QTest::newRow("upper xxxix") << ListMarkerKind::UpperRoman << 1 << 38 << QStringLiteral("XXXIX");
    QTest::newRow("upper xl") << ListMarkerKind::UpperRoman << 1 << 39 << QStringLiteral("XL");
    QTest::newRow("upper cmxcix") << ListMarkerKind::UpperRoman << 1 << 998 << QStringLiteral("CMXCIX");
    QTest::newRow("upper max 3999")
        << ListMarkerKind::UpperRoman << 1 << 3998 << QStringLiteral("MMMCMXCIX");
    QTest::newRow("lower i") << ListMarkerKind::LowerRoman << 1 << 0 << QStringLiteral("i");
    QTest::newRow("lower xlii") << ListMarkerKind::LowerRoman << 1 << 41 << QStringLiteral("xlii");
    // Offset start
    QTest::newRow("upper start 4") << ListMarkerKind::UpperRoman << 4 << 0 << QStringLiteral("IV");
    // Out of range falls back to decimal digits.
    QTest::newRow("upper 4000 fallback")
        << ListMarkerKind::UpperRoman << 1 << 3999 << QStringLiteral("4000");
    QTest::newRow("lower 0 fallback") << ListMarkerKind::LowerRoman << 0 << 0 << QStringLiteral("0");
    QTest::newRow("upper negative fallback")
        << ListMarkerKind::UpperRoman << -3 << 0 << QStringLiteral("-3");
}

void tst_ListMarker::roman()
{
    QFETCH(ListMarkerKind, kind);
    QFETCH(int, start);
    QFETCH(int, index);
    QFETCH(QString, expected);

    ListMarkerStyle style;
    style.kind = kind;
    style.start = start;

    QCOMPARE(markerText(style, index), expected);
}

void tst_ListMarker::prefixAndSuffix_data()
{
    QTest::addColumn<ListMarkerKind>("kind");
    QTest::addColumn<int>("index");
    QTest::addColumn<QString>("prefix");
    QTest::addColumn<QString>("suffix");
    QTest::addColumn<QString>("expected");

    QTest::newRow("decimal dot")
        << ListMarkerKind::Decimal << 0 << QString() << QStringLiteral(".")
        << QStringLiteral("1.");
    QTest::newRow("decimal paren")
        << ListMarkerKind::Decimal << 2 << QString() << QStringLiteral(")")
        << QStringLiteral("3)");
    QTest::newRow("roman in parens")
        << ListMarkerKind::LowerRoman << 0 << QStringLiteral("(") << QStringLiteral(")")
        << QStringLiteral("(i)");
    QTest::newRow("alpha dash")
        << ListMarkerKind::UpperAlpha << 1 << QStringLiteral("-") << QStringLiteral("-")
        << QStringLiteral("-B-");
    QTest::newRow("bullet with brackets")
        << ListMarkerKind::Bullet << 0 << QStringLiteral("[") << QStringLiteral("]")
        << QStringLiteral("[") + QString(QChar(u'•')) + QStringLiteral("]");
    QTest::newRow("decimal pad with dot")
        << ListMarkerKind::Decimal << 0 << QString() << QStringLiteral(".")
        << QStringLiteral("01.");
}

void tst_ListMarker::prefixAndSuffix()
{
    QFETCH(ListMarkerKind, kind);
    QFETCH(int, index);
    QFETCH(QString, prefix);
    QFETCH(QString, suffix);
    QFETCH(QString, expected);

    ListMarkerStyle style;
    style.kind = kind;
    style.prefix = prefix;
    style.suffix = suffix;
    if (kind == ListMarkerKind::Decimal && expected.startsWith(QLatin1Char('0')))
        style.minDigits = 2;

    QCOMPARE(markerText(style, index), expected);
}

void tst_ListMarker::negativeIndex()
{
    for (auto kind : { ListMarkerKind::Bullet, ListMarkerKind::Decimal,
                       ListMarkerKind::UpperAlpha, ListMarkerKind::LowerAlpha,
                       ListMarkerKind::UpperRoman, ListMarkerKind::LowerRoman }) {
        ListMarkerStyle style;
        style.kind = kind;
        QVERIFY2(markerText(style, -1).isEmpty(),
                 qPrintable(QStringLiteral("kind %1")
                                .arg(static_cast<int>(kind), 0, 10)));
    }
}

void tst_ListMarker::defaults()
{
    ListMarkerStyle style;
    QCOMPARE(style.kind, ListMarkerKind::Bullet);
    QCOMPARE(style.bullet, QChar(u'•'));
    QCOMPARE(style.start, 1);
    QVERIFY(style.prefix.isEmpty());
    QVERIFY(style.suffix.isEmpty());
    QCOMPARE(style.minDigits, 0);
}

void tst_ListMarker::bulletShapeGeometry_data()
{
    QTest::addColumn<QChar>("bullet");
    QTest::addColumn<bool>("bold");
    QTest::addColumn<int>("kind");
    QTest::addColumn<qreal>("size");   // at em 100
    QTest::addColumn<qreal>("stroke");

    const int none = int(BulletShapeKind::None);
    QTest::newRow("dot") << QChar(0x2022) << false << int(BulletShapeKind::Dot) << 21.5 << 0.0;
    QTest::newRow("dot bold") << QChar(0x2022) << true << int(BulletShapeKind::Dot) << 24.5 << 0.0;
    QTest::newRow("square") << QChar(0x25AA) << false << int(BulletShapeKind::Square) << 21.5 << 0.0;
    QTest::newRow("ring") << QChar(0x25E6) << false << int(BulletShapeKind::Ring) << 26.0 << 4.5;
    QTest::newRow("white circle") << QChar(0x25CB) << false << int(BulletShapeKind::Ring) << 26.0 << 4.5;
    QTest::newRow("hyphen") << QChar(u'-') << false << none << 0.0 << 0.0;
    QTest::newRow("digit") << QChar(u'1') << false << none << 0.0 << 0.0;
}

void tst_ListMarker::bulletShapeGeometry()
{
    QFETCH(QChar, bullet);
    QFETCH(bool, bold);
    QFETCH(int, kind);
    QFETCH(qreal, size);
    QFETCH(qreal, stroke);

    const auto shape = bulletShape(bullet, 100, bold);
    QCOMPARE(int(shape.kind), kind);
    QVERIFY(qAbs(shape.size - size) < 1e-9);
    QVERIFY(qAbs(shape.stroke - stroke) < 1e-9);
    if (kind != int(BulletShapeKind::None))
        QVERIFY(shape.dy < 0); // above the baseline
}

void tst_ListMarker::bulletShapeScalesWithEm()
{
    // The geometry depends on the em size only, linearly
    for (const QChar c : {QChar(u'\u2022'), QChar(u'\u25AA'), QChar(u'\u25E6')}) {
        const auto a = bulletShape(c, 20);
        const auto b = bulletShape(c, 24);
        QVERIFY(qAbs(a.size * 24 - b.size * 20) < 1e-9);
        QVERIFY(qAbs(a.stroke * 24 - b.stroke * 20) < 1e-9);
        QVERIFY(qAbs(a.dy * 24 - b.dy * 20) < 1e-9);
        QVERIFY(qAbs(a.dx * 24 - b.dx * 20) < 1e-9);
    }
    // Bold text gets a larger dot, other bullets are unaffected
    QVERIFY(bulletShape(QChar(u'\u2022'), 24, true).size > bulletShape(QChar(u'\u2022'), 24, false).size);
    QCOMPARE(bulletShape(QChar(u'\u25AA'), 24, true).size, bulletShape(QChar(u'\u25AA'), 24, false).size);
    // Sizes at 24 px as measured on the Photoshop composite (list_bullet)
    QVERIFY(qAbs(bulletShape(QChar(u'\u2022'), 24).size - 4.9) < 0.5);
}

QTEST_GUILESS_MAIN(tst_ListMarker)

#include "tst_listmarker.moc"
