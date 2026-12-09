// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/qpsdlayerandmaskinformation.h>
#include <QtPsdCore/qpsdlayerinfo.h>
#include <QtPsdCore/qpsdlayerrecord.h>
#include <QtPsdGui/QPsdTextLayerItem>

using namespace Qt::StringLiterals;

// Photoshop's Tracking is in 1/1000 em. text/tracking.psd has /Tracking 200 at
// /FontSize 36, so the spacing is 7.2 px; the Photoshop composite is 50.4 px
// (7 gaps) wider than the untracked text.
class tst_TextTracking : public QObject
{
    Q_OBJECT
private slots:
    void tracked();
    void untracked();
private:
    static QList<QPsdTextLayerItem::Run> runsOf(const QString &name);
};

QList<QPsdTextLayerItem::Run> tst_TextTracking::runsOf(const QString &name)
{
    QList<QPsdTextLayerItem::Run> result;
    const QString dir = QFINDTESTDATA("../../3rdparty/psd-zoo/text");
    if (dir.isEmpty() || !QFileInfo(dir).isDir())
        return result;
    const QString path = QDir(dir).filePath(name + u".psd"_s);
    if (!QFileInfo::exists(path))
        return result;
    QPsdParser parser;
    parser.load(path);
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    for (const auto &record : records) {
        if (!record.additionalLayerInformation().contains("TySh"))
            continue;
        QPsdTextLayerItem layer(record);
        result += layer.runs();
    }
    return result;
}

void tst_TextTracking::tracked()
{
    const auto runs = runsOf(u"tracking"_s);
    if (runs.isEmpty())
        QSKIP("psd-zoo text/tracking.psd not available");
    for (const auto &run : runs) {
        QCOMPARE(run.font.letterSpacingType(), QFont::AbsoluteSpacing);
        QVERIFY2(qAbs(run.font.letterSpacing() - 7.2) < 0.05, qPrintable(QString::number(run.font.letterSpacing())));
    }
}

void tst_TextTracking::untracked()
{
    const auto runs = runsOf(u"single_text_layer"_s);
    if (runs.isEmpty())
        QSKIP("psd-zoo text/single_text_layer.psd not available");
    for (const auto &run : runs)
        QCOMPARE(run.font.letterSpacing(), 0.0);
}

QTEST_MAIN(tst_TextTracking)
#include "tst_texttracking.moc"
