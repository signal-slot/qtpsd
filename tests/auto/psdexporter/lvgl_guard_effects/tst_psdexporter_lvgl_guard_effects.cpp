// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtCore/QtEndian>
#include <QtTest/QtTest>

#include <algorithm>
#include <cstdio>
#include <functional>

#include "lvglcapture.h"

using namespace Qt::StringLiterals;

// Scored guard of the LVGL export of the psd-zoo effect/ and bevel/ files.
// Per file:
//  - the export succeeds and every visible non-adjustment layer has an object
//    in main_screen.c;
//  - the files under images/ are only allowed ones (image layers, pattern
//    tiles, the merged image of a PSD without layers): no image of a shape, text or effect;
//  - the render of main_screen.c (tools/lvgl_capture, scripts/lvgl2png.sh)
//    scores at least the row's floor against the Photoshop-merged Image Data.
// The score part skips without an lvgl_capture build (QTPSD_LVGL_CAPTURE,
// LVGL_CAPTURE_ENV, $CONNECTED_DEPS_DIR/lvgl_capture_build).
// Floors are the measured score minus 0.5 (Linux offscreen, LVGL v9.4.0), or
// 99.9 where a form known to be wrong scored between the two.
// QTPSD_LVGL_REPORT=1 prints every score instead of asserting.
class tst_LvglGuardEffects : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void coverage();
    void guard_data();
    void guard();
    void patternOverlay_data();
    void patternOverlay();
    void shadowAndGlow_data();
    void shadowAndGlow();
    void satinWithoutMemory();

private:
    QString m_zoo;
    QString m_root;
};

// imageFileName() is protected; expose it to name the layer assets.
struct FileNames : QPsdExporterPlugin
{
    using QPsdExporterPlugin::imageFileName;
};

