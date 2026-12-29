// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtGui/QPainterPath>
#include <QtGui/QPainterPathStroker>
#include <QtTest/QtTest>

#include "lvglcapture.h"

using namespace Qt::StringLiterals;

// Scored guard of the LVGL export of the psd-zoo group/, mask/ and channel/
// files. Each file is exported, rendered with scripts/lvgl2png.sh (LVGL v9.4.0,
// tools/lvgl_capture) and scored against the Photoshop-merged Image Data.
// Without an lvgl_capture build the score part is skipped; the export checks
// (layers emitted, only allowed images) still run.
// QTPSD_LVGL_REPORT=1 prints every score and the reported attributes instead
// of asserting the floor.
class tst_LvglGuardGroupsMasks : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void coverage();
    void capture_data();
    void capture();
    void vectorMaskClip_data();
    void vectorMaskClip();
    void layerMaskReport_data();
    void layerMaskReport();
    void densityWithOpacity();

private:
    // A copy of a psd-zoo file with the bytes of from (the occurrence after
    // the first skip ones) replaced by to; empty when from is not there
    QString patched(const QString &file, const QByteArray &from, const QByteArray &to, int skip = 0) const;

    QString m_zoo;
    QString m_root;
    QTemporaryDir m_out;
};

struct Row { const char *file; double floor; };

// Floors are the measured score minus 0.5 (Linux offscreen, LVGL v9.4.0 lvgl_capture);
// 0 marks a smoke-only row. The measured value is in the comment.
static const Row rows[] = {
    {"channel/alpha.psd", 99.5},  // measured 100.00
    {"channel/multiple_alpha.psd", 99.5},  // measured 100.00
    {"channel/selection.psd", 99.5},  // measured 100.00
    {"channel/spot_color.psd", 99.5},  // measured 100.00
    {"group/blend_clipped.psd", 99.5},  // measured 100.00
    {"group/blend_mode.psd", 99.50},  // measured 100.00
    {"group/blend_multiply.psd", 99.5},  // measured 100.00 (native group Multiply)
    {"group/blend_normal.psd", 99.5},  // measured 100.00
    {"group/deep_nesting_10.psd", 99.5},  // measured 100.00
    {"group/empty_group.psd", 99.5},  // measured 100.00
    {"group/group.psd", 99.5},  // measured 100.00
    {"group/group_closed.psd", 99.5},  // measured 100.00
    {"group/many_groups.psd", 99.5},  // measured 100.00
    {"group/nested_groups.psd", 99.5},  // measured 100.00
    {"group/nested_groups_blend.psd", 99.5},  // measured 100.00 (native group Screen)
    {"group/nesting_5_levels.psd", 99.5},  // measured 100.00
    {"group/opacity.psd", 99.50},  // measured 100.00
    {"group/pass_through_group.psd", 99.5},  // measured 100.00
    {"group/passthrough.psd", 99.5},  // measured 100.00
    {"group/siblings.psd", 99.5},  // measured 100.00
    {"group/with_vector_mask.psd", 99.5},  // measured 100.00
    {"mask/clipping_chain.psd", 99.5},  // measured 100.00 (native clip; was 37.21)
    {"mask/clipping_mask.psd", 99.5},  // measured 100.00 (native clip; was 26.01)
    {"mask/clipping_mask_chain.psd", 99.5},  // measured 100.00 (native clip; was 50.41)
    {"mask/density.psd", 99.5},  // measured 100.00
    {"mask/disabled.psd", 99.5},  // measured 100.00
    {"mask/feather.psd", 99.5},  // measured 100.00
    {"mask/mask.psd", 99.5},  // measured 100.00
    {"mask/mask_disabled.psd", 99.5},  // measured 100.00
    {"mask/mask_inverted.psd", 99.5},  // measured 100.00
    {"mask/multiple_layer_masks.psd", 99.5},  // measured 100.00
    {"mask/multiple_masks.psd", 99.5},  // measured 100.00 (rectangular layer mask clipped natively; 42.10 before)
    {"mask/vector_mask_combined.psd", 99.5},  // measured 100.00 (shape vector mask)
    {"mask/vector_mask_density.psd", 99.5},  // measured 100.00 (fill over the canvas under the shape; was 66.72)
    {"mask/vector_mask_disabled.psd", 99.5},  // measured 100.00 (disabled mask ignored)
    {"mask/vector_mask_ellipse.psd", 99.5},  // measured 100.00 (shape vector mask)
    {"mask/vector_mask_feather.psd", 99.5},  // measured 100.00 (box shadow, feather still reported; was 92.38)
    {"mask/vector_mask_rectangle.psd", 99.5},  // measured 100.00 (shape vector mask)
    {"mask/vector_mask_triangle.psd", 99.5},  // measured 100.00
};

