// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

using namespace Qt::StringLiterals;

// Crash smoke: every PSD/PSB in the third-party corpora must export through
// the React Native exporter without crashing, asserting or hanging, and must
// produce a components/*.tsx file whose brackets balance. Nothing about the
// appearance or content of the output is checked: the ag-psd and psd-tools
// files are crash-only inputs.
class tst_PsdExporterReactNativeSmoke : public QObject
{
    Q_OBJECT
private slots:
    void exportsWithoutCrash_data();
    void exportsWithoutCrash();
};

static bool bracketsBalance(const QString &code)
{
    // Skip string literals, template literals and comments so that brackets
    // inside layer names or text content do not count.
    QList<QChar> stack;
    const int n = code.size();
    for (int i = 0; i < n; ++i) {
        const QChar c = code.at(i);
        if (c == u'"' || c == u'\'' || c == u'`') {
            const QChar quote = c;
            for (++i; i < n && code.at(i) != quote; ++i) {
                if (code.at(i) == u'\\')
                    ++i;
            }
            continue;
        }
        if (c == u'/' && i + 1 < n && code.at(i + 1) == u'/') {
            while (i < n && code.at(i) != u'\n')
                ++i;
            continue;
        }
        if (c == u'/' && i + 1 < n && code.at(i + 1) == u'*') {
            const int end = code.indexOf(u"*/"_s, i + 2);
            if (end < 0)
                return false;
            i = end + 1;
            continue;
        }
        if (c == u'{' || c == u'[' || c == u'(') {
            stack.append(c);
        } else if (c == u'}' || c == u']' || c == u')') {
            const QChar open = c == u'}' ? u'{' : c == u']' ? u'[' : u'(';
            if (stack.isEmpty() || stack.takeLast() != open)
                return false;
        }
    }
    return stack.isEmpty();
}

void tst_PsdExporterReactNativeSmoke::exportsWithoutCrash_data()
{
    QTest::addColumn<QString>("file");

    const QStringList roots = {
        u"../../3rdparty/psd-zoo"_s,
        u"../../3rdparty/ag-psd"_s,
        u"../../3rdparty/psd-tools"_s,
    };
    int count = 0;
    for (const QString &root : roots) {
        const QString dir = QFINDTESTDATA(root);
        if (dir.isEmpty() || !QDir(dir).exists())
            continue;
        QDirIterator it(dir, {u"*.psd"_s, u"*.psb"_s}, QDir::Files,
                        QDirIterator::Subdirectories);
        QStringList files;
        while (it.hasNext())
            files << it.next();
        files.sort();
        const QDir base(dir);
        for (const QString &f : std::as_const(files)) {
            QTest::newRow(qPrintable(QFileInfo(dir).fileName() + u'/' + base.relativeFilePath(f)))
                << f;
            ++count;
        }
    }
    if (count == 0)
        QSKIP("psd-zoo, ag-psd and psd-tools submodules are not checked out");
}

void tst_PsdExporterReactNativeSmoke::exportsWithoutCrash()
{
    QFETCH(QString, file);

    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    QVERIFY2(plugin, "ReactNative exporter plugin not found");

    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(file);
    if (model.size().isEmpty())
        QSKIP("input has no loadable document");

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(plugin->exportTo(&model, dir.path(), config));

    QDirIterator it(dir.filePath(u"components"_s), {u"*.tsx"_s}, QDir::Files);
    QVERIFY2(it.hasNext(), "no components/*.tsx was written");
    while (it.hasNext()) {
        QFile f(it.next());
        QVERIFY(f.open(QIODevice::ReadOnly | QIODevice::Text));
        const QString code = QString::fromUtf8(f.readAll());
        QVERIFY2(bracketsBalance(code),
                 qPrintable(u"unbalanced brackets in "_s + f.fileName()));
    }
}

QTEST_MAIN(tst_PsdExporterReactNativeSmoke)
#include "tst_psdexporter_reactnative_smoke.moc"
