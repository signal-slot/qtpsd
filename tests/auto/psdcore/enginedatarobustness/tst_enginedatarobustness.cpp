// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdCore/QPsdEngineDataParser>

class tst_EngineDataRobustness : public QObject
{
    Q_OBJECT
private slots:
    void deepArrays();
    void deepDictionaries();
    void normalDepth30();
    void depthLimitBoundary();
};

void tst_EngineDataRobustness::deepArrays()
{
    QByteArray data = "<</A ";
    data += QByteArray(1000000, '[');
    QElapsedTimer t;
    t.start();
    QPsdEngineDataParser::ParseError err;
    QPsdEngineDataParser::parseEngineData(data, &err);
    QVERIFY(err);
    QVERIFY(t.elapsed() < 5000);
}

void tst_EngineDataRobustness::deepDictionaries()
{
    QByteArray data = "<<";
    for (int i = 0; i < 1000000; ++i)
        data += "/A <<";
    QElapsedTimer t;
    t.start();
    QPsdEngineDataParser::ParseError err;
    QPsdEngineDataParser::parseEngineData(data, &err);
    QVERIFY(err);
    QVERIFY(t.elapsed() < 5000);
}

static QByteArray nested(int levels)
{
    // outer dictionary counts as level 1
    QByteArray data = "<<";
    for (int i = 1; i < levels; ++i)
        data += "/A <<";
    data += "/V 1";
    for (int i = 0; i < levels; ++i)
        data += " >>";
    return data;
}

void tst_EngineDataRobustness::normalDepth30()
{
    QPsdEngineDataParser::ParseError err;
    const QCborMap map = QPsdEngineDataParser::parseEngineData(nested(30), &err);
    QVERIFY2(!err, qPrintable(err.errorMessage));
    QCborMap m = map;
    for (int i = 1; i < 30; ++i)
        m = m.value("A"_L1).toMap();
    QCOMPARE(m.value("V"_L1).toInteger(), 1);
}

void tst_EngineDataRobustness::depthLimitBoundary()
{
    QPsdEngineDataParser::ParseError err;
    QPsdEngineDataParser::parseEngineData(nested(256), &err);
    QVERIFY2(!err, qPrintable(err.errorMessage));
    QPsdEngineDataParser::parseEngineData(nested(257), &err);
    QVERIFY(err);
}

QTEST_APPLESS_MAIN(tst_EngineDataRobustness)
#include "tst_enginedatarobustness.moc"
