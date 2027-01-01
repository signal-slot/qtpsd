// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdUnitFloat>
#include <QtPsdGui/QPsdImageLayerItem>

#include <QtCore/QDir>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

#include <array>

#include "renderdiff.h"
#include "slintcapture.h"

using namespace Qt::StringLiterals;

// Colour overlays with a blend mode other than Normal on image layers in the
// Slint export (slintimage.cpp).
//
// composite(): effect/color_overlay_blendmode.psd (Overlay 80% on a layer of
// one colour) against the Photoshop-merged Image Data it holds.
//
// synthetic(): no psd-zoo file has a grey Multiply or Screen overlay on a layer
// of several colours, or an overlay on a partly transparent layer of one
// colour. These rows edit effect/gradient_overlay.psd and there is no
// Photoshop picture of the result: the render is compared with the blend
// formulas, so it checks the algebra of the export, not Photoshop.
using Descriptor = QHash<QByteArray, QVariant>;

namespace {

enum Pixels { Varying, VaryingAlpha, UniformAlpha };

struct Row {
    const char *name;
    Pixels pixels;
    QByteArray mode; // of the overlay
    QColor color;
    double opacity;
    double fill;
    bool interiorAsGroup; // infx
    double layerOpacity;
    bool drawn;
    const char *element; // what draws a drawn overlay
};

QList<Row> syntheticRows()
{
    const QColor grey(96, 96, 96);
    const QColor blue(40, 90, 220);
    return {
        { "grey multiply", Varying, "Mltp", grey, 0.8, 1, false, 1, true, "background:" },
        { "grey screen", Varying, "Scrn", grey, 0.7, 1, false, 1, true, "background:" },
        { "grey screen, layer opacity", Varying, "Scrn", grey, 1, 1, false, 0.5, true, "background:" },
        { "grey multiply, fill as group", Varying, "Mltp", grey, 1, 0.5, true, 1, true, "background:" },
        { "one colour, partial alpha", UniformAlpha, "Ovrl", blue, 0.8, 1, false, 1, true, "colorize:" },
        { "overlay", Varying, "Ovrl", grey, 0.8, 1, false, 1, false, nullptr },
        { "coloured multiply", Varying, "Mltp", blue, 0.8, 1, false, 1, false, nullptr },
        { "grey multiply, partial alpha", VaryingAlpha, "Mltp", grey, 0.8, 1, false, 1, false, nullptr },
        { "grey multiply, fill", Varying, "Mltp", grey, 0.8, 0.5, false, 1, false, nullptr },
    };
}

QImage layerPixels(Pixels pixels, const QSize &size)
{
    QImage image(size, QImage::Format_ARGB32);
    for (int y = 0; y < size.height(); ++y) {
        for (int x = 0; x < size.width(); ++x) {
            const int ramp = 255 * x / size.width();
            const QRgb color = pixels == UniformAlpha ? qRgb(200, 120, 30)
                                                      : qRgb(ramp, 255 * y / size.height(), 255 - ramp);
            const int alpha = pixels == Varying ? 255 : 255 - ramp;
            image.setPixel(x, y, qRgba(qRed(color), qGreen(color), qBlue(color), alpha));
        }
    }
    return image;
}

// Photoshop's blend functions, channels in 0..1
double blend(const QByteArray &mode, double base, double color)
{
    if (mode == "Mltp")
        return base * color;
    if (mode == "Scrn")
        return base + color - base * color;
    // Overlay
    return base <= 0.5 ? 2 * base * color : 1 - 2 * (1 - base) * (1 - color);
}

void edit(QVariant *v, const std::function<void(Descriptor *)> &change)
{
    QPsdDescriptor descriptor = v->value<QPsdDescriptor>();
    Descriptor data = descriptor.data();
    change(&data);
    descriptor.setData(data);
    *v = QVariant::fromValue(descriptor);
}

// The descriptor of the only colour overlay
void setColorOverlay(Descriptor *fx, const Row &row)
{
    edit(&(*fx)["GrFl"], [](Descriptor *d) { d->insert("enab", false); });
    edit(&(*fx)["SoFi"], [&row](Descriptor *d) {
        QPsdEnum mode;
        mode.setType("BlnM");
        mode.setValue(row.mode);
        d->insert("enab", true);
        d->insert("Md  ", QVariant::fromValue(mode));
        d->insert("Opct", QVariant::fromValue(QPsdUnitFloat("#Prc", row.opacity * 100)));
        edit(&(*d)["Clr "], [&row](Descriptor *rgb) {
            rgb->insert("Rd  ", double(row.color.red()));
            rgb->insert("Grn ", double(row.color.green()));
            rgb->insert("Bl  ", double(row.color.blue()));
        });
    });
    fx->insert("solidFillMulti", QVariantList { fx->value("SoFi") });
}

} // namespace

class tst_SlintOverlayBlend : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void composite();
    void synthetic_data();
    void synthetic();

private:
    QString m_zoo;
    QString m_root;
};

void tst_SlintOverlayBlend::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    m_root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    if (!QFileInfo::exists(m_zoo + "/effect/color_overlay_blendmode.psd"_L1))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
}

