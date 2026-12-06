// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdLayerInfo>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdTextListInfo>
#include <QtPsdCore/QPsdTypeToolObjectSetting>
#include <QtTest/QtTest>

using Kind = QPsdTextListInfo::Kind;

// One expected paragraph: text, kind (None = not a list item), level, item index
struct ExpectedParagraph {
    QString text;
    Kind kind;
    int level;
    int index;
};
using ExpectedLayer = QList<ExpectedParagraph>;

Q_DECLARE_METATYPE(ExpectedLayer)

class tst_TextListInfo : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void lists_data();
    void lists();
    void styles();
    void zeroPrefix();
    void storedStyle();
    void bulletGlyph();
    void nonListText();
    void allTextLayersMapped();
    void emptyInput();
    void hugeRunLengths();

private:
    QString zooText(const QString &name) const;
    QString m_zoo;
};

void tst_TextListInfo::initTestCase()
{
    m_zoo = QFINDTESTDATA("../../3rdparty/psd-zoo/text/");
}

QString tst_TextListInfo::zooText(const QString &name) const
{
    if (m_zoo.isEmpty())
        return {};
    const QString path = QDir(m_zoo).filePath(name + ".psd"_L1);
    return QFileInfo::exists(path) ? path : QString();
}

static ExpectedLayer flat(Kind kind, const QStringList &texts)
{
    ExpectedLayer ret;
    for (int i = 0; i < texts.size(); ++i)
        ret.append({ texts.at(i), kind, 0, i });
    return ret;
}

void tst_TextListInfo::lists_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QList<ExpectedLayer>>("layers");

    const QStringList fruit { u"Apples"_s, u"Pears"_s, u"Plums"_s };
    QTest::newRow("list_bullet") << u"list_bullet"_s << QList<ExpectedLayer>{ flat(Kind::Bullet, fruit) };
    QTest::newRow("list_numbered") << u"list_numbered"_s << QList<ExpectedLayer>{ flat(Kind::Decimal, fruit) };
    QTest::newRow("list_alpha_lower") << u"list_alpha_lower"_s << QList<ExpectedLayer>{ flat(Kind::LowerAlpha, fruit) };
    QTest::newRow("list_alpha_upper") << u"list_alpha_upper"_s << QList<ExpectedLayer>{ flat(Kind::UpperAlpha, fruit) };
    QTest::newRow("list_roman_lower") << u"list_roman_lower"_s << QList<ExpectedLayer>{ flat(Kind::LowerRoman, fruit) };
    QTest::newRow("list_roman_upper") << u"list_roman_upper"_s << QList<ExpectedLayer>{ flat(Kind::UpperRoman, fruit) };
    QTest::newRow("list_numbered_zero_prefix") << u"list_numbered_zero_prefix"_s << QList<ExpectedLayer>{ flat(Kind::Decimal, fruit) };
    QTest::newRow("list_bullet_centered") << u"list_bullet_centered"_s
        << QList<ExpectedLayer>{ flat(Kind::Bullet, { u"One"_s, u"Two"_s, u"Three"_s }) };
    QTest::newRow("list_numbered_paragraph_box") << u"list_numbered_paragraph_box"_s
        << QList<ExpectedLayer>{ flat(Kind::Decimal, { u"Measure the flour and sugar into a bowl"_s,
                                                       u"Stir until everything is combined"_s, u"Bake"_s }) };

    QStringList items;
    for (int i = 1; i <= 12; ++i)
        items.append(u"Item %1"_s.arg(i));
    QTest::newRow("list_numbered_long") << u"list_numbered_long"_s << QList<ExpectedLayer>{ flat(Kind::Decimal, items) };

    QTest::newRow("list_nested") << u"list_nested"_s << QList<ExpectedLayer>{ {
        { u"Fruit"_s, Kind::Bullet, 0, 0 },
        { u"Apples"_s, Kind::Bullet, 1, 0 },
        { u"Pears"_s, Kind::Bullet, 1, 1 },
        { u"Bread"_s, Kind::Bullet, 0, 1 },
    } };
    QTest::newRow("list_bullet_three_tiers") << u"list_bullet_three_tiers"_s << QList<ExpectedLayer>{ {
        { u"Food"_s, Kind::Bullet, 0, 0 },
        { u"Fruit"_s, Kind::Bullet, 1, 0 },
        { u"Apples"_s, Kind::Bullet, 2, 0 },
        { u"Pears"_s, Kind::Bullet, 2, 1 },
        { u"Bread"_s, Kind::Bullet, 1, 1 },
    } };
    QTest::newRow("list_numbered_nested_alpha") << u"list_numbered_nested_alpha"_s << QList<ExpectedLayer>{ {
        { u"Plan"_s, Kind::Decimal, 0, 0 },
        // Stored as lower alpha, but shown as "1." / "2." (style of the list root)
        { u"Draft"_s, Kind::Decimal, 1, 0 },
        { u"Review"_s, Kind::Decimal, 1, 1 },
        { u"Build"_s, Kind::Decimal, 0, 1 },
        { u"Ship"_s, Kind::Decimal, 0, 2 },
    } };
    QTest::newRow("list_mixed_with_plain") << u"list_mixed_with_plain"_s << QList<ExpectedLayer>{ {
        { u"Steps"_s, Kind::None, 0, -1 },
        { u"Mix"_s, Kind::Decimal, 0, 0 },
        { u"Bake"_s, Kind::Decimal, 0, 1 },
        { u"Serve"_s, Kind::Decimal, 0, 2 },
    } };
    // Two text layers, bottom to top
    QTest::newRow("list_two_layers") << u"list_two_layers"_s << QList<ExpectedLayer>{
        flat(Kind::Bullet, { u"Apples"_s, u"Pears"_s }),
        flat(Kind::Decimal, { u"First"_s, u"Second"_s }),
    };
}