namespace {
struct Row {
    const char *file;
    double floor;  // measured score minus 0.5 or 0.1; 0 = smoke-only
    bool objects;  // false: the layer tree of the file is not decoded (see the row)
};

// Each row comment is the baseline record: the measured score (Linux offscreen,
// LVGL v9.4.0 capture harness), the image files written and the omissions reported.
const Row rows[] = {
    { "bevel/chisel_hard.psd", 99.50, true }, // measured 100.00 (native bevel edge strips; was 97.82), 2 image files, 0 omissions reported
    { "bevel/chisel_soft.psd", 99.50, true }, // measured 100.00 (native bevel edge strips; was 97.82), 2 image files, 0 omissions reported
    { "bevel/emboss.psd", 99.50, true }, // measured 100.00 (native bevel edge strips; was 95.93), 2 image files, 0 omissions reported
    { "bevel/emboss_style.psd", 99.50, true }, // measured 100.00 (native bevel edge strips; was 98.64), 2 image files, 0 omissions reported
    { "bevel/outer.psd", 99.50, true }, // measured 100.00, 2 image files, 1 omission reported (bevel and emboss effect; it falls off the canvas)
    { "bevel/pillow.psd", 99.50, true }, // measured 100.00 (native bevel edge strips; was 99.17), 2 image files, 0 omissions reported
    { "bevel/stroke_emboss.psd", 99.50, true }, // measured 100.00, 2 image files, 1 omission reported (bevel and emboss effect; it falls off the canvas)
    { "bevel/texture.psd", 99.50, true }, // measured 100.00 (native bevel edge strips; was 97.82), 2 image files, 0 omissions reported
    { "effect/color_overlay.psd", 100, true }, // measured 100.00 (smoke-only, floor 0), 2 image files, 0 omissions reported
    { "effect/color_overlay_blendmode.psd", 99.50, true }, // measured 100.00 (native recolor in the blended color of the flat layer; was 55.44), 2 image files, 0 omissions reported
    { "effect/combined_3.psd", 99.50, true }, // measured 100.00 (drop shadow and outer glow as two objects behind the layer; was 97.97), 2 image files, 0 omissions reported
    { "effect/disabled.psd", 99.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "effect/drop_shadow.psd", 99.50, true }, // measured 100.00 (native box shadow on the opaque pixel layer; was 94.76), 2 image files, 0 omissions reported
    { "effect/drop_shadow_knockout.psd", 99.50, true }, // measured 100.00 (native box shadow on the opaque pixel layer; was 91.62), 2 image files, 0 omissions reported
    { "effect/drop_shadow_noise.psd", 99.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "effect/drop_shadow_spread.psd", 99.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "effect/global_light.psd", 99.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "effect/gradient_overlay.psd", 99.50, true }, // measured 100.00 (native bg_grad child on the opaque pixel layer; was 0.00), 2 image files, 0 omissions reported
    { "effect/gradient_overlay2.psd", 99.50, true }, // measured 100.00 (native bg_grad child on the opaque pixel layer; was 0.00), 2 image files, 0 omissions reported
    { "effect/gradient_overlay_classic.psd", 99.50, true }, // measured 100.00 (native bg_grad, was 2.80), 1 image files, 0 omissions reported
    { "effect/gradient_overlay_linear.psd", 99.50, true }, // measured 100.00 (native bg_grad, was 2.80), 1 image files, 0 omissions reported
    { "effect/gradient_overlay_perceptual.psd", 99.50, true }, // measured 100.00 (native bg_grad, was 2.80), 1 image files, 0 omissions reported
    { "effect/gradient_overlay_perceptual_radial.psd", 99.50, true }, // measured 100.00 (native bg_grad, was 2.80), 1 image files, 0 omissions reported
    { "effect/gradient_overlay_smooth.psd", 99.50, true }, // measured 100.00 (native bg_grad, was 2.80), 1 image files, 0 omissions reported
    { "effect/gradient_overlay_stripes.psd", 99.50, true }, // measured 100.00 (native bg_grad, was 2.80), 1 image files, 0 omissions reported
    { "effect/inner_glow.psd", 99.50, true }, // measured 100.00 (native inner glow; was 93.40), 2 image files, 0 omissions reported
    { "effect/inner_glow_center.psd", 99.50, true }, // measured 100.00 (native center glow in the blended color of the flat layer; was 15.30), 2 image files, 0 omissions reported
    { "effect/inner_shadow.psd", 99.90, true }, // measured 100.00 (strips standing back from the blur; was 99.78), 2 image files, 0 omissions reported
    { "effect/knockout_deep.psd", 99.50, false }, // measured 100.00; layer tree not decoded (names carry a descriptor prefix, groups are not folders): object check off, 3 image files, 0 omissions reported
    { "effect/knockout_shallow.psd", 99.50, false }, // measured 100.00; layer tree not decoded (names carry a descriptor prefix, groups are not folders): object check off, 3 image files, 0 omissions reported
    { "effect/multiple_effects.psd", 99.90, true }, // measured 100.00 (shadow cast by the layer without its stroke; was 99.84), 2 image files, 0 omissions reported
    { "effect/multiple_styled_layers.psd", 99.50, true }, // measured 100.00 (native box shadow on the opaque pixel layer; was 96.87), 4 image files, 0 omissions reported
    { "effect/outer_glow.psd", 99.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "effect/outer_glow_spread.psd", 99.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "effect/pattern_overlay_angle.psd", 99.50, true }, // measured 100.00 (native tiled child on the box shape; was 2.80), 2 image files (the background layer, the pattern tile), 0 omissions reported
    { "effect/satin.psd", 99.90, true }, // measured 100.00 (inverted satin under a run-time mask; was 99.55), 2 image files, 0 omissions reported
    { "effect/scaled.psd", 99.50, true }, // measured 100.00 (native box shadow on the opaque pixel layer; was 94.76), 2 image files, 0 omissions reported
    { "effect/stroke_center.psd", 99.90, true }, // measured 100.00 (border over the unmoved image; was 99.49), 2 image files, 0 omissions reported
    { "effect/stroke_effect.psd", 99.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "effect/stroke_gradient.psd", 99.50, true }, // measured 100.00, 2 image files, 1 omission reported (gradient stroke, no longer drawn as a solid black border; it falls off the canvas)
    { "effect/stroke_gradient_smooth.psd", 99.50, true }, // measured 100.00 (native bg_grad container; was 76.25), 1 image files, 0 omissions reported
    { "effect/stroke_gradient_stripes.psd", 99.50, true }, // measured 100.00 (native bg_grad container; was 60.87), 1 image files, 0 omissions reported
    { "effect/stroke_inside.psd", 99.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "effect/stroke_outside.psd", 99.50, true }, // measured 100.00, 2 image files, 0 omissions reported
    { "effect/stroke_pattern_angle.psd", 99.50, true }, // measured 100.00 (tiled pattern under a run-time mask of the stroke; was 91.41), 2 image files (the background layer, the pattern tile), 0 omissions reported
};
}

