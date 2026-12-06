// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdUnitFloat>
#include <QtPsdCore/QPsdParser>
#include <QtTest/QtTest>

namespace {
QStringList g_messages;
QtMessageHandler g_previous = nullptr;

bool isDescriptorMessage(const QMessageLogContext &context, const QString &msg)
{
    const QByteArray category = context.category ? context.category : "";
    if (category.startsWith("qt.psdcore.descriptor")
        || category.startsWith("qt.psdcore.plugins.descriptor"))
        return true;
    return msg.contains(u"is not a valid unit");
}

void handler(QtMsgType type, const QMessageLogContext &context, const QString &msg)
{
    if (type >= QtWarningMsg && isDescriptorMessage(context, msg)) {
        g_messages << msg;
        return;
    }
    if (g_previous)
        g_previous(type, context, msg);
}

void writeU32(QByteArray *ba, quint32 v)
{
    ba->append(char(v >> 24)).append(char(v >> 16)).append(char(v >> 8)).append(char(v));
}
void writeUnicode(QByteArray *ba, const QString &s)
{
    writeU32(ba, s.size() + 1);
    for (QChar c : s) {
        ba->append(char(c.unicode() >> 8)).append(char(c.unicode()));
    }
    ba->append('\0').append('\0');
}
// Descriptor header with one item: key "Test" of the given OSType
QByteArray header(const QByteArray &osType, quint32 count = 1)
{
    QByteArray ba;
    writeUnicode(&ba, QString());
    writeU32(&ba, 0);
    ba.append("null");
    writeU32(&ba, count);
    if (count) {
        writeU32(&ba, 0);
        ba.append("Test");
        ba.append(osType);
    }
    return ba;
}
// Appends the "bool" item "Last" = true. Used to prove the stream is still aligned.
void appendSentinel(QByteArray *ba)
{
    writeU32(ba, 0);
    ba->append("Last");
    ba->append("bool");
    ba->append('\1');
}
QByteArray withSentinel(const QByteArray &osType, const QByteArray &payload)
{
    QByteArray ba = header(osType, 2);
    ba.append(payload);
    appendSentinel(&ba);
    return ba;
}
} // namespace

class tst_DescriptorCoverage : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase() { g_previous = qInstallMessageHandler(handler); }
    void cleanupTestCase() { qInstallMessageHandler(g_previous); }
    void init() { g_messages.clear(); }

    void osType_data();
    void osType();
    void unknownOsTypeWarns();
    void unknownReferenceTypeWarns();
    void unknownListTypeWarns();

    void corpus_data();
    void corpus();
};

void tst_DescriptorCoverage::osType_data()
{
    QTest::addColumn<QByteArray>("data");
    QTest::addColumn<QVariant>("expected");

    QByteArray p;
    p.append("#Pxl");
    const float v = 12.5f;
    quint32 raw;
    memcpy(&raw, &v, 4);
    const quint32 f = qToBigEndian(raw);
    p.append(reinterpret_cast<const char *>(&f), 4);
    QTest::newRow("UnFl") << withSentinel("UnFl", p) << QVariant(12.5);

    p.clear();
    writeU32(&p, 0x00000001); // low
    writeU32(&p, 0x00000002); // high
    QTest::newRow("comp") << withSentinel("comp", p) << QVariant::fromValue<qlonglong>((qlonglong(2) << 32) | 1);

    p.clear();
    writeUnicode(&p, u"name"_s);
    writeU32(&p, 0);
    p.append("Rctn");
    QTest::newRow("type") << withSentinel("type", p) << QVariant(u"Rctn"_s);
    QTest::newRow("GlbC") << withSentinel("GlbC", p) << QVariant(u"Rctn"_s);

    p.clear();
    writeU32(&p, 3);
    p.append("abc");
    QTest::newRow("alis") << withSentinel("alis", p) << QVariant(QByteArray("abc"));

    p.clear();
    writeUnicode(&p, QString());
    writeU32(&p, 0);
    p.append("Nest");
    writeU32(&p, 1);
    writeU32(&p, 5);
    p.append("Inner");
    p.append("long");
    writeU32(&p, 7);
    QTest::newRow("GlbO") << withSentinel("GlbO", p) << QVariant(7);

    // Reference (obj) containing an Idnt item followed by an indx item
    p.clear();
    writeU32(&p, 2);
    p.append("Idnt");
    writeU32(&p, 5);
    p.append("indx");
    writeU32(&p, 6);
    QTest::newRow("obj") << withSentinel("obj ", p) << QVariant();
}

