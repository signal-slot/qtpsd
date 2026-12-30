// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdUnitFloat>
#include <QtPsdGui/QPsdImageLayerItem>

#include <QtCore/QDir>
#include <QtCore/QTemporaryDir>
#include <QtCore/QThreadPool>
#include <QtGui/QImage>
#include <QtTest/QtTest>

#include <array>
#include <functional>
#include <vector>

#include "slintcapture.h"

using namespace Qt::StringLiterals;

// Colour and gradient overlays of image layers in the Slint export, drawn with
// the colorize property of Image (slintimage.cpp).
//
// score(): the psd-zoo files with such an overlay, rendered with slint-viewer
// and scored against the Photoshop-merged Image Data they hold.
//
// options(): what those files do not use (angle, scale, offset, type, fill
// opacity, several overlays, ...) is set in the descriptor Photoshop stored in
// effect/gradient_overlay.psd. There is no Photoshop picture of the result: the
// render is compared with the overlay as qtpsd decodes it from the descriptor
// (QPsdAbstractLayerItem::gradientOverlayImage()), so this checks that the
// Slint gradients follow the decoded geometry, not the decoding.
using Descriptor = QHash<QByteArray, QVariant>;

namespace {

struct ScoreRow {
    const char *file;
    double floor;
    const char *report; // all that is reported, "; "-separated
};

// Floors are the measured score minus 0.5
const ScoreRow scoreRows[] = {
    { "color_overlay", 99.50, "" }, // measured 100.00
    { "color_overlay_blendmode", 54.94, "ColorOverlayBlend: color overlay effect" }, // measured 55.44, Overlay blend mode
    { "gradient_overlay", 99.50, "" }, // measured 100.00
    { "gradient_overlay2", 99.50, "" }, // measured 100.00
    { "multiple_effects", 99.50, "" }, // measured 100.00
};

// The overlay options of a row, applied to the file and to the expectation
struct Options {
    const char *name = nullptr;
    // The gradient overlay; not enabled: no gradient
    bool gradient = true;
    QByteArray type = "Lnr ";
    double angle = 90;
    double scale = 100;
    QPointF offset = {}; // percent
    bool reverse = false;
    bool aligned = true;
    double opacity = 100;
    double lastStopOpacity = 100;
    // The colour overlays, top-most first, with the opacity as alpha
    QList<QColor> colors = {};
    double fill = 1;
    double layerOpacity = 1;
    bool interiorAsGroup = false; // infx
    bool alphaRamp = false;       // pixels that fade out to the right
    int images = 1;               // Image elements of the layer
};

QList<Options> optionRows()
{
    const QColor green(0, 160, 40);
    const QColor half(250, 200, 0, 128);
    // No designated initializers: they need C++20 and Qt builds as C++17
    const auto row = [](const auto &set) {
        Options options;
        set(options);
        return options;
    };
    return {
        row([&](Options &o) { o.name = "reverse"; o.reverse = true; }),
        row([&](Options &o) { o.name = "angle 0"; o.angle = 0; }),
        row([&](Options &o) { o.name = "angle 30"; o.angle = 30; }),
        row([&](Options &o) { o.name = "angle -120"; o.angle = -120; }),
        row([&](Options &o) { o.name = "scale 50"; o.angle = 45; o.scale = 50; }),
        row([&](Options &o) { o.name = "scale 150"; o.scale = 150; }),
        row([&](Options &o) { o.name = "offset"; o.angle = 20; o.offset = { 20, -15 }; }),
        row([&](Options &o) { o.name = "aligned with the canvas"; o.angle = 60; o.aligned = false; }),
        row([&](Options &o) { o.name = "reflected"; o.type = "Rflc"; o.angle = 30; o.offset = { 10, 0 }; }),
        row([&](Options &o) { o.name = "radial"; o.type = "Rdl "; }),
        row([&](Options &o) { o.name = "radial scale and offset"; o.type = "Rdl "; o.scale = 70; o.offset = { -20, 25 }; }),
        row([&](Options &o) { o.name = "angle gradient"; o.type = "Angl"; o.angle = 0; }),
        row([&](Options &o) { o.name = "angle gradient offset"; o.type = "Angl"; o.angle = 130; o.offset = { 15, 10 }; }),
        row([&](Options &o) { o.name = "opacity 40"; o.opacity = 40; o.images = 2; }),
        row([&](Options &o) { o.name = "transparent stop"; o.lastStopOpacity = 0; o.images = 2; }),
        row([&](Options &o) { o.name = "colour over gradient"; o.colors = { half }; o.images = 2; }),
        row([&](Options &o) { o.name = "opaque colour hides gradient"; o.opacity = 50; o.colors = { green }; }),
        row([&](Options &o) { o.name = "two colours"; o.gradient = false; o.colors = { half, green }; o.images = 2; }),
        row([&](Options &o) { o.name = "alpha, opaque overlay"; o.alphaRamp = true; }),
        row([&](Options &o) { o.name = "alpha, opaque colour, fill 0"; o.gradient = false; o.colors = { green }; o.fill = 0; o.alphaRamp = true; }),
        row([&](Options &o) { o.name = "fill 30"; o.opacity = 40; o.fill = 0.3; o.images = 2; }),
        row([&](Options &o) { o.name = "fill 30 interior as group"; o.opacity = 40; o.fill = 0.3; o.interiorAsGroup = true; o.images = 2; }),
        row([&](Options &o) { o.name = "layer opacity"; o.gradient = false; o.colors = { half }; o.layerOpacity = 0.5; o.images = 2; }),
        row([&](Options &o) { o.name = "layer opacity and fill"; o.gradient = false; o.colors = { half }; o.fill = 0.5; o.layerOpacity = 0.5; o.images = 2; }),
    };
}

QPsdEnum psdEnum(const QByteArray &type, const QByteArray &value)
{
    QPsdEnum e;
    e.setType(type);
    e.setValue(value);
    return e;
}

QVariant percent(double value)
{
    return QVariant::fromValue(QPsdUnitFloat("#Prc", value));
}

// Changes the data of the descriptor in v
void edit(QVariant *v, const std::function<void(Descriptor *)> &change)
{
    QPsdDescriptor descriptor = v->value<QPsdDescriptor>();
    Descriptor data = descriptor.data();
    change(&data);
    descriptor.setData(data);
    *v = QVariant::fromValue(descriptor);
}

QModelIndex findOverlayLayer(const QPsdExporterTreeItemModel &model)
{
    for (int i = 0; i < model.rowCount(); ++i) {
        const QModelIndex index = model.index(i, 0);
        const auto *item = model.layerItem(index);
        if (item && item->type() == QPsdAbstractLayerItem::Image && item->hasGradientOverlay())
            return index;
    }
    return {};
}

// effect/gradient_overlay.psd, exported with a changed effects descriptor
struct Edited {
    QString dir;
    QString slint;
    QStringList reported; // of the overlay layer
    QStringList images;
    QSize size;
    QRect rect;
    QImage background;
    QImage own;     // the layer's pixels
    QImage overlay; // the gradient, as qtpsd decodes it; straight alpha
};

void exportEdited(const std::function<void(Descriptor *)> &change, const std::function<void(QPsdAbstractLayerItem *)> &tweak,
                  bool aligned, bool interiorAsGroup, const QString &dir, Edited *out)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(QStringLiteral(PSD_ZOO_DIR) + "/effect/gradient_overlay.psd"_L1);
    const QModelIndex index = findOverlayLayer(model);
    QVERIFY2(index.isValid(), "no image layer with a gradient overlay");
    QCOMPARE(index.row(), 0);
    QCOMPARE(model.rowCount(), 2);
    auto *layer = const_cast<QPsdAbstractLayerItem *>(model.layerItem(index));

