// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

using namespace Qt::StringLiterals;

// LVGL borders are one colour, so a shape layer whose stroke is painted with a
// gradient is exported as an lv_image of the layer raster at the layer's
// place, with no lv_obj border. Ground truth is only the Photoshop-merged
// Image Data inside the file (psd-zoo shape/stroke_gradient*.psd).
//
// Tolerance: the layer raster is Photoshop's own rendering, but anti-aliased
// edge pixels blend with the background in the merged image, so the mean
// absolute RGB difference over the layer's opaque pixels must stay below
// kMeanDifference (8 of 255) and over the stroke ring below kStrokeDifference
// (12 of 255).

namespace {

constexpr double kMeanDifference = 8.0;
constexpr double kStrokeDifference = 12.0;

const QPsdShapeLayerItem *findGradientStroke(const QPsdExporterTreeItemModel &model, const QModelIndex &parent = {})
{
    for (int i = 0; i < model.rowCount(parent); ++i) {
        const QModelIndex index = model.index(i, 0, parent);
        const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model.layerItem(index));
        if (shape && shape->pen().style() != Qt::NoPen
            && (shape->pen().brush().gradient() || shape->pen().brush().style() == Qt::TexturePattern))
            return shape;
        if (const auto *found = findGradientStroke(model, index))
            return found;
    }
    return nullptr;
}

template<typename Pred>
double meanDifference(const QImage &png, const QImage &merged, const QRect &rect, Pred &&pred, qint64 *count)
{
    const QImage a = png.convertToFormat(QImage::Format_ARGB32);
    double sum = 0;
    qint64 n = 0;
    for (int y = 0; y < a.height(); ++y) {
        for (int x = 0; x < a.width(); ++x) {
            const QRgb p = a.pixel(x, y);
            if (qAlpha(p) < 255 || !pred(x, y))
                continue;
            const QRgb t = merged.pixel(rect.x() + x, rect.y() + y);
            sum += qAbs(qRed(p) - qRed(t)) + qAbs(qGreen(p) - qGreen(t)) + qAbs(qBlue(p) - qBlue(t));
            ++n;
        }
    }
    *count = n;
    return n ? sum / (3.0 * n) : 1e9;
}

} // namespace

class tst_PsdExporterLvglStrokeGradient : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void strokeGradient_data();
    void strokeGradient();
};

void tst_PsdExporterLvglStrokeGradient::initTestCase()
{
    QVERIFY(QPsdExporterPlugin::plugin("LVGL"));
    if (!QFileInfo::exists(QFINDTESTDATA("../../3rdparty/psd-zoo/shape/stroke_gradient.psd")))
        QSKIP("psd-zoo submodule is not checked out");
}

void tst_PsdExporterLvglStrokeGradient::strokeGradient_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("stroke_gradient") << u"shape/stroke_gradient.psd"_s;
    QTest::newRow("stroke_gradient_perceptual") << u"shape/stroke_gradient_perceptual.psd"_s;
}

void tst_PsdExporterLvglStrokeGradient::strokeGradient()
{
    QFETCH(QString, file);
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + file));
    QVERIFY(model.rowCount() > 0);

    const auto *shape = findGradientStroke(model);
    QVERIFY2(shape, "no shape layer with a gradient stroke");
    const QRect rect = shape->rect();
    const qreal width = shape->pen().widthF();
    const QImage merged = gui.mergedImage().convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!merged.isNull());

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(QPsdExporterPlugin::plugin("LVGL")->exportTo(&model, dir.path(), config));
    QFile f(dir.filePath(u"main_screen.c"_s));
    QVERIFY(f.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString code = QString::fromUtf8(f.readAll());

    // No colour border stands in for the gradient stroke
    QVERIFY2(!code.contains(u"lv_obj_set_style_border_color"_s), "a colour border is left in the output");

    // An lv_image sits at the layer's place
    static const QRegularExpression srcRe(u"lv_image_set_src\\((\\w+), \"A:([^\"]+)\"\\)"_s);
    bool found = false;
    for (auto it = srcRe.globalMatch(code); it.hasNext();) {
        const auto m = it.next();
        const QRegularExpression posRe(u"lv_obj_set_pos\\(%1, (-?\\d+), (-?\\d+)\\)"_s.arg(m.captured(1)));
        const auto pm = posRe.match(code);
        if (!pm.hasMatch() || pm.captured(1).toInt() != rect.x() || pm.captured(2).toInt() != rect.y())
            continue;
        const QImage png(dir.filePath(m.captured(2)));
        if (png.size() != rect.size())
            continue;

        qint64 n = 0;
        const double all = meanDifference(png, merged, rect, [](int, int) { return true; }, &n);
        QVERIFY2(n > 100, "too few opaque pixels");
        QVERIFY2(all < kMeanDifference, qPrintable(u"mean difference to the Image Data: %1"_s.arg(all)));

        const int inner = int(width / 2);
        const double ring = meanDifference(png, merged, rect, [&](int x, int y) {
            const int d = qMin(qMin(x, y), qMin(png.width() - 1 - x, png.height() - 1 - y));
            return d >= 1 && d <= inner + 1;
        }, &n);
        QVERIFY2(n > 100, "no stroke pixels");
        QVERIFY2(ring < kStrokeDifference, qPrintable(u"stroke difference to the Image Data: %1"_s.arg(ring)));
        found = true;
        break;
    }
    QVERIFY2(found, "no lv_image for the gradient stroke layer");
}

QTEST_MAIN(tst_PsdExporterLvglStrokeGradient)
#include "tst_psdexporter_lvgl_stroke_gradient.moc"
