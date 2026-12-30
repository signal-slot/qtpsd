// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAdjustmentLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdcolorlookup.h>

#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// An adjustment layer the Flutter export cannot draw is reported, unless it
// is an identity: then nothing is missing from the output. The identities are
// the facts qtpsd decodes from the Photoshop-authored psd-zoo files: Selective
// Color with every value zero and Color Lookup with no table, in Normal mode.
// The files that are not identities are those same Photoshop files with one
// value patched (no psd-zoo file stores a non-zero Selective Color).
class tst_FlutterNoopAdjustments : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void decoded_data();
    void decoded();
    void report_data();
    void report();

private:
    const QPsdAdjustmentLayerItem *adjustment(const QPsdExporterTreeItemModel &model,
                                              const QModelIndex &parent = {}) const;
    QString m_zoo;
    QTemporaryDir m_dir;
};

void tst_FlutterNoopAdjustments::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR) + "/adjustment/"_L1;
    if (!QFileInfo::exists(m_zoo + "selective_color.psd"_L1))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_dir.isValid());
}

const QPsdAdjustmentLayerItem *tst_FlutterNoopAdjustments::adjustment(const QPsdExporterTreeItemModel &model,
                                                                      const QModelIndex &parent) const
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

void tst_FlutterNoopAdjustments::decoded_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("selective_color") << u"selective_color.psd"_s;
    QTest::newRow("selective_perchannel") << u"selective_perchannel.psd"_s;
    QTest::newRow("color_lookup") << u"color_lookup.psd"_s;
}

void tst_FlutterNoopAdjustments::decoded()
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
    QCOMPARE(values, 9 * 4);
}

void tst_FlutterNoopAdjustments::report_data()
{
    QTest::addColumn<QString>("file");
    // Bytes to replace: `size` bytes at `offset` from the first `anchor`
    // (searched backwards from `before` when that is set)
    QTest::addColumn<QByteArray>("before");
    QTest::addColumn<QByteArray>("anchor");
    QTest::addColumn<int>("offset");
    QTest::addColumn<QByteArray>("patch");
    QTest::addColumn<QString>("attribute"); // empty: nothing to report

    const QString selective = u"adjustment layer Selective Color"_s;
    const QString lookup = u"adjustment layer Color Lookup"_s;
    const QByteArray none;
    for (const char *file : { "selective_color", "selective_perchannel" }) {
        const QString psd = QLatin1String(file) + ".psd"_L1;
        QTest::newRow(file) << psd << none << none << 0 << none << QString();
    }
    QTest::newRow("color_lookup") << u"color_lookup.psd"_s << none << none << 0 << none << QString();
    // 'selc', length (4), version (2), mode (2), one unused record (8), then
    // reds: cyan is its first 16-bit value, blacks: black is the 9th record's last
    QTest::newRow("selective reds cyan 10") << u"selective_color.psd"_s << none
        << QByteArray("8BIMselc") << 8 + 4 + 12 << QByteArray::fromHex("000a") << selective;
    QTest::newRow("selective blacks black -5") << u"selective_color.psd"_s << none
        << QByteArray("8BIMselc") << 8 + 4 + 12 + 8 * 8 + 6 << QByteArray::fromHex("fffb") << selective;
    // The blend mode of the layer record that holds the adjustment block
    QTest::newRow("selective multiply") << u"selective_color.psd"_s << QByteArray("8BIMselc")
        << QByteArray("8BIMnorm") << 4 << QByteArray("mul ") << selective;
    QTest::newRow("color_lookup multiply") << u"color_lookup.psd"_s << QByteArray("8BIMclrL")
        << QByteArray("8BIMnorm") << 4 << QByteArray("mul ") << lookup;
}

void tst_FlutterNoopAdjustments::report()
{
    QFETCH(QString, file);
    QFETCH(QByteArray, before);
    QFETCH(QByteArray, anchor);
    QFETCH(int, offset);
    QFETCH(QByteArray, patch);
    QFETCH(QString, attribute);

    QString psd = m_zoo + file;
    if (!anchor.isEmpty()) {
        QFile in(psd);
        QVERIFY(in.open(QIODevice::ReadOnly));
        QByteArray bytes = in.readAll();
        const qsizetype limit = before.isEmpty() ? -1 : bytes.indexOf(before);
        const qsizetype at = before.isEmpty() ? bytes.indexOf(anchor) : bytes.lastIndexOf(anchor, limit);
        QVERIFY(at >= 0);
        QVERIFY(bytes.mid(at + offset, patch.size()) != patch);
        bytes.replace(at + offset, patch.size(), patch);
        psd = m_dir.filePath(QString::fromLatin1(QTest::currentDataTag()).replace(u' ', u'_') + ".psd"_L1);
        QFile out(psd);
        QVERIFY(out.open(QIODevice::WriteOnly));
        QCOMPARE(out.write(bytes), bytes.size());
    }

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    const auto *item = adjustment(model);
    QVERIFY(item);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QTemporaryDir out;
    auto *exporter = QPsdExporterPlugin::plugin("Flutter");
    QVERIFY(exporter->exportTo(&model, out.path(), config));

    QStringList reported;
    for (const auto &u : exporter->unsupportedAttributes()) {
        if (u.layerName == item->name())
            reported.append(u.attribute);
    }
    QCOMPARE(reported, attribute.isEmpty() ? QStringList() : QStringList { attribute });
}

QTEST_MAIN(tst_FlutterNoopAdjustments)
#include "tst_psdexporter_flutter_noop_adjustments.moc"
