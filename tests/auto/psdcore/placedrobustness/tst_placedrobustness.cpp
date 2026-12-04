// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdLinkedLayer>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdPlacedLayer>
#include <QtPsdCore/QPsdPlacedLayerData>
#include <QtPsdCore/QPsdSectionDividerSetting>
#include <QtCore/QBuffer>
#include <QtCore/QDirIterator>
#include <QtCore/QtEndian>
#include <QtTest/QtTest>

class tst_PlacedRobustness : public QObject
{
    Q_OBJECT
private slots:
    void placedLayer_data();
    void placedLayer();
    void placedLayerData_data();
    void placedLayerData();
    void sectionDivider_data();
    void sectionDivider();
    void linkedLayer_data();
    void linkedLayer();
    void corpus_data();
    void corpus();
};

static void put32(QByteArray &b, quint32 v)
{
    char t[4];
    qToBigEndian(v, t);
    b.append(t, 4);
}

static QByteArray placedBlock(const QByteArray &sig, quint32 version, quint32 warpVersion = 0, quint32 warpDescVersion = 16)
{
    QByteArray b = sig;
    put32(b, version);
    b.append(char(0)); // empty pascal string
    for (int i = 0; i < 4; ++i)
        put32(b, 1);
    b.append(QByteArray(64, '\0'));
    put32(b, warpVersion);
    put32(b, warpDescVersion);
    b.append(QByteArray(32, '\0'));
    return b;
}

static QByteArray soldBlock(const QByteArray &sig, quint32 version, quint32 descVersion = 16)
{
    QByteArray b = sig;
    put32(b, version);
    put32(b, descVersion);
    b.append(QByteArray(16, '\0'));
    return b;
}

void tst_PlacedRobustness::placedLayer_data()
{
    QTest::addColumn<QByteArray>("data");
    QTest::newRow("bad-signature") << placedBlock("XXXX", 3);
    QTest::newRow("bad-version") << placedBlock("plcL", 99);
    QTest::newRow("bad-warp-version") << placedBlock("plcL", 3, 7);
    QTest::newRow("bad-warp-descriptor-version") << placedBlock("plcL", 3, 0, 7);
    QTest::newRow("short") << QByteArray("plcL\0\0", 6);
    QTest::newRow("empty") << QByteArray();
}

void tst_PlacedRobustness::placedLayer()
{
    QFETCH(QByteArray, data);
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("QPsdPlacedLayer: .*skipping block"));
    QByteArray padded = data + "TAIL";
    QBuffer buf(&padded);
    buf.open(QIODevice::ReadOnly);
    QPsdPlacedLayer layer(&buf, data.size());
    QCOMPARE(buf.pos(), data.size()); // stream aligned to declared length
    QVERIFY(layer.uniqueId().isEmpty());
}

void tst_PlacedRobustness::placedLayerData_data()
{
    QTest::addColumn<QByteArray>("data");
    QTest::newRow("bad-signature") << soldBlock("XXXX", 4);
    QTest::newRow("bad-version") << soldBlock("soLD", 99);
    QTest::newRow("bad-descriptor-version") << soldBlock("soLD", 4, 7);
    QTest::newRow("short") << QByteArray("soLD\0", 5);
    QTest::newRow("empty") << QByteArray();
}

void tst_PlacedRobustness::placedLayerData()
{
    QFETCH(QByteArray, data);
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("QPsdPlacedLayerData: .*skipping block"));
    QByteArray padded = data + "TAIL";
    QBuffer buf(&padded);
    buf.open(QIODevice::ReadOnly);
    QPsdPlacedLayerData layer(&buf, data.size());
    QCOMPARE(buf.pos(), data.size());
    QVERIFY(layer.descriptor().data().isEmpty());
}

void tst_PlacedRobustness::sectionDivider_data()
{
    QTest::addColumn<QByteArray>("data");
    QTest::addColumn<QString>("warning");
    QByteArray bad;
    put32(bad, 1);
    bad += "XXXXnorm";
    put32(bad, 0);
    QTest::newRow("bad-signature") << bad << "bad signature";
    QByteArray badType;
    put32(badType, 42);
    QTest::newRow("bad-type") << badType << "unknown type";
    QTest::newRow("short") << QByteArray("\0\0", 2) << "too short";
}

void tst_PlacedRobustness::sectionDivider()
{
    QFETCH(QByteArray, data);
    QFETCH(QString, warning);
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("QPsdSectionDividerSetting: .*" + warning));
    QByteArray padded = data + "TAIL";
    QBuffer buf(&padded);
    buf.open(QIODevice::ReadOnly);
    quint32 length = data.size();
    QPsdSectionDividerSetting s(&buf, &length);
    QCOMPARE(length, 0u);
    QCOMPARE(buf.pos(), data.size());
    QCOMPARE(s.key(), QPsdBlend::Invalid);
    if (warning == "bad signature")
        QCOMPARE(s.type(), QPsdSectionDividerSetting::OpenFolder);
    else
        QCOMPARE(s.type(), QPsdSectionDividerSetting::AnyOtherTypeOfLayer);
}

void tst_PlacedRobustness::linkedLayer_data()
{
    QTest::addColumn<QByteArray>("data");
    QTest::newRow("no-marker") << QByteArray(64, 'x');
    QTest::newRow("marker-too-early") << (QByteArray("liFD") + QByteArray(60, '\0'));
    QByteArray badType(8, '\0');
    badType += "liFX";
    badType += QByteArray(40, '\0');
    QTest::newRow("bad-type") << badType;
}

void tst_PlacedRobustness::linkedLayer()
{
    QFETCH(QByteArray, data);
    if (QByteArray(data).contains("liFX"))
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("unsupported linked file type"));
    QBuffer buf(&data);
    buf.open(QIODevice::ReadOnly);
    QPsdLinkedLayer layer(&buf, data.size());
    QVERIFY(layer.files().isEmpty());
}

void tst_PlacedRobustness::corpus_data()
{
    QTest::addColumn<QString>("psd");
    int n = 0;
    for (const char *sub : {"../../3rdparty/ag-psd/test/", "../../3rdparty/psd-tools/tests/psd_files/"}) {
        const QString root = QFINDTESTDATA(sub);
        if (root.isEmpty())
            continue;
        QDirIterator it(root, {"*.psd", "*.psb"}, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = it.next();
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly))
                continue;
            const QByteArray bytes = f.readAll();
            if (bytes.contains("plcL") || bytes.contains("SoLd") || bytes.contains("PlLd")
                || bytes.contains("lnk2") || bytes.contains("lnkD") || bytes.contains("lnk3")
                || bytes.contains("lsct") || bytes.contains("lsdk")) {
                QTest::newRow(QDir(root).relativeFilePath(path).toLatin1().constData()) << path;
                ++n;
            }
        }
    }
    if (!n)
        QSKIP("corpus submodules not initialised");
}

void tst_PlacedRobustness::corpus()
{
    QFETCH(QString, psd);
    QPsdParser parser;
    parser.load(psd); // must not abort
}

QTEST_MAIN(tst_PlacedRobustness)
#include "tst_placedrobustness.moc"
