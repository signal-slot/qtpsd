// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtTest/QtTest>

// Every additional layer information key found in the ag-psd and psd-tools
// corpora must have a plugin, and the plugin must consume exactly the block
// length. Both problems are reported by the parser as warnings
// ("not supported", "plugin consumed N bytes of M"), which are collected here.

namespace {
QStringList *g_warnings = nullptr;
QtMessageHandler g_previous = nullptr;

void handler(QtMsgType type, const QMessageLogContext &context, const QString &msg)
{
    if (g_warnings && type >= QtWarningMsg)
        g_warnings->append(msg);
    else if (g_previous)
        g_previous(type, context, msg);
}

// Keys that are known to be broken but are owned by other plan items. A
// warning that mentions one of these keys is tolerated.
const QByteArrayList &allowedKeys()
{
    static const QByteArrayList keys = {
        // shmd, lfx2, lmfx, iOpa, Patt/Pat2/Pat3: owned by other items
        "shmd", "lfx2", "lmfx", "iOpa", "Patt", "Pat2", "Pat3",
        // CgEd (clarity/grain adjustments), artboards, frames: added by Plan #1
        "CgEd", "artb", "artd", "abdd", "PlLd", "SoLd", "SoLE",
        // Not a layer key: QPsdColorSpace reports out-of-range colour space ids
        // read from files (e.g. sai/src.psd); covered by tst_colorspaceid.
        "unknown colour space id",
    };
    return keys;
}
}

class tst_AdditionalLayerInfo : public QObject
{
    Q_OBJECT
private slots:
    void parse_data();
    void parse();
};

// Only *.psd: the *.psb files of the corpora fail in the file header
// ("Version error") before any layer key is read; PSB support is owned by Plan #1.
static void addFiles(const QString &root)
{
    QDirIterator it(root, {"*.psd"}, QDir::Files, QDirIterator::Subdirectories);
    const QDir base(root);
    while (it.hasNext()) {
        const QString path = it.next();
        QTest::newRow(base.relativeFilePath(path).toLatin1().constData()) << path;
    }
}

void tst_AdditionalLayerInfo::parse_data()
{
    QTest::addColumn<QString>("psd");
    addFiles(QFINDTESTDATA("../../3rdparty/ag-psd/test/"));
    addFiles(QFINDTESTDATA("../../3rdparty/psd-tools/tests/psd_files/"));
}

void tst_AdditionalLayerInfo::parse()
{
    QFETCH(QString, psd);

    QStringList warnings;
    g_warnings = &warnings;
    g_previous = qInstallMessageHandler(handler);
    {
        QPsdParser parser;
        parser.load(psd);
    }
    qInstallMessageHandler(g_previous);
    g_warnings = nullptr;

    QStringList failures;
    for (const QString &w : std::as_const(warnings)) {
        // Colour space id warnings are about colour data, not about layer keys.
        bool allowed = w.contains(QLatin1String("unknown colour space id"));
        for (const QByteArray &key : allowedKeys()) {
            if (w.contains(QString::fromLatin1(key))) {
                allowed = true;
                break;
            }
        }
        if (!allowed)
            failures << w;
    }
    QVERIFY2(failures.isEmpty(), qPrintable(failures.join('\n')));
}

QTEST_MAIN(tst_AdditionalLayerInfo)
#include "tst_additionallayerinfo.moc"
