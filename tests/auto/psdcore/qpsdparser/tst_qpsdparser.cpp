// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdParser>
#include <QtTest/QtTest>

#include <QtCore/QtEndian>

class tst_QPsdParser : public QObject
{
    Q_OBJECT
private slots:
    void parse_data();
    void parse();
    void psbHugeLengths_data();
    void psbHugeLengths();

private:
    void addPsdFiles();
};

void tst_QPsdParser::addPsdFiles()
{
    QTest::addColumn<QString>("psd");

    std::function<void(QDir *dir, const QDir &baseDir)> findPsd;
    findPsd = [&](QDir *dir, const QDir &baseDir) {
        for (const QString &subdir : dir->entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            dir->cd(subdir);
            findPsd(dir, baseDir);
            dir->cdUp();
        }
        for (const QString &fileName : dir->entryList(QStringList() << "*.psd" << "*.psb")) {
            // Use relative path from base directory for test row name
            QString relativePath = baseDir.relativeFilePath(dir->filePath(fileName));
            QTest::newRow(relativePath.toLatin1().data()) << dir->filePath(fileName);
        }
    };

    QDir agPsd(QFINDTESTDATA("../../3rdparty/ag-psd/test/"));
    findPsd(&agPsd, QDir(agPsd));

    QDir psdTools(QFINDTESTDATA("../../3rdparty/psd-tools/tests/psd_files/"));
    findPsd(&psdTools, QDir(psdTools));
}

void tst_QPsdParser::parse_data()
{
    addPsdFiles();
}

void tst_QPsdParser::parse()
{
    QFETCH(QString, psd);

    QPsdParser parser;
    parser.load(psd);
}

namespace {
template <typename T>
void appendBE(QByteArray &bytes, T value)
{
    const T be = qToBigEndian(value);
    bytes.append(reinterpret_cast<const char *>(&be), sizeof(T));
}

// A 1x1 RGB 8-bit PSB (version 2) header with empty colour mode data and
// image resources.
QByteArray psbHeader()
{
    QByteArray bytes("8BPS");
    appendBE<quint16>(bytes, 2);         // version: PSB
    bytes.append(6, '\0');               // reserved
    appendBE<quint16>(bytes, 3);         // channels
    appendBE<quint32>(bytes, 1);         // height
    appendBE<quint32>(bytes, 1);         // width
    appendBE<quint16>(bytes, 8);         // depth
    appendBE<quint16>(bytes, 3);         // colour mode: RGB
    appendBE<quint32>(bytes, 0);         // colour mode data length
    appendBE<quint32>(bytes, 0);         // image resources length
    return bytes;
}

QByteArray rawImageData()
{
    QByteArray bytes;
    appendBE<quint16>(bytes, 0);         // compression: raw
    bytes.append(3, '\x7f');             // one pixel, three channels
    return bytes;
}
} // namespace

void tst_QPsdParser::psbHugeLengths_data()
{
    // 8-byte lengths of 2^63 and more turn negative as qint64. They must be
    // bounded to the file instead of making the parser seek backwards and
    // read the same block forever.
    QTest::addColumn<QByteArray>("contents");

    for (quint64 huge : {Q_UINT64_C(0x8000000000000000), Q_UINT64_C(0xFFFFFFFFFFFFFFF0), Q_UINT64_C(0x0000FFFFFFFFFFFF)}) {
        const QByteArray suffix = QByteArray::number(huge, 16);

        // Layer and mask information section length.
        QByteArray lmsk = psbHeader();
        appendBE<quint64>(lmsk, huge);
        appendBE<quint64>(lmsk, 0);      // layer info length
        appendBE<quint32>(lmsk, 0);      // global layer mask info length
        lmsk.append(rawImageData());
        QTest::newRow(("layerAndMask-" + suffix).constData()) << lmsk;

        // Layer info section length.
        QByteArray layerInfo = psbHeader();
        QByteArray section;
        appendBE<quint64>(section, huge);   // layer info length
        appendBE<quint16>(section, 0);      // layer count
        appendBE<quint32>(section, 0);      // global layer mask info length
        appendBE<quint64>(layerInfo, section.size());
        layerInfo.append(section);
        layerInfo.append(rawImageData());
        QTest::newRow(("layerInfo-" + suffix).constData()) << layerInfo;

        // Additional layer information block with an 8-byte length, both for a
        // key from the PSB list and for an '8B64' block.
        for (const QByteArray &sigKey : {QByteArray("8BIMFEid"), QByteArray("8B64Zzzz")}) {
            QByteArray ali = psbHeader();
            QByteArray block;
            appendBE<quint64>(block, 0);    // layer info length
            appendBE<quint32>(block, 0);    // global layer mask info length
            block.append(sigKey);
            appendBE<quint64>(block, huge);
            block.append(16, '\0');
            appendBE<quint64>(ali, block.size());
            ali.append(block);
            ali.append(rawImageData());
            QTest::newRow(("ali-" + sigKey.mid(4) + "-" + suffix).constData()) << ali;
        }
    }
}

void tst_QPsdParser::psbHugeLengths()
{
    QFETCH(QByteArray, contents);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("huge.psb"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(contents), qint64(contents.size()));
    file.close();


    QPsdParser parser;
    parser.load(path);   // must return (no endless loop, no crash)
    QVERIFY(parser.fileHeader().isPsb());
}

QTEST_MAIN(tst_QPsdParser)
#include "tst_qpsdparser.moc"