void tst_LvglGuardEffects::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    m_root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    if (!QFileInfo::exists(m_zoo + "/effect/drop_shadow.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("LVGL"));
}

void tst_LvglGuardEffects::coverage()
{
    QSet<QString> have;
    for (const Row &r : rows)
        have.insert(QString::fromLatin1(r.file));
    QStringList missing;
    for (const QString &dir : { u"effect"_s, u"bevel"_s }) {
        const auto files = QDir(m_zoo + u"/"_s + dir).entryList({ u"*.psd"_s }, QDir::Files, QDir::Name);
        for (const QString &f : files) {
            if (!have.contains(dir + u"/"_s + f))
                missing << dir + u"/"_s + f;
        }
    }
    QVERIFY2(missing.isEmpty(), qPrintable(u"files without a row: "_s + missing.join(u", "_s)));
}

void tst_LvglGuardEffects::guard_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    QTest::addColumn<bool>("objects");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor << r.objects;
}

void tst_LvglGuardEffects::guard()
{
    QFETCH(QString, file);
    QFETCH(double, floor);
    QFETCH(bool, objects);
    const QString psd = m_zoo + u"/"_s + file;
    QVERIFY(QFileInfo::exists(psd));

    // Visible non-adjustment, non-folder layers, and the image layers
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    int leaves = 0;
    bool anyLayer = false;
    QStringList imageLayerNames, names;
    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int row = 0; row < model.rowCount(parent); ++row) {
            const QModelIndex index = model.index(row, 0, parent);
            const auto *item = model.layerItem(index);
            if (!item)
                continue;
            anyLayer = true;
            if (item->type() == QPsdAbstractLayerItem::Image)
                imageLayerNames << item->name();
            if (!item->isVisible())
                continue; // a hidden layer hides its subtree
            if (item->type() == QPsdAbstractLayerItem::Folder)
                walk(index);
            else if (item->type() != QPsdAbstractLayerItem::Adjustment) {
                ++leaves;
                names << QString::fromLatin1(item->name().toUtf8().toPercentEncoding()) + u"(type "_s + QString::number(int(item->type())) + u")"_s;
            }
        }
    };
    walk({});

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString reason = LvglCapture::skipReason(m_root);
    LvglCapture::Score s;
    if (reason.isEmpty()) {
        s = LvglCapture::score(psd, tmp.path(), m_root);
    } else {
        s.exportInfo = LvglCapture::exportLvgl(psd, tmp.path() + u"/export"_s);
        s.exported = s.exportInfo.ok;
        s.log = s.exportInfo.error;
        for (const auto &u : std::as_const(s.exportInfo.report))
            s.report.append(u.layerName + u": "_s + u.attribute);
    }
    QVERIFY2(s.exported, qPrintable(s.log));

    // Every visible leaf layer has an object in main_screen.c (the root is one)
    QFile c(tmp.path() + u"/export/main_screen.c"_s);
    QVERIFY(c.open(QIODevice::ReadOnly));
    const QString code = QString::fromUtf8(c.readAll());
    static const QRegularExpression create(u"lv_(?:obj|label|image|button)_create\\("_s);
    const int objectCount = code.count(create) - 1;
    if (objects) {
    QVERIFY2(objectCount >= leaves,
             qPrintable(u"%1 visible layers but only %2 objects: %3"_s.arg(leaves).arg(objectCount).arg(names.join(u", "_s))));
    }

    // Only allowed images, by exception (shared rules of lvgl_image_policy)
    const QStringList unallowed = LvglCapture::unallowedImages(psd, s.exportInfo.images);
    QVERIFY2(unallowed.isEmpty(),
             qPrintable(u"images for no allowed layer (image layer, linked image, pattern, LUT/weight, merged, export hint): "_s
                        + unallowed.join(u", "_s)));

    if (!reason.isEmpty())
        QSKIP(qPrintable(u"score: "_s + reason));
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    // stderr, not qInfo: QtTest stops printing messages after its warning limit
    if (qEnvironmentVariableIsSet("QTPSD_LVGL_REPORT")) {
        fprintf(stderr, "SCORE\t%s\t%.2f\t%d\t%s\t%s\n", qPrintable(file), s.score, int(s.imageCount),
                qPrintable(s.exportInfo.images.join(u","_s)), qPrintable(s.report.join(u"; "_s)));
        return;
    }
    QVERIFY2(s.score >= floor, qPrintable(u"%1: %2 < floor %3"_s.arg(file).arg(s.score).arg(floor)));
}

