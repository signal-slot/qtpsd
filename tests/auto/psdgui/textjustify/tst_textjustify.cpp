// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/qpsdlayerandmaskinformation.h>
#include <QtPsdCore/qpsdlayerinfo.h>
#include <QtPsdCore/qpsdlayerrecord.h>
#include <QtPsdGui/QPsdTextLayerItem>

using namespace Qt::StringLiterals;

// Paragraph justification: the alignment picked for each Photoshop
// Justification value and how a justified line is stretched. Only layout
// attributes and arithmetic are checked, no fonts and no glyph pixels.
class tst_TextJustify : public QObject
{
    Q_OBJECT
private slots:
    void paragraphAlignment_data();
    void paragraphAlignment();
    void justifiedSpacing_data();
    void justifiedSpacing();
    void zooRuns_data();
    void zooRuns();
    void ligatureFlags_data();
    void ligatureFlags();
};

void tst_TextJustify::paragraphAlignment_data()
{
    QTest::addColumn<int>("justification");
    QTest::addColumn<int>("alignment");
    QTest::addColumn<int>("lastLineAlignment");
    QTest::addColumn<bool>("justifyAll");

    QTest::newRow("0 left") << 0 << int(Qt::AlignLeft) << int(Qt::AlignLeft) << false;
    QTest::newRow("1 right") << 1 << int(Qt::AlignRight) << int(Qt::AlignLeft) << false;
    QTest::newRow("2 center") << 2 << int(Qt::AlignHCenter) << int(Qt::AlignLeft) << false;
    QTest::newRow("3 justify, last left") << 3 << int(Qt::AlignJustify) << int(Qt::AlignLeft) << false;
    QTest::newRow("4 justify, last right") << 4 << int(Qt::AlignJustify) << int(Qt::AlignRight) << false;
    QTest::newRow("5 justify, last centred") << 5 << int(Qt::AlignJustify) << int(Qt::AlignHCenter) << false;
    QTest::newRow("6 justify all") << 6 << int(Qt::AlignJustify) << int(Qt::AlignLeft) << true;
    QTest::newRow("unknown -1") << -1 << int(Qt::AlignJustify) << int(Qt::AlignLeft) << false;
    QTest::newRow("unknown 7") << 7 << int(Qt::AlignJustify) << int(Qt::AlignLeft) << false;
}

void tst_TextJustify::paragraphAlignment()
{
    QFETCH(int, justification);
    QFETCH(int, alignment);
    QFETCH(int, lastLineAlignment);
    QFETCH(bool, justifyAll);

    const auto mode = QPsdTextLayerItem::paragraphAlignment(justification);
    QCOMPARE(int(mode.alignment), alignment);
    QCOMPARE(int(mode.lastLineAlignment), lastLineAlignment);
    QCOMPARE(mode.justifyAll, justifyAll);
}

void tst_TextJustify::justifiedSpacing_data()
{
    QTest::addColumn<qreal>("extra");
    QTest::addColumn<qreal>("spaceWidth");
    QTest::addColumn<int>("gaps");
    QTest::addColumn<qreal>("maxWordSpacing");
    QTest::addColumn<qreal>("wordSpacing");   // extra per pixel of space advance
    QTest::addColumn<qreal>("letterSpacing"); // extra per gap

    // Within the word spacing limit (133%): the spaces take all of it
    QTest::newRow("within limit") << 3.0 << 10.0 << 20 << 1.33 << 0.3 << 0.0;
    QTest::newRow("at limit") << 3.3 << 10.0 << 20 << 1.33 << 0.33 << 0.0;
    // Beyond the limit: spaces stay, every gap gets the same share
    QTest::newRow("beyond limit") << 22.0 << 10.0 << 22 << 1.33 << 0.0 << 1.0;
    QTest::newRow("larger limit") << 4.0 << 10.0 << 20 << 1.5 << 0.4 << 0.0;
    QTest::newRow("no word spacing allowed") << 2.0 << 10.0 << 20 << 1.0 << 0.0 << 0.1;
    // A single word is letter spaced
    QTest::newRow("no spaces") << 10.0 << 0.0 << 5 << 1.33 << 0.0 << 2.0;
    // Nothing to stretch
    QTest::newRow("no extra") << 0.0 << 10.0 << 20 << 1.33 << 0.0 << 0.0;
    QTest::newRow("too long") << -5.0 << 10.0 << 20 << 1.33 << 0.0 << 0.0;
    QTest::newRow("single character") << 5.0 << 0.0 << 0 << 1.33 << 0.0 << 0.0;
    QTest::newRow("nan") << qQNaN() << 10.0 << 20 << 1.33 << 0.0 << 0.0;
    QTest::newRow("inf") << qInf() << 10.0 << 20 << 1.33 << 0.0 << 0.0;
}

