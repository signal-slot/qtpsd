// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Owner policy (2026-12-23): what LVGL cannot express natively stays
// unsupported. Each row exports a psd-zoo file with the LVGL plugin (no
// rendering, no lvgl_capture build) and checks that
//  - the report holds (layer name, attribute) in the QPsdUnsupportedNames form
//    of docs/export_unsupported_inventory.md, and
//  - no image stands in for the omitted attribute: the only files below
//    images/ are those of image layers (their own pixels), never a baked
//    or merged cut of a text or shape layer.
// Only psd-zoo files are used; nothing is compared with a rendering.

#include "lvglcapture.h"

#include <QtCore/QTemporaryDir>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtTest/QtTest>

#include <functional>

using namespace Qt::Literals::StringLiterals;

namespace {

// Layer names carry NUL / length-prefix artifacts in some environments:
// compare without control characters
QString clean(const QString &name)
{
    QString s;
    for (const QChar c : name) {
        if (c.unicode() >= 0x20)
            s.append(c);
    }
    return s.trimmed();
}

QString squash(const QString &s)
{
    QString r;
    for (const QChar c : s) {
        if (c.isLetterOrNumber())
            r.append(c.toLower());
    }
    return r;
}

} // namespace

class tst_PsdExporterLvglOmissionReport : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void omissionsAreReported_data();
    void omissionsAreReported();
    void measuredWarpIsDrawn_data();
    void measuredWarpIsDrawn();
    void unmeshedWarpIsReported_data();
    void unmeshedWarpIsReported();

private:
    QString m_zoo;
};

void tst_PsdExporterLvglOmissionReport::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + u"/text_warp/arc.psd"_s))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("LVGL"));
}

void tst_PsdExporterLvglOmissionReport::omissionsAreReported_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QString>("attribute");
    QTest::addColumn<int>("layerType"); // QPsdAbstractLayerItem::Type of the layer

    using T = QPsdAbstractLayerItem;
    // text warp with a vertical distortion, whose geometry is not known: the
    // text stays a label (the measured warps: measuredWarpIsDrawn)
    QTest::newRow("text_warp/vdistort") << u"text_warp/vdistort.psd"_s << u"VDISTORT"_s << u"text warp"_s << int(T::Text);
    // bevel and emboss outside the layer's box or on its stroke: left out
    // (inner bevel, emboss and pillow emboss: tst_psdexporter_lvgl_bake_caps)
    QTest::newRow("bevel/stroke_emboss") << u"bevel/stroke_emboss.psd"_s << u"StrokeEmboss"_s << u"bevel and emboss effect"_s << int(T::Image);
    QTest::newRow("bevel/outer") << u"bevel/outer.psd"_s << u"OuterBevel"_s << u"bevel and emboss effect"_s << int(T::Image);
    // feathered vector mask on a shape: the shape stays, no mask image
    QTest::newRow("mask/vector_mask_feather") << u"mask/vector_mask_feather.psd"_s << u"Feathered Vector"_s
                                              << u"vector mask feather"_s << int(T::Shape);
}

void tst_PsdExporterLvglOmissionReport::omissionsAreReported()
{
    QFETCH(QString, file);
    QFETCH(QString, layer);
    QFETCH(QString, attribute);
    QFETCH(int, layerType);

    const QString psd = m_zoo + u'/' + file;
    QVERIFY2(QFileInfo::exists(psd), qPrintable(psd));

    // The layers as Photoshop stored them
    int imageLayers = 0;
    bool found = false;
    {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&guiModel);
        model.load(psd);
        QVERIFY(!model.size().isEmpty());
        std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
            for (int row = 0; row < model.rowCount(parent); ++row) {
                const QModelIndex index = model.index(row, 0, parent);
                const auto *item = model.layerItem(index);
                if (!item)
                    continue;
                if (item->type() == QPsdAbstractLayerItem::Image)
                    ++imageLayers;
                if (clean(item->name()) == layer && int(item->type()) == layerType)
                    found = true;
                walk(index);
            }
        };
        walk({});
    }
    QVERIFY2(found, qPrintable(u"layer \"%1\" of the expected type is not in %2"_s.arg(layer, file)));

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const auto r = LvglCapture::exportLvgl(psd, out.path() + u"/export"_s);
    QVERIFY2(r.ok, qPrintable(r.error));

    // (layer name, attribute) is in the report
    QStringList seen;
    bool reported = false;
    for (const auto &e : r.report) {
        seen << u"%1: %2"_s.arg(clean(e.layerName), e.attribute);
        if (clean(e.layerName) == layer && e.attribute == attribute)
            reported = true;
    }
    QVERIFY2(reported, qPrintable(u"\"%1\" / \"%2\" is not reported; report: %3"_s
                                      .arg(layer, attribute, seen.join(u"; "_s))));

    // No image stands in for the attribute
    QVERIFY2(r.images.size() <= imageLayers,
             qPrintable(u"%1 image files for %2 image layers: %3"_s
                            .arg(r.images.size()).arg(imageLayers).arg(r.images.join(u", "_s))));
    for (const QString &img : r.images) {
        const QString base = squash(QFileInfo(img).completeBaseName());
        QVERIFY2(!base.contains(u"baked"_s) && !base.contains(u"merged"_s), qPrintable(img));
        // a text or shape layer never gets an image under its name
        if (layerType != int(QPsdAbstractLayerItem::Image))
            QVERIFY2(base != squash(layer), qPrintable(img));
    }
}

