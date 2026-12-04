// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdVectorMaskSetting>
#include <QtTest/QtTest>

#include <QtCore/QBuffer>
#include <QtCore/QDirIterator>

namespace {

void appendU16(QByteArray *b, quint16 v)
{
    b->append(char(v >> 8));
    b->append(char(v & 0xff));
}

void appendU32(QByteArray *b, quint32 v)
{
    appendU16(b, v >> 16);
    appendU16(b, v & 0xffff);
}

// 26-byte path records
QByteArray lengthRecord(quint16 points, quint16 operation)
{
    QByteArray b;
    appendU16(&b, 0); // closed subpath length record
    appendU16(&b, points);
    appendU16(&b, operation);
    appendU16(&b, 1);
    b.append(QByteArray(26 - b.size(), '\0'));
    return b;
}

QByteArray knotRecord()
{
    QByteArray b;
    appendU16(&b, 1); // closed, linked knot
    b.append(QByteArray(24, '\0'));
    return b;
}

QByteArray vmsk(const QList<QByteArray> &records)
{
    QByteArray b;
    appendU32(&b, 3); // version
    appendU32(&b, 0); // flags
    for (const auto &r : records)
        b.append(r);
    return b;
}

QList<QPsdVectorMaskSetting::PathInfo> parse(const QByteArray &data)
{
    QByteArray copy = data;
    QBuffer buffer(&copy);
    buffer.open(QIODevice::ReadOnly);
    QPsdVectorMaskSetting s(&buffer, quint32(data.size()));
    return s.subPathList();
}

} // namespace

class tst_VectorMaskOperation : public QObject
{
    Q_OBJECT
private slots:
    void defaultConstructed();
    void validOperations_data();
    void validOperations();
    void outOfRangeOperation_data();
    void outOfRangeOperation();
    void minusOneOperation();
    void secondPathOutOfRange();
    void psdToolsCorpus();
};

void tst_VectorMaskOperation::defaultConstructed()
{
    QPsdVectorMaskSetting::PathInfo info;
    QCOMPARE(info.operation, QPsdVectorMaskSetting::PathInfo::Or);
}

void tst_VectorMaskOperation::validOperations_data()
{
    QTest::addColumn<quint16>("raw");
    QTest::addColumn<int>("expected");
    QTest::newRow("xor") << quint16(0) << int(QPsdVectorMaskSetting::PathInfo::Xor);
    QTest::newRow("or") << quint16(1) << int(QPsdVectorMaskSetting::PathInfo::Or);
    QTest::newRow("notor") << quint16(2) << int(QPsdVectorMaskSetting::PathInfo::NotOr);
    QTest::newRow("and") << quint16(3) << int(QPsdVectorMaskSetting::PathInfo::And);
}

void tst_VectorMaskOperation::validOperations()
{
    QFETCH(quint16, raw);
    QFETCH(int, expected);
    const auto paths = parse(vmsk({ lengthRecord(1, raw), knotRecord() }));
    QCOMPARE(paths.size(), 1);
    QCOMPARE(int(paths.at(0).operation), expected);
}

void tst_VectorMaskOperation::outOfRangeOperation_data()
{
    QTest::addColumn<quint16>("raw");
    QTest::newRow("4") << quint16(4);
    QTest::newRow("7") << quint16(7);
}

void tst_VectorMaskOperation::minusOneOperation()
{
    // -1 is written by Photoshop for "no operation"; silent fallback to combine
    const auto paths = parse(vmsk({ lengthRecord(1, 0xffff), knotRecord() }));
    QCOMPARE(paths.size(), 1);
    QCOMPARE(int(paths.at(0).operation), int(QPsdVectorMaskSetting::PathInfo::Or));
}

void tst_VectorMaskOperation::outOfRangeOperation()
{
    QFETCH(quint16, raw);
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("unknown path operation"));
    const auto paths = parse(vmsk({ lengthRecord(1, raw), knotRecord() }));
    QCOMPARE(paths.size(), 1);
    // falls back to combine
    QCOMPARE(int(paths.at(0).operation), int(QPsdVectorMaskSetting::PathInfo::Or));
}

void tst_VectorMaskOperation::secondPathOutOfRange()
{
    // Each path record is validated on its own; the invalid second one
    // must not leak the first path's value or an invalid enum.
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("unknown path operation"));
    const auto paths = parse(vmsk({ lengthRecord(1, 3), knotRecord(), lengthRecord(1, 99), knotRecord() }));
    QCOMPARE(paths.size(), 2);
    QCOMPARE(int(paths.at(0).operation), int(QPsdVectorMaskSetting::PathInfo::And));
    QCOMPARE(int(paths.at(1).operation), int(QPsdVectorMaskSetting::PathInfo::Or));
}

void tst_VectorMaskOperation::psdToolsCorpus()
{
    const QString root = QFINDTESTDATA("../../3rdparty/psd-tools/tests/psd_files/");
    if (root.isEmpty())
        QSKIP("psd-tools submodule not initialised");

    int checked = 0;
    QDirIterator it(root, { "*.psd" }, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString file = it.next();
        QPsdParser parser;
        parser.load(file);
        auto check = [&](const QHash<QByteArray, QVariant> &ali) {
            for (const char *key : { "vmsk", "vsms" }) {
                if (!ali.contains(key))
                    continue;
                const auto setting = ali.value(key).value<QPsdVectorMaskSetting>();
                for (const auto &p : setting.subPathList()) {
                    ++checked;
                    const int op = int(p.operation);
                    QVERIFY2(op >= int(QPsdVectorMaskSetting::PathInfo::Xor)
                                 && op <= int(QPsdVectorMaskSetting::PathInfo::And),
                             qPrintable(QStringLiteral("%1: operation %2").arg(file).arg(op)));
                }
            }
        };
        const auto lami = parser.layerAndMaskInformation();
        for (const auto &layer : lami.layerInfo().records())
            check(layer.additionalLayerInformation());
        check(lami.additionalLayerInformation());
    }
    qDebug() << "vector mask paths checked:" << checked;
}

QTEST_MAIN(tst_VectorMaskOperation)
#include "tst_vectormaskoperation.moc"