    QPsdLayerRecord record = layer->record();
    auto info = record.additionalLayerInformation();
    QVERIFY(info.value("lfx2").canConvert<QPsdDescriptor>());
    edit(&info["lfx2"], change);
    if (interiorAsGroup)
        info.insert("infx", QVariant::fromValue(quint8(1)));
    record.setAdditionalLayerInformation(info);
    layer->setRecord(record);
    if (tweak)
        tweak(layer);

    out->size = model.size();
    out->rect = layer->rect();
    const auto *below = model.layerItem(model.index(1, 0));
    QCOMPARE(below->rect(), QRect(QPoint(0, 0), model.size()));
    out->background = below->image().convertToFormat(QImage::Format_RGB32);
    out->own = layer->image().convertToFormat(QImage::Format_ARGB32);
    // An item keeps what it decoded when it was made
    // and does not know the canvas: a layer as large as it stands in for it
    const QRect box = aligned ? out->rect : QRect(QPoint(0, 0), model.size());
    record.setRect(box);
    QPsdImageLayerItem decoded(record);
    out->overlay = decoded.gradientOverlayImage(box.size()).convertToFormat(QImage::Format_ARGB32)
                       .copy(out->rect.translated(-box.topLeft()));

    out->dir = dir;
    QVERIFY(QDir().mkpath(dir));
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto *exporter = QPsdExporterPlugin::plugin("Slint");
    QVERIFY(exporter->exportTo(&model, dir, config));
    for (const auto &u : exporter->unsupportedAttributes()) {
        if (u.layerName == layer->name())
            out->reported.append(u.attribute);
    }
    out->images = QDir(dir + "/images"_L1).entryList(QDir::Files);
    QFile file(dir + "/MainWindow.slint"_L1);
    QVERIFY(file.open(QIODevice::ReadOnly));
    out->slint = QString::fromUtf8(file.readAll());
}

