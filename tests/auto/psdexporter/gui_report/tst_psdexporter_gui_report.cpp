// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The psdexporter GUI shows "layer: attribute" lines after an export. This
// builds them with the same function (unsupportedlines.h) from a real
// export of a PolicyFixtures file and from a crafted list. No dialog.

#include "policyfixtures.h"
#include "unsupportedlines.h"

#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;
namespace PF = PolicyFixtures;

namespace {

// Reports one attribute per non-pixel layer, like a real exporter does.
class ReportingExporter : public QPsdExporterPlugin
{
public:
    int priority() const override { return 0; }
    QString name() const override { return u"Test"_s; }
    ExportType exportType() const override { return File; }
    bool exportTo(const QPsdExporterTreeItemModel *model, const QString &to,
                  const ExportConfig &config) const override
    {
        if (!initializeExport(model, to, config))
            return false;
        for (int r = 0; r < model->rowCount(); ++r) {
            if (const auto *item = model->layerItem(model->index(r, 0));
                item && item->name() == QLatin1StringView(PF::EffectsShapeLayerName)) {
                reportUnsupported(item, u"outer glow"_s);
                reportUnsupported(item, u"stroke"_s);
                reportUnsupported(item, u"stroke"_s); // duplicate
            }
        }
        return true;
    }
};

} // namespace

class tst_GuiReport : public QObject
{
    Q_OBJECT
private slots:
    void exportedLines();
    void craftedList();
    void nothingOmitted();
};

void tst_GuiReport::exportedLines()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QString error;
    const QString psd = PF::writeEffectsShape(dir.path(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(psd);

    ReportingExporter exporter;
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"outer glow"_s));
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"stroke"_s));
    QVERIFY(exporter.exportTo(&model, dir.filePath(u"out.txt"_s), {}));

    const QStringList lines = unsupportedAttributeLines(exporter.unsupportedAttributes());
    const QString layer = QString::fromLatin1(PF::EffectsShapeLayerName);
    QCOMPARE(lines, (QStringList{ layer + u": outer glow"_s, layer + u": stroke"_s }));
}

void tst_GuiReport::craftedList()
{
    const QList<QPsdExporterPlugin::UnsupportedAttribute> list{
        { u"レイヤー 1"_s, u"blend mode Dissolve"_s },
        { u"a: b"_s, u"gradient"_s },
    };
    QCOMPARE(unsupportedAttributeLines(list),
             (QStringList{ u"レイヤー 1: blend mode Dissolve"_s, u"a: b: gradient"_s }));
}

void tst_GuiReport::nothingOmitted()
{
    QVERIFY(unsupportedAttributeLines({}).isEmpty());
}

QTEST_GUILESS_MAIN(tst_GuiReport)
#include "tst_psdexporter_gui_report.moc"