void tst_TextListInfo::lists()
{
    QFETCH(QString, file);
    QFETCH(QList<ExpectedLayer>, layers);

    const QString path = zooText(file);
    if (path.isEmpty())
        QSKIP("psd-zoo submodule not available");

    QPsdParser parser;
    parser.load(path);
    const auto infos = QPsdTextListInfo::fromParser(parser);
    QCOMPARE(infos.size(), layers.size());

    // Every text layer must be mapped to its own text object
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    QSet<int> objectIndices;
    for (auto it = infos.cbegin(); it != infos.cend(); ++it) {
        QVERIFY(records.at(it.key()).additionalLayerInformation().contains("TySh"));
        objectIndices.insert(it.value().textObjectIndex());
    }
    QCOMPARE(objectIndices.size(), infos.size());

    int n = 0;
    for (auto it = infos.cbegin(); it != infos.cend(); ++it, ++n) {
        const auto &info = it.value();
        const auto &expected = layers.at(n);
        QVERIFY(info.isValid());
        QVERIFY(info.hasListItems());
        const auto paragraphs = info.paragraphs();
        QCOMPARE(paragraphs.size(), expected.size());
        for (int i = 0; i < expected.size(); ++i) {
            const auto &p = paragraphs.at(i);
            const auto &e = expected.at(i);
            const QByteArray where = QByteArray::number(n) + '/' + QByteArray::number(i);
            QVERIFY2(p.text == e.text, where + ": " + p.text.toUtf8());
            QCOMPARE(info.text().mid(p.start, p.length), p.text);
            QVERIFY2(p.isListItem == (e.kind != Kind::None), where);
            QVERIFY2(info.listStyle(p).kind == e.kind, where);
            QVERIFY2(p.level == e.level, where + " level " + QByteArray::number(p.level));
            QVERIFY2(p.itemIndex == e.index, where + " index " + QByteArray::number(p.itemIndex));
            // Photoshop stores no explicit indents for the predefined list styles
            QCOMPARE(p.firstLineIndent, 0.0);
            QCOMPARE(p.startIndent, 0.0);
            QCOMPARE(p.endIndent, 0.0);
        }
    }
}