// What the pattern overlay child is made of, on effect/pattern_overlay_angle.psd
// with bytes of its shape layer (its effects descriptor and the blocks around
// it) replaced in place by others of the same length
struct Edit {
    QByteArray from;
    QByteArray to;
};

static QByteArray number(double value)
{
    QByteArray ret(sizeof(double), Qt::Uninitialized);
    qToBigEndian(value, ret.data());
    return ret;
}

static QList<Edit> strokeEdits(const QByteArray &position)
{
    // Photoshop wrote the disabled stroke as a frameFXMulti list of one; as a
    // plain FrFX it is 16 bytes shorter, taken by the descriptor's (unused)
    // name, 8 characters longer
    const QByteArray multi = "\0\0\0\x0c" "frameFXMultiVlLs\0\0\0\1Objc\0\0\0\1\0\0"_ba;
    const QByteArray single = "\0\0\0\0FrFXObjc\0\0\0\x09"_ba + QByteArray(18, '\0');
    return {
        { multi, single },
        { "FrFX\0\0\0\x0a\0\0\0\0enabbool\0"_ba, "FrFX\0\0\0\x0a\0\0\0\0enabbool\1"_ba },
        { "FStl\0\0\0\0InsF"_ba, "FStl\0\0\0\0"_ba + position },
        { "Sz  UntF#Pxl"_ba + number(1), "Sz  UntF#Pxl"_ba + number(20) },
    };
}

