// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Flutter tracked text: SkParagraph puts half of the letter spacing before
// each glyph, so the Positioned frame moves left by letterSpacing / 2.
// Facts are decoded by qtpsd from the Photoshop-authored psd-zoo file.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>

#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

class tst_PsdExporterFlutterTextTrackingOffset : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void trackedLeftOffset();
    void untrackedIsNotShifted();

private:
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/" + rel); }
    QString exportFile(const QString &rel, const QPsdTextLayerItem **text = nullptr) const;
    mutable std::unique_ptr<QPsdGuiLayerTreeItemModel> guiModelHolder;
    mutable std::unique_ptr<QPsdExporterTreeItemModel> modelHolder;
};

void tst_PsdExporterFlutterTextTrackingOffset::initTestCase()
{
    if (zoo("text/rotated.psd").isEmpty())
        QSKIP("psd-zoo submodule is not available");
    QVERIFY(QPsdExporterPlugin::plugin("Flutter"));
}

QString tst_PsdExporterFlutterTextTrackingOffset::exportFile(const QString &rel, const QPsdTextLayerItem **text) const
{
    modelHolder.reset();
    guiModelHolder = std::make_unique<QPsdGuiLayerTreeItemModel>();
    modelHolder = std::make_unique<QPsdExporterTreeItemModel>();
    auto &model = *modelHolder;
    model.setSourceModel(guiModelHolder.get());
    model.load(zoo(rel));
    if (text) {
        *text = nullptr;
        std::function<void(const QModelIndex &)> visit = [&](const QModelIndex &parent) {
            for (int i = 0; i < model.rowCount(parent); ++i) {
                const auto idx = model.index(i, 0, parent);
                if (const auto *t = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(idx)))
                    *text = t;
                visit(idx);
            }
        };
        visit({});
    }
    QTemporaryDir tmp;
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    if (!QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, tmp.path(), config))
        return {};
    QDirIterator it(tmp.path(), {"main_window.dart"_L1}, QDir::Files, QDirIterator::Subdirectories);
    if (!it.hasNext())
        return {};
    QFile f(it.next());
    if (!f.open(QFile::ReadOnly))
        return {};
    return QString::fromUtf8(f.readAll());
}

void tst_PsdExporterFlutterTextTrackingOffset::trackedLeftOffset()
{
    const QPsdTextLayerItem *text = nullptr;
    const QString code = exportFile("text/tracking.psd", &text);
    QVERIFY(text);
    const auto runs = text->runs();
    QVERIFY(!runs.isEmpty());
    QCOMPARE(runs.first().font.letterSpacingType(), QFont::AbsoluteSpacing);
    const qreal ls = 7.2; // tracking decoded by qtpsd (QFont keeps 1/64 px)
    QVERIFY(qAbs(runs.first().font.letterSpacing() - ls) < 0.05);
    QVERIFY2(code.contains("letterSpacing: 7.2,"_L1), qPrintable(code));
    static const QRegularExpression pos(u"Positioned\\(\\s*height: [0-9.]+,\\s*left: ([0-9.e+-]+),"_s);
    // the text layer is the last Positioned (the background image comes first)
    QRegularExpressionMatch m;
    for (auto it = pos.globalMatch(code); it.hasNext();)
        m = it.next();
    QVERIFY2(m.hasMatch(), qPrintable(code));
    // left edge of the unshifted frame is the decoded text bounds
    QVERIFY2(qAbs(m.captured(1).toDouble() - (text->bounds().left() - ls / 2)) < 0.5,
             qPrintable(u"left %1, bounds left %2"_s.arg(m.captured(1)).arg(text->bounds().left())));
}

void tst_PsdExporterFlutterTextTrackingOffset::untrackedIsNotShifted()
{
    const QPsdTextLayerItem *text = nullptr;
    const QString code = exportFile("text/single_text_layer.psd", &text);
    QVERIFY(text);
    QVERIFY(!code.contains("letterSpacing"_L1));
    static const QRegularExpression pos(u"Positioned\\(\\s*height: [0-9.]+,\\s*left: ([0-9.e+-]+),"_s);
    // the text layer is the last Positioned (the background image comes first)
    QRegularExpressionMatch m;
    for (auto it = pos.globalMatch(code); it.hasNext();)
        m = it.next();
    QVERIFY2(m.hasMatch(), qPrintable(code));
    QVERIFY(qAbs(m.captured(1).toDouble() - text->bounds().left()) < 0.5);
}

QTEST_MAIN(tst_PsdExporterFlutterTextTrackingOffset)
#include "tst_psdexporter_flutter_text_tracking_offset.moc"