void tst_TextJustify::justifiedSpacing()
{
    QFETCH(qreal, extra);
    QFETCH(qreal, spaceWidth);
    QFETCH(int, gaps);
    QFETCH(qreal, maxWordSpacing);
    QFETCH(qreal, wordSpacing);
    QFETCH(qreal, letterSpacing);

    const auto spacing = QPsdTextLayerItem::justifiedSpacing(extra, spaceWidth, gaps, maxWordSpacing);
    QVERIFY2(qAbs(spacing.wordSpacing - wordSpacing) < 1e-9, qPrintable(QString::number(spacing.wordSpacing)));
    QVERIFY2(qAbs(spacing.letterSpacing - letterSpacing) < 1e-9, qPrintable(QString::number(spacing.letterSpacing)));
    // Whatever is stretched adds up to the missing width
    if (wordSpacing > 0 || letterSpacing > 0)
        QVERIFY(qAbs(spacing.wordSpacing * spaceWidth + spacing.letterSpacing * gaps - extra) < 1e-9);
}

// The justified psd-zoo files: both are "Justify All" (Justification 6) as
// their Photoshop composites show (the last line spans the box), with
// Photoshop's default word spacing limit of 133%.
void tst_TextJustify::zooRuns_data()
{
    QTest::addColumn<QString>("name");
    QTest::newRow("align_justify") << u"align_justify"_s;
    QTest::newRow("justify_all") << u"justify_all"_s;
}

void tst_TextJustify::zooRuns()
{
    const QString dir = QFINDTESTDATA("../../3rdparty/psd-zoo/text");
    if (dir.isEmpty() || !QFileInfo(dir).isDir())
        QSKIP("psd-zoo submodule not checked out");
    QFETCH(QString, name);
    const QString path = QDir(dir).filePath(name + u".psd"_s);
    if (!QFileInfo::exists(path))
        QSKIP("file not present in psd-zoo");

    QPsdParser parser;
    parser.load(path);
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    int textLayers = 0;
    for (const auto &record : records) {
        if (!record.additionalLayerInformation().contains("TySh"))
            continue;
        ++textLayers;
        QPsdTextLayerItem layer(record);
        QCOMPARE(layer.textType(), QPsdTextLayerItem::TextType::ParagraphText);
        const auto runs = layer.runs();
        QVERIFY(!runs.isEmpty());
        for (const auto &run : runs) {
            QCOMPARE(int(run.alignment & Qt::AlignHorizontal_Mask), int(Qt::AlignJustify));
            QVERIFY(run.justifyAll);
            QCOMPARE(run.maxWordSpacing, 1.33);
        }
    }
    QCOMPARE(textLayers, 1);
}

void tst_TextJustify::ligatureFlags_data()
{
    QTest::addColumn<QString>("name");
    QTest::newRow("align_justify") << u"align_justify"_s;
    QTest::newRow("justify_all") << u"justify_all"_s;
}

// The parsed Ligatures / DiscretionaryLigatures engine-data flags of every
// style run (parsed values only, no rendering): psd-zoo has Ligatures true
// and DiscretionaryLigatures false everywhere.
void tst_TextJustify::ligatureFlags()
{
    const QString dir = QFINDTESTDATA("../../3rdparty/psd-zoo/text");
    if (dir.isEmpty() || !QFileInfo(dir).isDir())
        QSKIP("psd-zoo submodule not checked out");
    QFETCH(QString, name);
    const QString path = QDir(dir).filePath(name + u".psd"_s);
    if (!QFileInfo::exists(path))
        QSKIP("file not present in psd-zoo");

    QPsdParser parser;
    parser.load(path);
    int runCount = 0;
    for (const auto &record : parser.layerAndMaskInformation().layerInfo().records()) {
        if (!record.additionalLayerInformation().contains("TySh"))
            continue;
        QPsdTextLayerItem layer(record);
        for (const auto &run : layer.runs()) {
            ++runCount;
            QVERIFY(run.ligatures);
            QVERIFY(!run.discretionaryLigatures);
        }
    }
    QVERIFY(runCount > 0);
}

QTEST_MAIN(tst_TextJustify)
#include "tst_textjustify.moc"
