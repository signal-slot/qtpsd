// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/qpsdlayerandmaskinformation.h>
#include <QtPsdCore/qpsdlayerinfo.h>
#include <QtPsdCore/qpsdlayerrecord.h>
#include <QtPsdCore/QPsdTextListInfo>
#include <QtPsdCore/qpsdtypetoolobjectsetting.h>
#include <QtPsdGui/QPsdTextLayerItem>

using namespace Qt::StringLiterals;

// Expected list attributes of the paragraphs of the psd-zoo text/list_* files.
// The values were read from each file's Photoshop-merged composite (Image
// Data): the marker glyphs and numbers shown there, and the nesting visible
// as indentation. Only font-independent data is asserted: no glyph pixels, no
// text layout.
namespace {

struct Para {
    QString text;
    int level;          // -1 = not a list item
    QString marker;     // shown marker, empty for plain paragraphs
    int listId;         // items of one list share the id
    int parentId;       // enclosing list id, -1 = top level
};

struct Layer {
    QString name;       // first layer text (paragraphs joined are checked per run)
    QList<Para> paras;
};

using Layers = QList<Layer>;

const QString B = u"•"_s;   // bullet seen at level 0
const QString SQ = u"▪"_s;  // filled square seen at level 1
const QString WB = u"◦"_s;  // white bullet seen at level 2

Para item(const QString &text, const QString &marker, int level = 0, int id = 0, int parent = -1)
{
    return { text, level, marker, id, parent };
}

Para plain(const QString &text)
{
    return { text, -1, {}, -1, -1 };
}

Layers simple(const QStringList &texts, const QStringList &markers)
{
    Layer layer;
    for (qsizetype i = 0; i < texts.size(); ++i)
        layer.paras.append(item(texts.at(i), markers.at(i)));
    return { layer };
}

const QStringList fruit = { u"Apples"_s, u"Pears"_s, u"Plums"_s };

QMap<QString, Layers> expectations()
{
    QMap<QString, Layers> m;
    m[u"list_bullet"_s] = simple(fruit, { B, B, B });
    m[u"list_bullet_bold_font"_s] = simple(fruit, { B, B, B });
    m[u"list_bullet_with_effect"_s] = simple(fruit, { B, B, B });
    m[u"list_bullet_centered"_s] = simple({ u"One"_s, u"Two"_s, u"Three"_s }, { B, B, B });
    m[u"list_bullet_colored"_s] = simple({ u"Red"_s, u"Green"_s, u"Blue"_s }, { B, B, B });
    m[u"list_bullet_paragraph_box"_s] = simple({ u"A first item long enough to wrap onto a second line"_s,
                                                  u"A second item that also wraps inside the box"_s,
                                                  u"Short"_s }, { B, B, B });
    m[u"list_numbered"_s] = simple(fruit, { u"1."_s, u"2."_s, u"3."_s });
    m[u"list_numbered_mixed_fonts"_s] = simple({ u"Regular"_s, u"Bold"_s, u"Italic"_s },
                                               { u"1."_s, u"2."_s, u"3."_s });
    m[u"list_numbered_zero_prefix"_s] = simple(fruit, { u"01."_s, u"02."_s, u"03."_s });
    m[u"list_numbered_paragraph_box"_s] = simple({ u"Measure the flour and sugar into a bowl"_s,
                                                    u"Stir until everything is combined"_s,
                                                    u"Bake"_s }, { u"1."_s, u"2."_s, u"3."_s });
    m[u"list_alpha_lower"_s] = simple(fruit, { u"a."_s, u"b."_s, u"c."_s });
    m[u"list_alpha_upper"_s] = simple(fruit, { u"A."_s, u"B."_s, u"C."_s });
    m[u"list_roman_lower"_s] = simple(fruit, { u"i."_s, u"ii."_s, u"iii."_s });
    m[u"list_roman_upper"_s] = simple(fruit, { u"I."_s, u"II."_s, u"III."_s });

    {
        QStringList texts, markers;
        for (int i = 1; i <= 12; ++i) {
            texts << u"Item %1"_s.arg(i);
            markers << u"%1."_s.arg(i);
        }
        m[u"list_numbered_long"_s] = simple(texts, markers);
    }

    m[u"list_nested"_s] = { { {}, {
        item(u"Fruit"_s, B), item(u"Apples"_s, SQ, 1, 1, 0), item(u"Pears"_s, SQ, 1, 1, 0),
        item(u"Bread"_s, B) } } };
    m[u"list_bullet_three_tiers"_s] = { { {}, {
        item(u"Food"_s, B), item(u"Fruit"_s, SQ, 1, 1, 0), item(u"Apples"_s, WB, 2, 2, 1),
        item(u"Pears"_s, WB, 2, 2, 1), item(u"Bread"_s, SQ, 1, 1, 0) } } };
    // Level-1 paragraphs store the lower-alpha style but Photoshop shows "1." "2."
    m[u"list_numbered_nested_alpha"_s] = { { {}, {
        item(u"Plan"_s, u"1."_s), item(u"Draft"_s, u"1."_s, 1, 1, 0), item(u"Review"_s, u"2."_s, 1, 1, 0),
        item(u"Build"_s, u"2."_s), item(u"Ship"_s, u"3."_s) } } };
    // A plain paragraph before the list: numbering starts at 1 on "Mix"
    m[u"list_mixed_with_plain"_s] = { { {}, {
        plain(u"Steps"_s), item(u"Mix"_s, u"1."_s), item(u"Bake"_s, u"2."_s), item(u"Serve"_s, u"3."_s) } } };
    // Two text layers, in layer record order: bullets, then numbers
    m[u"list_two_layers"_s] = {
        { {}, { item(u"Apples"_s, B), item(u"Pears"_s, B) } },
        { {}, { item(u"First"_s, u"1."_s), item(u"Second"_s, u"2."_s) } } };
    return m;
}

bool isBulletMarker(const QString &marker)
{
    return marker == B || marker == SQ || marker == WB;
}

} // namespace

