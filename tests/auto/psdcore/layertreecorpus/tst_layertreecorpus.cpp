// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdLayerTreeItemModel>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdSectionDividerSetting>

// Structural checks of QPsdLayerTreeItemModel over every .psd/.psb of the
// ag-psd and psd-tools corpora:
//
//  - every layer record shows up exactly once, bounding dividers excepted;
//  - the open/closed folder markers balance;
//  - the nesting depth of every row matches the divider sequence;
//  - a clipped layer attaches to a valid base of its own level;
//  - visibility and opacity in the model equal the record values.
//
// Unbalanced dividers occur in real files. Like Photoshop and psd-tools, a
// bounding section divider without a matching open/closed folder is ignored:
// the layers below it simply stay at the current level. An open/closed folder
// without a bounding divider extends to the bottom of its level. Neither
// corpus has such a file today; both cases are accepted here and reported, so
// that a newly unbalanced file stays visible.

using Type = QPsdSectionDividerSetting::Type;

class tst_LayerTreeCorpus : public QObject
{
    Q_OBJECT
private slots:
    void checkStructure_data();
    void checkStructure();
};

static QStringList collectFiles(const QString &root)
{
    QStringList files;
    QDirIterator it(root, { "*.psd", "*.psb" }, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        files << it.next();
    files.sort();
    return files;
}

// Mirrors the lsdk/lsct lookup of QPsdLayerTreeItemModel::fromParser().
static Type dividerType(const QPsdLayerRecord &record)
{
    const auto ali = record.additionalLayerInformation();
    const QByteArray key = ali.contains("lsdk") ? QByteArrayLiteral("lsdk") : QByteArrayLiteral("lsct");
    if (!ali.contains(key))
        return Type::AnyOtherTypeOfLayer;
    return ali.value(key).value<QPsdSectionDividerSetting>().type();
}

static bool isOpener(Type t)
{
    return t == Type::OpenFolder || t == Type::ClosedFolder;
}

static bool isBoundingDivider(Type t)
{
    return t == Type::BoundingSectionDivider;
}

void tst_LayerTreeCorpus::checkStructure_data()
{
    QTest::addColumn<QString>("path");

    const QString root = QString::fromLatin1(CORPUS_ROOT);
    const struct { const char *corpus; QString dir; } corpora[] = {
        { "ag-psd", root + "/ag-psd/test" },
        { "psd-tools", root + "/psd-tools/tests/psd_files" },
    };
    for (const auto &c : corpora) {
        const QDir base(c.dir);
        for (const auto &file : collectFiles(c.dir))
            QTest::newRow(qPrintable(QStringLiteral("%1/%2").arg(QLatin1String(c.corpus), base.relativeFilePath(file)))) << file;
    }
}

void tst_LayerTreeCorpus::checkStructure()
{
    QFETCH(QString, path);

    QPsdParser parser;
    parser.load(path);
    const auto layerInfo = parser.layerAndMaskInformation().layerInfo();
    const QList<QPsdLayerRecord> records = layerInfo.records();

    QPsdLayerTreeItemModel model;
    model.fromParser(parser);

    const int n = records.size();
    QList<Type> types;
    types.reserve(n);
    for (const auto &record : records)
        types.append(dividerType(record));

    // Expected structure straight from the divider sequence. Records are
    // walked top to bottom (last record first), the way the model reads them.
    QList<int> expectedDepth(n, -1);
    int openers = 0, dividers = 0, strayDividers = 0;
    {
        int depth = 0;
        for (int i = n - 1; i >= 0; --i) {
            const Type t = types.at(i);
            if (isBoundingDivider(t)) {
                ++dividers;
                if (depth == 0) {
                    // Nothing to close: Photoshop and psd-tools ignore it.
                    ++strayDividers;
                } else {
                    --depth;
                }
                continue;
            }
            expectedDepth[i] = depth;
            if (isOpener(t)) {
                ++openers;
                ++depth;
            }
        }
    }

    // Open/closed folder markers balance unless the file itself is unbalanced.
    const int unclosedOpeners = openers - (dividers - strayDividers);
    if (strayDividers != 0 || unclosedOpeners != 0) {
        qInfo("Unbalanced section dividers in %s: %d open/closed, %d bounding, %d stray, %d unclosed",
              qPrintable(path), openers, dividers, strayDividers, unclosedOpeners);
    } else {
        QCOMPARE(openers, dividers);
    }

    // Walk the model and check every row.
    QList<int> seen(n, 0);
    int folderRows = 0;
    std::function<void(const QModelIndex &, int)> walk = [&](const QModelIndex &parent, int depth) {
        const int rows = model.rowCount(parent);
        for (int r = 0; r < rows; ++r) {
            const QModelIndex idx = model.index(r, 0, parent);
            QVERIFY2(idx.isValid(), qPrintable(QStringLiteral("row %1 of %2 is not creatable").arg(r).arg(rows)));
            QCOMPARE(model.parent(idx), parent);

            const int rec = int(idx.internalId());
            QVERIFY2(rec >= 0 && rec < n, qPrintable(QStringLiteral("record index %1 out of range").arg(rec)));
            ++seen[rec];

            // Nesting depth follows the divider sequence.
            QCOMPARE(depth, expectedDepth.at(rec));
            QVERIFY2(!isBoundingDivider(types.at(rec)), "a bounding divider must not be a row");

            const auto *layerRecord = model.layerRecord(idx);
            QVERIFY(layerRecord);
            QCOMPARE(layerRecord->name(), records.at(rec).name());

            // The row carries the values of the record it stands for.
            QCOMPARE(layerRecord->isVisible(), records.at(rec).isVisible());
            QCOMPARE(layerRecord->opacity(), records.at(rec).opacity());

            const QPsdLayerRecord::Clipping clipping = records.at(rec).clipping();
            QCOMPARE(layerRecord->clipping(), clipping);

            const Type t = types.at(rec);
            const auto folderType = model.folderType(idx);
            if (isOpener(t)) {
                ++folderRows;
                QCOMPARE(folderType, t == Type::OpenFolder ? QPsdLayerTreeItemModel::FolderType::OpenFolder
                                                           : QPsdLayerTreeItemModel::FolderType::ClosedFolder);
            } else {
                QCOMPARE(folderType, QPsdLayerTreeItemModel::FolderType::NotFolder);
                QCOMPARE(model.rowCount(idx), 0);
            }

            // Clipping: a clipped layer is clipped to the first base layer
            // below it at the same level.
            const QModelIndex clipBase = model.clippingMaskIndex(idx);
            if (clipping == QPsdLayerRecord::Clipping::Base) {
                QVERIFY2(!clipBase.isValid(), "a base layer is not clipped to anything");
            } else if (clipBase.isValid()) {
                const int clipBaseRec = int(clipBase.internalId());
                QVERIFY2(clipBaseRec >= 0 && clipBaseRec < n, "clipping base out of range");
                QCOMPARE(model.parent(clipBase), parent);
                QCOMPARE(model.layerRecord(clipBase)->clipping(), QPsdLayerRecord::Clipping::Base);
                // Bases sit below the clipped layer, so they come later in the
                // record order and higher in the tree walk.
                QVERIFY(clipBaseRec < rec);
            }
            // A clipped layer with no base left in its level is dangling; the
            // model must then not point clippingMaskIndex() at a base of
            // another level.

            walk(idx, depth + 1);
        }
    };
    walk(QModelIndex(), 0);

    // Every record appears exactly once, bounding dividers excepted.
    for (int i = 0; i < n; ++i) {
        const int expected = isBoundingDivider(types.at(i)) ? 0 : 1;
        QVERIFY2(seen.at(i) == expected,
                 qPrintable(QStringLiteral("record %1 (%2) seen %3 times, expected %4")
                                .arg(i)
                                .arg(QString::fromUtf8(records.at(i).name()))
                                .arg(seen.at(i))
                                .arg(expected)));
    }
    QCOMPARE(folderRows, openers);
}

QTEST_MAIN(tst_LayerTreeCorpus)
#include "tst_layertreecorpus.moc"