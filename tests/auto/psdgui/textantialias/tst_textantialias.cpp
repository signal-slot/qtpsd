// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdTypeToolObjectSetting>
#include <QtPsdCore/qpsdlayerrecord.h>
#include <QtPsdGui/QPsdTextLayerItem>

using namespace Qt::StringLiterals;

// The type tool descriptor's AntA value switches text antialiasing off only
// when it is 'Anno'. The descriptor is built in memory, so neither fonts nor
// the psd-zoo submodule are needed.
class tst_TextAntialias : public QObject
{
    Q_OBJECT
private slots:
    void antialiased_data();
    void antialiased();
    void method_data();
    void method();
    void missing();
    void notAnEnum();
};

namespace {

QPsdLayerRecord makeRecord(const QHash<QByteArray, QVariant> &textData)
{
    QPsdDescriptor descriptor;
    descriptor.setData(textData);
    QPsdTypeToolObjectSetting tysh;
    tysh.setTextData(descriptor);

    QHash<QByteArray, QVariant> ali;
    ali.insert("TySh", QVariant::fromValue(tysh));
    QPsdLayerRecord record;
    record.setAdditionalLayerInformation(ali);
    return record;
}

QVariant antAValue(const QByteArray &value)
{
    QPsdEnum e;
    e.setType("Annt");
    e.setValue(value);
    return QVariant::fromValue(e);
}

} // namespace

void tst_TextAntialias::antialiased_data()
{
    QTest::addColumn<QByteArray>("mode");
    QTest::addColumn<bool>("expected");

    QTest::newRow("Anno (none)") << QByteArray("Anno") << false;
    QTest::newRow("Anni (sharp)") << QByteArray("Anni") << true;
    QTest::newRow("AnCr (crisp)") << QByteArray("AnCr") << true;
    QTest::newRow("AnSt (strong)") << QByteArray("AnSt") << true;
    QTest::newRow("AnSm (smooth)") << QByteArray("AnSm") << true;
    QTest::newRow("Anst") << QByteArray("Anst") << true;
    QTest::newRow("Ashr") << QByteArray("Ashr") << true;
}

void tst_TextAntialias::antialiased()
{
    QFETCH(QByteArray, mode);
    QFETCH(bool, expected);

    QHash<QByteArray, QVariant> data;
    data.insert("AntA", antAValue(mode));
    const QPsdTextLayerItem layer(makeRecord(data));
    QCOMPARE(layer.isAntialiased(), expected);
}

// The AntA values Photoshop writes (psd-zoo text/anti_alias_*.psd)
void tst_TextAntialias::method_data()
{
    QTest::addColumn<QByteArray>("mode");
    QTest::addColumn<QPsdTextLayerItem::AntiAliasMethod>("expected");

    using M = QPsdTextLayerItem::AntiAliasMethod;
    QTest::newRow("Anno (none)") << QByteArray("Anno") << M::None;
    QTest::newRow("antiAliasSharp") << QByteArray("antiAliasSharp") << M::Sharp;
    QTest::newRow("AnCr (crisp)") << QByteArray("AnCr") << M::Crisp;
    QTest::newRow("AnSt (strong)") << QByteArray("AnSt") << M::Strong;
    QTest::newRow("AnSm (smooth)") << QByteArray("AnSm") << M::Smooth;
    QTest::newRow("antiAliasPlatformLCD") << QByteArray("antiAliasPlatformLCD") << M::Other;
}

void tst_TextAntialias::method()
{
    QFETCH(QByteArray, mode);
    QFETCH(QPsdTextLayerItem::AntiAliasMethod, expected);

    QHash<QByteArray, QVariant> data;
    data.insert("AntA", antAValue(mode));
    const QPsdTextLayerItem layer(makeRecord(data));
    QCOMPARE(layer.antiAliasMethod(), expected);
}

void tst_TextAntialias::missing()
{
    const QPsdTextLayerItem layer(makeRecord({}));
    QVERIFY(layer.isAntialiased());
    QCOMPARE(layer.antiAliasMethod(), QPsdTextLayerItem::AntiAliasMethod::Other);
}

// A value that is not an enum is ignored and leaves antialiasing on
void tst_TextAntialias::notAnEnum()
{
    QHash<QByteArray, QVariant> data;
    data.insert("AntA", u"Anno"_s);
    const QPsdTextLayerItem layer(makeRecord(data));
    QVERIFY(layer.isAntialiased());
}

QTEST_MAIN(tst_TextAntialias)
#include "tst_textantialias.moc"
