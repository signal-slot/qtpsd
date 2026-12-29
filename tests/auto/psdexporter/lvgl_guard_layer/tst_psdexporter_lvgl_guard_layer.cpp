// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include "lvglcapture.h"

using namespace Qt::StringLiterals;

// Scored guard for the LVGL export of the psd-zoo layer/ and layer_comp/ files.
// Per file: the export succeeds, every visible non-adjustment layer gets an
// LVGL object, images/ holds only allowed images (image layers) and the score
// against the Photoshop-merged Image Data stays at or above the floor.
// The score part skips without a tools/lvgl_capture build
// (QTPSD_LVGL_CAPTURE, LVGL_CAPTURE_ENV, $CONNECTED_DEPS_DIR/lvgl_capture_build).
// QTPSD_LVGL_REPORT=1 prints scores and the reported omissions.
class tst_LvglGuardLayer : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void coverage();
    void scored_data() { addRows(); }
    void scored();

private:
    void addRows();
    // Counts drawable visible layers (ancestors visible) and all image layers
    static void count(const QPsdExporterTreeItemModel &model, const QModelIndex &parent, bool shown,
                      int *visible, int *images);
    QString m_zoo;
    QString m_root;
};

// Floor = measured score - 1.5 (Linux offscreen, LVGL v9.4.0 lvgl_capture);
// 0 marks smoke-only rows. The measured value is in the comment.
struct Row {
    const char *file;
    double floor;
};
static const Row rows[] = {
    {"layer/100.psd", 99.5}, // 100.00, 0 omissions, 101 image files
    {"layer/50.psd", 99.5}, // 100.00, 0 omissions, 1 image files
    {"layer/background_layer.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/background_locked.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/color_blue.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/color_gray.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/color_green.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/color_orange.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/color_red.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/color_tag.psd", 99.5}, // 100.00, 0 omissions, 3 image files
    {"layer/color_violet.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/color_yellow.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/empty.psd", 99.5}, // 100.00, 0 omissions, 1 image files
    {"layer/empty_layer.psd", 99.5}, // 100.00, 0 omissions, 1 image files
    {"layer/flipped_horizontal.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/flipped_vertical.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/hidden.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/linked_layers.psd", 99.5}, // 100.00, 0 omissions, 3 image files
    {"layer/locked_all.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/locked_layer.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/locked_pixels.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/locked_position.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/locked_transparent.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/long_name.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/many_layers.psd", 99.2}, // 99.70, 10 omissions, 1 image files
    {"layer/mixed_layers.psd", 99.4}, // 99.99, 1 omissions, 0 image files
    {"layer/moved.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/name_empty.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/name_special.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/name_special_chars.psd", 99.5}, // 100.00, 0 omissions, 5 image files
    {"layer/name_unicode.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/negative_bounds.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/opacity.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/opacity_1.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/opacity_99.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/opacity_gradient.psd", 99.5}, // 100.00, 0 omissions, 6 image files
    {"layer/order.psd", 99.5}, // 100.00, 0 omissions, 4 image files
    {"layer/order_rgb.psd", 99.5}, // 100.00, 0 omissions, 4 image files
    {"layer/outside_canvas.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/raster_transparency.psd", 99.5}, // 100.00, 0 omissions, 1 image files
    {"layer/rotated.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/scaled.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/transformed.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer/transparency_shapes_layer.psd", 99.5}, // 100.00, 1 omissions, 2 image files
    {"layer_comp/appearance.psd", 99.5}, // 100.00, 1 omissions, 2 image files
    {"layer_comp/comp.psd", 99.5}, // 100.00, 0 omissions, 3 image files
    {"layer_comp/comps.psd", 99.5}, // 100.00, 0 omissions, 3 image files
    {"layer_comp/position.psd", 99.5}, // 100.00, 0 omissions, 2 image files
    {"layer_comp/visibility.psd", 99.5}, // 100.00, 0 omissions, 4 image files
};

