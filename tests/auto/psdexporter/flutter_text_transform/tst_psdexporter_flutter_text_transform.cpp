// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Flutter text: tracking as letterSpacing and rotation as Transform.rotate,
// decoded from Photoshop-authored psd-zoo files.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>

#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

class tst_PsdExporterFlutterTextTransform : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void tracking();
    void rotated();
    void unrotatedHasNoRotate();

private:
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/" + rel); }
    QString exportFile(const QString &rel, const QPsdTextLayerItem **text = nullptr) const;
    mutable std::unique_ptr<QPsdGuiLayerTreeItemModel> guiModelHolder;
    mutable std::unique_ptr<QPsdExporterTreeItemModel> modelHolder;
};

void tst_PsdExporterFlutterTextTransform::initTestCase()
{
    if (zoo("text/rotated.psd").isEmpty())
        QSKIP("psd-zoo submodule is not available");
    QVERIFY(QPsdExporterPlugin::plugin("Flutter"));
}

QString tst_PsdExporterFlutterTextTransform::exportFile(const QString &rel, const QPsdTextLayerItem **text) const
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

void tst_PsdExporterFlutterTextTransform::tracking()
{
    const QPsdTextLayerItem *text = nullptr;
    const QString code = exportFile("text/tracking.psd", &text);
    QVERIFY(text);
    const auto runs = text->runs();
    QVERIFY(!runs.isEmpty());
    QCOMPARE(runs.first().font.letterSpacingType(), QFont::AbsoluteSpacing);
    QVERIFY(qAbs(runs.first().font.letterSpacing() - 7.2) < 0.05); // QFont keeps 1/64 px
    QVERIFY2(code.contains("letterSpacing: 7.2,"_L1), qPrintable(code));
}

void tst_PsdExporterFlutterTextTransform::rotated()
{
    const QPsdTextLayerItem *text = nullptr;
    const QString code = exportFile("text/rotated.psd", &text);
    QVERIFY(text);
    QCOMPARE(text->runs().first().font.pointSizeF(), 30.0);
    QVERIFY(qAbs(text->rotationAngle() - 45.0) < 0.01);
    QVERIFY2(code.contains("fontSize: 30,"_L1), qPrintable(code));
    static const QRegularExpression re(u"Transform\\.rotate\\(\\s*alignment: Alignment\\.topLeft,\\s*angle: ([0-9.e+-]+),\\s*origin: Offset\\(([0-9.e+-]+), ([0-9.e+-]+)\\)"_s);
    const auto m = re.match(code);
    QVERIFY2(m.hasMatch(), qPrintable(code));
    QVERIFY(qAbs(m.captured(1).toDouble() - M_PI / 4) < 0.001);
    // The Positioned frame is the unrotated one: its left edge is the text
    // origin, its baseline (top + origin y) is at the text origin's y
    static const QRegularExpression pos(u"Positioned\\(\\s*height: [0-9.]+,\\s*left: ([0-9.e+-]+),\\s*top: ([0-9.e+-]+),[^\\n]*\\n[^\\n]*\\n\\s*child: Transform\\.rotate"_s);
    const auto p = pos.match(code);
    QVERIFY2(p.hasMatch(), qPrintable(code));
    QVERIFY(qAbs(p.captured(1).toDouble() - text->textOrigin().x()) < 0.5);
    QVERIFY(qAbs(p.captured(2).toDouble() + m.captured(3).toDouble() - text->textOrigin().y()) < 0.5);
}

void tst_PsdExporterFlutterTextTransform::unrotatedHasNoRotate()
{
    const QString code = exportFile("text/single_text_layer.psd");
    QVERIFY(!code.isEmpty());
    QVERIFY(!code.contains("Transform.rotate"_L1));
}

QTEST_MAIN(tst_PsdExporterFlutterTextTransform)
#include "tst_psdexporter_flutter_text_transform.moc"
