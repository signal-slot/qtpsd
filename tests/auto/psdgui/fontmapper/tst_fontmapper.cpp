// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/QPsdFontMapper>
#include <QtGui/QFont>
#include <QtGui/QFontDatabase>

// Font resolution for the PostScript names found in PSD text layers.
// The assertions must hold on any host: weight/italic come from the name
// itself, and the family is only checked against the host's font database
// (installed family, an installed close match, or a generic fallback).

namespace {

QString normalize(const QString &name)
{
    QString n;
    for (const QChar &c : name) {
        if (c.isLetterOrNumber())
            n += c.toLower();
    }
    return n;
}

enum Category {
    Sans,
    Serif,
    Monospace
};

bool familyInstalled(const QString &normalizedFamily)
{
    const QStringList families = QFontDatabase::families();
    for (const QString &family : families) {
        if (normalize(family) == normalizedFamily)
            return true;
    }
    return false;
}

bool isGenericFamily(const QString &family, Category category)
{
    const QString n = normalize(family);
    switch (category) {
    case Serif:
        return n == "serif";
    case Monospace:
        return n == "monospace";
    case Sans:
        break;
    }
    return n == "sansserif";
}

// Whether the font carries a rendering fallback: either its primary family
// is installed, or one of its fallback families is the generic family of the
// expected category.
bool hasCloseFallback(const QFont &font, Category category)
{
    const QStringList list = font.families();
    if (list.isEmpty())
        return false;
    if (familyInstalled(normalize(list.first())))
        return true;
    for (const QString &family : list) {
        if (isGenericFamily(family, category))
            return true;
    }
    return false;
}

// A resolved font is acceptable if its family is the mapped family (or an
// installed family the mapper considers close), or it carries a generic
// fallback of the expected category.
bool fontIsAcceptable(const QFont &font, const QString &expectedFamily, Category category)
{
    const QString n = normalize(font.family());
    const QString e = normalize(expectedFamily);
    if (!e.isEmpty() && n == e)
        return true;
    if (familyInstalled(n))  // an installed close match
        return true;
    if (isGenericFamily(font.family(), category))
        return true;
    return hasCloseFallback(font, category);
}

} // namespace

class tst_FontMapper : public QObject
{
    Q_OBJECT

private slots:
    // Release the mapper's cached QFont objects while the application is
    // still alive; the font mapper singleton outlives it otherwise.
    void cleanupTestCase() { QPsdFontMapper::instance()->clearCache(); }

    void knownPostScriptNames_data();
    void knownPostScriptNames();
    void realFamilyPreferredWhenInstalled();
    void genericFallbackForUnknownNames();
    void genericFallbackKeepsStyle();
};

void tst_FontMapper::knownPostScriptNames_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<QString>("expectedFamily");
    QTest::addColumn<int>("weight");
    QTest::addColumn<bool>("italic");
    QTest::addColumn<int>("category");

    // PostScript names used by text layers in the ag-psd corpus.
    QTest::newRow("ArialMT")
        << "ArialMT" << "Arial" << int(QFont::Normal) << false << int(Sans);
    QTest::newRow("Arial-BoldMT")
        << "Arial-BoldMT" << "Arial" << int(QFont::Bold) << false << int(Sans);
    QTest::newRow("Arial-ItalicMT")
        << "Arial-ItalicMT" << "Arial" << int(QFont::Normal) << true << int(Sans);
    QTest::newRow("Arial-BoldItalicMT")
        << "Arial-BoldItalicMT" << "Arial" << int(QFont::Bold) << true << int(Sans);
    QTest::newRow("CourierNewPSMT")
        << "CourierNewPSMT" << "Courier New" << int(QFont::Normal) << false << int(Monospace);
    QTest::newRow("CourierNewPS-BoldMT")
        << "CourierNewPS-BoldMT" << "Courier New" << int(QFont::Bold) << false << int(Monospace);
    QTest::newRow("CourierNewPS-ItalicMT")
        << "CourierNewPS-ItalicMT" << "Courier New" << int(QFont::Normal) << true << int(Monospace);
    QTest::newRow("TimesNewRomanPSMT")
        << "TimesNewRomanPSMT" << "Times New Roman" << int(QFont::Normal) << false << int(Serif);
    QTest::newRow("TimesNewRomanPS-BoldMT")
        << "TimesNewRomanPS-BoldMT" << "Times New Roman" << int(QFont::Bold) << false << int(Serif);
    QTest::newRow("TimesNewRomanPS-ItalicMT")
        << "TimesNewRomanPS-ItalicMT" << "Times New Roman" << int(QFont::Normal) << true << int(Serif);
    QTest::newRow("Calibri")
        << "Calibri" << "Calibri" << int(QFont::Normal) << false << int(Sans);
    QTest::newRow("MyriadPro-Regular")
        << "MyriadPro-Regular" << "Myriad Pro" << int(QFont::Normal) << false << int(Sans);
    QTest::newRow("MyriadPro-Bold")
        << "MyriadPro-Bold" << "Myriad Pro" << int(QFont::Bold) << false << int(Sans);
    // Adobe style codes: "It" is italic, "BoldIt" is bold italic.
    QTest::newRow("MyriadPro-It")
        << "MyriadPro-It" << "Myriad Pro" << int(QFont::Normal) << true << int(Sans);
    QTest::newRow("MyriadPro-BoldIt")
        << "MyriadPro-BoldIt" << "Myriad Pro" << int(QFont::Bold) << true << int(Sans);
    QTest::newRow("AdobeInvisFont")
        << "AdobeInvisFont" << QString() << int(QFont::Normal) << false << int(Sans);
    QTest::newRow("MicrosoftYaHei")
        << "MicrosoftYaHei" << "Microsoft YaHei" << int(QFont::Normal) << false << int(Sans);
    QTest::newRow("NotoSansKR-Regular")
        << "NotoSansKR-Regular" << "Noto Sans KR" << int(QFont::Normal) << false << int(Sans);
    QTest::newRow("GargleRg-Italic")
        << "GargleRg-Italic" << "Gargle Rg" << int(QFont::Normal) << true << int(Sans);
    QTest::newRow("Helvetica-Bold")
        << "Helvetica-Bold" << "Helvetica" << int(QFont::Bold) << false << int(Sans);
    QTest::newRow("Helvetica-BoldOblique")
        << "Helvetica-BoldOblique" << "Helvetica" << int(QFont::Bold) << true << int(Sans);
    QTest::newRow("Helvetica-Light")
        << "Helvetica-Light" << "Helvetica" << int(QFont::Light) << false << int(Sans);
}