// The document as Photoshop's rules for the options give it
QImage expectedImage(const Edited &e, const Options &o)
{
    using Rgb = std::array<double, 3>;
    const auto rgb = [](QRgb c) { return Rgb { double(qRed(c)), double(qGreen(c)), double(qBlue(c)) }; };
    const auto mix = [](const Rgb &a, const Rgb &b, double t) {
        return Rgb { a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t };
    };
    QImage ret = e.background;
    for (int y = 0; y < e.rect.height(); ++y) {
        for (int x = 0; x < e.rect.width(); ++x) {
            const QPoint p = e.rect.topLeft() + QPoint(x, y);
            if (!ret.rect().contains(p))
                continue;
            const Rgb below = rgb(ret.pixel(p));
            const QRgb own = e.own.pixel(x, y);
            // Fill fades the pixels, or the whole when the interior is a group
            Rgb c = o.interiorAsGroup ? rgb(own) : mix(below, rgb(own), o.fill);
            if (o.gradient) {
                const QRgb g = e.overlay.pixel(x, y);
                c = mix(c, rgb(g), qAlpha(g) / 255.0 * o.opacity / 100);
            }
            for (auto it = o.colors.crbegin(); it != o.colors.crend(); ++it)
                c = mix(c, rgb(it->rgb()), it->alphaF());
            c = mix(below, c, qAlpha(own) / 255.0 * o.layerOpacity * (o.interiorAsGroup ? o.fill : 1.0));
            ret.setPixel(p, qRgb(qRound(c[0]), qRound(c[1]), qRound(c[2])));
        }
    }
    return ret;
}

} // namespace

class tst_SlintImageOverlays : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void score_data();
    void score();
    void options();
    void reports_data();
    void reports();

private:
    QString m_zoo;
    QString m_root;
};

void tst_SlintImageOverlays::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    m_root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    if (!QFileInfo::exists(m_zoo + "/effect/gradient_overlay.psd"_L1))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
}

void tst_SlintImageOverlays::score_data()
{
    QTest::addColumn<double>("floor");
    QTest::addColumn<QString>("report");
    for (const ScoreRow &r : scoreRows)
        QTest::newRow(r.file) << r.floor << QString::fromLatin1(r.report);
}

void tst_SlintImageOverlays::score()
{
    QFETCH(double, floor);
    QFETCH(QString, report);
    const QString psd = m_zoo + u"/effect/%1.psd"_s.arg(QLatin1StringView(QTest::currentDataTag()));
    QTemporaryDir tmp;
    SlintCapture::Score s = SlintCapture::exportScore(psd, tmp.path());
    QVERIFY2(s.exported, qPrintable(s.log));
    QCOMPARE(s.report.join(u"; "_s), report);
    QCOMPARE(s.imageCount, 2); // the two layers' own pixels
    QCOMPARE(SlintCapture::unallowedImages(psd, s.exportInfo.images), QStringList());

    const QString reason = SlintCapture::skipReason(m_root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));
    SlintCapture::renderScore(&s, SlintCapture::decodeImageData(psd), tmp.path(), m_root);
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    if (qEnvironmentVariableIsSet("QTPSD_SLINT_REPORT"))
        qInfo("%s %.2f", QTest::currentDataTag(), s.score);
    QVERIFY2(s.score >= floor, qPrintable(u"%1 < floor %2"_s.arg(s.score).arg(floor)));
}

