// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Flutter faux bold advance. Photoshop's Faux Bold widens every glyph advance
// by 0.0267 of the font size (measured from the Photoshop pixels of
// text/faux_bold.psd, the same factor QPsdView uses). The export puts that in
// the run's letterSpacing, on top of any tracking.
//
// The Dart letterSpacing of the faux-bold run is 0.0267 * the font size decoded
// by qtpsd from the Photoshop-authored text/faux_bold.psd.

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>

#include <QtCore/QDir>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

class tst_FlutterTextFauxBoldAdvance : public QObject
{
    Q_OBJECT
private slots:
    void letterSpacing();
};

void tst_FlutterTextFauxBoldAdvance::letterSpacing()
{
    const QString psd = QStringLiteral(PSD_ZOO_DIR "/text/faux_bold.psd");
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QTemporaryDir out;
    QVERIFY(out.isValid());

    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(psd);
    const QPsdTextLayerItem *text = nullptr;
    std::function<void(const QModelIndex &)> visit = [&](const QModelIndex &parent) {
        for (int i = 0; i < model.rowCount(parent); ++i) {
            const auto idx = model.index(i, 0, parent);
            if (const auto *t = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(idx)))
                text = t;
            visit(idx);
        }
    };
    visit({});
    QVERIFY(text);
    const auto runs = text->runs();
    QVERIFY(!runs.isEmpty());
    QVERIFY(runs.first().fauxBold);
    const qreal fontSize = runs.first().font.pointSizeF();
    QCOMPARE(fontSize, 30.0);
    // no tracking in the file: the whole spacing is the faux bold advance
    QCOMPARE(runs.first().font.letterSpacing(), 0.0);

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, out.path(), config));
    QFile f(out.filePath(u"main_window.dart"_s));
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QString dart = QString::fromUtf8(f.readAll());
    static const QRegularExpression re(u"letterSpacing: (-?[0-9.e+-]+)"_s);
    const auto m = re.match(dart);
    QVERIFY2(m.hasMatch(), qPrintable(dart));
    QVERIFY2(qAbs(m.captured(1).toDouble() - 0.0267 * fontSize) < 1e-3, qPrintable(m.captured(0)));
}

QTEST_MAIN(tst_FlutterTextFauxBoldAdvance)
#include "tst_psdexporter_flutter_text_faux_bold_advance.moc"
