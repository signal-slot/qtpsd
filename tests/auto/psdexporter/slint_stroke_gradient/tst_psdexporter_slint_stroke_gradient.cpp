// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

#include <memory>

using namespace Qt::StringLiterals;

// Slint has no gradient stroke: a shape layer whose stroke is painted with a
// gradient (or any other brush) is exported as an Image of the layer raster
// at the layer's place instead of a Rectangle/Path with a colour border.
// Ground truth is only the Photoshop-merged Image Data inside the file
// (psd-zoo shape/stroke_gradient.psd).
//
// Tolerance: the layer raster is Photoshop's own rendering of the layer, but
// anti-aliased edge pixels blend with the background in the merged image, so
// the mean absolute RGB difference over the layer's opaque pixels must stay
// below kMeanDifference (8 of 255), and the stroke pixels (the 5px ring)
// must differ by less than kStrokeDifference (12 of 255) on average.

namespace {

constexpr double kMeanDifference = 8.0;
constexpr double kStrokeDifference = 12.0;

struct Block {
    QString head;
    QString body;
};

QList<Block> blocks(const QString &slint)
{
    QList<Block> ret;
    const QStringList lines = slint.split(u'\n');
    for (int i = 0; i < lines.size(); ++i) {
        const QString line = lines.at(i).trimmed();
        if (!line.endsWith(u'{'))
            continue;
        int depth = 1;
        QString body;
        for (int j = i + 1; j < lines.size() && depth > 0; ++j) {
            const QString l = lines.at(j).trimmed();
            if (l.endsWith(u'{'))
                ++depth;
            else if (l == u"}"_s)
                --depth;
            if (depth > 0)
                body += l + u'\n';
        }
        ret.append({ line, body });
    }
    return ret;
}

QString slintProperty(const QString &body, const QString &key)
{
    const QRegularExpression re(u"(?:^|\\n)%1: ([^;]*);"_s.arg(key));
    const auto m = re.match(body);
    return m.hasMatch() ? m.captured(1) : QString();
}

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

// Mean absolute RGB difference over the pixels of png (placed at rect in the
// merged image) selected by the predicate; opaque pixels only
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

class tst_PsdExporterSlintStrokeGradient : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void strokeGradient_data();
    void strokeGradient();
};

void tst_PsdExporterSlintStrokeGradient::initTestCase()
{
    QVERIFY(QPsdExporterPlugin::plugin("Slint"));
    if (!QFileInfo::exists(QFINDTESTDATA("../../3rdparty/psd-zoo/shape/stroke_gradient.psd")))
        QSKIP("psd-zoo submodule is not checked out");
}

void tst_PsdExporterSlintStrokeGradient::strokeGradient_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("stroke_gradient") << u"shape/stroke_gradient.psd"_s;
    QTest::newRow("stroke_gradient_perceptual") << u"shape/stroke_gradient_perceptual.psd"_s;
}

void tst_PsdExporterSlintStrokeGradient::strokeGradient()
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
    QVERIFY(QPsdExporterPlugin::plugin("Slint")->exportTo(&model, dir.path(), config));
    QFile f(dir.filePath(u"MainWindow.slint"_s));
    QVERIFY(f.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString slint = QString::fromUtf8(f.readAll());

    // The stroke is an Image at the layer's place, not a colour border
    bool found = false;
    for (const Block &b : blocks(slint)) {
        QVERIFY2(!b.body.contains(u"border-color"_s), "a colour border is left in the output");
        if (!b.head.contains(u"Image"_s) || slintProperty(b.body, u"x"_s) != u"%1px"_s.arg(rect.x())
            || slintProperty(b.body, u"y"_s) != u"%1px"_s.arg(rect.y())
            || slintProperty(b.body, u"width"_s) != u"%1px"_s.arg(rect.width()))
            continue;
        const QRegularExpression re(u"images/([^\"]+)\""_s);
        const auto m = re.match(slintProperty(b.body, u"source"_s));
        QVERIFY(m.hasMatch());
        const QImage png(dir.filePath(u"images/"_s + m.captured(1)));
        QCOMPARE(png.size(), rect.size());

        qint64 n = 0;
        const double all = meanDifference(png, merged, rect, [](int, int) { return true; }, &n);
        QVERIFY2(n > 100, "too few opaque pixels");
        QVERIFY2(all < kMeanDifference, qPrintable(u"mean difference to the Image Data: %1"_s.arg(all)));

        // The ring of the stroke itself (the outer `width` pixels, inset by
        // one for the anti-aliased edge) is where a flat colour would differ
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
    QVERIFY2(found, "no Image element for the gradient stroke layer");
}

QTEST_MAIN(tst_PsdExporterSlintStrokeGradient)
#include "tst_psdexporter_slint_stroke_gradient.moc"