void tst_LvglGuardGroupsMasks::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    m_root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    if (!QFileInfo::exists(m_zoo + "/group/group.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("LVGL"));
    QVERIFY(m_out.isValid());
}

// The table covers every file of the three directories
void tst_LvglGuardGroupsMasks::coverage()
{
    QStringList onDisk;
    for (const QString &dir : { u"channel"_s, u"group"_s, u"mask"_s }) {
        const QStringList files = QDir(m_zoo + "/" + dir).entryList({ "*.psd" }, QDir::Files, QDir::Name);
        for (const QString &f : files)
            onDisk.append(dir + "/" + f);
    }
    QStringList listed;
    for (const Row &r : rows)
        listed.append(QString::fromLatin1(r.file));
    listed.sort();
    onDisk.sort();
    QCOMPARE(listed, onDisk);
}

void tst_LvglGuardGroupsMasks::capture_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

// Visible leaf layers (own eye and all ancestors') that must be emitted, and
// the number of image layers that may write a file to images/
static void walk(const QPsdExporterTreeItemModel &model, const QModelIndex &parent, bool shown,
                 int *visibleLeaves, int *imageLayers)
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (!item)
            continue;
        const bool vis = shown && item->isVisible();
        switch (item->type()) {
        case QPsdAbstractLayerItem::Folder:
            walk(model, index, vis, visibleLeaves, imageLayers);
            break;
        case QPsdAbstractLayerItem::Adjustment:
            break;
        default:
            // A layer without pixels (a group's end marker) is not emitted
            if (item->rect().isEmpty())
                break;
            if (item->type() == QPsdAbstractLayerItem::Image)
                ++*imageLayers;
            if (vis)
                ++*visibleLeaves;
        }
    }
}

void tst_LvglGuardGroupsMasks::capture()
{
    QFETCH(QString, file);
    QFETCH(double, floor);

    const QString psd = m_zoo + "/" + file;
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");

    int visibleLeaves = 0;
    int imageLayers = 0;
    bool noLayers = false;
    {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&guiModel);
        model.load(psd);
        walk(model, QModelIndex(), true, &visibleLeaves, &imageLayers);
        noLayers = model.rowCount() == 0;
    }

    const QString work = m_out.filePath(QString(file).replace(u'/', u'_'));
    QDir().mkpath(work);
    const QString skip = LvglCapture::skipReason(m_root);
    const bool report = qEnvironmentVariableIsSet("QTPSD_LVGL_REPORT");

    LvglCapture::Score s;
    if (skip.isEmpty()) {
        s = LvglCapture::score(psd, work, m_root);
    } else {
        s.exportInfo = LvglCapture::exportLvgl(psd, work + "/export");
        s.exported = s.exportInfo.ok;
        s.imageCount = s.exportInfo.images.size();
        for (const auto &u : s.exportInfo.report)
            s.report.append(u.layerName + u": "_s + u.attribute);
    }
    QVERIFY2(s.exported, qPrintable(s.log));

    // Every visible non-adjustment layer is emitted as an object
    QFile code(work + "/export/main_screen.c");
    QVERIFY(code.open(QIODevice::ReadOnly));
    const QString c = QString::fromUtf8(code.readAll());
    const int created = c.count(u"_create("_s);
    if (!report)
        QVERIFY2(created >= visibleLeaves, qPrintable(u"%1: %2 objects for %3 visible layers"_s
                                                          .arg(file).arg(created).arg(visibleLeaves)));

    // images/ holds only the allowed images: image layers, or the merged
    // image of a PSD without layers; nothing is baked
    const int allowed = imageLayers + (noLayers ? 1 : 0);
    const QStringList unallowed = LvglCapture::unallowedImages(psd, s.exportInfo.images);
    QVERIFY2(unallowed.isEmpty(),
             qPrintable(u"images for no allowed layer (image layer, linked image, pattern, LUT/weight, merged, export hint): "_s
                        + unallowed.join(u", "_s)));
    if (!report)
        QVERIFY2(s.imageCount <= allowed, qPrintable(u"%1: %2 images, %3 allowed (%4)"_s
                     .arg(file).arg(s.imageCount).arg(allowed).arg(s.exportInfo.images.join(u','))));

    if (report)
        qInfo().noquote() << "REPORT" << file << QDebug::toString(s.report);

    if (!skip.isEmpty())
        QSKIP(qPrintable(skip));
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    if (report) {
        qInfo().noquote() << "SCORE" << file << QString::number(s.score, 'f', 2)
                          << "images" << s.imageCount;
        return;
    }
    if (floor <= 0)
        return; // smoke only: must export and render without crashing
    QVERIFY2(s.score >= floor, qPrintable(u"%1: %2 < %3"_s.arg(file).arg(s.score).arg(floor)));
}

