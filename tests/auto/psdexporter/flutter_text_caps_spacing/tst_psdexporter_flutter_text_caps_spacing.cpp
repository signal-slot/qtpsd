// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Photoshop sets All Caps text with the font's cpsp (capital spacing)
// feature. The Dart exported for the Photoshop-authored psd-zoo
// text/all_caps.psd must enable it on the run whose qtpsd-decoded fontCaps
// is 2, and must not enable it on runs that are not All Caps.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtCore/QDirIterator>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

class tst_PsdExporterFlutterTextCapsSpacing : public QObject {
    Q_OBJECT
private slots:
    void allCapsEnablesCpsp();
    void otherTextHasNoCpsp();

private:
    static bool exportDart(const QString &psd, QTemporaryDir &dir, QString *dart,
                           QList<QPsdTextLayerItem::Run> *runs);
};

bool tst_PsdExporterFlutterTextCapsSpacing::exportDart(const QString &psd, QTemporaryDir &dir,
                                                      QString *dart, QList<QPsdTextLayerItem::Run> *runs)
{
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(psd);
    std::function<void(const QModelIndex &)> visit = [&](const QModelIndex &parent) {
        for (int i = 0; i < model.rowCount(parent); ++i) {
            const auto idx = model.index(i, 0, parent);
            if (const auto *t = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(idx)))
                *runs += t->runs();
            visit(idx);
        }
    };
    visit({});
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto *plugin = QPsdExporterPlugin::plugin("Flutter");
    if (!plugin || !plugin->exportTo(&model, dir.path(), config))
        return false;
    QDirIterator it(dir.path(), {"main_window.dart"_L1}, QDir::Files, QDirIterator::Subdirectories);
    if (!it.hasNext())
        return false;
    QFile f(it.next());
    if (!f.open(QFile::ReadOnly))
        return false;
    *dart = QString::fromUtf8(f.readAll());
    return true;
}

void tst_PsdExporterFlutterTextCapsSpacing::allCapsEnablesCpsp()
{
    const QString file = QFINDTESTDATA("../../3rdparty/psd-zoo/text/all_caps.psd");
    if (file.isEmpty())
        QSKIP("psd-zoo submodule is not available");
    QTemporaryDir dir;
    QString dart;
    QList<QPsdTextLayerItem::Run> runs;
    QVERIFY(exportDart(file, dir, &dart, &runs));
    int caps = 0;
    for (const auto &run : std::as_const(runs))
        if (!run.text.trimmed().isEmpty() && run.fontCaps == 2)
            ++caps;
    QVERIFY(caps > 0);
    QVERIFY2(dart.contains("FontFeature.enable('cpsp')"_L1), qPrintable(dart));
    QVERIFY(!dart.contains("smcp"_L1));
}

void tst_PsdExporterFlutterTextCapsSpacing::otherTextHasNoCpsp()
{
    const QString file = QFINDTESTDATA("../../3rdparty/psd-zoo/text/single_text_layer.psd");
    if (file.isEmpty())
        QSKIP("psd-zoo submodule is not available");
    QTemporaryDir dir;
    QString dart;
    QList<QPsdTextLayerItem::Run> runs;
    QVERIFY(exportDart(file, dir, &dart, &runs));
    for (const auto &run : std::as_const(runs))
        QVERIFY(run.fontCaps != 2);
    QVERIFY(!dart.contains("cpsp"_L1));
}

QTEST_MAIN(tst_PsdExporterFlutterTextCapsSpacing)
#include "tst_psdexporter_flutter_text_caps_spacing.moc"