void tst_LvglGuardEffects::patternOverlay_data()
{
    QTest::addColumn<QList<Edit>>("edits");
    QTest::addColumn<QStringList>("tileCalls"); // styles of the tiled child; none: no child, reported instead
    QTest::addColumn<int>("content"); // left of the box the child is placed in, on the canvas
    QTest::addColumn<QStringList>("calls"); // what else main_screen.c has (regular expressions)
    const int left = 29; // of the shape
    const QString rotation = u"style_transform_rotation(%1, -300,"_s;

    QTest::newRow("file") << QList<Edit>() << QStringList { rotation, u"style_bg_opa(%1, 0,"_s } << left << QStringList();
    QTest::newRow("opacity 50") << QList<Edit> { { "OpctUntF#Prc"_ba + number(100), "OpctUntF#Prc"_ba + number(50) } }
                                << QStringList { u"style_bg_image_opa(%1, 128,"_s } << left << QStringList();
    // scale() is a percentage, LVGL's scale 1/256
    QTest::newRow("scale 50") << QList<Edit> { { "Scl UntF#Prc"_ba + number(100), "Scl UntF#Prc"_ba + number(50) } }
                              << QStringList { u"style_transform_scale_x(%1, 128,"_s, u"style_transform_scale_y(%1, 128,"_s }
                              << left << QStringList();
    QTest::newRow("moved") << QList<Edit> { { "Hrzndoub"_ba + number(0), "Hrzndoub"_ba + number(7) } }
                           << QStringList() << 0 << QStringList();

    // The fill opacity, which Photoshop applies to the shape's fill only, is
    // in style_opa when the layer has no other effect
    const Edit fill50 { "infx\0\0\0\4\0"_ba, "iOpa\0\0\0\4\x80"_ba };
    QTest::newRow("fill opacity 50") << QList<Edit> { fill50 } << QStringList() << 0
                                     << QStringList { uR"(style_opa\(\w+, 128,)"_s };

    // The stroke effect lies over the pattern overlay
    const QString border = uR"(style_border_width\(\w+, 20,)"_s;
    const QString outline = uR"(style_outline_width\(\w+, 20,)"_s;
    QTest::newRow("outside stroke") << strokeEdits("OutF") << QStringList { rotation } << left << QStringList { outline };
    QTest::newRow("inside stroke") << strokeEdits("InsF") << QStringList() << 0 << QStringList { border };
    QTest::newRow("centred stroke") << strokeEdits("CtrF") << QStringList() << 0 << QStringList { outline };

    // The same layer as opaque pixels: without its fill and its vector mask,
    // and its transparency (channel -1) made a channel that is not drawn
    const QList<Edit> pixels { { "8BIMSoCo"_ba, "8BIMzzz1"_ba }, { "8BIMvmsk"_ba, "8BIMzzz2"_ba },
                               { "8BIMvogk"_ba, "8BIMzzz3"_ba }, { "\0\4\xff\xff"_ba, "\0\4\0\4"_ba } };
    QTest::newRow("image with transparency") << pixels.first(3) << QStringList() << 0 << QStringList();
    QTest::newRow("image") << pixels << QStringList { rotation } << left << QStringList();
    QTest::newRow("image, fill opacity 50") << pixels + QList<Edit> { fill50 } << QStringList() << 0 << QStringList();
    QTest::newRow("image, outside stroke") << pixels + strokeEdits("OutF") << QStringList { rotation } << left
                                           << QStringList { border };
    QTest::newRow("image, inside stroke") << pixels + strokeEdits("InsF") << QStringList { rotation } << left
                                          << QStringList { border };
    QTest::newRow("image, centred stroke") << pixels + strokeEdits("CtrF") << QStringList { rotation } << left
                                           << QStringList { border };
}

void tst_LvglGuardEffects::patternOverlay()
{
    QFETCH(QList<Edit>, edits);
    QFETCH(QStringList, tileCalls);
    QFETCH(int, content);
    QFETCH(QStringList, calls);
    QFile in(m_zoo + u"/effect/pattern_overlay_angle.psd"_s);
    QVERIFY(in.open(QIODevice::ReadOnly));
    QByteArray bytes = in.readAll();
    const qsizetype effect = bytes.indexOf("patternFillObjc");
    QVERIFY(effect > 0);
    for (const Edit &edit : std::as_const(edits)) {
        QCOMPARE(edit.to.size(), edit.from.size());
        // In or after the pattern overlay, else the layer's only one before it
        qsizetype at = bytes.indexOf(edit.from, effect);
        if (at < 0)
            at = bytes.indexOf(edit.from);
        QVERIFY2(at > 0, edit.from.constData());
        bytes.replace(at, edit.to.size(), edit.to);
    }
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString psd = tmp.filePath(u"overlay.psd"_s);
    QFile out(psd);
    QVERIFY(out.open(QIODevice::WriteOnly));
    out.write(bytes);
    out.close();
    const auto e = LvglCapture::exportLvgl(psd, tmp.path() + u"/export"_s);
    QVERIFY2(e.ok, qPrintable(e.error));
    QFile c(tmp.path() + u"/export/main_screen.c"_s);
    QVERIFY(c.open(QIODevice::ReadOnly));
    const QString code = QString::fromUtf8(c.readAll());

    // Drawn or reported, and nothing else is left out
    QStringList reported;
    for (const auto &u : e.report)
        reported << u.attribute;
    QCOMPARE(reported, tileCalls.isEmpty() ? QStringList { u"pattern overlay effect"_s } : QStringList());
    static const QRegularExpression tiled(u"style_bg_image_tiled\\((\\w+), true"_s);
    const auto m = tiled.match(code);
    QCOMPARE(m.hasMatch(), !tileCalls.isEmpty());
    // The tile is the only image that is not a pixel layer's
    QCOMPARE(e.images.filter(u"pattern_"_s).size(), tileCalls.isEmpty() ? 0 : 1);
    QCOMPARE(LvglCapture::unallowedImages(psd, e.images), QStringList());
    const QString tile = m.captured(1);
    for (const QString &call : std::as_const(tileCalls))
        QVERIFY2(code.contains(call.arg(tile)), qPrintable(call + u'\n' + code));
    if (!tileCalls.isEmpty()) {
        // The pivot of the child is the origin of the document
        const auto x = QRegularExpression(u"lv_obj_set_pos\\(%1, (-?\\d+),"_s.arg(tile)).match(code);
        const auto pivot = QRegularExpression(u"style_transform_pivot_x\\(%1, (-?\\d+),"_s.arg(tile)).match(code);
        QVERIFY2(x.hasMatch() && pivot.hasMatch(), qPrintable(code));
        QCOMPARE(content + x.captured(1).toInt() + pivot.captured(1).toInt(), 0);
    }
    for (const QString &call : std::as_const(calls))
        QVERIFY2(code.contains(QRegularExpression(call)), qPrintable(call + u'\n' + code));
}

