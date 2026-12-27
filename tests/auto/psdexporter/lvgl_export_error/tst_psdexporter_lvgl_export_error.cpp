// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRandomGenerator>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include "lvglcapture.h"

using namespace Qt::StringLiterals;

// Error path of the LVGL export: inputs that cannot be loaded must give an
// error (no crash, no hang) and must not leave a partial main_screen.c.
class tst_LvglExportError : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void unloadable_data();
    void unloadable();
};

void tst_LvglExportError::initTestCase()
{
    QVERIFY(QPsdExporterPlugin::keys().contains("LVGL"));
}

void tst_LvglExportError::unloadable_data()
{
    QTest::addColumn<QByteArray>("content");
    QTest::addColumn<bool>("exists");

    QTest::newRow("missing") << QByteArray() << false;
    QTest::newRow("empty") << QByteArray() << true;
    QTest::newRow("truncated-header") << QByteArray("8BPS\x00\x01\x00\x00\x00\x00\x00\x00", 12) << true;
    QTest::newRow("signature-only") << QByteArray("8BPS") << true;

    QByteArray random(4096, Qt::Uninitialized);
    QRandomGenerator rng(12345);
    for (auto &c : random)
        c = char(rng.bounded(256));
    random[0] = 'X'; // never a valid "8BPS" signature
    QTest::newRow("random-bytes") << random << true;
}

void tst_LvglExportError::unloadable()
{
    QFETCH(QByteArray, content);
    QFETCH(bool, exists);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString psd = dir.filePath(u"input.psd"_s);
    if (exists) {
        QFile f(psd);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(content);
    }
    const QString out = dir.filePath(u"out"_s);

    const auto r = LvglCapture::exportLvgl(psd, out);
    QVERIFY2(!r.ok, "export of an unloadable file must fail");
    QVERIFY(!r.error.isEmpty());
    QVERIFY2(!QFileInfo::exists(out + u"/main_screen.c"_s), "partial main_screen.c written");
}

QTEST_MAIN(tst_LvglExportError)
#include "tst_psdexporter_lvgl_export_error.moc"
