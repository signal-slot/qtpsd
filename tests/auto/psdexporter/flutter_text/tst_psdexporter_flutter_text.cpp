// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Flutter text: baseline shift, drop shadow, colour overlay and emoji
// fallback of Photoshop-authored psd-zoo files reach main_window.dart.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>

#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

class tst_PsdExporterFlutterText : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void baselineShift();
    void dropShadowAndOverlay();
    void emoji();
    void plainTextUnchanged();

private:
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/" + rel); }
    QString exportFile(const QString &rel, QList<QPsdTextLayerItem::Run> *runs = nullptr, QPointF *origin = nullptr) const;
};

void tst_PsdExporterFlutterText::initTestCase()
{
    if (zoo("text/align_left.psd").isEmpty())
        QSKIP("psd-zoo submodule is not available");
    QVERIFY(QPsdExporterPlugin::plugin("Flutter"));
}

QString tst_PsdExporterFlutterText::exportFile(const QString &rel, QList<QPsdTextLayerItem::Run> *runs, QPointF *origin) const
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(rel));
    if (runs) {
        std::function<void(const QModelIndex &)> visit = [&](const QModelIndex &parent) {
            for (int i = 0; i < model.rowCount(parent); ++i) {
                const auto idx = model.index(i, 0, parent);
                if (const auto *t = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(idx))) {
                    *runs = t->runs();
                    if (origin)
                        *origin = t->textOrigin();
                }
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
    QFile f(tmp.path() + "/lib/main_window.dart"_L1);
    if (!f.open(QFile::ReadOnly)) {
        QDirIterator it(tmp.path(), {"main_window.dart"_L1}, QDir::Files, QDirIterator::Subdirectories);
        if (!it.hasNext())
            return {};
        f.setFileName(it.next());
        if (!f.open(QFile::ReadOnly))
            return {};
    }
    return QString::fromUtf8(f.readAll());
}

static qreal positionedTop(const QString &code)
{
    static const QRegularExpression re(u"top:\\s*(-?[0-9.e+-]+),\\s*width:[^\\n]*\\n\\s*child: Text"_s);
    const auto m = re.match(code);
    return m.hasMatch() ? m.captured(1).toDouble() : qQNaN();
}

void tst_PsdExporterFlutterText::baselineShift()
{
    QList<QPsdTextLayerItem::Run> runs;
    QPointF origin;
    const QString shifted = exportFile("text/baseline_shift.psd", &runs, &origin);
    QVERIFY(!shifted.isEmpty());
    QVERIFY(!runs.isEmpty());
    // decoded from the Photoshop-authored file: every run is shifted up
    const qreal shift = runs.first().baselineShift;
    QVERIFY(shift > 1.0);
    for (const auto &run : runs)
        QCOMPARE(run.baselineShift, shift);
    const qreal top = positionedTop(shifted);
    QVERIFY(!qIsNaN(top));
    // Flutter puts the first baseline one ascent below the top of the Text and
    // Photoshop has it at the text origin, so without the shift the top would
    // be origin.y - ascent. The ascent comes from the host's font, which
    // differs between systems (fallback face, OS/2 vs hhea metrics), so it is
    // taken from the host's own metrics with a tolerance of 15% of the font
    // size. That is below the Photoshop shift (10 px at 36 px), so a top that
    // does not subtract the shift, or subtracts it twice, still fails.
    const qreal size = runs.first().font.pointSizeF();
    QVERIFY(size > 0);
    QFont font = runs.first().font;
    font.setPixelSize(qRound(size));
    const qreal expectedUnshifted = origin.y() - QFontMetricsF(font).ascent();
    QVERIFY2(qAbs(top + shift - expectedUnshifted) < 0.15 * size && 0.15 * size < shift,
             qPrintable(QString::number(top)));
}

void tst_PsdExporterFlutterText::dropShadowAndOverlay()
{
    const QString code = exportFile("text/with_effect.psd");
    QVERIFY(!code.isEmpty());
    QVERIFY2(code.contains("shadows:"_L1), qPrintable(code));
    QVERIFY(code.contains("Shadow("_L1));
    QVERIFY(code.contains("blurRadius:"_L1));
    // angle 120 deg, distance 5, size 5, black at 75%
    QVERIFY(code.contains("offset: Offset(2.5, 4.3301"_L1));
    QVERIFY(code.contains("blurRadius: 5,"_L1));
    QVERIFY(code.contains("Color.fromARGB(191, 0, 0, 0)"_L1));
    // the colour overlay is the text colour
    QVERIFY(code.contains("color: Color.fromARGB(255, 200, 50, 50)"_L1));
    const QString shadowOnly = exportFile("text/drop_shadow.psd");
    QVERIFY(shadowOnly.contains("Shadow("_L1));
    QVERIFY(!exportFile("text/align_left.psd").contains("shadows:"_L1));
}

void tst_PsdExporterFlutterText::emoji()
{
    const QString code = exportFile("text/emoji.psd");
    QVERIFY(!code.isEmpty());
    QVERIFY(code.contains("Noto Color Emoji"_L1));
}

void tst_PsdExporterFlutterText::plainTextUnchanged()
{
    const QString code = exportFile("text/align_left.psd");
    QVERIFY(!code.contains("Noto Color Emoji"_L1));
}

QTEST_MAIN(tst_PsdExporterFlutterText)
#include "tst_psdexporter_flutter_text.moc"
