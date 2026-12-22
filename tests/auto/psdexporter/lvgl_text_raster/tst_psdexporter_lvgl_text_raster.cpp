// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// LVGL text that lv_label cannot match (any font but the built-in Montserrat
// at an even size of 8..48 px, tracking, underline, strikethrough, a
// non-default anti-aliasing, ...) is exported as an lv_image of the text
// layer's own raster. LVGL blends that image in sRGB values where Photoshop
// blends text with its text gamma, so the exporter remaps the coverage of the
// partly covered pixels; composed the way LVGL draws, the images must then
// reproduce the Photoshop-merged Image Data of the same file where the text
// is. The Image Data is the only ground truth used here.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>

#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

namespace {

struct Obj {
    QString type; // lv_obj, lv_image, lv_label or lv_button
    int x = 0, y = 0;
    int width = 0, height = 0;
    QString src; // path below the export directory
    QRgb bgColor = 0;
    int bgOpa = 0; // only lv_obj_set_style_bg_opa() is read; unset counts as none
    int radius = 0;
};

// Objects of the generated C code, in creation (= paint) order
QList<Obj> parseC(const QString &code)
{
    QList<Obj> objs;
    QHash<QString, qsizetype> byVar;
    static const QRegularExpression create(R"(lv_obj_t \* (\w+) = (lv_\w+)_create\()");
    static const QRegularExpression pos(R"(lv_obj_set_pos\((\w+), (-?\d+), (-?\d+)\))");
    static const QRegularExpression size(R"(lv_obj_set_size\((\w+), (\d+), (\d+)\))");
    static const QRegularExpression src("lv_image_set_src\\((\\w+), \"A:([^\"]+)\"\\)");
    static const QRegularExpression bgColor(R"(lv_obj_set_style_bg_color\((\w+), lv_color_hex\(0x([0-9a-fA-F]+)\), 0\))");
    static const QRegularExpression bgOpa(R"(lv_obj_set_style_bg_opa\((\w+), (\d+), 0\))");
    static const QRegularExpression radius(R"(lv_obj_set_style_radius\((\w+), (\d+), 0\))");
    for (const QString &line : code.split(u'\n')) {
        const QString t = line.trimmed();
        if (const auto m = create.match(t); m.hasMatch()) {
            byVar.insert(m.captured(1), objs.size());
            objs.append(Obj { m.captured(2) });
            continue;
        }
        auto obj = [&](const QRegularExpressionMatch &m) -> Obj * {
            const auto it = byVar.constFind(m.captured(1));
            return it == byVar.constEnd() ? nullptr : &objs[*it];
        };
        if (const auto m = pos.match(t); m.hasMatch()) {
            if (Obj *o = obj(m)) { o->x = m.captured(2).toInt(); o->y = m.captured(3).toInt(); }
        } else if (const auto m = size.match(t); m.hasMatch()) {
            if (Obj *o = obj(m)) { o->width = m.captured(2).toInt(); o->height = m.captured(3).toInt(); }
        } else if (const auto m = src.match(t); m.hasMatch()) {
            if (Obj *o = obj(m)) o->src = m.captured(2);
        } else if (const auto m = bgColor.match(t); m.hasMatch()) {
            if (Obj *o = obj(m)) o->bgColor = m.captured(2).toUInt(nullptr, 16);
        } else if (const auto m = bgOpa.match(t); m.hasMatch()) {
            if (Obj *o = obj(m)) o->bgOpa = m.captured(2).toInt();
        } else if (const auto m = radius.match(t); m.hasMatch()) {
            if (Obj *o = obj(m)) o->radius = m.captured(2).toInt();
        }
    }
    return objs;
}

struct TextLayer {
    QString name;
    QRect rect;
    QImage image; // the layer's own raster
};

void collectTextLayers(const QPsdExporterTreeItemModel &model, const QModelIndex &parent, QList<TextLayer> *out)
{
    for (int i = 0; i < model.rowCount(parent); ++i) {
        const QModelIndex index = model.index(i, 0, parent);
        if (const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(index)))
            out->append({ text->name(), text->rect(), text->image().convertToFormat(QImage::Format_ARGB32) });
        collectTextLayers(model, index, out);
    }
}

