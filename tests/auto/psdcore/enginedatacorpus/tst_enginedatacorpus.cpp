// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdCore/QPsdEngineDataParser>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdLayerInfo>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdTypeToolObjectSetting>

// Parses every EngineData blob (TySh text data) of every text layer in the
// ag-psd and psd-tools corpora and checks structural invariants.

namespace {
QStringList g_messages;
QtMessageHandler g_prev = nullptr;
void collect(QtMsgType type, const QMessageLogContext &ctx, const QString &msg)
{
    if (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg)
        g_messages << msg;
    else if (g_prev && false)
        g_prev(type, ctx, msg);
}

// Row name -> reason, for rows known to fail (QEXPECT_FAIL). Currently empty:
// every row passes.
const QHash<QString, QString> &expectedFailures()
{
    static const QHash<QString, QString> h = {
    };
    return h;
}
}

class tst_EngineDataCorpus : public QObject
{
    Q_OBJECT
private slots:
    void parse_data();
    void parse();
};

static void collectFiles(const QString &root, QStringList *out)
{
    QDirIterator it(root, { "*.psd", "*.psb" }, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        out->append(it.next());
    out->sort();
}

void tst_EngineDataCorpus::parse_data()
{
    QTest::addColumn<QByteArray>("engineData");
    QTest::addColumn<QString>("expectedFailure");

    const QString root = QString::fromLatin1(CORPUS_ROOT);
    QStringList files;
    collectFiles(root + "/ag-psd/test", &files);
    collectFiles(root + "/psd-tools/tests/psd_files", &files);
    if (files.isEmpty())
        QSKIP("corpora not checked out");

    int rows = 0;
    for (const QString &file : files) {
        QPsdParser parser;
        g_messages.clear();
        g_prev = qInstallMessageHandler(collect);
        parser.load(file);
        qInstallMessageHandler(g_prev);
        const auto records = parser.layerAndMaskInformation().layerInfo().records();
        for (int i = 0; i < records.size(); ++i) {
            const auto ali = records.at(i).additionalLayerInformation();
            if (!ali.contains("TySh"))
                continue;
            const auto tysh = ali.value("TySh").value<QPsdTypeToolObjectSetting>();
            const QByteArray blob = tysh.textData().data().value("EngineData").toByteArray();
            const QString name = file.mid(root.size() + 1) + QLatin1Char('#') + QString::number(i);
            QTest::newRow(qPrintable(name)) << blob << expectedFailures().value(name);
            ++rows;
        }
    }
    qInfo() << rows << "text layers in" << files.size() << "files";
}

void tst_EngineDataCorpus::parse()
{
    QFETCH(QByteArray, engineData);
    QFETCH(QString, expectedFailure);

    QString failure;
    auto fail = [&](const QString &s) { if (failure.isEmpty()) failure = s; };

    if (engineData.isEmpty()) {
        fail("empty EngineData blob");
    } else {
        QPsdEngineDataParser::ParseError err;
        g_messages.clear();
        g_prev = qInstallMessageHandler(collect);
        const QCborMap data = QPsdEngineDataParser::parseEngineData(engineData, &err);
        qInstallMessageHandler(g_prev);
        if (err)
            fail("parse error: " + err.errorMessage);
        if (!g_messages.isEmpty())
            fail("warning: " + g_messages.first());

        const auto res = data.value("DocumentResources"_L1).toMap();
        const auto dict = data.value("EngineDict"_L1).toMap();
        const QString text = dict.value("Editor"_L1).toMap().value("Text"_L1).toString();
        if (text.isEmpty())
            fail("editor text empty");

        const auto fontCount = res.value("FontSet"_L1).toArray().size();
        for (const char *key : { "StyleRun", "ParagraphRun" }) {
            const auto run = dict.value(QLatin1String(key)).toMap();
            qint64 sum = 0;
            for (const auto &v : run.value("RunLengthArray"_L1).toArray())
                sum += v.toInteger();
            if (sum != text.size())
                fail(QString("%1 length sum %2 != text length %3").arg(key).arg(sum).arg(text.size()));
        }
        const auto runs = dict.value("StyleRun"_L1).toMap().value("RunArray"_L1).toArray();
        for (const auto &r : runs) {
            const auto sheet = r.toMap().value("StyleSheet"_L1).toMap().value("StyleSheetData"_L1).toMap();
            if (!sheet.contains("Font"_L1))
                continue; // inherits the base style sheet
            const auto idx = sheet.value("Font"_L1).toInteger();
            if (idx < 0 || idx >= fontCount) {
                fail(QString("font index %1 outside FontSet (%2)").arg(idx).arg(fontCount));
                break;
            }
        }
    }

    if (!expectedFailure.isEmpty()) {
        QEXPECT_FAIL("", qPrintable(expectedFailure), Continue);
    }
    QVERIFY2(failure.isEmpty(), qPrintable(failure));
}

QTEST_GUILESS_MAIN(tst_EngineDataCorpus)
#include "tst_enginedatacorpus.moc"
