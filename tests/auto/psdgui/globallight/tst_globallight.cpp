// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtCore/QtEndian>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdImageResourceBlock>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

using namespace Qt::StringLiterals;

// The document global light is exposed from image resources 1037 / 1049.
class tst_GlobalLight : public QObject
{
    Q_OBJECT
private slots:
    void matchesResources_data();
    void matchesResources();
    void defaults();
};

void tst_GlobalLight::matchesResources_data()
{
    QTest::addColumn<QString>("name");
    QTest::newRow("drop_shadow") << u"drop_shadow"_s;
    QTest::newRow("global_light") << u"global_light"_s;
}

void tst_GlobalLight::matchesResources()
{
    QFETCH(QString, name);
    const QString dir = QFINDTESTDATA("../../3rdparty/psd-zoo/effect");
    const QString path = QDir(dir).filePath(name + u".psd"_s);
    if (dir.isEmpty() || !QFileInfo::exists(path))
        QSKIP("psd-zoo effect files not available");

    QPsdParser parser;
    parser.load(path);

    std::optional<qint32> angle, altitude;
    for (const auto &block : parser.imageResources().imageResourceBlocks()) {
        const QByteArray data = block.data();
        if (data.size() < 4)
            continue;
        const qint32 value = qFromBigEndian<qint32>(data.constData());
        if (block.id() == 1037)
            angle = value;
        else if (block.id() == 1049)
            altitude = value;
    }
    QVERIFY(angle.has_value());
    QCOMPARE(*angle, 90);

    QPsdGuiLayerTreeItemModel model;
    model.fromParser(parser);
    QCOMPARE(model.globalLightAngle(), qreal(*angle));
    QCOMPARE(model.globalLightAltitude(), altitude ? qreal(*altitude) : qreal(30));
}

void tst_GlobalLight::defaults()
{
    QPsdGuiLayerTreeItemModel model;
    QCOMPARE(model.globalLightAngle(), qreal(120));
    QCOMPARE(model.globalLightAltitude(), qreal(30));
}

QTEST_MAIN(tst_GlobalLight)
#include "tst_globallight.moc"
