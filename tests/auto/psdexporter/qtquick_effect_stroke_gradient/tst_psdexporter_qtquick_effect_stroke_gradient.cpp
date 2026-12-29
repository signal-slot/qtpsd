// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdgradientsampler.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <cmath>

// Regression test for the gradient Stroke layer effect (FrFX with a gradient
// fill) in the QtQuick export. It used to be left out and reported as
// "gradient stroke effect"; it is now a ShapePath filled with a gradient over
// the stroke area. The Photoshop-authored psd-zoo files are decoded by qtpsd
// and the export is checked against the decoded effect: the gradient stops
// (colours), the stroke width (extent of the outline around the layer) and
// the report.

namespace {

const QPsdAbstractLayerItem *findLayerWithGradientBorder(const QPsdExporterTreeItemModel &model,
                                                         const QPsdBorder **border,
                                                         const QModelIndex &parent = {})
{
    for (int i = 0; i < model.rowCount(parent); ++i) {
        const QModelIndex index = model.index(i, 0, parent);
        const auto *item = model.layerItem(index);
        if (item) {
            for (const QPsdBorder *b : item->borders()) {
                if (b && b->isEnable() && b->size() > 0 && b->fillType() == QPsdBorder::Gradient) {
                    *border = b;
                    return item;
                }
            }
        }
        if (const auto *found = findLayerWithGradientBorder(model, border, index))
            return found;
    }
    return nullptr;
}

} // namespace

class tst_QtQuickEffectStrokeGradient : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void gradientStrokeEffect_data();
    void gradientStrokeEffect();

private:
    QString m_zoo;
};