void tst_LvglGuardGroupsMasks::vectorMaskClip_data()
{
    using PathInfo = QPsdAbstractLayerItem::PathInfo;
    QTest::addColumn<int>("type");
    QTest::addColumn<QRectF>("rect");
    QTest::addColumn<double>("radius");
    QTest::addColumn<QString>("expected"); // in main_screen.c
    QTest::newRow("rectangle") << int(PathInfo::Rectangle) << QRectF(40, 30, 120, 100) << 0.0
                               << u"lv_obj_set_size(obj_1, 120, 100);"_s;
    QTest::newRow("rounded") << int(PathInfo::RoundedRectangle) << QRectF(40, 30, 120, 100) << 30.0
                             << u"lv_obj_set_style_clip_corner(obj_1, true, 0);"_s;
    QTest::newRow("ellipse") << int(PathInfo::Path) << QRectF(30, 50, 140, 90) << 0.0
                             << u"lv_obj_set_style_bitmap_mask_src(obj_1, mask, 0);"_s;
}

// No Photoshop-authored psd-zoo file has a vector mask on a layer other than
// a shape, so this one is put on the image layer of a psd-zoo file, which
// shows its pixels unmasked. The layer is clipped by a parent lv_obj (no
// image is written for the mask) and nothing is reported. In the render the
// pixels inside the mask are the Photoshop composite (the layer covers the
// canvas) and those outside it are the Background layer's.
void tst_LvglGuardGroupsMasks::vectorMaskClip()
{
    using PathInfo = QPsdAbstractLayerItem::PathInfo;
    QFETCH(int, type);
    QFETCH(QRectF, rect);
    QFETCH(double, radius);
    QFETCH(QString, expected);

    const QString psd = m_zoo + u"/mask/vector_mask_triangle.psd"_s;
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");
    const QString work = m_out.filePath(u"vector_mask_clip_"_s + QString::fromLatin1(QTest::currentDataTag()));
    QDir().mkpath(work + u"/export"_s);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QPsdAbstractLayerItem *layer = nullptr;
    QImage background;
    for (int row = 0; row < model.rowCount(); ++row) {
        auto *item = const_cast<QPsdAbstractLayerItem *>(model.layerItem(model.index(row, 0)));
        if (item && item->name() == "Triangle"_L1)
            layer = item;
        else if (item && item->name() == "Background"_L1)
            background = item->image();
    }
    QVERIFY(layer && layer->type() == QPsdAbstractLayerItem::Image);
    QCOMPARE(layer->rect(), QRect(0, 0, 200, 200));
    QCOMPARE(background.size(), QSize(200, 200));
    PathInfo mask;
    mask.type = PathInfo::Type(type);
    mask.rect = rect;
    mask.radius = radius;
    if (mask.type == PathInfo::Path)
        mask.path.addEllipse(rect);
    else if (mask.type == PathInfo::RoundedRectangle)
        mask.path.addRoundedRect(rect, radius, radius);
    else
        mask.path.addRect(rect);
    layer->setVectorMask(mask);

    auto *exporter = QPsdExporterPlugin::plugin("LVGL");
    QVERIFY(exporter);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(exporter->exportTo(&model, work + u"/export"_s, config));
    for (const auto &u : exporter->unsupportedAttributes())
        QVERIFY2(u.layerName != "Triangle"_L1, qPrintable(u.attribute));
    // The two image layers, no mask image
    QCOMPARE(QDir(work + u"/export/images"_s).entryList(QDir::Files).size(), 2);
    QFile code(work + u"/export/main_screen.c"_s);
    QVERIFY(code.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString c = QString::fromUtf8(code.readAll());
    QVERIFY2(c.contains(expected), qPrintable(c));

    const QString skip = LvglCapture::skipReason(m_root);
    if (!skip.isEmpty())
        QSKIP(qPrintable(skip));
    const auto rendered = LvglCapture::render(work + u"/export"_s, work + u"/lvgl.png"_s, m_root);
    QVERIFY2(rendered.ok, qPrintable(rendered.log.right(2000)));
    const QImage out = QImage(work + u"/lvgl.png"_s).convertToFormat(QImage::Format_ARGB32);
    const QImage truth = LvglCapture::decodeImageData(psd).convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(out.size(), truth.size());
    const QImage bg = background.convertToFormat(QImage::Format_ARGB32);

    QPainterPathStroker stroker;
    stroker.setWidth(6); // the antialiased edge
    const QPainterPath edge = stroker.createStroke(mask.path);
    const auto close = [](QRgb a, QRgb b) {
        return qAbs(qRed(a) - qRed(b)) <= 8 && qAbs(qGreen(a) - qGreen(b)) <= 8 && qAbs(qBlue(a) - qBlue(b)) <= 8;
    };
    int inside = 0, outside = 0, wrong = 0;
    for (int y = 0; y < out.height(); ++y) {
        for (int x = 0; x < out.width(); ++x) {
            const QPointF p(x + 0.5, y + 0.5);
            if (edge.contains(p))
                continue;
            const bool in = mask.path.contains(p);
            const QRgb want = in ? truth.pixel(x, y) : bg.pixel(x, y);
            (in ? inside : outside)++;
            if (!close(out.pixel(x, y), want))
                ++wrong;
        }
    }
    QVERIFY(inside > 1000 && outside > 1000);
    // The masked-out layer differs from the background there
    QVERIFY(!close(truth.pixel(2, 2), bg.pixel(2, 2)));
    QVERIFY2(wrong == 0, qPrintable(u"%1 pixels differ (%2 inside, %3 outside)"_s.arg(wrong).arg(inside).arg(outside)));
}

void tst_LvglGuardGroupsMasks::layerMaskReport_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<bool>("reported");
    QTest::addColumn<QString>("expected"); // in main_screen.c; empty: no check
    // A rectangular layer mask on a shape: a clipping parent at its box
    QTest::newRow("multiple_masks") << u"mask/multiple_masks.psd"_s << u"Dual Mask"_s << false
                                    << u"lv_obj_set_pos(obj_1, 50, 50);\n        lv_obj_set_size(obj_1, 100, 100);"_s;
    // A mask that hides nothing changes nothing
    QTest::newRow("depth_16bit") << u"psb/depth_16bit.psb"_s << u"Gradient Fill 1"_s << false << QString();
    // An antialiased circle: a clipping parent with rounded corners
    QTest::newRow("layer_mask") << u"psb/layer_mask.psb"_s << u"Gradient Fill 1"_s << false
                                << u"lv_obj_set_style_radius(obj_1, 60, 0);"_s;
    // The same mask on a shown default is a hole, which has no native form:
    // left out and reported, no image
    QTest::newRow("hole") << u"hole:psb/layer_mask.psb"_s << u"Gradient Fill 1"_s << true << QString();
}