// All rows in one function: they are exported one by one and rendered in parallel
void tst_SlintImageOverlays::options()
{
    const QList<Options> rows = optionRows();
    QTemporaryDir tmp;
    std::vector<Edited> edited(rows.size());
    for (qsizetype i = 0; i < rows.size(); ++i) {
        const Options &o = rows.at(i);
        const auto change = [&o](Descriptor *fx) {
            edit(&(*fx)["GrFl"], [&o](Descriptor *d) {
                d->insert("enab", o.gradient);
                d->insert("Type", QVariant::fromValue(psdEnum("GrdT", o.type)));
                d->insert("Angl", QVariant::fromValue(QPsdUnitFloat("#Ang", o.angle)));
                d->insert("Scl ", percent(o.scale));
                d->insert("Opct", percent(o.opacity));
                d->insert("Rvrs", o.reverse);
                d->insert("Algn", o.aligned);
                edit(&(*d)["Ofst"], [&o](Descriptor *ofst) {
                    ofst->insert("Hrzn", percent(o.offset.x()));
                    ofst->insert("Vrtc", percent(o.offset.y()));
                });
                edit(&(*d)["Grad"], [&o](Descriptor *grad) {
                    QVariantList stops = grad->value("Trns").toList();
                    edit(&stops.last(), [&o](Descriptor *stop) { stop->insert("Opct", percent(o.lastStopOpacity)); });
                    grad->insert("Trns", stops);
                });
            });
            QVariantList colors;
            for (const QColor &color : o.colors) {
                QVariant overlay = fx->value("SoFi");
                edit(&overlay, [&color](Descriptor *d) {
                    d->insert("enab", true);
                    d->insert("Opct", percent(color.alphaF() * 100));
                    edit(&(*d)["Clr "], [&color](Descriptor *rgb) {
                        rgb->insert("Rd  ", double(color.red()));
                        rgb->insert("Grn ", double(color.green()));
                        rgb->insert("Bl  ", double(color.blue()));
                    });
                });
                colors.append(overlay);
            }
            if (!colors.isEmpty())
                fx->insert("SoFi", colors.constFirst());
            fx->insert("solidFillMulti", colors);
        };
        const auto tweak = [&o](QPsdAbstractLayerItem *layer) {
            layer->setFillOpacity(o.fill);
            layer->setOpacity(o.layerOpacity);
            if (o.alphaRamp) {
                QImage image = layer->image().convertToFormat(QImage::Format_ARGB32);
                for (int y = 0; y < image.height(); ++y) {
                    for (int x = 0; x < image.width(); ++x) {
                        const QColor c = image.pixelColor(x, y);
                        image.setPixelColor(x, y, QColor(c.red(), c.green(), c.blue(), 255 - 255 * x / image.width()));
                    }
                }
                layer->setImage(image);
            }
        };
        exportEdited(change, tweak, o.aligned, o.interiorAsGroup, tmp.filePath(QString::number(i)), &edited[i]);
        if (QTest::currentTestFailed())
            return;

        const Edited &e = edited[i];
        // The layer item was decoded with the gradient overlay on; where the
        // row switches it off, the item still counts it as an effect
        const QStringList reported = o.gradient ? QStringList() : QStringList { u"gradient overlay effect"_s };
        QVERIFY2(e.reported == reported, qPrintable(QLatin1StringView(o.name) + ": "_L1 + e.reported.join(u", "_s)));
        QCOMPARE(e.images.size(), 2);
        // One Image for the background
        QVERIFY2(e.slint.count("Image {"_L1) == o.images + 1, qPrintable(QLatin1StringView(o.name) + '\n' + e.slint));
    }

    const QString reason = SlintCapture::skipReason(m_root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));
    std::vector<SlintCapture::Render> renders(rows.size());
    QThreadPool pool;
    pool.setMaxThreadCount(4);
    for (qsizetype i = 0; i < rows.size(); ++i) {
        pool.start([&, i] {
            renders[i] = SlintCapture::render(edited[i].dir, edited[i].dir + "/render.png"_L1, m_root, edited[i].size);
        });
    }
    pool.waitForDone();

    QStringList failures;
    for (qsizetype i = 0; i < rows.size(); ++i) {
        const Edited &e = edited[i];
        const QString name = QString::fromLatin1(rows.at(i).name);
        const QImage render = QImage(e.dir + "/render.png"_L1).convertToFormat(QImage::Format_RGB32);
        if (!renders[i].ok || render.isNull()) {
            failures.append(name + ": not rendered\n"_L1 + renders[i].log.right(500));
            continue;
        }
        const QImage expected = expectedImage(e, rows.at(i));
        // Three levels of rounding; an angle gradient has a seam where Slint
        // and qtpsd may take the other end of the gradient for a pixel
        int off = 0;
        int worst = 0;
        for (int y = 0; y < e.rect.height(); ++y) {
            for (int x = 0; x < e.rect.width(); ++x) {
                const QRgb a = expected.pixel(e.rect.topLeft() + QPoint(x, y));
                const QRgb b = render.pixel(e.rect.topLeft() + QPoint(x, y));
                const int diff = qMax(qMax(qAbs(qRed(a) - qRed(b)), qAbs(qGreen(a) - qGreen(b))), qAbs(qBlue(a) - qBlue(b)));
                worst = qMax(worst, diff);
                if (diff > 3)
                    ++off;
            }
        }
        if (qEnvironmentVariableIsSet("QTPSD_SLINT_REPORT"))
            qInfo("%s: %d of %d pixels off, worst %d", rows.at(i).name, off, e.rect.width() * e.rect.height(), worst);
        const int allowed = rows.at(i).type == "Angl" ? 2 * e.rect.width() : 0;
        if (off > allowed)
            failures.append(u"%1: %2 pixels off, worst %3\n%4"_s.arg(name).arg(off).arg(worst).arg(e.slint));
    }
    QVERIFY2(failures.isEmpty(), qPrintable(failures.join(u'\n')));
}