void tst_QtQuickEffectStrokeGradient::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR "/effect");
    if (!QFileInfo::exists(m_zoo + "/stroke_gradient_smooth.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

void tst_QtQuickEffectStrokeGradient::gradientStrokeEffect_data()
{
    QTest::addColumn<QString>("name");
    QTest::newRow("smooth") << u"stroke_gradient_smooth"_s;
    QTest::newRow("stripes") << u"stroke_gradient_stripes"_s;
}

void tst_QtQuickEffectStrokeGradient::gradientStrokeEffect()
{
    QFETCH(QString, name);
    const QString psdPath = m_zoo + "/" + name + ".psd";
    QVERIFY2(QFileInfo::exists(psdPath), qPrintable(psdPath));

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psdPath);

    // The file really has a gradient stroke effect, decoded by qtpsd
    const QPsdBorder *border = nullptr;
    const auto *item = findLayerWithGradientBorder(model, &border);
    QVERIFY2(item && border, "no layer with a gradient stroke effect");
    QVERIFY(border->gradientType() != "Dmnd");
    const auto spec = QtPsdGui::gradientSpecFromDescriptor(border->gradient(), border->gradientMethod(),
                                                          border->isGradientReversed());
    const QGradientStops stops = QtPsdGui::gradientStops(spec);
    QVERIFY(stops.size() >= 2);

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    QVERIFY(exporter);
    QVERIFY(exporter->exportTo(&model, out.path(), config));

    // Not omitted: nothing is reported for the effect, no report file
    for (const auto &u : exporter->unsupportedAttributes())
        QVERIFY2(!u.attribute.contains(u"gradient stroke effect"_s),
                 qPrintable(u.layerName + u"\t"_s + u.attribute));
    QFile report(QDir(out.path()).filePath(QPsdExporterPlugin::unsupportedReportFileName()));
    if (report.open(QIODevice::ReadOnly))
        QVERIFY2(!report.readAll().contains("gradient stroke effect"), "reported");

    QFile qmlFile(out.path() + "/MainWindow.ui.qml");
    QVERIFY(qmlFile.open(QIODevice::ReadOnly));
    const QString qml = QString::fromUtf8(qmlFile.readAll());
    const qsizetype gradientAt = qml.indexOf(u"fillGradient"_s);
    QVERIFY2(gradientAt >= 0, qPrintable(qml));
    QVERIFY(qml.contains(u"QtQuick.Shapes"_s));
    // No baked image of the stroke
    QVERIFY(!QFileInfo::exists(out.path() + "/images/merged.png"));

    // The gradient stops are those of the decoded effect, at their positions
    static const QRegularExpression stopRe(
        uR"re(GradientStop\s*\{\s*color:\s*"(#[0-9a-fA-F]{8})"\s*position:\s*([-\d.e+]+))re"_s);
    QList<QPair<double, QColor>> exported;
    for (auto it = stopRe.globalMatch(qml, gradientAt); it.hasNext();) {
        const auto m = it.next();
        exported.append({ m.captured(2).toDouble(), QColor(m.captured(1)) });
    }
    QVERIFY2(exported.size() >= stops.size(), qPrintable(u"%1 stops exported"_s.arg(exported.size())));
    // Linear or Radial: the stops as they are; Reflected mirrors them
    if (border->gradientType() != "Rflc") {
        QCOMPARE(exported.size(), stops.size());
        for (int i = 0; i < stops.size(); ++i) {
            QVERIFY2(qAbs(exported[i].first - stops[i].first) < 1e-3, qPrintable(QString::number(i)));
            QColor want = stops[i].second;
            want.setAlphaF(want.alphaF() * border->opacity());
            QVERIFY2(qAbs(exported[i].second.red() - want.red()) <= 1
                         && qAbs(exported[i].second.green() - want.green()) <= 1
                         && qAbs(exported[i].second.blue() - want.blue()) <= 1
                         && qAbs(exported[i].second.alpha() - want.alpha()) <= 2,
                     qPrintable(u"stop %1: %2 vs %3"_s.arg(i).arg(exported[i].second.name(QColor::HexArgb),
                                                              want.name(QColor::HexArgb))));
        }
    }

    // The stroke width: the outline's extent around the layer's own box is
    // the stroke size on the sides it grows to (Outer: size outside; Center:
    // size / 2; Inner: none, the outline stays in the box)
    const QString tail = qml.mid(gradientAt);
    static const QRegularExpression xRe(uR"re(\n\s*x:\s*([-\d.e+]+))re"_s);
    const qsizetype pathAt = tail.indexOf(u"PathMove"_s);
    QVERIFY2(pathAt >= 0, qPrintable(tail));
    const QString pathText = tail.mid(pathAt);
    double minX = 1e9, maxX = -1e9;
    for (auto it = xRe.globalMatch(pathText); it.hasNext();) {
        const double v = it.next().captured(1).toDouble();
        minX = qMin(minX, v);
        maxX = qMax(maxX, v);
    }
    QVERIFY(maxX > minX);
    const double size = border->size();
    const double boxWidth = item->rect().width();
    QVERIFY2(size >= 1, "stroke width");
    // The outline is the box stroked at the effect's position: it reaches
    // at most `size` outside the box on each side, and the band between
    // its outer and inner edge is `size` wide (an edge `size` in from the
    // outermost coordinate: the inner edge of an inside stroke, the box
    // edge of an outside one, the far edge of a centred one)
    QVERIFY2(maxX - minX <= boxWidth + 2 * size + 2.5, qPrintable(u"extent %1 box %2 size %3"_s
                 .arg(maxX - minX).arg(boxWidth).arg(size)));
    QVERIFY2(maxX - minX >= boxWidth - 2.5, qPrintable(u"extent %1 box %2"_s.arg(maxX - minX).arg(boxWidth)));
    bool bandEdge = false;
    for (auto it = xRe.globalMatch(pathText); it.hasNext();)
        if (qAbs(it.next().captured(1).toDouble() - (minX + size)) < 0.75)
            bandEdge = true;
    QVERIFY2(bandEdge, qPrintable(u"no outline edge %1 in from %2"_s.arg(size).arg(minX)));
    qInfo() << name << "type" << border->gradientType() << "size" << size << "position"
            << int(border->position()) << "stops" << stops.size() << "extent" << (maxX - minX)
            << "box" << boxWidth;
}

QTEST_MAIN(tst_QtQuickEffectStrokeGradient)
#include "tst_psdexporter_qtquick_effect_stroke_gradient.moc"
