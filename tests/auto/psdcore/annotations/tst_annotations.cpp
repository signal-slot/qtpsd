// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/qpsdadditionallayerinformationplugin.h>
#include <QtTest/QtTest>

class tst_Annotations : public QObject
{
    Q_OBJECT
private slots:
    void psdToolsFiles_data();
    void psdToolsFiles();
    void bomDecoding();
    void unknownDataType();
    void truncated();

private:
    static QByteArray be32(quint32 v) { QByteArray b; for (int s = 24; s >= 0; s -= 8) b.append(char(v >> s)); return b; }
    static QByteArray annotation(const QByteArray &dataType, const QByteArray &data)
    {
        QByteArray body;
        body += "txtC";
        body += char(1); body += char(0);           // open, flags
        body += QByteArray(2, 0);                   // optional blocks
        body += QByteArray(32, 0);                  // two rectangles
        body += QByteArray(10, 0);                  // colour space
        body += QByteArray(2, 0);                   // author ""
        body += QByteArray(2, 0);                   // name ""
        body += QByteArray(2, 0);                   // date ""
        body += be32(data.size() + 12);
        body += dataType;
        body += be32(data.size());
        body += data;
        return be32(body.size() + 4) + body;
    }
    static QByteArray block(const QList<QByteArray> &annotations)
    {
        QByteArray b;
        b += QByteArray("\0\2\0\1", 4);
        b += be32(annotations.size());
        for (const auto &a : annotations)
            b += a;
        return b;
    }
    static QVariantList parse(const QByteArray &data)
    {
        auto *plugin = QPsdAdditionalLayerInformationPlugin::plugin("Anno");
        if (!plugin)
            return {};
        QBuffer buffer;
        buffer.setData(data);
        buffer.open(QIODevice::ReadOnly);
        return plugin->parse(&buffer, data.size()).toList();
    }
};

void tst_Annotations::psdToolsFiles_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QStringList>("expectedTexts");
    QTest::newRow("note.psd") << QFINDTESTDATA("../../3rdparty/psd-tools/tests/psd_files/note.psd") << QStringList{ "note!\r" };
    QTest::newRow("smart-object-slice.psd") << QFINDTESTDATA("../../3rdparty/psd-tools/tests/psd_files/smart-object-slice.psd") << QStringList{};
}

void tst_Annotations::psdToolsFiles()
{
    QFETCH(QString, file);
    QFETCH(QStringList, expectedTexts);
    if (file.isEmpty())
        QSKIP("psd-tools submodule not checked out");
    QFile f(file);
    QVERIFY2(f.open(QIODevice::ReadOnly), qPrintable(file));
    const QByteArray all = f.readAll();
    QVERIFY(QPsdAdditionalLayerInformationPlugin::plugin("Anno"));
    bool found = false;
    int pos = all.indexOf("8BIMAnno");
    // Not every file with the key has annotation data of the expected version.
    while (pos >= 0) {
        const quint32 len = qFromBigEndian<quint32>(all.constData() + pos + 8);
        const QByteArray data = all.mid(pos + 12, len);
        const auto list = parse(data);
        QVERIFY(data.size() == int(len));
        QCOMPARE(list.size(), expectedTexts.size());
        for (int i = 0; i < list.size(); i++) {
            const auto m = list.at(i).toMap();
            QCOMPARE(m.value("dataType").toString(), QString("txtC"));
            QCOMPARE(m.value("text").toString(), expectedTexts.at(i));
        }
        found = true;
        pos = all.indexOf("8BIMAnno", pos + 1);
    }
    QVERIFY(found);
}

void tst_Annotations::bomDecoding()
{
    // UTF-16BE with BOM 0xFEFF; bytes >= 0x80 must not break the BOM check.
    const QByteArray be("\xfe\xff\0H\0i\x30\x42", 8);
    auto list = parse(block({ annotation("txtC", be) }));
    QCOMPARE(list.size(), 1);
    QCOMPARE(list.at(0).toMap().value("text").toString(), QString(u"Hiあ"));

    // UTF-16LE with BOM 0xFFFE
    const QByteArray le("\xff\xfeH\0i\0", 6);
    list = parse(block({ annotation("txtC", le) }));
    QCOMPARE(list.size(), 1);
    QCOMPARE(list.at(0).toMap().value("text").toString(), QString("Hi"));
}

void tst_Annotations::unknownDataType()
{
    // An unknown type must neither abort nor desync the following annotation.
    const QByteArray be("\xfe\xff\0O\0K", 6);
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("unknown annotation data type"));
    const auto list = parse(block({ annotation("zzzz", "abcdef"), annotation("txtC", be) }));
    QCOMPARE(list.size(), 1);
    QCOMPARE(list.at(0).toMap().value("text").toString(), QString("OK"));
}

void tst_Annotations::truncated()
{
    // Declared count larger than available data must not crash.
    QByteArray data = block({ annotation("sndA", "abcd") });
    data.chop(5);
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(".*"));
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(".*"));
    parse(data);
}

QTEST_MAIN(tst_Annotations)
#include "tst_annotations.moc"