QString tst_LvglGuardGroupsMasks::patched(const QString &file, const QByteArray &from, const QByteArray &to, int skip) const
{
    QFile in(m_zoo + u"/"_s + file);
    if (!in.open(QIODevice::ReadOnly))
        return {};
    QByteArray data = in.readAll();
    qsizetype at = data.indexOf(from);
    for (; skip > 0 && at >= 0; --skip)
        at = data.indexOf(from, at + 1);
    if (at < 0)
        return {};
    data.replace(at, from.size(), to);
    const QString path = m_out.filePath(u"patched_"_s + QFileInfo(file).fileName());
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size())
        return {};
    return path;
}

// What the exporter reports of a shape's layer mask
void tst_LvglGuardGroupsMasks::layerMaskReport()
{
    QFETCH(QString, file);
    QFETCH(QString, layer);
    QFETCH(bool, reported);
    QFETCH(QString, expected);
    QString psd = m_zoo + u"/"_s + file;
    if (file.startsWith(u"hole:"_s)) {
        // The mask rectangle 40,40 - 160,160 and its default colour; the
        // layer record begins with the same rectangle
        const QByteArray rect = QByteArray::fromHex("0000002800000028000000a0000000a0");
        psd = patched(file.mid(5), rect + '\0', rect + '\xff', 1);
        QVERIFY(!psd.isEmpty());
    }
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");
    const QString work = m_out.filePath(u"layer_mask_"_s + QString::fromLatin1(QTest::currentDataTag()));
    const auto e = LvglCapture::exportLvgl(psd, work);
    QVERIFY2(e.ok, qPrintable(e.error));
    const QPsdExporterPlugin::UnsupportedAttribute mask { layer, u"layer mask"_s };
    QCOMPARE(e.report.contains(mask), reported);
    // Only the Background image layer has an image
    QCOMPARE(e.images.size(), 1);
    if (!expected.isEmpty()) {
        QFile code(work + u"/main_screen.c"_s);
        QVERIFY(code.open(QIODevice::ReadOnly | QIODevice::Text));
        const QString c = QString::fromUtf8(code.readAll());
        QVERIFY2(c.contains(expected), qPrintable(c));
    }
}

