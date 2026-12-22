// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

using namespace Qt::StringLiterals;

// Photoshop's All Caps setting must reach the exported Slint Text string.
class tst_PsdExporterSlintCaps : public QObject
{
    Q_OBJECT
private slots:
    void allCapsIsUppercase();
};

void tst_PsdExporterSlintCaps::allCapsIsUppercase()
{
    auto *plugin = QPsdExporterPlugin::plugin("Slint");
    QVERIFY2(plugin, "Slint exporter plugin not found");
    const QString file = QFINDTESTDATA("../../3rdparty/psd-zoo/text/all_caps.psd"_L1);
    if (file.isEmpty())
        QSKIP("psd-zoo submodule is not checked out");

    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(file);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(plugin->exportTo(&model, dir.path(), config));

    QFile slintFile(dir.filePath(u"MainWindow.slint"_s));
    QVERIFY(slintFile.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString slint = QString::fromUtf8(slintFile.readAll());

    const QRegularExpression re(u"\\btext: (?:@tr\\()?\"([^\"]*)\""_s);
    int count = 0;
    for (const auto &m : re.globalMatch(slint)) {
        const QString str = m.captured(1);
        if (str.trimmed().isEmpty())
            continue;
        ++count;
        QCOMPARE(str, str.toUpper());
    }
    QVERIFY2(count > 0, "no Text string found");
}

QTEST_MAIN(tst_PsdExporterSlintCaps)
#include "tst_psdexporter_slint_caps.moc"
