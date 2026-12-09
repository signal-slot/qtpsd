// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtCore/QCborArray>
#include <QtCore/QCborMap>
#include <QtCore/QRegularExpression>
#include <QtPsdCore/QPsdEngineDataParser>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdLayerInfo>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdTypeToolObjectSetting>

using namespace Qt::StringLiterals;

// Decodes the text engine data of psd-zoo text/emoji.psd (Photoshop-authored)
// and checks it against the file itself: the decoded text matches the glyphs
// Photoshop drew into the file's merged Image Data (grinning face, rocket,
// heart, glowing star, separated by spaces), held as UTF-16 surrogate pairs,
// and the style runs cover the whole text.

class tst_EngineDataEmoji : public QObject
{
    Q_OBJECT
private slots:
    void init();
    void emojiPsd();
    void escapedBytesInUtf16String_data();
    void escapedBytesInUtf16String();
    void escapedBytesRoundTrip();
};

void tst_EngineDataEmoji::init()
{
    // Any parse failure of the engine data must fail the test, not only be
    // logged (QPsdEngineDataParser reports failures with this prefix).
    QTest::failOnWarning(QRegularExpression(u"QPsdEngineDataParser::ParseError"_s));
    QTest::failOnWarning(QRegularExpression(u"Unexpected end of data"_s));
}

static qint64 runLengthSum(const QCborMap &run)
{
    qint64 sum = 0;
    for (const auto &v : run.value("RunLengthArray"_L1).toArray())
        sum += v.toInteger();
    return sum;
}

void tst_EngineDataEmoji::emojiPsd()
{
    const QString path = QStringLiteral(PSD_ZOO_ROOT "/text/emoji.psd");
    if (!QFile::exists(path))
        QSKIP("psd-zoo submodule is not available");

    QPsdParser parser;
    parser.load(path);
    const auto records = parser.layerAndMaskInformation().layerInfo().records();

    QByteArray engineDataBytes;
    int textLayers = 0;
    for (const auto &record : records) {
        const auto ali = record.additionalLayerInformation();
        if (!ali.contains("TySh"))
            continue;
        ++textLayers;
        const auto tysh = ali.value("TySh").value<QPsdTypeToolObjectSetting>();
        engineDataBytes = tysh.textData().data().value("EngineData").toByteArray();
    }
    QCOMPARE(textLayers, 1);
    QVERIFY(!engineDataBytes.isEmpty());

    QPsdEngineDataParser::ParseError error;
    const QCborMap engineData = QPsdEngineDataParser::parseEngineData(engineDataBytes, &error);
    QVERIFY2(!error, qPrintable(error.errorMessage));
    QVERIFY(!engineData.isEmpty());

    const auto engineDict = engineData.value("EngineDict"_L1).toMap();
    const QString text = engineDict.value("Editor"_L1).toMap().value("Text"_L1).toString();

    // U+1F600 GRINNING FACE, U+1F680 ROCKET, U+2764 HEAVY BLACK HEART,
    // U+1F31F GLOWING STAR, each followed by a space except the last, which
    // is followed by the paragraph end ('\r').
    const QString expected = QString::fromUtf8("\xF0\x9F\x98\x80 \xF0\x9F\x9A\x80 \xE2\x9D\xA4 \xF0\x9F\x8C\x9F\r");
    QCOMPARE(text, expected);
    QCOMPARE(text.size(), 11); // UTF-16 code units

    QVERIFY(text.isValidUtf16());
    bool hasSupplementary = false;
    for (const char32_t ucs4 : text.toUcs4())
        hasSupplementary |= ucs4 >= 0x1F000;
    QVERIFY(hasSupplementary);
    QCOMPARE(text.at(0).unicode(), u'\xD83D'); // high surrogate of U+1F600
    QCOMPARE(text.at(1).unicode(), u'\xDE00'); // low surrogate of U+1F600

    // The style and paragraph runs cover every UTF-16 code unit of the text.
    const auto styleRun = engineDict.value("StyleRun"_L1).toMap();
    const auto paragraphRun = engineDict.value("ParagraphRun"_L1).toMap();
    QCOMPARE(runLengthSum(styleRun), qint64(text.size()));
    QCOMPARE(runLengthSum(paragraphRun), qint64(text.size()));

    const auto runLengths = styleRun.value("RunLengthArray"_L1).toArray();
    const auto runArray = styleRun.value("RunArray"_L1).toArray();
    QCOMPARE(runArray.size(), runLengths.size());
    QCOMPARE(runLengths.size(), 7);

    // Emoji runs use the emoji font of the FontSet, the spaces another font.
    const auto fontSet = engineData.value("DocumentResources"_L1).toMap()
                             .value("FontSet"_L1).toArray();
    const QList<qint64> expectedLengths = { 2, 1, 2, 1, 1, 1, 3 };
    for (qsizetype i = 0; i < runArray.size(); ++i) {
        QCOMPARE(runLengths.at(i).toInteger(), expectedLengths.at(i));
        const auto sheet = runArray.at(i).toMap().value("StyleSheet"_L1).toMap()
                               .value("StyleSheetData"_L1).toMap();
        const qint64 fontIndex = sheet.value("Font"_L1).toInteger(-1);
        QVERIFY(fontIndex >= 0 && fontIndex < fontSet.size());
        const QString fontName = fontSet.at(fontIndex).toMap().value("Name"_L1).toString();
        if (i % 2 == 0)
            QCOMPARE(fontName, u"NotoColorEmoji-SVG"_s);
        else
            QVERIFY2(fontName != u"NotoColorEmoji-SVG"_s, qPrintable(fontName));
    }
}