// A warp measured against its Photoshop composite (psd-zoo text_warp/: bend 50,
// Arc also -50 and 30) is drawn through the warp itself when the export has
// the text's font file (main_screen_warp_mesh computes the glyphs' coverage at
// run time): nothing is left out, so nothing is reported. On the built-in
// Montserrat the glyphs are only placed along the warp: "text warp" stays
// reported. Either way the text is a label and no image is written for it.
void tst_PsdExporterLvglOmissionReport::measuredWarpIsDrawn_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<bool>("fontFiles");

    const struct { const char *file; const char *layer; } warps[] = {
        { "text_warp/arc.psd", "WarpArc" },
        { "text_warp/flag.psd", "WarpFlag" },
        { "text_warp/wave.psd", "WarpWave" },
        { "text_warp/shellupper.psd", "SHELLUPPER" },
        { "text_warp/twist.psd", "TWIST" },
        { "text_warp/negative.psd", "NEGATIVE" },
        { "text_warp/hdistort.psd", "DISTORT" },
    };
    for (const auto &w : warps) {
        for (const bool fontFiles : { true, false }) {
            QTest::addRow("%s%s", w.file, fontFiles ? "" : " (Montserrat)")
                << QString::fromLatin1(w.file) << QString::fromLatin1(w.layer) << fontFiles;
        }
    }
}

