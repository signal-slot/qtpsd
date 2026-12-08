// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

#include <memory>

using namespace Qt::StringLiterals;

// Shape layers whose fill Slint cannot draw natively (a texture brush, a
// gradient type beyond linear/radial/conical) or that carry a raster layer
// mask are exported as an Image of the layer raster, at the layer's place.
// Ground truth is only the Photoshop-merged Image Data inside the file.

namespace {

struct Document {
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
};

std::unique_ptr<Document> load(const QString &file)
{
    auto doc = std::make_unique<Document>();
    doc->model.setSourceModel(&doc->gui);
    doc->model.load(QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + file));
    return doc;
}

// Slint source split into the blocks of its elements: { type, text } where
// text runs up to the matching closing brace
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
        int j = i + 1;
        for (; j < lines.size() && depth > 0; ++j) {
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
    // First occurrence at the element's own level is good enough: properties
    // are listed before children
    const QRegularExpression re(u"(?:^|\\n)%1: ([^;]*);"_s.arg(key));
    const auto m = re.match(body);
    return m.hasMatch() ? m.captured(1) : QString();
}

// Mean absolute RGB difference over the opaque merged pixels of rect
double meanDifference(const QImage &png, const QImage &merged, const QRect &rect, double *opaqueFraction = nullptr)
{
    const QImage a = png.convertToFormat(QImage::Format_ARGB32);
    double sum = 0;
    qint64 n = 0;
    qint64 opaque = 0;
    for (int y = 0; y < a.height(); ++y) {
        for (int x = 0; x < a.width(); ++x) {
            const QRgb p = a.pixel(x, y);
            if (qAlpha(p) == 0)
                continue;
            ++opaque;
            const QRgb t = merged.pixel(rect.x() + x, rect.y() + y);
            sum += qAbs(qRed(p) - qRed(t)) + qAbs(qGreen(p) - qGreen(t)) + qAbs(qBlue(p) - qBlue(t));
            ++n;
        }
    }
    if (opaqueFraction)
        *opaqueFraction = double(opaque) / (double(a.width()) * a.height());
    return n ? sum / (3.0 * n) : 0.0;
}

} // namespace

class tst_PsdExporterSlintNative : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void gradientDiamond();
    void multipleMasks();

private:
    QString exportFile(const QString &file, QTemporaryDir &dir, std::unique_ptr<Document> &doc);
    QPsdExporterPlugin *plugin = nullptr;
};

void tst_PsdExporterSlintNative::initTestCase()
{
    plugin = QPsdExporterPlugin::plugin("Slint");
    QVERIFY(plugin);
}

QString tst_PsdExporterSlintNative::exportFile(const QString &file, QTemporaryDir &dir, std::unique_ptr<Document> &doc)
{
    doc = load(file);
    if (!dir.isValid() || doc->model.rowCount() == 0)
        return {};
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = doc->model.size();
    if (!plugin->exportTo(&doc->model, dir.path(), config))
        return {};
    QFile f(dir.filePath(u"MainWindow.slint"_s));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    return QString::fromUtf8(f.readAll());
}

void tst_PsdExporterSlintNative::gradientDiamond()
{
    QTemporaryDir dir;
    std::unique_ptr<Document> doc;
    const QString slint = exportFile(u"fill/gradient_diamond.psd"_s, dir, doc);
    QVERIFY(!slint.isEmpty());
    const auto &model = doc->model;
    const QImage merged = doc->gui.mergedImage().convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!merged.isNull());

    int checked = 0;
    for (int r = 0; r < model.rowCount(); ++r) {
        const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model.layerItem(model.index(r, 0)));
        if (!shape || shape->gradient() || shape->brush().style() != Qt::TexturePattern)
            continue;
        ++checked;
        const QRect rect = shape->rect();
        bool found = false;
        // the shape is above the background Image of the same size: the last match
        QList<Block> all = blocks(slint);
        std::reverse(all.begin(), all.end());
        for (const Block &b : std::as_const(all)) {
            if (!b.head.contains(u"Image"_s))
                continue;
            if (slintProperty(b.body, u"x"_s) != u"%1px"_s.arg(rect.x()) || slintProperty(b.body, u"y"_s) != u"%1px"_s.arg(rect.y())
                || slintProperty(b.body, u"width"_s) != u"%1px"_s.arg(rect.width()))
                continue;
            const QRegularExpression re(u"images/([^\"]+)\""_s);
            const auto m = re.match(slintProperty(b.body, u"source"_s));
            QVERIFY(m.hasMatch());
            const QImage png(dir.filePath(u"images/"_s + m.captured(1)));
            QCOMPARE(png.size(), rect.size());
            double opaque = 0;
            const double diff = meanDifference(png, merged, rect, &opaque);
            QVERIFY2(opaque > 0.5, qPrintable(QString::number(opaque)));
            QVERIFY2(diff < 8.0, qPrintable(u"mean difference to the Image Data: %1"_s.arg(diff)));
            found = true;
            break;
        }
        QVERIFY2(found, qPrintable(u"no Image element for shape '%1'"_s.arg(shape->name())));
        // The fill is no longer a black rectangle
        for (const Block &b : blocks(slint)) {
            QVERIFY2(!(b.head.contains(u"Rectangle"_s) && slintProperty(b.body, u"background"_s) == u"#000000"_s),
                     "black Rectangle fill left in the output");
        }
    }
    QVERIFY2(checked > 0, "no texture-brush shape layer in the file");
}

void tst_PsdExporterSlintNative::multipleMasks()
{
    QTemporaryDir dir;
    std::unique_ptr<Document> doc;
    const QString slint = exportFile(u"mask/multiple_masks.psd"_s, dir, doc);
    QVERIFY(!slint.isEmpty());
    const auto &model = doc->model;
    const QImage merged = doc->gui.mergedImage().convertToFormat(QImage::Format_ARGB32);

    int checked = 0;
    for (int r = 0; r < model.rowCount(); ++r) {
        const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model.layerItem(model.index(r, 0)));
        if (!shape || shape->layerMask().isNull())
            continue;
        ++checked;
        const QRect rect = shape->rect();
        bool found = false;
        QList<Block> all = blocks(slint);
        std::reverse(all.begin(), all.end());
        for (const Block &b : std::as_const(all)) {
            if (!b.head.contains(u"Image"_s) || slintProperty(b.body, u"x"_s) != u"%1px"_s.arg(rect.x())
                || slintProperty(b.body, u"y"_s) != u"%1px"_s.arg(rect.y()))
                continue;
            const QRegularExpression re(u"images/([^\"]+)\""_s);
            const auto m = re.match(slintProperty(b.body, u"source"_s));
            if (!m.hasMatch())
                continue;
            const QImage png(dir.filePath(u"images/"_s + m.captured(1)));
            QCOMPARE(png.size(), rect.size());
            // The mask is applied: some pixels are cut away, and what is
            // left matches the Image Data
            double opaque = 0;
            const double diff = meanDifference(png, merged, rect, &opaque);
            QVERIFY2(opaque < 0.999, "mask not applied: the image is fully opaque");
            QVERIFY2(diff < 8.0, qPrintable(u"mean difference to the Image Data: %1"_s.arg(diff)));
            found = true;
            break;
        }
        QVERIFY2(found, qPrintable(u"no Image element for masked shape '%1'"_s.arg(shape->name())));
    }
    QVERIFY2(checked > 0, "no masked shape layer in the file");
}

QTEST_MAIN(tst_PsdExporterSlintNative)
#include "tst_psdexporter_slint_native.moc"