struct Score {
    qreal within = 0; // fraction of the pixels within Tolerance levels
    int maxDiff = 0;  // largest channel difference, in levels
};

// Per channel difference of two opaque images over area
Score compare(const QImage &a, const QImage &b, const QRect &area, int tolerance)
{
    Score s;
    qint64 good = 0;
    for (int y = area.top(); y <= area.bottom(); ++y) {
        const QRgb *l1 = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const QRgb *l2 = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        for (int x = area.left(); x <= area.right(); ++x) {
            const int d = qMax(qAbs(qRed(l1[x]) - qRed(l2[x])),
                               qMax(qAbs(qGreen(l1[x]) - qGreen(l2[x])), qAbs(qBlue(l1[x]) - qBlue(l2[x]))));
            s.maxDiff = qMax(s.maxDiff, d);
            if (d <= tolerance)
                ++good;
        }
    }
    s.within = qreal(good) / qMax<qint64>(1, qint64(area.width()) * area.height());
    return s;
}

} // namespace

class tst_PsdExporterLvglTextRaster : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void textRaster_data();
    void textRaster();

private:
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + rel); }
};

void tst_PsdExporterLvglTextRaster::initTestCase()
{
    if (zoo("canvas/portrait.psd"_L1).isEmpty())
        QSKIP("psd-zoo submodule is not available");
    QVERIFY(QPsdExporterPlugin::plugin("LVGL"));
}

void tst_PsdExporterLvglTextRaster::textRaster_data()
{
    QTest::addColumn<QString>("psd");
    // Roboto 48 px: LVGL would draw lv_font_montserrat_48 instead
    QTest::newRow("canvas/portrait") << u"canvas/portrait.psd"_s;
    QTest::newRow("canvas/landscape") << u"canvas/landscape.psd"_s;
    // Tracking, decorations and anti-aliasing modes lv_label has no match for
    QTest::newRow("text/tracking") << u"text/tracking.psd"_s;
    QTest::newRow("text/underline") << u"text/underline.psd"_s;
    QTest::newRow("text/strikethrough") << u"text/strikethrough.psd"_s;
    QTest::newRow("text/anti_alias_none") << u"text/anti_alias_none.psd"_s;
    QTest::newRow("text/anti_alias_strong") << u"text/anti_alias_strong.psd"_s;
    // Small dark text on white, where the text gamma matters most
    QTest::newRow("text/small_font") << u"text/small_font.psd"_s;
    // Light text on a dark background: the remap goes the other way
    QTest::newRow("text/white_on_black") << u"text/white_on_black.psd"_s;
}

