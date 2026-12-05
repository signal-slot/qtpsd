// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdCore/QPsdUnitFloat>
#include <QtPsdGui/private/qpsddescriptorcolor_p.h>

using namespace QtPsdGui;

using Data = QHash<QByteArray, QVariant>;
Q_DECLARE_METATYPE(Data)

class tst_DescriptorColor : public QObject
{
    Q_OBJECT

private slots:
    void colors_data();
    void colors();
    void unitFloats();
    void descriptorOverloads();
    void unknown();
};


void tst_DescriptorColor::colors_data()
{
    QTest::addColumn<QByteArray>("classId");
    QTest::addColumn<Data>("data");
    QTest::addColumn<QColor>("expected");
    QTest::addColumn<int>("tolerance");

    QTest::newRow("grsc-0") << QByteArray("Grsc") << Data{{"Gry ", 0.0}} << QColor(255, 255, 255) << 1;
    QTest::newRow("grsc-100") << QByteArray("Grsc") << Data{{"Gry ", 100.0}} << QColor(0, 0, 0) << 1;
    QTest::newRow("grsc-50") << QByteArray("Grsc") << Data{{"Gry ", 50.0}} << QColor(128, 128, 128) << 1;
    QTest::newRow("grsc-25") << QByteArray("Grsc") << Data{{"Gry ", 25.0}} << QColor(191, 191, 191) << 1;

    QTest::newRow("lab-white") << QByteArray("LbCl")
        << Data{{"Lmnc", 100.0}, {"A   ", 0.0}, {"B   ", 0.0}} << QColor(255, 255, 255) << 2;
    QTest::newRow("lab-black") << QByteArray("LbCl")
        << Data{{"Lmnc", 0.0}, {"A   ", 0.0}, {"B   ", 0.0}} << QColor(0, 0, 0) << 2;
    QTest::newRow("lab-mid-gray") << QByteArray("LbCl")
        << Data{{"Lmnc", 50.0}, {"A   ", 0.0}, {"B   ", 0.0}} << QColor(119, 119, 119) << 2;
    QTest::newRow("lab-red") << QByteArray("LbCl")
        << Data{{"Lmnc", 54.29}, {"A   ", 80.81}, {"B   ", 69.89}} << QColor(255, 0, 0) << 2;
    QTest::newRow("lab-green") << QByteArray("LbCl")
        << Data{{"Lmnc", 87.82}, {"A   ", -79.29}, {"B   ", 80.99}} << QColor(0, 255, 0) << 2;
    QTest::newRow("lab-blue") << QByteArray("LbCl")
        << Data{{"Lmnc", 29.57}, {"A   ", 68.30}, {"B   ", -112.03}} << QColor(0, 0, 255) << 2;

    QTest::newRow("hsb-red") << QByteArray("HSBC")
        << Data{{"H   ", 0.0}, {"Strt", 100.0}, {"Brgh", 100.0}} << QColor(255, 0, 0) << 1;
    QTest::newRow("hsb-green") << QByteArray("HSBC")
        << Data{{"H   ", 120.0}, {"Strt", 100.0}, {"Brgh", 100.0}} << QColor(0, 255, 0) << 1;
    QTest::newRow("hsb-blue") << QByteArray("HSBC")
        << Data{{"H   ", 240.0}, {"Strt", 100.0}, {"Brgh", 100.0}} << QColor(0, 0, 255) << 1;
    QTest::newRow("hsb-half") << QByteArray("HSBC")
        << Data{{"H   ", 60.0}, {"Strt", 50.0}, {"Brgh", 50.0}} << QColor(128, 128, 64) << 1;
    QTest::newRow("hsb-wrap") << QByteArray("HSBC")
        << Data{{"H   ", 360.0}, {"Strt", 100.0}, {"Brgh", 100.0}} << QColor(255, 0, 0) << 1;
    QTest::newRow("hsb-white") << QByteArray("HSBC")
        << Data{{"H   ", 0.0}, {"Strt", 0.0}, {"Brgh", 100.0}} << QColor(255, 255, 255) << 1;

    QTest::newRow("cmyk-white") << QByteArray("CMYC")
        << Data{{"Cyn ", 0.0}, {"Mgnt", 0.0}, {"Ylw ", 0.0}, {"Blck", 0.0}} << QColor(255, 255, 255) << 1;
    QTest::newRow("cmyk-black") << QByteArray("CMYC")
        << Data{{"Cyn ", 0.0}, {"Mgnt", 0.0}, {"Ylw ", 0.0}, {"Blck", 100.0}} << QColor(0, 0, 0) << 1;
    QTest::newRow("cmyk-cyan") << QByteArray("CMYC")
        << Data{{"Cyn ", 100.0}, {"Mgnt", 0.0}, {"Ylw ", 0.0}, {"Blck", 0.0}} << QColor(0, 255, 255) << 1;
    QTest::newRow("cmyk-red") << QByteArray("CMYC")
        << Data{{"Cyn ", 0.0}, {"Mgnt", 100.0}, {"Ylw ", 100.0}, {"Blck", 0.0}} << QColor(255, 0, 0) << 1;

    QTest::newRow("rgb-8bit") << QByteArray("RGBC")
        << Data{{"Rd  ", 255.0}, {"Grn ", 128.0}, {"Bl  ", 0.0}} << QColor(255, 128, 0) << 1;
    QTest::newRow("rgb-float") << QByteArray("RGBC")
        << Data{{"redFloat", 1.0}, {"greenFloat", 0.5}, {"blueFloat", 0.0}} << QColor(255, 128, 0) << 1;
    QTest::newRow("rgb-clamped") << QByteArray("RGBC")
        << Data{{"Rd  ", 300.0}, {"Grn ", -5.0}, {"Bl  ", 10.0}} << QColor(255, 0, 10) << 1;
    QTest::newRow("noclass-rgb") << QByteArray()
        << Data{{"Rd  ", 10.0}, {"Grn ", 20.0}, {"Bl  ", 30.0}} << QColor(10, 20, 30) << 1;
    QTest::newRow("noclass-cmyk") << QByteArray()
        << Data{{"Cyn ", 0.0}, {"Mgnt", 0.0}, {"Ylw ", 0.0}, {"Blck", 100.0}} << QColor(0, 0, 0) << 1;
}