void tst_SlintImageOverlays::reports_data()
{
    QTest::addColumn<QByteArray>("key");
    QTest::addColumn<QVariant>("value");
    QTest::addColumn<bool>("softPixels");
    QTest::addColumn<QStringList>("reported");
    QTest::addColumn<bool>("drawn");

    const QStringList overlay { u"gradient overlay effect"_s };
    QTest::newRow("diamond") << "Type"_ba << QVariant::fromValue(psdEnum("GrdT", "Dmnd")) << false << overlay << false;
    QTest::newRow("Multiply") << "Md  "_ba << QVariant::fromValue(psdEnum("BlnM", "Mltp")) << false << overlay << false;
    QTest::newRow("Dissolve") << "Md  "_ba << QVariant::fromValue(psdEnum("BlnM", "Dslv")) << false << overlay << false;
    // Two images do not mix as Photoshop does where the alpha is partial
    QTest::newRow("translucent on soft pixels") << "Opct"_ba << percent(50) << true
        << QStringList { u"gradient overlay effect exact mix on partly transparent pixels"_s } << true;
    QTest::newRow("opaque on soft pixels") << "Opct"_ba << percent(100) << true << QStringList() << true;
}

void tst_SlintImageOverlays::reports()
{
    QFETCH(QByteArray, key);
    QFETCH(QVariant, value);
    QFETCH(bool, softPixels);
    QFETCH(QStringList, reported);
    QFETCH(bool, drawn);
    QTemporaryDir tmp;
    Edited e;
    exportEdited([&](Descriptor *fx) { edit(&(*fx)["GrFl"], [&](Descriptor *d) { d->insert(key, value); }); },
                 [&](QPsdAbstractLayerItem *layer) {
                     if (!softPixels)
                         return;
                     QImage image = layer->image().convertToFormat(QImage::Format_ARGB32);
                     image.setPixelColor(0, 0, QColor(10, 20, 30, 100));
                     layer->setImage(image);
                 },
                 true, false, tmp.filePath(u"out"_s), &e);
    if (QTest::currentTestFailed())
        return;
    // The layer keeps its own element and image either way
    QCOMPARE(e.images.size(), 2);
    QVERIFY(e.slint.contains("Image {"_L1));
    QCOMPARE(e.slint.contains("colorize:"_L1), drawn);
    QCOMPARE(e.reported, reported);
}

QTEST_MAIN(tst_SlintImageOverlays)
#include "tst_psdexporter_slint_image_overlays.moc"