void tst_FontMapper::knownPostScriptNames()
{
    QFETCH(QString, name);
    QFETCH(QString, expectedFamily);
    QFETCH(int, weight);
    QFETCH(bool, italic);
    QFETCH(int, category);

    const QFont font = QPsdFontMapper::instance()->resolveFont(name);

    QCOMPARE(int(font.weight()), weight);
    QCOMPARE(font.italic(), italic);
    QVERIFY2(fontIsAcceptable(font, expectedFamily, Category(category)),
             qPrintable(QStringLiteral("%1 resolved to family '%2' (fallbacks: %3)")
                            .arg(name, font.family(), font.families().join(u','))));
}

void tst_FontMapper::realFamilyPreferredWhenInstalled()
{
    // The resolved family is the real family name on every host, whether
    // the font is installed or not; installed hosts must select it.
    const QFont font = QPsdFontMapper::instance()->resolveFont("Arial-BoldMT");

    QCOMPARE(normalize(font.family()), QStringLiteral("arial"));
    if (familyInstalled("arial"))
        QCOMPARE(font.families().size(), 1);  // no fallback needed
    else
        QVERIFY2(hasCloseFallback(font, Sans),
                 qPrintable(font.families().join(u',')));

    QCOMPARE(int(font.weight()), int(QFont::Bold));
    QVERIFY(!font.italic());
}

void tst_FontMapper::genericFallbackForUnknownNames()
{
    auto *mapper = QPsdFontMapper::instance();

    const QFont plain = mapper->resolveFont("ThisFontWillNeverBeInstalled9000");
    QVERIFY2(hasCloseFallback(plain, Sans),
             qPrintable(plain.families().join(u',')));
    QCOMPARE(int(plain.weight()), int(QFont::Normal));
    QVERIFY(!plain.italic());

    // Family roots with known categories keep generic metrics close.
    const QFont mono = mapper->resolveFont("CourierCloneMT");
    QVERIFY2(hasCloseFallback(mono, Monospace),
             qPrintable(mono.families().join(u',')));

    const QFont serif = mapper->resolveFont("GeorgiaCloneRegular");
    QVERIFY2(hasCloseFallback(serif, Serif),
             qPrintable(serif.families().join(u',')));
}

void tst_FontMapper::genericFallbackKeepsStyle()
{
    auto *mapper = QPsdFontMapper::instance();

    const QFont italic = mapper->resolveFont("ThisFontWillNeverBeInstalled9000-Italic");
    QVERIFY2(hasCloseFallback(italic, Sans),
             qPrintable(italic.families().join(u',')));
    QVERIFY(italic.italic());

    const QFont light = mapper->resolveFont("ThisFontWillNeverBeInstalled9000-Light");
    QCOMPARE(int(light.weight()), int(QFont::Light));

    const QFont boldItalic = mapper->resolveFont("ThisFontWillNeverBeInstalled9000-BoldItalic");
    QCOMPARE(int(boldItalic.weight()), int(QFont::Bold));
    QVERIFY(boldItalic.italic());
}

QTEST_MAIN(tst_FontMapper)
#include "tst_fontmapper.moc"