void tst_LvglGuardLayer::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    m_root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    if (!QFileInfo::exists(m_zoo + "/layer/hidden.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("LVGL"));
}

void tst_LvglGuardLayer::coverage()
{
    QStringList expected;
    for (const char *category : { "layer", "layer_comp" }) {
        const QDir dir(m_zoo + u'/' + QLatin1String(category));
        for (const QString &file : dir.entryList({ "*.psd", "*.psb" }, QDir::Files, QDir::Name))
            expected.append(QLatin1String(category) + u'/' + file);
    }
    QStringList listed;
    for (const Row &row : rows)
        listed.append(QString::fromLatin1(row.file));
    expected.sort();
    listed.sort();
    QVERIFY(!expected.isEmpty());
    QCOMPARE(listed, expected);
}

void tst_LvglGuardLayer::addRows()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const Row &row : rows)
        QTest::newRow(row.file) << QString::fromLatin1(row.file) << row.floor;
}

void tst_LvglGuardLayer::count(const QPsdExporterTreeItemModel &model, const QModelIndex &parent,
                               bool shown, int *visible, int *images)
{
    for (int r = 0; r < model.rowCount(parent); ++r) {
        const QModelIndex index = model.index(r, 0, parent);
        const auto *item = model.layerItem(index);
        if (!item)
            continue;
        const bool nodeShown = shown && item->isVisible();
        const auto type = item->type();
        // A layer without pixels or content (empty rect) has nothing to draw
        if (nodeShown && type != QPsdAbstractLayerItem::Adjustment && type != QPsdAbstractLayerItem::Folder
            && !item->rect().isEmpty())
            ++*visible;
        if (type == QPsdAbstractLayerItem::Image)
            ++*images; // hidden image layers are exported too
        if (item->type() == QPsdAbstractLayerItem::Folder)
            count(model, index, nodeShown, visible, images);
    }
}

void tst_LvglGuardLayer::scored()
{
    QFETCH(QString, file);
    QFETCH(double, floor);
    const QString psd = m_zoo + u'/' + file;
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    // Layers the exporter has to emit
    int visible = 0, imageLayers = 0;
    {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&guiModel);
        model.load(psd);
        QVERIFY(!model.size().isEmpty());
        count(model, QModelIndex(), true, &visible, &imageLayers);
    }

    const QString reason = LvglCapture::skipReason(m_root);
    const bool capture = reason.isEmpty();
    LvglCapture::Export info;
    LvglCapture::Score s;
    if (capture) {
        s = LvglCapture::score(psd, tmp.path(), m_root);
        info = s.exportInfo;
    } else {
        info = LvglCapture::exportLvgl(psd, tmp.path() + u"/export"_s);
    }
    QVERIFY2(info.ok, qPrintable(info.error));

    // Every visible non-adjustment layer is emitted as an LVGL object
    QFile c(tmp.path() + u"/export/main_screen.c"_s);
    QVERIFY2(c.open(QIODevice::ReadOnly), "main_screen.c is missing");
    const QString code = QString::fromUtf8(c.readAll());
    const int created = code.count(QRegularExpression(uR"(= lv_\w+_create\()"_s)) - 1; // minus root
    QVERIFY2(created >= visible,
             qPrintable(u"%1: %2 visible layers, %3 objects"_s.arg(file).arg(visible).arg(created)));

    // images/ holds image layers only: never more files than image layers
    const QStringList unallowed = LvglCapture::unallowedImages(psd, info.images);
    QVERIFY2(unallowed.isEmpty(),
             qPrintable(u"images for no allowed layer (image layer, linked image, pattern, LUT/weight, merged, export hint): "_s
                        + unallowed.join(u", "_s)));
    QVERIFY2(info.images.size() <= imageLayers,
             qPrintable(u"%1: %2 image files for %3 image layers: %4"_s.arg(file).arg(info.images.size())
                        .arg(imageLayers).arg(info.images.join(u", "_s))));

    if (!capture)
        QSKIP(qPrintable(u"score skipped: "_s + reason));
    QVERIFY2(s.exported, qPrintable(s.log));
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    if (qEnvironmentVariableIntValue("QTPSD_LVGL_REPORT") == 1)
        // Not qInfo: Qt Test stops printing messages after its warning limit
        fprintf(stderr, "SCORE %s %.2f reports %lld images %d | %s\n", qPrintable(file), s.score,
                static_cast<long long>(s.report.size()), s.imageCount, qPrintable(s.report.join(u"; "_s)));
    QVERIFY2(s.score >= floor, qPrintable(u"%1: %2 < floor %3"_s.arg(file).arg(s.score).arg(floor)));
}

QTEST_MAIN(tst_LvglGuardLayer)
#include "tst_psdexporter_lvgl_guard_layer.moc"
