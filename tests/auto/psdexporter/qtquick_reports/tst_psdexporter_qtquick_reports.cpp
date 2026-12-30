// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The unsupported report of the QtQuick export names what is left out and
// nothing else: a gradient overlay it draws and an adjustment that changes
// nothing are not in it. The expected facts are what qtpsd decodes from the
// Photoshop-authored psd-zoo files. Where no file has the other case (a
// diamond overlay, a non-zero Selective Color, another blend mode) a copy of
// such a file with that one value patched is exported.

#include "policyassert.h"

#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdAdjustmentLayerItem>
#include <QtPsdGui/qpsdcolorlookup.h>

#include <QtCore/QFileInfo>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;
namespace PA = PolicyAssert;

class tst_QtQuickReports : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void identityAdjustmentsDecoded_data();
    void identityAdjustmentsDecoded();
    void report_data();
    void report();

private:
    static const QPsdAbstractLayerItem *find(const QPsdExporterTreeItemModel &model,
                                             const QModelIndex &parent, const QString &name);
    static const QPsdAdjustmentLayerItem *adjustment(const QPsdExporterTreeItemModel &model,
                                                     const QModelIndex &parent = {});
    QString m_zoo;
    QTemporaryDir m_dir;
};

void tst_QtQuickReports::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR) + u'/';
    if (!QFileInfo::exists(m_zoo + "adjustment/selective_color.psd"_L1))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
    QVERIFY(m_dir.isValid());
}

const QPsdAbstractLayerItem *tst_QtQuickReports::find(const QPsdExporterTreeItemModel &model,
                                                      const QModelIndex &parent, const QString &name)
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (item && item->name() == name)
            return item;
        if (const auto *child = find(model, index, name))
            return child;
    }
    return nullptr;
}

const QPsdAdjustmentLayerItem *tst_QtQuickReports::adjustment(const QPsdExporterTreeItemModel &model,
                                                              const QModelIndex &parent)
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        if (const auto *item = dynamic_cast<const QPsdAdjustmentLayerItem *>(model.layerItem(index)))
            return item;
        if (const auto *item = adjustment(model, index))
            return item;
    }
    return nullptr;
}

void tst_QtQuickReports::identityAdjustmentsDecoded_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("selective_color") << u"adjustment/selective_color.psd"_s;
    QTest::newRow("selective_perchannel") << u"adjustment/selective_perchannel.psd"_s;
    QTest::newRow("color_lookup") << u"adjustment/color_lookup.psd"_s;
}

void tst_QtQuickReports::identityAdjustmentsDecoded()
{
    QFETCH(QString, file);
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + file);
    const auto *item = adjustment(model);
    QVERIFY(item);
    QCOMPARE(item->record().blendMode(), QPsdBlend::Normal);
    const QVariant value = item->record().additionalLayerInformation().value(item->adjustmentKey());
    if (item->adjustmentKey() == "clrL") {
        QCOMPARE(QtPsdGui::ColorLookup::fromLayerInformation(value).status(),
                 QtPsdGui::ColorLookup::Status::NoTable);
        return;
    }
    QCOMPARE(item->adjustmentKey(), QByteArray("selc"));
    const QVariantMap data = value.toMap();
    int values = 0;
    for (auto it = data.cbegin(); it != data.cend(); ++it) {
        if (it.key() == "mode"_L1)
            continue;
        for (const QVariant &ink : it.value().toMap()) {
            QCOMPARE(ink.toInt(), 0);
            ++values;
        }
    }
    QCOMPARE(values, 9 * 4); // nine ranges of C, M, Y, K
}