void tst_SlintOverlayBlend::composite()
{
    const QString psd = m_zoo + "/effect/color_overlay_blendmode.psd"_L1;
    QTemporaryDir tmp;
    SlintCapture::Score s = SlintCapture::exportScore(psd, tmp.path());
    QVERIFY2(s.exported, qPrintable(s.log));
    QCOMPARE(s.report, QStringList());
    QCOMPARE(s.imageCount, 2); // the two layers' own pixels
    QCOMPARE(SlintCapture::unallowedImages(psd, s.exportInfo.images), QStringList());

    const QString reason = SlintCapture::skipReason(m_root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));
    const QImage truth = SlintCapture::decodeImageData(psd);
    SlintCapture::renderScore(&s, truth, tmp.path(), m_root);
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    const QImage render(tmp.filePath(u"render.png"_s));
    const int diff = RenderDiff::maxChannelDiff(truth, render, false);
    qInfo("score %.2f, maximum difference %d", s.score, diff);
    QVERIFY(s.score >= 99);
    QVERIFY2(diff <= 2, qPrintable(QString::number(diff)));
}

void tst_SlintOverlayBlend::synthetic_data()
{
    QTest::addColumn<int>("index");
    const auto rows = syntheticRows();
    for (int i = 0; i < rows.size(); ++i)
        QTest::newRow(rows.at(i).name) << i;
}

void tst_SlintOverlayBlend::synthetic()
{
    QFETCH(int, index);
    const Row row = syntheticRows().at(index);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/effect/gradient_overlay.psd"_L1);
    QCOMPARE(model.rowCount(), 2);
    auto *layer = const_cast<QPsdAbstractLayerItem *>(model.layerItem(model.index(0, 0)));
    QVERIFY(layer && layer->type() == QPsdAbstractLayerItem::Image);
    const auto *below = model.layerItem(model.index(1, 0));
    QCOMPARE(below->rect(), QRect(QPoint(0, 0), model.size()));

    QPsdLayerRecord record = layer->record();
    auto info = record.additionalLayerInformation();
    QVERIFY(info.value("lfx2").canConvert<QPsdDescriptor>());
    edit(&info["lfx2"], [&row](Descriptor *fx) { setColorOverlay(fx, row); });
    if (row.interiorAsGroup)
        info.insert("infx", QVariant::fromValue(quint8(1)));
    record.setAdditionalLayerInformation(info);
    layer->setRecord(record);
    layer->setFillOpacity(row.fill);
    layer->setOpacity(row.layerOpacity);
    const QImage own = layerPixels(row.pixels, layer->rect().size());
    layer->setImage(own);

    QTemporaryDir tmp;
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto *exporter = QPsdExporterPlugin::plugin("Slint");
    QVERIFY(exporter->exportTo(&model, tmp.path(), config));
    QStringList reported;
    for (const auto &u : exporter->unsupportedAttributes()) {
        // The layer item was decoded with its gradient overlay on
        if (u.layerName == layer->name() && u.attribute != "gradient overlay effect"_L1)
            reported.append(u.attribute);
    }
    QCOMPARE(reported, row.drawn ? QStringList() : QStringList { u"color overlay effect"_s });
    QFile file(tmp.filePath(u"MainWindow.slint"_s));
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString slint = QString::fromUtf8(file.readAll());
    if (!row.drawn) {
        QVERIFY2(!slint.contains("colorize:"_L1), qPrintable(slint));
        return;
    }
    QVERIFY2(slint.contains(QLatin1StringView(row.element)), qPrintable(slint));

    // The saved image keeps the layer's pixels
    const QDir images(tmp.filePath(u"images"_s));
    bool saved = false;
    for (const QString &name : images.entryList(QDir::Files))
        saved = saved || QImage(images.filePath(name)).convertToFormat(QImage::Format_ARGB32) == own;
    QVERIFY2(saved, "no image holds the layer's pixels");

    const QString reason = SlintCapture::skipReason(m_root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));
    const auto render = SlintCapture::render(tmp.path(), tmp.filePath(u"render.png"_s), m_root, model.size());
    QVERIFY2(render.ok, qPrintable(render.log.right(2000)));
    const QImage captured = QImage(tmp.filePath(u"render.png"_s)).convertToFormat(QImage::Format_RGB32);

    QImage expected = below->image().convertToFormat(QImage::Format_RGB32);
    const double layerAlpha = row.layerOpacity * (row.interiorAsGroup ? row.fill : 1.0);
    const std::array<int, 3> color { row.color.red(), row.color.green(), row.color.blue() };
    for (int y = 0; y < own.height(); ++y) {
        for (int x = 0; x < own.width(); ++x) {
            const QPoint p = layer->rect().topLeft() + QPoint(x, y);
            if (!expected.rect().contains(p))
                continue;
            const QRgb b = expected.pixel(p);
            const QRgb s = own.pixel(x, y);
            const std::array<int, 3> under { qRed(b), qGreen(b), qBlue(b) };
            const std::array<int, 3> pixel { qRed(s), qGreen(s), qBlue(s) };
            std::array<int, 3> out;
            for (int c = 0; c < 3; ++c) {
                const double base = pixel[c] / 255.0;
                const double mixed = base + (blend(row.mode, base, color[c] / 255.0) - base) * row.opacity;
                const double alpha = qAlpha(s) / 255.0 * layerAlpha;
                out[c] = qRound(under[c] + (mixed * 255 - under[c]) * alpha);
            }
            expected.setPixel(p, qRgb(out[0], out[1], out[2]));
        }
    }
    const int diff = RenderDiff::maxChannelDiff(expected, captured, false);
    QVERIFY2(diff <= 3, qPrintable(u"maximum difference %1\n%2"_s.arg(diff).arg(slint)));
}

QTEST_MAIN(tst_SlintOverlayBlend)
#include "tst_psdexporter_slint_overlay_blend.moc"
