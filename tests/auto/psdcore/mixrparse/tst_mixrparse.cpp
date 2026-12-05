// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdLayerInfo>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdParser>
#include <QtTest/QtTest>

class tst_MixrParse : public QObject
{
    Q_OBJECT
private slots:
    void parse_data();
    void parse();
};

void tst_MixrParse::parse_data()
{
    QTest::addColumn<QString>("psd");
    QTest::newRow("channel-mixer")
        << QFINDTESTDATA("../../3rdparty/psd-tools/tests/psd_files/layers/channel-mixer.psd");
    QTest::newRow("fill_adjustments")
        << QFINDTESTDATA("../../3rdparty/psd-tools/tests/psd_files/fill_adjustments.psd");
}

void tst_MixrParse::parse()
{
    QFETCH(QString, psd);
    QVERIFY2(!psd.isEmpty(), "test file missing (submodule not initialised?)");

    QPsdParser parser;
    parser.load(psd);

    int found = 0;
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    for (const auto &record : records) {
        const auto info = record.additionalLayerInformation();
        if (!info.contains("mixr"))
            continue;
        ++found;
        const auto map = info.value("mixr").toMap();
        QCOMPARE(map.value("version").toInt(), 1);
        QCOMPARE(map.value("monochrome").toBool(), false);
        for (const char *key : {"red", "green", "blue", "gray"})
            QVERIFY2(map.contains(key), key);
        // identity mixer: each of R, G, B maps to itself at 100%
        QCOMPARE(map.value("red").toMap().value("red").toInt(), 100);
        QCOMPARE(map.value("red").toMap().value("green").toInt(), 0);
        QCOMPARE(map.value("green").toMap().value("green").toInt(), 100);
        QCOMPARE(map.value("blue").toMap().value("blue").toInt(), 100);
        QCOMPARE(map.value("gray").toMap().value("red").toInt(), 0);
        QCOMPARE(map.value("gray").toMap().value("constant").toInt(), 0);
    }
    QVERIFY(found > 0);
}

QTEST_MAIN(tst_MixrParse)
#include "tst_mixrparse.moc"