void tst_PsdExporterLvglOmissionReport::measuredWarpIsDrawn()
{
    QFETCH(QString, file);
    QFETCH(QString, layer);
    QFETCH(bool, fontFiles);

    const QString psd = m_zoo + u'/' + file;
    QVERIFY2(QFileInfo::exists(psd), qPrintable(psd));

    // QTPSD_LVGL_TTF_FONTS=0 keeps the export on the built-in Montserrat
    const QByteArray before = qgetenv("QTPSD_LVGL_TTF_FONTS");
    if (!fontFiles)
        qputenv("QTPSD_LVGL_TTF_FONTS", "0");
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const auto r = LvglCapture::exportLvgl(psd, out.path() + u"/export"_s);
    if (before.isNull())
        qunsetenv("QTPSD_LVGL_TTF_FONTS");
    else
        qputenv("QTPSD_LVGL_TTF_FONTS", before);
    QVERIFY2(r.ok, qPrintable(r.error));
    if (!fontFiles)
        QVERIFY2(r.fonts.isEmpty(), qPrintable(r.fonts.join(u", "_s)));

    bool reported = false;
    QStringList seen;
    for (const auto &e : r.report) {
        seen << u"%1: %2"_s.arg(clean(e.layerName), e.attribute);
        if (clean(e.layerName) == layer && e.attribute == u"text warp"_s)
            reported = true;
    }
    QFile code(out.path() + u"/export/main_screen.c"_s);
    QVERIFY(code.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString c = QString::fromUtf8(code.readAll());
    const bool meshed = c.contains(u"if (!main_screen_warp_mesh(obj_"_s);
    // The text is a label either way, with the glyph placement helper for a
    // host that cannot load the font file
    QVERIFY(c.contains(u"lv_label_create("_s));
    QVERIFY(c.contains(u"main_screen_warp_text(obj_"_s));
    // Only the background image layer has an image, none stands in for the text
    const QStringList unallowed = LvglCapture::unallowedImages(psd, r.images);
    QVERIFY2(unallowed.isEmpty(), qPrintable(unallowed.join(u", "_s)));
    for (const QString &img : r.images)
        QVERIFY2(squash(QFileInfo(img).completeBaseName()) != squash(layer), qPrintable(img));

    // Without the font's file on this host (fontconfig) the export is the
    // Montserrat one
    const bool drawn = !r.fonts.isEmpty();
    QCOMPARE(meshed, drawn);
    if (meshed) {
        // The mesh draws the whole line or leaves it to the helper: it asks
        // for memory before each step that allocates and reads the large
        // glyphs without TinyTTF's cache
        const qsizetype from = c.indexOf(u"static bool main_screen_warp_mesh_at("_s);
        const qsizetype to = c.indexOf(u"static bool main_screen_warp_mesh("_s);
        QVERIFY(from >= 0 && to > from);
        const QString mesh = c.mid(from, to - from);
        QVERIFY(mesh.contains(u"main_screen_warp_room("_s));
        QVERIFY(mesh.contains(u"lv_tiny_ttf_create_file_ex(path, size * scale, LV_FONT_KERNING_NORMAL, 0)"_s));
    }
    QVERIFY2(reported != drawn, qPrintable(u"fonts: %1; report: %2"_s.arg(r.fonts.join(u", "_s), seen.join(u"; "_s))));
}

// A measured warp whose line the mesh does not draw stays reported, with or
// without the font file: the export calls main_screen_warp_mesh only for a
// line it draws in full, as far as the export can know. The inputs are
// psd-zoo's text_warp/arc.psd with some bytes replaced by as many (read for
// the report and the generated code only, never scored):
// - Small Caps with lower-case letters are an lv_spangroup, which is not
//   warped at all;
// - a letter the font file has no glyph for makes the mesh leave the whole
//   line to main_screen_warp_text, which does not bend glyphs.
void tst_PsdExporterLvglOmissionReport::unmeshedWarpIsReported_data()
{
    QTest::addColumn<QByteArray>("from");
    QTest::addColumn<QByteArray>("to");
    QTest::addColumn<bool>("label"); // the text is an lv_label, else an lv_spangroup

    const auto utf16be = [](const QString &text) {
        QByteArray bytes;
        for (const QChar c : text) {
            bytes.append(char(c.unicode() >> 8));
            bytes.append(char(c.unicode() & 0xff));
        }
        return bytes;
    };
    QTest::newRow("small caps") << QByteArray("FontCaps 0") << QByteArray("FontCaps 1") << false;
    // U+4E00, which a Latin font file lacks
    QTest::newRow("letter the font lacks") << utf16be(u"Warped Arc"_s) << utf16be(u"Warped A\u4e00c"_s) << true;
}

void tst_PsdExporterLvglOmissionReport::unmeshedWarpIsReported()
{
    QFETCH(QByteArray, from);
    QFETCH(QByteArray, to);
    QFETCH(bool, label);
    QCOMPARE(from.size(), to.size());

    QFile source(m_zoo + u"/text_warp/arc.psd"_s);
    QVERIFY2(source.open(QIODevice::ReadOnly), qPrintable(source.fileName()));
    QByteArray bytes = source.readAll();
    QVERIFY2(bytes.contains(from), from.toHex().constData());
    bytes.replace(from, to);

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString psd = out.path() + u"/arc.psd"_s;
    QFile changed(psd);
    QVERIFY(changed.open(QIODevice::WriteOnly));
    QCOMPARE(changed.write(bytes), bytes.size());
    changed.close();

    const auto r = LvglCapture::exportLvgl(psd, out.path() + u"/export"_s);
    QVERIFY2(r.ok, qPrintable(r.error));
    // With the font file, this is the export whose plain twin calls the mesh
    // (measuredWarpIsDrawn, text_warp/arc.psd)
    if (r.fonts.isEmpty())
        qInfo("no font file of the text on this host: the export is the Montserrat one");

    bool reported = false;
    QStringList seen;
    for (const auto &e : r.report) {
        seen << u"%1: %2"_s.arg(clean(e.layerName), e.attribute);
        if (clean(e.layerName) == u"WarpArc"_s && e.attribute == u"text warp"_s)
            reported = true;
    }
    QVERIFY2(reported, qPrintable(u"fonts: %1; report: %2"_s.arg(r.fonts.join(u", "_s), seen.join(u"; "_s))));

    QFile code(out.path() + u"/export/main_screen.c"_s);
    QVERIFY(code.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString c = QString::fromUtf8(code.readAll());
    QVERIFY(!c.contains(u"main_screen_warp_mesh("_s));
    // The text stays text, and the label keeps the glyph placement
    QCOMPARE(c.contains(u"lv_label_create("_s), label);
    QCOMPARE(c.contains(u"lv_spangroup_create("_s), !label);
    QCOMPARE(c.contains(u"main_screen_warp_text(obj_"_s), label);
    for (const QString &img : r.images)
        QVERIFY2(squash(QFileInfo(img).completeBaseName()) != squash(u"WarpArc"_s), qPrintable(img));
}

QTEST_MAIN(tst_PsdExporterLvglOmissionReport)
#include "tst_psdexporter_lvgl_omission_report.moc"
