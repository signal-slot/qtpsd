// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Flutter text metrics of a bitmap font: QRawFont::unitsPerEm() is 109 for
// Noto Color Emoji while its head table says 2048, which used to push the
// text of the Photoshop-authored psd-zoo text/emoji.psd far above the canvas.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>

#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtCore/QDirIterator>
#include <QtGui/QFontDatabase>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

class tst_PsdExporterFlutterTextEmojiMetrics : public QObject {
    Q_OBJECT
private slots:
    void topIsInsideCanvas();
};

void tst_PsdExporterFlutterTextEmojiMetrics::topIsInsideCanvas()
{
    const QString file = QFINDTESTDATA("../../3rdparty/psd-zoo/text/emoji.psd");
    if (file.isEmpty())
        QSKIP("psd-zoo submodule is not available");
    if (!QFontDatabase::families().contains("Noto Color Emoji"_L1))
        QSKIP("Noto Color Emoji is not installed");
    QVERIFY(QPsdExporterPlugin::plugin("Flutter"));

    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(file);

    QRectF bounds;
    std::function<void(const QModelIndex &)> visit = [&](const QModelIndex &parent) {
        for (int i = 0; i < model.rowCount(parent); ++i) {
            const auto idx = model.index(i, 0, parent);
            if (const auto *t = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(idx)))
                if (bounds.isNull())
                    bounds = t->rect();
            visit(idx);
        }
    };
    visit({});
    QVERIFY(!bounds.isNull());

    QTemporaryDir dir;
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, dir.path(), config));
    QDirIterator it(dir.path(), {"main_window.dart"_L1}, QDir::Files, QDirIterator::Subdirectories);
    QVERIFY(it.hasNext());
    QFile f(it.next());
    QVERIFY(f.open(QFile::ReadOnly));
    const QString dart = QString::fromUtf8(f.readAll());

    const QRegularExpression re(u"top:\\s*(-?[0-9.]+)"_s);
    auto m = re.globalMatch(dart);
    int checked = 0;
    while (m.hasNext()) {
        const qreal top = m.next().captured(1).toDouble();
        QVERIFY2(top >= -1 && top <= model.size().height(), qPrintable(u"top %1 outside the canvas"_s.arg(top)));
        // The text sits near the bounds Photoshop stored for the layer
        QVERIFY2(qAbs(top - bounds.top()) <= bounds.height() + 60,
                 qPrintable(u"top %1 far from text bounds top %2"_s.arg(top).arg(bounds.top())));
        ++checked;
    }
    QVERIFY(checked > 0);
}

QTEST_MAIN(tst_PsdExporterFlutterTextEmojiMetrics)
#include "tst_psdexporter_flutter_text_emoji_metrics.moc"