void tst_DescriptorCoverage::osType()
{
    QFETCH(QByteArray, data);
    QFETCH(QVariant, expected);

    QPsdDescriptor descriptor(data, -1);
    QVERIFY2(g_messages.isEmpty(), qPrintable(g_messages.join('\n')));
    // the stream must stay aligned: the sentinel after the value is read
    QVERIFY(descriptor.data().contains("Last"));
    QCOMPARE(descriptor.data().value("Last"), QVariant(true));
    const auto test = descriptor.data().value("Test");
    if (QTest::currentDataTag() == QByteArray("GlbO")) {
        const auto nested = test.value<QPsdDescriptor>();
        QCOMPARE(nested.data().value("Inner"), expected);
    } else if (QTest::currentDataTag() == QByteArray("UnFl")) {
        QCOMPARE(test.value<QPsdUnitFloat>().value(), expected.toDouble());
        QCOMPARE(test.value<QPsdUnitFloat>().unit(), QPsdUnitFloat::Pixels);
    } else if (expected.isValid()) {
        QCOMPARE(test, expected);
    } else {
        QVERIFY(descriptor.data().contains("Test"));
    }
}

void tst_DescriptorCoverage::unknownReferenceTypeWarns()
{
    QByteArray p;
    writeU32(&p, 1);
    p.append("zzzz");
    QPsdDescriptor descriptor(withSentinel("obj ", p), -1);
    QCOMPARE(g_messages.size(), 1);
    QVERIFY(g_messages.first().contains(u"unknown reference type"));
    g_messages.clear();
}

void tst_DescriptorCoverage::unknownListTypeWarns()
{
    QByteArray p;
    writeU32(&p, 1);
    p.append("zzzz");
    QPsdDescriptor descriptor(withSentinel("VlLs", p), -1);
    QVERIFY(!g_messages.isEmpty());
    QVERIFY(g_messages.first().contains(u"not supported in list"));
    g_messages.clear();
}

void tst_DescriptorCoverage::unknownOsTypeWarns()
{
    // An unsupported OSType must be reported under the descriptor logging category.
    QByteArray p;
    p.append("zzzz");
    QPsdDescriptor descriptor(withSentinel("zzzz", QByteArray()), -1);
    QCOMPARE(g_messages.size(), 1);
    QVERIFY(g_messages.first().contains(u"not supported"));
    g_messages.clear();
}

void tst_DescriptorCoverage::corpus_data()
{
    QTest::addColumn<QString>("psd");

    auto add = [](const QString &root) {
        const QDir base(root);
        QDirIterator it(root, {"*.psd", "*.psb"}, QDir::Files, QDirIterator::Subdirectories);
        QStringList files;
        while (it.hasNext())
            files << it.next();
        files.sort();
        for (const auto &f : files)
            QTest::newRow(qPrintable(base.relativeFilePath(f))) << f;
    };
    add(QFINDTESTDATA("../../3rdparty/ag-psd/test/"));
    add(QFINDTESTDATA("../../3rdparty/psd-tools/tests/psd_files/"));
}

void tst_DescriptorCoverage::corpus()
{
    QFETCH(QString, psd);
    QPsdParser parser;
    parser.load(psd);
    QVERIFY2(g_messages.isEmpty(), qPrintable(g_messages.join('\n')));
}

QTEST_MAIN(tst_DescriptorCoverage)
#include "tst_descriptorcoverage.moc"