class tst_TextListRuns : public QObject
{
    Q_OBJECT
private slots:
    void listRuns_data();
    void listRuns();
    void allListFilesCovered();
    void hugeRunLengths_data();
    void hugeRunLengths();
};

static QString zooDir()
{
    const QString dir = QFINDTESTDATA("../../3rdparty/psd-zoo/text");
    return (dir.isEmpty() || !QFileInfo(dir).isDir()) ? QString() : dir;
}

void tst_TextListRuns::listRuns_data()
{
    QTest::addColumn<QString>("name");
    const auto expected = expectations();
    for (auto it = expected.cbegin(); it != expected.cend(); ++it)
        QTest::newRow(qPrintable(it.key())) << it.key();
}

void tst_TextListRuns::listRuns()
{
    const QString dir = zooDir();
    if (dir.isEmpty())
        QSKIP("psd-zoo submodule not checked out");
    QFETCH(QString, name);
    const QString path = QDir(dir).filePath(name + u".psd"_s);
    if (!QFileInfo::exists(path))
        QSKIP("file not present in psd-zoo");

    const Layers layers = expectations().value(name);

    QPsdParser parser;
    parser.load(path);
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    const auto infos = QPsdTextListInfo::fromParser(parser);

    qsizetype layerIndex = 0;
    for (int i = 0; i < records.size(); ++i) {
        if (!records.at(i).additionalLayerInformation().contains("TySh"))
            continue;
        QVERIFY2(layerIndex < layers.size(), "more text layers than expected");
        const auto &expectedParas = layers.at(layerIndex++).paras;
        QVERIFY2(infos.contains(i), "no list info for the text layer");

        QPsdTextLayerItem layer(records.at(i), infos.value(i));
        const auto runs = layer.runs();
        QCOMPARE(runs.size(), expectedParas.size());

        for (qsizetype p = 0; p < runs.size(); ++p) {
            const auto &run = runs.at(p);
            const auto &exp = expectedParas.at(p);
            const QByteArray tag = QByteArray(name.toUtf8()) + " paragraph " + QByteArray::number(p);
            // One run per paragraph; the paragraph ends with the line break
            QVERIFY2(run.text.trimmed() == exp.text, tag.constData());
            QVERIFY2(run.listLevel == exp.level, tag.constData());
            QVERIFY2(run.listId == exp.listId, tag.constData());
            QVERIFY2(run.listParentId == exp.parentId, tag.constData());
            // Marker string and kind
            QVERIFY2(run.listMarker == exp.marker, tag + " marker " + run.listMarker.toUtf8());
            QVERIFY2(run.listBullet == isBulletMarker(exp.marker), tag.constData());
            // Indents in points as stored: none of the files sets a
            // paragraph indent, Photoshop's hanging indent comes from the list.
            QCOMPARE(run.firstLineIndent, 0.0);
            QCOMPARE(run.startIndent, 0.0);
            QCOMPARE(run.endIndent, 0.0);
            // The text is pushed right of the marker column only for list items
            if (exp.level >= 0)
                QVERIFY2(run.listGap > 0, tag.constData());
            else
                QCOMPARE(run.listGap, 0.0);
        }
    }
    QCOMPARE(layerIndex, layers.size());
}