void tst_TextListInfo::styles()
{
    const QString path = zooText(u"list_numbered"_s);
    if (path.isEmpty())
        QSKIP("psd-zoo submodule not available");

    QPsdParser parser;
    parser.load(path);
    const auto infos = QPsdTextListInfo::fromParser(parser);
    QCOMPARE(infos.size(), 1);
    const auto styles = infos.first().listStyles();
    // The document list-style table holds all predefined styles
    QCOMPARE(styles.size(), 11);
    const QList<Kind> kinds {
        Kind::Decimal, Kind::UpperAlpha, Kind::LowerAlpha, Kind::UpperRoman, Kind::LowerRoman,
        Kind::Bullet, Kind::Bullet, Kind::Bullet, Kind::Bullet, Kind::Decimal, Kind::Decimal,
    };
    for (int i = 0; i < styles.size(); ++i) {
        QCOMPARE(styles.at(i).kind, kinds.at(i));
        QCOMPARE(styles.at(i).kindId, i < 6 ? i + 1 : (i < 9 ? 6 : i - 2));
        QCOMPARE(styles.at(i).startValue, 1);
        QCOMPARE(styles.at(i).prefix, QString());
        QCOMPARE(styles.at(i).suffix, kinds.at(i) == Kind::Bullet ? QString() : u"."_s);
    }
    QCOMPARE(styles.at(0).name, u"kPredefinedNumericListStyleTag"_s);
    QCOMPARE(styles.at(5).name, u"kPredefinedBulletListStyleTag"_s);

    const auto p = infos.first().paragraphs().first();
    QCOMPARE(p.listStyleIndex, 0);
    QCOMPARE(infos.first().listStyle(p).minimumDigits, 1);
}

void tst_TextListInfo::zeroPrefix()
{
    const QString path = zooText(u"list_numbered_zero_prefix"_s);
    if (path.isEmpty())
        QSKIP("psd-zoo submodule not available");

    QPsdParser parser;
    parser.load(path);
    const auto infos = QPsdTextListInfo::fromParser(parser);
    QCOMPARE(infos.size(), 1);
    const auto &info = infos.first();
    for (const auto &p : info.paragraphs()) {
        QCOMPARE(info.listStyle(p).name, u"kPredefinedSingleZeroPrefixNumericListStyleTag"_s);
        QCOMPARE(info.listStyle(p).kindId, 7);
        QCOMPARE(info.listStyle(p).minimumDigits, 2);
    }
}

void tst_TextListInfo::storedStyle()
{
    const QString path = zooText(u"list_numbered_nested_alpha"_s);
    if (path.isEmpty())
        QSKIP("psd-zoo submodule not available");

    QPsdParser parser;
    parser.load(path);
    const auto infos = QPsdTextListInfo::fromParser(parser);
    QCOMPARE(infos.size(), 1);
    const auto &info = infos.first();
    const auto styles = info.listStyles();
    const auto paragraphs = info.paragraphs();
    QCOMPARE(paragraphs.size(), 5);
    const QList<Kind> stored { Kind::Decimal, Kind::LowerAlpha, Kind::LowerAlpha, Kind::Decimal, Kind::Decimal };
    for (int i = 0; i < paragraphs.size(); ++i) {
        QCOMPARE(styles.at(paragraphs.at(i).storedListStyleIndex).kind, stored.at(i));
        QCOMPARE(paragraphs.at(i).listStyleIndex, 0);
    }
}

void tst_TextListInfo::bulletGlyph()
{
    const QString path = zooText(u"list_bullet"_s);
    if (path.isEmpty())
        QSKIP("psd-zoo submodule not available");

    QPsdParser parser;
    parser.load(path);
    const auto infos = QPsdTextListInfo::fromParser(parser);
    QCOMPARE(infos.size(), 1);
    const auto &info = infos.first();
    for (const auto &p : info.paragraphs()) {
        QCOMPARE(p.listStyleIndex, 5);
        QCOMPARE(info.listStyle(p).bullet, QString(QChar(0x2022)));
    }
}