// Photoshop writes engine-data strings as UTF-16BE behind a BOM and escapes
// every byte equal to '(', ')' or '\' with a backslash, including bytes that
// are only half of a UTF-16 code unit (e.g. the high byte of U+2800 or the
// low byte of a surrogate). The parser must unescape them per byte.
void tst_EngineDataEmoji::escapedBytesInUtf16String_data()
{
    QTest::addColumn<QByteArray>("stringBytes");
    QTest::addColumn<QString>("expected");

    QTest::newRow("ascii parens and backslash")
        << QByteArray("\xFE\xFF\x00\\(\x00\\)\x00\\\\", 11) << u"()\\"_s;
    // U+2800: high byte 0x28 '('
    QTest::newRow("high byte is paren")
        << QByteArray("\xFE\xFF\\(\x00", 5) << QString(QChar(0x2800));
    // U+0029 ')' is the low byte of U+2929
    QTest::newRow("both bytes are close paren")
        << QByteArray("\xFE\xFF\\)\\)", 6) << QString(QChar(0x2929));
    // U+1F65C = D83D DE5C: the low surrogate's low byte is '\'
    QTest::newRow("surrogate byte is backslash")
        << QByteArray("\xFE\xFF\xD8\x3D\xDE\\\\", 7) << QString::fromUcs4(U"\U0001F65C");
    // U+1F628 = D83D DE28: the low surrogate's low byte is '('
    QTest::newRow("surrogate byte is paren")
        << QByteArray("\xFE\xFF\xD8\x3D\xDE\\(\x00 ", 9) << QString::fromUcs4(U"\U0001F628 ");
}

void tst_EngineDataEmoji::escapedBytesInUtf16String()
{
    QFETCH(QByteArray, stringBytes);
    QFETCH(QString, expected);

    const QByteArray data = "<<\n\t/Editor\n\t<<\n\t\t/Text ("_ba + stringBytes
                            + ")\n\t>>\n\t/After 1\n>>"_ba;
    QPsdEngineDataParser::ParseError error;
    const QCborMap map = QPsdEngineDataParser::parseEngineData(data, &error);
    QVERIFY2(!error, qPrintable(error.errorMessage));
    QCOMPARE(map.value("Editor"_L1).toMap().value("Text"_L1).toString(), expected);
    QCOMPARE(map.value("After"_L1).toInteger(), 1); // parsing continued past the string
}

void tst_EngineDataEmoji::escapedBytesRoundTrip()
{
    // The serializer escapes the same bytes, so a string holding all of
    // them parses back unchanged.
    const QString text = u"(a)\\"_s + QChar(0x2800) + QChar(0x2929)
                         + QString::fromUcs4(U"\U0001F65C\U0001F628\U0001F600");
    QCborMap editor;
    editor.insert(u"Text"_s, text);
    QCborMap root;
    root.insert(u"Editor"_s, editor);

    QPsdEngineDataParser::ParseError error;
    const QCborMap parsed = QPsdEngineDataParser::parseEngineData(
        QPsdEngineDataParser::serializeEngineData(root), &error);
    QVERIFY2(!error, qPrintable(error.errorMessage));
    QCOMPARE(parsed.value("Editor"_L1).toMap().value("Text"_L1).toString(), text);
}

QTEST_GUILESS_MAIN(tst_EngineDataEmoji)
#include "tst_enginedataemoji.moc"