void tst_PsdExporterLvglTextRaster::textRaster()
{
    QFETCH(QString, psd);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(psd));
    const QImage truth = guiModel.mergedImage().convertToFormat(QImage::Format_ARGB32);
    QVERIFY2(!truth.isNull(), "the file has no Image Data");
    QCOMPARE(truth.size(), model.size());
    QList<TextLayer> texts;
    collectTextLayers(model, {}, &texts);
    QCOMPARE(texts.size(), 1);
    const TextLayer &text = texts.first();
    QVERIFY(!text.image.isNull());

    QTemporaryDir tmp;
    tmp.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    QVERIFY(tmp.isValid());
    const QDir dir(tmp.path());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(QPsdExporterPlugin::plugin("LVGL")->exportTo(&model, dir.absolutePath(), config));
    QFile file(dir.filePath(u"main_screen.c"_s));
    QVERIFY(file.open(QFile::ReadOnly));
    const QString code = QString::fromUtf8(file.readAll());

    // The text layer is an lv_image at the layer's rect, not an lv_label
    QVERIFY2(!code.contains("lv_label_create"_L1), "the text must not become an lv_label");
    const QList<Obj> objs = parseC(code);
    const Obj *image = nullptr;
    for (const Obj &o : objs) {
        if (o.type == "lv_image"_L1 && QRect(o.x, o.y, o.width, o.height) == text.rect)
            image = &o;
    }
    QVERIFY2(image, "the text must become an lv_image at the layer's rect");
    QVERIFY(image->src.startsWith("images/"_L1));
    const QImage png = QImage(dir.filePath(image->src)).convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(png.size(), text.image.size());

    // It is the layer raster: same footprint and colors, only the coverage
    // of partly covered pixels is remapped
    for (int y = 0; y < png.height(); ++y) {
        const QRgb *e = reinterpret_cast<const QRgb *>(png.constScanLine(y));
        const QRgb *r = reinterpret_cast<const QRgb *>(text.image.constScanLine(y));
        for (int x = 0; x < png.width(); ++x) {
            const int ea = qAlpha(e[x]), ra = qAlpha(r[x]);
            QVERIFY2((ea == 0) == (ra == 0) && (ea == 255) == (ra == 255),
                     qPrintable(u"alpha %1 -> %2 at %3,%4"_s.arg(ra).arg(ea).arg(x).arg(y)));
            if (ra != 0)
                QCOMPARE(e[x] & 0xffffff, r[x] & 0xffffff);
        }
    }

    // Compose the images and the plain filled rectangles in paint order the
    // way LVGL draws them (sRGB source-over), once with the exported text image and once with the raw
    // layer raster in its place
    auto compose = [&](bool raw) {
        QImage canvas(model.size(), QImage::Format_ARGB32_Premultiplied);
        canvas.fill(Qt::transparent);
        QPainter p(&canvas);
        for (const Obj &o : objs) {
            if (o.type == "lv_obj"_L1 && o.bgOpa > 0 && o.radius == 0) {
                QColor c = QColor::fromRgb(o.bgColor);
                c.setAlpha(o.bgOpa);
                p.fillRect(QRect(o.x, o.y, o.width, o.height), c);
                continue;
            }
            if (o.type != "lv_image"_L1)
                continue;
            const QImage img = raw && &o == image ? text.image : QImage(dir.filePath(o.src));
            if (img.isNull())
                return QImage();
            p.drawImage(QPoint(o.x, o.y), img);
        }
        p.end();
        return canvas.convertToFormat(QImage::Format_ARGB32);
    };
    const QImage exported = compose(false);
    const QImage rawRaster = compose(true);
    QVERIFY(!exported.isNull());
    QVERIFY(!rawRaster.isNull());
    for (int y = 0; y < truth.height(); ++y) {
        const QRgb *l = reinterpret_cast<const QRgb *>(truth.constScanLine(y));
        for (int x = 0; x < truth.width(); ++x)
            QVERIFY2(qAlpha(l[x]) == 255, "the Image Data must be opaque");
    }

    // Tolerance: 2 levels per channel on every pixel of the text's rect. The
    // remap is solved per pixel from 8-bit values, so a pixel can be off by a
    // level; measured, the largest difference is 0 on these files except
    // text/white_on_black (1). The raw layer raster blended in sRGB is up to
    // 40 levels off on the glyph edges (0.54 to 0.90 of the pixels within
    // the tolerance; anti_alias_none has no partly covered pixels).
    constexpr int Tolerance = 2;
    const QRect area = text.rect.intersected(truth.rect());
    QVERIFY(!area.isEmpty());
    const Score s = compare(exported, truth, area, Tolerance);
    const Score raw = compare(rawRaster, truth, area, Tolerance);
    qInfo().noquote() << psd << u"within %1 levels: exported %2 (max %3), raw layer raster %4 (max %5)"_s
                                     .arg(Tolerance).arg(s.within, 0, 'f', 4).arg(s.maxDiff)
                                     .arg(raw.within, 0, 'f', 4).arg(raw.maxDiff);
    QVERIFY2(s.within >= 1.0, qPrintable(QString::number(s.within)));
    QVERIFY2(s.maxDiff <= Tolerance, qPrintable(QString::number(s.maxDiff)));
    // Where the glyphs have anti-aliased edges, the remap is what makes the
    // difference
    bool partial = false;
    for (int y = 0; y < text.image.height() && !partial; ++y) {
        const QRgb *l = reinterpret_cast<const QRgb *>(text.image.constScanLine(y));
        for (int x = 0; x < text.image.width() && !partial; ++x)
            partial = qAlpha(l[x]) > 0 && qAlpha(l[x]) < 255;
    }
    if (partial)
        QVERIFY(raw.maxDiff > 10);
    else
        QCOMPARE(raw.maxDiff, s.maxDiff);
}

QTEST_MAIN(tst_PsdExporterLvglTextRaster)
#include "tst_psdexporter_lvgl_text_raster.moc"