void tst_TextListInfo::nonListText()
{
    const QString path = zooText(u"align_left"_s);
    if (path.isEmpty())
        QSKIP("psd-zoo submodule not available");

    QPsdParser parser;
    parser.load(path);
    const auto infos = QPsdTextListInfo::fromParser(parser);
    QCOMPARE(infos.size(), 1);
    const auto &info = infos.first();
    QVERIFY(info.isValid());
    QVERIFY(!info.hasListItems());
    QVERIFY(!info.paragraphs().isEmpty());
    for (const auto &p : info.paragraphs()) {
        QVERIFY(!p.isListItem);
        QCOMPARE(p.itemIndex, -1);
        QCOMPARE(info.listStyle(p).kind, Kind::None);
    }
}

// Every text layer of every psd-zoo .psd file is paired with the Txt2 text
// object named by its TySh TextIndex.
void tst_TextListInfo::allTextLayersMapped()
{
    if (m_zoo.isEmpty())
        QSKIP("psd-zoo submodule not available");
    QDir zoo(m_zoo);
    zoo.cdUp();

    int files = 0;
    int layers = 0;
    QDirIterator it(zoo.absolutePath(), { u"*.psd"_s }, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        QPsdParser parser;
        parser.load(path);
        const auto lmi = parser.layerAndMaskInformation();
        if (!lmi.additionalLayerInformation().contains("Txt2"))
            continue;
        const auto records = lmi.layerInfo().records();
        int textLayers = 0;
        for (const auto &record : records)
            textLayers += record.additionalLayerInformation().contains("TySh") ? 1 : 0;
        const auto infos = QPsdTextListInfo::fromParser(parser);
        QVERIFY2(infos.size() == textLayers,
                 qPrintable(u"%1: %2 of %3 text layers mapped"_s.arg(zoo.relativeFilePath(path)).arg(infos.size()).arg(textLayers)));
        for (auto i = infos.cbegin(); i != infos.cend(); ++i) {
            const auto textData = records.at(i.key()).additionalLayerInformation().value("TySh")
                                          .value<QPsdTypeToolObjectSetting>().textData().data();
            QVERIFY(textData.contains("TextIndex"));
            QCOMPARE(i.value().textObjectIndex(), textData.value("TextIndex").toInt());
        }
        ++files;
        layers += textLayers;
    }
    qDebug() << "checked" << layers << "text layers in" << files << "files";
    QVERIFY(files > 0);
}

void tst_TextListInfo::emptyInput()
{
    QVERIFY(QPsdTextListInfo::fromTxt2({}).isEmpty());
    QVERIFY(QPsdTextListInfo::fromParser(QPsdParser()).isEmpty());
    QVERIFY(!QPsdTextListInfo().isValid());
}

// Run lengths are read from the file; values near INT64_MAX must not overflow
// pos + length (checked by UBSan) and must still produce the paragraphs.
void tst_TextListInfo::hugeRunLengths()
{
    // The text is UTF-16BE "a\rb"; a literal with embedded NULs needs its size.
    const QByteArray txt2 =
        "/0 << /6 << /0 [ << /0 << /5 << >> >> >> ] >> /9 << /0 [ ] >> >>\n"
        "/1 << /1 [ << /0 << /0 (\xfe\xff\x00" "a\x00\r\x00" "b) /5 << /0 [ "
        "<< /0 << /0 << /5 << >> >> >> /1 9223372036854775807 >> "
        "<< /0 << /0 << /5 << >> >> >> /1 9223372036854775807 >> "
        "<< /0 << /0 << /5 << >> >> >> /1 -5 >> ] >> >> >> ] >>"_ba;
    const auto infos = QPsdTextListInfo::fromTxt2(txt2);
    QCOMPARE(infos.size(), 1);
    QCOMPARE(infos.first().paragraphs().size(), 2);
}

QTEST_MAIN(tst_TextListInfo)
#include "tst_textlistinfo.moc"
