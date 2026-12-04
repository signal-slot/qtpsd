// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdLayerTreeItemModel>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdSectionDividerSetting>

// Structural checks of QPsdLayerTreeItemModel over every file of the ag-psd
// and psd-tools corpora.
//
// Unbalanced dividers: a bounding divider without a matching open/closed
// folder record is ignored (the layers stay at the current level), as
// Photoshop and psd-tools do. An open/closed folder without a bounding
// divider simply extends to the bottom of its level.

using Type = QPsdSectionDividerSetting::Type;

class tst_LayerTreeCorpus : public QObject
{
    Q_OBJECT
private slots:
    void checkStructure_data();
    void checkStructure();
};

static QStringList collect(const QString &dirPath)
{
    QStringList files;
    if (dirPath.isEmpty())
        return files;
    QDirIterator it(dirPath, { "*.psd", "*.psb" }, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        files << it.next();
    files.sort();
    return files;
}

static Type dividerType(const QPsdLayerRecord &record)
{
    const auto ali = record.additionalLayerInformation();
    const char *key = ali.contains("lsdk") ? "lsdk" : "lsct";
    if (!ali.contains(key))
        return QPsdSectionDividerSetting::AnyOtherTypeOfLayer;
    return ali.value(key).value<QPsdSectionDividerSetting>().type();
}

void tst_LayerTreeCorpus::checkStructure_data()
{
    QTest::addColumn<QString>("path");
    const struct { const char *prefix; QString dir; } corpora[] = {
        { "ag-psd", QFINDTESTDATA("../../3rdparty/ag-psd/test/") },
        { "psd-tools", QFINDTESTDATA("../../3rdparty/psd-tools/tests/psd_files/") },
    };
    for (const auto &c : corpora) {
        const QDir base(c.dir);
        for (const auto &file : collect(c.dir))
            QTest::newRow(qPrintable(QStringLiteral("%1/%2").arg(QLatin1StringView(c.prefix), base.relativeFilePath(file)))) << file;
    }
}

void tst_LayerTreeCorpus::checkStructure()
{
    QFETCH(QString, path);

    QPsdParser parser;
    parser.load(path);
    const auto records = parser.layerAndMaskInformation().layerInfo().records();

    QPsdLayerTreeItemModel model;
    model.fromParser(parser);

    const int n = records.size();

    // Expected structure from the raw divider sequence, bottom to top.
    QList<int> expectedDepth(n, -1);
    int openers = 0, closers = 0, strayClosers = 0;
    {
        int depth = 0;
        for (int i = 0; i < n; ++i) {
            const auto t = dividerType(records.at(i));
            if (t == QPsdSectionDividerSetting::BoundingSectionDivider)
                ++closers;
            if (t == QPsdSectionDividerSetting::OpenFolder || t == QPsdSectionDividerSetting::ClosedFolder)
                ++openers;
        }
        // Walk top to bottom: an opener increases the depth of what follows.
        for (int i = n - 1; i >= 0; --i) {
            const auto t = dividerType(records.at(i));
            if (t == QPsdSectionDividerSetting::BoundingSectionDivider) {
                if (depth == 0)
                    ++strayClosers;
                else
                    --depth;
                continue;
            }
            expectedDepth[i] = depth;
            if (t == QPsdSectionDividerSetting::OpenFolder || t == QPsdSectionDividerSetting::ClosedFolder)
                ++depth;
        }
    }
    // Open/closed markers balance, except for files that are unbalanced on disk.
    const int unclosedOpeners = openers - (closers - strayClosers);
    if (strayClosers == 0 && unclosedOpeners == 0)
        QCOMPARE(openers, closers);

    // Walk the model.
    QList<int> seen(n, 0);
    int folders = 0;
    std::function<void(const QModelIndex &, int)> walk = [&](const QModelIndex &parent, int depth) {
        const int rows = model.rowCount(parent);
        for (int r = 0; r < rows; ++r) {
            const auto idx = model.index(r, 0, parent);
            QVERIFY(idx.isValid());
            QCOMPARE(model.parent(idx), parent);
            const int rec = int(idx.internalId());
            QVERIFY(rec >= 0 && rec < n);
            seen[rec]++;
            QCOMPARE(depth, expectedDepth.at(rec));

            const auto *lr = model.layerRecord(idx);
            QVERIFY(lr);
            QCOMPARE(lr->isVisible(), records.at(rec).isVisible());
            QCOMPARE(lr->opacity(), records.at(rec).opacity());
            QCOMPARE(lr->name(), records.at(rec).name());

            const auto t = dividerType(records.at(rec));
            const bool isFolder = t == QPsdSectionDividerSetting::OpenFolder || t == QPsdSectionDividerSetting::ClosedFolder;
            const auto ft = model.folderType(idx);
            if (isFolder) {
                ++folders;
                QCOMPARE(ft, t == QPsdSectionDividerSetting::OpenFolder
                                 ? QPsdLayerTreeItemModel::FolderType::OpenFolder
                                 : QPsdLayerTreeItemModel::FolderType::ClosedFolder);
            } else {
                QCOMPARE(ft, QPsdLayerTreeItemModel::FolderType::NotFolder);
                QCOMPARE(model.rowCount(idx), 0);
            }

            // Clipping chain: a clipped layer needs a base at the same level.
            const auto base = model.clippingMaskIndex(idx);
            if (lr->clipping() == QPsdLayerRecord::Clipping::NonBase) {
                if (base.isValid()) {
                    QCOMPARE(model.parent(base), parent);
                    QCOMPARE(model.layerRecord(base)->clipping(), QPsdLayerRecord::Clipping::Base);
                    QVERIFY(base.internalId() < idx.internalId());
                }
                // else: clipped layer without a base in its level (dangling)
            } else {
                QVERIFY(!base.isValid());
            }

            walk(idx, depth + 1);
        }
    };
    walk({}, 0);

    // Every record exactly once, minus the bounding dividers.
    for (int i = 0; i < n; ++i) {
        const bool isDivider = dividerType(records.at(i)) == QPsdSectionDividerSetting::BoundingSectionDivider;
        QCOMPARE(seen.at(i), isDivider ? 0 : 1);
    }
    QCOMPARE(folders, openers);
}

QTEST_MAIN(tst_LayerTreeCorpus)
#include "tst_layertreecorpus.moc"