void tst_QtQuickReports::report_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<bool>("noGpu");
    // Patch: `patch` replaces the bytes `offset` after the first `anchor`
    // (the last one before `before` when that is set); no anchor, no patch
    QTest::addColumn<QByteArray>("before");
    QTest::addColumn<QByteArray>("anchor");
    QTest::addColumn<int>("offset");
    QTest::addColumn<QByteArray>("patch");
    QTest::addColumn<QString>("layer");     // of the expected entry
    QTest::addColumn<QString>("attribute"); // empty: the report is empty

    const QByteArray none;
    const auto row = [&](const char *tag, const char *file, bool noGpu, const char *layer,
                         const char *attribute, const QByteArray &anchor = {}, int offset = 0,
                         const QByteArray &patch = {}, const QByteArray &before = {}) {
        QTest::newRow(qPrintable(QString::fromLatin1(tag) + (noGpu ? u" NoGPU"_s : u" GPU"_s)))
            << QString::fromLatin1(file) << noGpu << before << anchor << offset << patch
            << QString::fromLatin1(layer) << QString::fromLatin1(attribute);
    };

    const char *overlay = "effect/gradient_overlay.psd";
    const char *overlay2 = "effect/gradient_overlay2.psd";
    row("gradient_overlay", overlay, false, "", "");
    row("gradient_overlay", overlay, true, "Gradient Overlay Target", "gradient overlay effect");
    row("gradient_overlay2", overlay2, false, "", "");
    row("gradient_overlay2", overlay2, true, "GradOverlay", "gradient overlay effect");
    // The overlay's gradient type: Type (enum GrdT) Lnr -> Dmnd, which is not drawn
    row("diamond gradient overlay", overlay, false, "Gradient Overlay Target",
        "gradient overlay effect", QByteArray("GrdT\0\0\0\0Lnr ", 12), 8, "Dmnd");

    // Effects of image layers that no shader draws without a GPU
    row("satin", "effect/satin.psd", false, "", "");
    row("satin", "effect/satin.psd", true, "Satin", "satin effect");
    row("inner_glow", "effect/inner_glow.psd", false, "", "");
    row("inner_glow", "effect/inner_glow.psd", true, "Inner Glow Layer", "inner glow effect");

    const char *selective = "adjustment/selective_color.psd";
    const char *perChannel = "adjustment/selective_perchannel.psd";
    const char *lookup = "adjustment/color_lookup.psd";
    for (bool noGpu : { false, true }) {
        row("selective_color", selective, noGpu, "", "");
        row("selective_perchannel", perChannel, noGpu, "", "");
        row("color_lookup", lookup, noGpu, "", "");
        // 'selc', length (4), version (2), mode (2), one unused record (8),
        // then reds: cyan is its first 16-bit value, black of the 9th
        // record (blacks) the last one
        row("selective reds cyan 10", selective, noGpu, "Selective Color 1",
            "adjustment layer Selective Color", "8BIMselc", 8 + 4 + 12,
            QByteArray::fromHex("000a"));
        row("selective blacks black -5", selective, noGpu, "Selective Color 1",
            "adjustment layer Selective Color", "8BIMselc", 8 + 4 + 12 + 8 * 8 + 6,
            QByteArray::fromHex("fffb"));
        // The blend mode of the layer record that holds the adjustment block
        row("selective multiply", selective, noGpu, "Selective Color 1",
            "adjustment layer Selective Color", "8BIMnorm", 4, "mul ", "8BIMselc");
        row("color_lookup multiply", lookup, noGpu, "Color Lookup 1",
            "adjustment layer Color Lookup", "8BIMnorm", 4, "mul ", "8BIMclrL");
    }
}

void tst_QtQuickReports::report()
{
    QFETCH(QString, file);
    QFETCH(bool, noGpu);
    QFETCH(QByteArray, before);
    QFETCH(QByteArray, anchor);
    QFETCH(int, offset);
    QFETCH(QByteArray, patch);
    QFETCH(QString, layer);
    QFETCH(QString, attribute);

    QString psd = m_zoo + file;
    if (!anchor.isEmpty()) {
        QFile in(psd);
        QVERIFY(in.open(QIODevice::ReadOnly));
        QByteArray bytes = in.readAll();
        qsizetype at = -1;
        if (before.isEmpty()) {
            at = bytes.indexOf(anchor);
        } else {
            const qsizetype limit = bytes.indexOf(before);
            QVERIFY(limit >= 0);
            at = bytes.lastIndexOf(anchor, limit);
        }
        QVERIFY(at >= 0);
        QVERIFY(bytes.mid(at + offset, patch.size()) != patch);
        bytes.replace(at + offset, patch.size(), patch);
        psd = m_dir.filePath(u"patched.psd"_s);
        QFile out(psd);
        QVERIFY(out.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(out.write(bytes), bytes.size());
    }

    if (!layer.isEmpty()) {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&guiModel);
        model.load(psd);
        QVERIFY2(find(model, {}, layer), qPrintable(u"no layer '%1'"_s.arg(layer)));
    }

    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(noGpu ? PA::QtQuickNoGPU : PA::QtQuick, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QList<PA::UnsupportedEntry> expected;
    if (!attribute.isEmpty())
        expected.append({ layer, attribute });
    QCOMPARE(r.unsupported, expected);
}

QTEST_MAIN(tst_QtQuickReports)
#include "tst_psdexporter_qtquick_reports.moc"