// Every list_* file must have an expectation so new files are noticed.
void tst_TextListRuns::allListFilesCovered()
{
    const QString dir = zooDir();
    if (dir.isEmpty())
        QSKIP("psd-zoo submodule not checked out");
    const auto expected = expectations();
    const QStringList files = QDir(dir).entryList({ u"list_*.psd"_s }, QDir::Files, QDir::Name);
    if (files.isEmpty())
        QSKIP("no list_* files");
    for (const QString &f : files)
        QVERIFY2(expected.contains(QFileInfo(f).completeBaseName()), qPrintable(f + u" has no expectation"_s));
}

// Style run lengths come straight from the file. Two runs of 0x7FFFFFFF must
// not overflow the position sum, and the runs must never cover more text
// than there is.
void tst_TextListRuns::hugeRunLengths_data()
{
    QTest::addColumn<QByteArray>("lengths");
    QTest::newRow("int-max-twice") << QByteArray("2147483647 2147483647");
    QTest::newRow("int-max-thrice") << QByteArray("2147483647 2147483647 2147483647");
    QTest::newRow("beyond-int") << QByteArray("5000000000 3");
    QTest::newRow("negative") << QByteArray("-5 2147483647");
    QTest::newRow("valid") << QByteArray("2 3");
}

void tst_TextListRuns::hugeRunLengths()
{
    QFETCH(QByteArray, lengths);
    const int runCount = lengths.split(' ').size();
    QByteArray runs;
    for (int i = 0; i < runCount; ++i)
        runs += "<< /StyleSheet << /StyleSheetData << >> >> >> ";
    const QByteArray engine =
        "<< /EngineDict << /Editor << /Text (abcd\r) >> "
        "/StyleRun << /RunArray [ " + runs + "] /RunLengthArray [ " + lengths + " ] >> >> "
        "/DocumentResources << /FontSet [ ] /StyleSheetSet [ ] >> >>";

    QPsdDescriptor textData;
    textData.setData({ { "EngineData", engine } });
    QPsdTypeToolObjectSetting tysh;
    tysh.setTransform({ 1, 0, 0, 1, 0, 0 });
    tysh.setTextData(textData);
    QPsdLayerRecord record;
    record.setAdditionalLayerInformation({ { "TySh", QVariant::fromValue(tysh) } });

    QPsdTextLayerItem layer(record);
    const auto runs_ = layer.runs();
    QVERIFY(!runs_.isEmpty());
    QString all;
    for (const auto &run : runs_)
        all += run.text;
    // Never more text than the layer has
    QVERIFY2(all.size() <= 5, qPrintable(all));
    if (QByteArray(QTest::currentDataTag()) == "valid")
        QCOMPARE(all, u"abcd\n"_s);
}

QTEST_MAIN(tst_TextListRuns)
#include "tst_textlistruns.moc"
