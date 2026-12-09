// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Vertical text carries an identity TySh transform, so its direction is
// only in the text descriptor (Ornt = Vrtc) and the engine data
// (WritingDirection 2). QPsdTextLayerItem::orientation() decodes it.
// Facts are read from Photoshop-authored psd-zoo files.

#include <QtTest/QtTest>

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/qpsdlayerinfo.h>
#include <QtPsdCore/qpsdlayerrecord.h>
#include <QtPsdGui/QPsdTextLayerItem>

using namespace Qt::StringLiterals;

class tst_textorientation : public QObject
{
    Q_OBJECT
private slots:
    void verticalIsVertical();
    void othersAreHorizontal();
    void defaultIsHorizontal();
};

static QString zooTextDir()
{
    return QFINDTESTDATA("../../3rdparty/psd-zoo/text");
}

static QList<Qt::Orientation> orientations(const QString &psd)
{
    QPsdParser parser;
    parser.load(psd);
    QList<Qt::Orientation> result;
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    for (const auto &record : records) {
        if (!record.additionalLayerInformation().contains(QByteArrayLiteral("TySh")))
            continue;
        result.append(QPsdTextLayerItem(record).orientation());
    }
    return result;
}

void tst_textorientation::verticalIsVertical()
{
    const QString dir = zooTextDir();
    if (dir.isEmpty())
        QSKIP("psd-zoo submodule not available");
    const auto list = orientations(QDir(dir).filePath(u"vertical.psd"_s));
    QVERIFY(!list.isEmpty());
    for (const auto o : list)
        QCOMPARE(o, Qt::Vertical);
}

void tst_textorientation::othersAreHorizontal()
{
    const QString dir = zooTextDir();
    if (dir.isEmpty())
        QSKIP("psd-zoo submodule not available");
    const auto files = QDir(dir).entryList({ u"*.psd"_s }, QDir::Files, QDir::Name);
    QVERIFY(files.size() > 10);
    int checked = 0;
    for (const auto &name : files) {
        if (name == "vertical.psd"_L1)
            continue;
        for (const auto o : orientations(QDir(dir).filePath(name))) {
            QVERIFY2(o == Qt::Horizontal, qPrintable(name));
            ++checked;
        }
    }
    QVERIFY(checked > 10);
}

void tst_textorientation::defaultIsHorizontal()
{
    QCOMPARE(QPsdTextLayerItem().orientation(), Qt::Horizontal);
}

QTEST_MAIN(tst_textorientation)
#include "tst_textorientation.moc"
