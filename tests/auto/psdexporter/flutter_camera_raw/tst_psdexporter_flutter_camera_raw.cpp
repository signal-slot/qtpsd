// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/qpsddescriptor.h>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdAdjustmentLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Camera Raw Clarity and Dehaze (clrd adjustment layers) in the Flutter
// export, from the Photoshop-authored psd-zoo adjustment/clarity*.psd and
// dehaze*.psd files. Both are local-contrast filters (neighbourhood
// operations), not per-pixel colour transforms, so Flutter cannot express
// them natively. The exporter keeps the layers below unchanged, reports each
// non-zero setting as an omission (layer name + attribute) and writes no
// image for the adjustment. The settings come from what qtpsd decodes.
class tst_FlutterCameraRaw : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void reported_data();
    void reported();

private:
    static void collect(const QPsdExporterTreeItemModel &model, const QModelIndex &parent,
                        QList<QPair<QString, QVariantMap>> *out);
    QString m_zoo;
    QTemporaryDir m_out;
};

void tst_FlutterCameraRaw::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/adjustment/clarity_positive.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

void tst_FlutterCameraRaw::collect(const QPsdExporterTreeItemModel &model, const QModelIndex &parent,
                                   QList<QPair<QString, QVariantMap>> *out)
{
    for (int r = 0; r < model.rowCount(parent); ++r) {
        const QModelIndex ix = model.index(r, 0, parent);
        const auto *item = model.layerItem(ix);
        if (!item)
            continue;
        const auto *adj = dynamic_cast<const QPsdAdjustmentLayerItem *>(item);
        if (adj && adj->adjustmentKey() == "clrd" && adj->isVisible()) {
            const auto ali = adj->record().additionalLayerInformation();
            QVariantMap data = ali.value("clrd").toMap();
            if (data.isEmpty() && ali.value("clrd").canConvert<QPsdDescriptor>()) {
                const auto hash = ali.value("clrd").value<QPsdDescriptor>().data();
                for (auto it = hash.cbegin(); it != hash.cend(); ++it)
                    data.insert(QString::fromLatin1(it.key()), it.value());
            }
            out->append({ item->name(), data });
        }
        if (item->type() == QPsdAbstractLayerItem::Folder)
            collect(model, ix, out);
    }
}

void tst_FlutterCameraRaw::reported_data()
{
    QTest::addColumn<QString>("file");
    const QDir dir(m_zoo + "/adjustment"_L1);
    for (const QString &f : dir.entryList({ "clarity*.psd", "dehaze*.psd" }, QDir::Files, QDir::Name))
        QTest::newRow(qPrintable(f.chopped(4))) << f.chopped(4);
}

void tst_FlutterCameraRaw::reported()
{
    QFETCH(QString, file);
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/adjustment/"_L1 + file + ".psd"_L1);

    QList<QPair<QString, QVariantMap>> layers;
    collect(model, QModelIndex(), &layers);
    QVERIFY2(!layers.isEmpty(), "no Camera Raw layer decoded");

    QPsdExporterPlugin *plugin = QPsdExporterPlugin::plugin("Flutter");
    QVERIFY(plugin);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const QString dir = m_out.filePath(file);
    QVERIFY(QDir().mkpath(dir));
    QVERIFY(plugin->exportTo(&model, dir, config));

    QSet<QPair<QString, QString>> expected;
    for (const auto &[name, data] : std::as_const(layers)) {
        if (data.value(u"clarity"_s).toDouble() != 0.0)
            expected.insert({ name, u"Camera Raw Clarity"_s });
        if (data.value(u"dehaze"_s).toDouble() != 0.0)
            expected.insert({ name, u"Camera Raw Dehaze"_s });
    }
    // A layer with both settings at zero changes nothing: nothing is omitted

    QSet<QPair<QString, QString>> got;
    for (const auto &u : plugin->unsupportedAttributes())
        if (u.attribute.startsWith("Camera Raw"_L1))
            got.insert({ u.layerName, u.attribute });
    QCOMPARE(got, expected);

    // Not baked: no image asset carries the adjustment's name
    QDirIterator it(dir, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        for (const auto &[name, data] : std::as_const(layers))
            QVERIFY2(!it.fileName().contains(name + u'_') && it.fileName() != name + ".png"_L1,
                     qPrintable(it.filePath()));
    }
}

QTEST_MAIN(tst_FlutterCameraRaw)
#include "tst_psdexporter_flutter_camera_raw.moc"