// The vector mask density of a layer below full opacity: psd-zoo
// mask/vector_mask_density.psd with the shape layer's opacity set to 128. The
// layer's alpha is its opacity inside the mask, and that times
// (255 - density) / 255 outside it.
void tst_LvglGuardGroupsMasks::densityWithOpacity()
{
    const QByteArray record("8BIMnorm");
    const QString psd = patched(u"mask/vector_mask_density.psd"_s, record + '\xff', record + '\x80', 1);
    QVERIFY(!psd.isEmpty());
    qreal opacity = 0;
    qreal density = 0;
    {
        QPsdGuiLayerTreeItemModel guiModel;
        guiModel.load(psd);
        for (int row = 0; row < guiModel.rowCount(); ++row) {
            const auto *item = guiModel.layerItem(guiModel.index(row, 0));
            if (item && item->type() == QPsdAbstractLayerItem::Shape) {
                opacity = item->opacity();
                density = item->vectorMaskDensity() / 255.0;
            }
        }
    }
    QVERIFY(qAbs(opacity - 128 / 255.0) < 0.01);
    QVERIFY(density > 0 && density < 1);

    const QString work = m_out.filePath(u"density_opacity"_s);
    QDir().mkpath(work);
    const auto e = LvglCapture::exportLvgl(psd, work + u"/export"_s);
    QVERIFY2(e.ok, qPrintable(e.error));
    QVERIFY(e.report.isEmpty());
    QCOMPARE(e.images.size(), 1); // the Background

    const QString skip = LvglCapture::skipReason(m_root);
    if (!skip.isEmpty())
        QSKIP(qPrintable(skip));
    const auto rendered = LvglCapture::render(work + u"/export"_s, work + u"/lvgl.png"_s, m_root);
    QVERIFY2(rendered.ok, qPrintable(rendered.log.right(2000)));
    const QImage out = QImage(work + u"/lvgl.png"_s).convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(out.size(), QSize(200, 200));
    // The fill 0, 128, 255 over the white Background
    const auto verify = [&](const QPoint &p, qreal alpha) {
        const QColor c = out.pixelColor(p);
        const int red = qRound(255 * (1 - alpha));
        const int green = qRound(255 * (1 - alpha) + 128 * alpha);
        QVERIFY2(qAbs(c.red() - red) <= 2 && qAbs(c.green() - green) <= 2 && c.blue() >= 253,
                 qPrintable(u"%1,%2: %3, expected red %4 green %5"_s
                                .arg(p.x()).arg(p.y()).arg(c.name()).arg(red).arg(green)));
    };
    verify(QPoint(100, 100), opacity);
    verify(QPoint(5, 5), opacity * (1 - density));
    verify(QPoint(195, 100), opacity * (1 - density));
}

QTEST_MAIN(tst_LvglGuardGroupsMasks)
#include "tst_psdexporter_lvgl_guard_groups_masks.moc"
