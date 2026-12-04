// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdColorSpace>
#include <QtPsdCore/QPsdGlobalLayerMaskInfo>
#include <QtPsdCore/QPsdParser>
#include <QtTest/QtTest>

class tst_ColorSpaceId : public QObject
{
    Q_OBJECT
private slots:
    void validIds_data();
    void validIds();
    void outOfRangeId_data();
    void outOfRangeId();
    void corpus_data();
    void corpus();
    void saiTriggersUnknown();
};

void tst_ColorSpaceId::validIds_data()
{
    QTest::addColumn<int>("value");
    for (int v : {0, 1, 2, 3, 4, 5, 6, 7, 8, 10})
        QTest::newRow(qPrintable(QString::number(v))) << v;
}

void tst_ColorSpaceId::validIds()
{
    QFETCH(int, value);
    QPsdColorSpace cs;
    cs.setId(static_cast<QPsdColorSpace::Id>(value));
    QCOMPARE(int(cs.id()), value);
    QVERIFY(cs.isValid());
}

void tst_ColorSpaceId::outOfRangeId_data()
{
    QTest::addColumn<int>("value");
    // 9 and 11..15 are in the enum's bit range but not defined; the rest are outside it.
    for (int v : {9, 11, 12, 15, 16, 99, 255, 4096, 65535, -2, -100})
        QTest::newRow(qPrintable(QString::number(v))) << v;
}

void tst_ColorSpaceId::outOfRangeId()
{
    QFETCH(int, value);

    // Static helper used for raw file values.
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("unknown colour space id"));
    QCOMPARE(QPsdColorSpace::idFromValue(value), QPsdColorSpace::Unknown);

    // Hand-built colour bytes: id followed by four components.
    QByteArray bytes;
    for (quint16 w : {quint16(value), quint16(0xffff), quint16(0xffff), quint16(0xffff), quint16(0xffff)}) {
        bytes.append(char(w >> 8));
        bytes.append(char(w & 0xff));
    }
    const quint16 raw = (quint8(bytes[0]) << 8) | quint8(bytes[1]);

    QPsdColorSpace cs;
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("unknown colour space id"));
    cs.setId(static_cast<QPsdColorSpace::Id>(raw));
    cs.color().raw.value1 = 0xffff;
    QCOMPARE(cs.id(), QPsdColorSpace::Unknown);
    QVERIFY(!cs.isValid());
    // Defined fallback, no garbage.
    QCOMPARE(cs.toString(), QStringLiteral("Unknown"));
    QPsdColorSpace copy = cs;
    QCOMPARE(copy.id(), QPsdColorSpace::Unknown);
}

void tst_ColorSpaceId::corpus_data()
{
    QTest::addColumn<QString>("psd");
    const QStringList roots = {
        QFINDTESTDATA("../../3rdparty/ag-psd/test/"),
        QFINDTESTDATA("../../3rdparty/psd-tools/tests/psd_files/"),
    };
    for (const QString &root : roots) {
        if (root.isEmpty())
            continue;
        QDirIterator it(root, {"*.psd", "*.psb"}, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString f = it.next();
            QTest::newRow(qPrintable(QDir(root).relativeFilePath(f))) << f;
        }
    }
}

void tst_ColorSpaceId::corpus()
{
    QFETCH(QString, psd);
    QPsdParser parser;
    parser.load(psd);
    const auto id = parser.layerAndMaskInformation().globalLayerMaskInfo().colorSpace().id();
    const QList<int> valid = {-1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 10};
    QVERIFY2(valid.contains(int(id)), qPrintable(QString::number(int(id))));
}

void tst_ColorSpaceId::saiTriggersUnknown()
{
    // read/sai/src.psd stores colour space id 35 in the global layer mask info.
    const QString psd = QFINDTESTDATA("../../3rdparty/ag-psd/test/read/sai/src.psd");
    if (psd.isEmpty())
        QSKIP("ag-psd submodule not available");
    QPsdParser parser;
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("unknown colour space id 35"));
    parser.load(psd);
    const auto gm = parser.layerAndMaskInformation().globalLayerMaskInfo();
    QCOMPARE(gm.colorSpace().id(), QPsdColorSpace::Unknown);
    QVERIFY(!gm.colorSpace().isValid());
}

QTEST_MAIN(tst_ColorSpaceId)
#include "tst_colorspaceid.moc"
