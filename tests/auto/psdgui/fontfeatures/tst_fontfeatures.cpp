// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/qpsdfontfeatures.h>
#include <QtGui/QFont>
#include <QtGui/QFontDatabase>

class tst_FontFeatures : public QObject
{
    Q_OBJECT
private slots:
    void smallCapsSubstitutes();
    void missingFeature();
};

static bool robotoInstalled()
{
    return QFontDatabase::families().contains(QStringLiteral("Roboto"));
}

void tst_FontFeatures::smallCapsSubstitutes()
{
    if (!robotoInstalled())
        QSKIP("Roboto is not installed");
    QFont font(QStringLiteral("Roboto"));
    font.setPixelSize(40);
    QVERIFY(QtPsdGui::fontFeatureSubstitutesGlyphs(font, QStringLiteral("hello world"), "smcp"));
}

void tst_FontFeatures::missingFeature()
{
    if (!robotoInstalled())
        QSKIP("Roboto is not installed");
    QFont font(QStringLiteral("Roboto"));
    font.setPixelSize(40);
    QVERIFY(!QtPsdGui::fontFeatureSubstitutesGlyphs(font, QStringLiteral("hello world"), "zzzz"));
}

QTEST_MAIN(tst_FontFeatures)
#include "tst_fontfeatures.moc"
