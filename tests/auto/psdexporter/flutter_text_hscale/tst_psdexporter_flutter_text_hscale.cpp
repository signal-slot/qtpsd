// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Flutter text with a horizontal scale: set at the scaled font size and
// squeezed back vertically, decoded from Photoshop-authored psd-zoo files.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>

#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

class tst_PsdExporterFlutterTextHscale : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void horizontalScale();
    void unscaledHasNoTransform();

private:
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/" + rel); }
    QString exportFile(const QString &rel, const QPsdTextLayerItem **text = nullptr) const;
    mutable std::unique_ptr<QPsdGuiLayerTreeItemModel> guiModelHolder;
    mutable std::unique_ptr<QPsdExporterTreeItemModel> modelHolder;
};

void tst_PsdExporterFlutterTextHscale::initTestCase()
{
    if (zoo("text/horizontal_scale.psd").isEmpty())
        QSKIP("psd-zoo submodule is not available");
    QVERIFY(QPsdExporterPlugin::plugin("Flutter"));
}

QString tst_PsdExporterFlutterTextHscale::exportFile(const QString &rel, const QPsdTextLayerItem **text) const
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

void tst_PsdExporterFlutterTextHscale::horizontalScale()
{
    const QPsdTextLayerItem *text = nullptr;
    const QString code = exportFile("text/horizontal_scale.psd", &text);
    QVERIFY(text);
    const auto run = text->runs().first();
    QCOMPARE(run.font.pointSizeF(), 36.0);
    QVERIFY(qAbs(run.horizontalScale - 1.5) < 0.001);
    QVERIFY(qAbs(run.verticalScale - 1.0) < 0.001);
    // Set at size x scale, not stretched from the nominal size
    QVERIFY2(code.contains("fontSize: 54,"_L1), qPrintable(code));
    QVERIFY2(!code.contains("fontSize: 36,"_L1), qPrintable(code));
    static const QRegularExpression re(u"Transform\\.scale\\(\\s*alignment: Alignment\\.topLeft,\\s*origin: Offset\\(([0-9.e+-]+), ([0-9.e+-]+)\\),\\s*scaleX: ([0-9.e+-]+),\\s*scaleY: ([0-9.e+-]+),"_s);
    const auto m = re.match(code);
    QVERIFY2(m.hasMatch(), qPrintable(code));
    QVERIFY(qAbs(m.captured(3).toDouble() - 1.0) < 1e-6);
    QVERIFY(qAbs(m.captured(4).toDouble() - 1.0 / 1.5) < 1e-4);
    // Shrunk about the top of the text, so the baseline (scaled font's
    // ascent below it) ends one nominal ascent below
    QVERIFY(qAbs(m.captured(2).toDouble()) < 1e-6);
    // The Positioned frame's top plus that nominal ascent is the baseline
    // of the decoded text frame: the text origin
    static const QRegularExpression pos(u"Positioned\\(\\s*height: [0-9.]+,\\s*left: ([0-9.e+-]+),\\s*top: ([0-9.e+-]+),[^\\n]*\\n[^\\n]*\\n\\s*child: Transform\\.scale"_s);
    const auto p = pos.match(code);
    QVERIFY2(p.hasMatch(), qPrintable(code));
    const qreal ascent = text->textOrigin().y() - p.captured(2).toDouble();
    QVERIFY2(ascent > 0.6 * 36 && ascent < 1.2 * 36, qPrintable(QString::number(ascent)));
    QVERIFY(qAbs(p.captured(1).toDouble() - text->bounds().left()) < 2.0);
}

void tst_PsdExporterFlutterTextHscale::unscaledHasNoTransform()
{
    const QString code = exportFile("text/single_text_layer.psd");
    QVERIFY(!code.isEmpty());
    QVERIFY(!code.contains("Transform.scale"_L1));
}

QTEST_MAIN(tst_PsdExporterFlutterTextHscale)
#include "tst_psdexporter_flutter_text_hscale.moc"