// A drop shadow and an outer glow on one layer (effect/combined_3.psd: a
// Screen glow in 255, 255, 0) are two objects behind it, each with its box
// shadow, the glow added where that is what Screen does
void tst_LvglGuardEffects::shadowAndGlow_data()
{
    QTest::addColumn<QList<Edit>>("edits"); // of the glow's descriptor
    QTest::addColumn<double>("opacity");    // of the layer
    QTest::addColumn<bool>("split");
    QTest::addColumn<bool>("additive");
    const Edit green { "Grn doub"_ba + number(255), "Grn doub"_ba + number(128) };
    const Edit normal { "Scrn"_ba, "Nrml"_ba };
    QTest::newRow("file") << QList<Edit>() << 1.0 << true << true;
    // Screen in 255, 128, 0 is not the sum
    QTest::newRow("middle channel") << QList<Edit> { green } << 1.0 << false << false;
    QTest::newRow("normal") << QList<Edit> { green, normal } << 1.0 << true << false;
    // In the layer of a translucent object there is no backdrop to add to
    QTest::newRow("opacity") << QList<Edit>() << 0.5 << false << false;
    QTest::newRow("normal, opacity") << QList<Edit> { normal } << 0.5 << true << false;
}

void tst_LvglGuardEffects::shadowAndGlow()
{
    QFETCH(QList<Edit>, edits);
    QFETCH(double, opacity);
    QFETCH(bool, split);
    QFETCH(bool, additive);
    QFile in(m_zoo + u"/effect/combined_3.psd"_s);
    QVERIFY(in.open(QIODevice::ReadOnly));
    QByteArray bytes = in.readAll();
    const qsizetype glow = bytes.indexOf("OrGlObjc");
    QVERIFY(glow > 0);
    for (const Edit &edit : std::as_const(edits)) {
        const qsizetype at = bytes.indexOf(edit.from, glow);
        QVERIFY2(at > 0 && at < glow + 400, edit.from.constData());
        bytes.replace(at, edit.to.size(), edit.to);
    }
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString psd = tmp.filePath(u"glow.psd"_s);
    QFile out(psd);
    QVERIFY(out.open(QIODevice::WriteOnly));
    out.write(bytes);
    out.close();

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    for (int row = 0; row < model.rowCount({}); ++row) {
        const auto *item = model.layerItem(model.index(row, 0, {}));
        if (!item->dropShadow().isEmpty())
            const_cast<QPsdAbstractLayerItem *>(item)->setOpacity(opacity);
    }
    auto *exporter = QPsdExporterPlugin::plugin("LVGL");
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(exporter->exportTo(&model, tmp.path(), config));
    QFile c(tmp.filePath(u"main_screen.c"_s));
    QVERIFY(c.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString code = QString::fromUtf8(c.readAll());

    // Drawn or reported
    bool reported = false;
    for (const auto &u : exporter->unsupportedAttributes())
        reported |= u.attribute == "outer glow effect"_L1;
    QCOMPARE(reported, !split);
    const qsizetype dropAt = code.indexOf(u"/* drop shadow */"_s);
    const qsizetype glowAt = code.indexOf(u"/* outer glow */"_s);
    QCOMPARE(dropAt > 0, split);
    QCOMPARE(glowAt > 0, split);
    if (!split) {
        // The drop shadow stays on the layer
        QVERIFY(code.contains(u"lv_obj_set_style_shadow_offset_y("_s));
        return;
    }
    // The drop shadow, the glow over it, then the layer without a shadow
    QVERIFY(dropAt < glowAt);
    const QString drop = code.mid(dropAt, glowAt - dropAt);
    const qsizetype end = code.indexOf(u'}', glowAt);
    const QString light = code.mid(glowAt, end - glowAt);
    QVERIFY(drop.contains(QRegularExpression(uR"(shadow_offset_y\(\w+, [1-9])"_s)));
    QVERIFY(drop.contains(u"lv_color_hex(0x000000)"_s) && !drop.contains(u"blend_mode"_s));
    QVERIFY(light.contains(edits.isEmpty() || edits.size() == 1 ? u"lv_color_hex(0xffff00)"_s
                                                                 : u"lv_color_hex(0xff8000)"_s));
    QVERIFY(!light.contains(u"shadow_offset"_s));
    QCOMPARE(light.contains(u"LV_BLEND_MODE_ADDITIVE"_s), additive);
    static const QRegularExpression shadow(uR"(style_shadow_width\(\w+, [1-9])"_s);
    QVERIFY(drop.contains(shadow) && light.contains(shadow));
    // (its children, the inner shadow, come after its own statements)
    const qsizetype layer = code.indexOf(u"lv_image_create("_s, end);
    QVERIFY(layer > 0);
    QVERIFY(!code.mid(layer, code.indexOf(u'{', layer) - layer).contains(shadow));
    // The layer opacity fades all three as a whole
    QCOMPARE(code.contains(u"lv_obj_set_style_opa_layered("_s), opacity < 1);
}

// When the satin's mask cannot be allocated, the helper in the generated code
// draws it as a box with a soft edge, which leaves out the ridge in two corners
void tst_LvglGuardEffects::satinWithoutMemory()
{
    const QString reason = LvglCapture::skipReason(m_root);
    if (!reason.isEmpty())
        QSKIP(qPrintable(u"score: "_s + reason));
    const QString psd = m_zoo + u"/effect/satin.psd"_s;
    for (const QString &failing : { u"lv_draw_buf_create((uint32_t)w, (uint32_t)h, LV_COLOR_FORMAT_A8, LV_STRIDE_AUTO)"_s,
                                    u"lv_malloc(2 * (size_t)w)"_s }) {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString dir = tmp.path() + u"/export"_s;
        const auto e = LvglCapture::exportLvgl(psd, dir);
        QVERIFY2(e.ok, qPrintable(e.error));
        QFile c(dir + u"/main_screen.c"_s);
        QVERIFY(c.open(QIODevice::ReadOnly));
        QString code = QString::fromUtf8(c.readAll());
        c.close();
        QCOMPARE(code.count(failing), 1);
        code.replace(failing, u"NULL"_s);
        QVERIFY(c.open(QIODevice::WriteOnly));
        c.write(code.toUtf8());
        c.close();
        const QString png = tmp.path() + u"/render.png"_s;
        const auto r = LvglCapture::render(dir, png, m_root);
        QVERIFY2(r.ok, qPrintable(r.log));
        const double score = LvglCapture::compareImages(LvglCapture::decodeImageData(psd), QImage(png));
        QVERIFY2(score >= 99.05, qPrintable(QString::number(score))); // measured 99.55
    }
}

QTEST_MAIN(tst_LvglGuardEffects)
#include "tst_psdexporter_lvgl_guard_effects.moc"
