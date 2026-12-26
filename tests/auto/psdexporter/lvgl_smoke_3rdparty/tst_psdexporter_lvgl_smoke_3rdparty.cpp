// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFileInfo>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include "lvglcapture.h"

using namespace Qt::StringLiterals;

// Crash-only smoke test: every PSD/PSB of the ag-psd and psd-tools submodules
// is exported with the LVGL exporter. These files come from third-party PSD
// libraries and are never ground truth, so nothing is compared with their
// PNGs, data.json or other outputs and nothing is scored. A row passes when
// the export finishes (no crash, assert or hang) and writes main_screen.c.
// There is no LVGL capture.
class tst_LvglSmoke3rdParty : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void smoke_data();
    void smoke();
};

void tst_LvglSmoke3rdParty::initTestCase()
{
    QVERIFY(QPsdExporterPlugin::keys().contains("LVGL"));
}

void tst_LvglSmoke3rdParty::smoke_data()
{
    QTest::addColumn<QString>("path");

    int count = 0;
    for (const QString &base : { QStringLiteral(AG_PSD_DIR), QStringLiteral(PSD_TOOLS_DIR) }) {
        QStringList files;
        QDirIterator it(base, { u"*.psd"_s, u"*.psb"_s }, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext())
            files.append(it.next());
        files.sort();
        const QString name = QFileInfo(base).fileName();
        for (const QString &f : std::as_const(files)) {
            QTest::newRow(qPrintable(name + u"/"_s + QDir(base).relativeFilePath(f))) << f;
            ++count;
        }
    }
    if (count == 0)
        QSKIP("ag-psd / psd-tools submodules are not checked out");
}

void tst_LvglSmoke3rdParty::smoke()
{
    QFETCH(QString, path);

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString out = tmp.path() + u"/export"_s;
    const LvglCapture::Export e = LvglCapture::exportLvgl(path, out);
    QVERIFY2(e.ok, qPrintable(e.error));
    QVERIFY(QFileInfo::exists(out + u"/main_screen.c"_s));
}

QTEST_MAIN(tst_LvglSmoke3rdParty)
#include "tst_psdexporter_lvgl_smoke_3rdparty.moc"