void tst_DescriptorColor::colors()
{
    QFETCH(QByteArray, classId);
    QFETCH(Data, data);
    QFETCH(QColor, expected);
    QFETCH(int, tolerance);

    const QColor c = descriptorColor(classId, data);
    QVERIFY(c.isValid());
    QVERIFY2(qAbs(c.red() - expected.red()) <= tolerance
                 && qAbs(c.green() - expected.green()) <= tolerance
                 && qAbs(c.blue() - expected.blue()) <= tolerance,
             qPrintable(QStringLiteral("got %1 expected %2").arg(c.name(), expected.name())));
}

void tst_DescriptorColor::unitFloats()
{
    Data hsb{{"H   ", QVariant::fromValue(QPsdUnitFloat("#Ang", 120.0))},
             {"Strt", 100.0}, {"Brgh", 100.0}};
    const QColor c = descriptorColor("HSBC", hsb);
    QCOMPARE(c, QColor(0, 255, 0));

    Data gray{{"Gry ", QVariant::fromValue(QPsdUnitFloat("#Prc", 100.0))}};
    QCOMPARE(descriptorColor("Grsc", gray), QColor(0, 0, 0));
}

void tst_DescriptorColor::descriptorOverloads()
{
    QPsdDescriptor d;
    d.setClassID("CMYC");
    d.setData({{"Cyn ", 0.0}, {"Mgnt", 100.0}, {"Ylw ", 100.0}, {"Blck", 0.0}});
    QCOMPARE(descriptorColor(d), QColor(255, 0, 0));
    QCOMPARE(descriptorColor(QVariant::fromValue(d)), QColor(255, 0, 0));

    QVariantMap m{{"Gry ", 100.0}};
    QCOMPARE(descriptorColor(QVariant(m)), QColor(0, 0, 0));
    QCOMPARE(descriptorColor(QVariant::fromValue(QColor(1, 2, 3))), QColor(1, 2, 3));
}

void tst_DescriptorColor::unknown()
{
    QVERIFY(!descriptorColor("Foo ", {{"Bar ", 1.0}}).isValid());
    QVERIFY(!descriptorColor("Grsc", {}).isValid());
    QVERIFY(!descriptorColor("HSBC", {{"H   ", 10.0}}).isValid());
    QVERIFY(!descriptorColor(QVariant(5)).isValid());
}

QTEST_APPLESS_MAIN(tst_DescriptorColor)
#include "tst_descriptorcolor.moc"
