// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "reactnativereport.h"
#include "reactnativeguard.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guard of the React Native export of the Stroke layer effect (FrFX).
//
// The rows are every psd-zoo layer with an enabled stroke effect (10 layers
// in 10 files; the other files with an FrFX block have it disabled):
// - a pixel layer with a one-colour stroke is a View border around the layer
//   box, grown by the part of the stroke outside the pixels (all of it
//   outside, half of it centred, nothing inside), coloured with the stroke
//   colour times its opacity;
// - a shape layer without a vector stroke draws the effect as the SVG stroke
//   of its outline, twice the effect size wide: an outside stroke under the
//   opaque fill, an inside one clipped to the path (ClipPath strokeClip<id>),
//   a centred one as is; a gradient effect is an SVG LinearGradient, a
//   pattern effect an SVG Pattern of the pattern tile (stroke="url(#stroke<id>)");
// - a gradient (linear, radial, reflected) or pattern stroke of a pixel
//   layer whose pixels fill its rect is an Svg above the Image that strokes
//   the rect at the middle of the band with the SVG paint (round joins: the
//   outer corners of Photoshop's distance band);
// - what React Native cannot draw (another blend mode than Normal, angle and
//   diamond gradients, several strokes, a gradient stroke around pixels that
//   do not fill their rect, the stroke of a text layer) is left out and
//   reported as "layer '<name>': stroke effect", never rasterized.
//
// structure() needs no toolchain: it asserts the export (fragments of the
// components, the exact omission report, no composite raster). render()
// scores the capture of scripts/reactnative2png.sh against the Photoshop
// Image Data of the file (the only ground truth) with the metric of
// tst_psdexporter_similarity and QSKIPs without the toolchain of
// tools/reactnative_capture. Floors are the measured score minus 1.5.
// QTPSD_REACTNATIVE_REPORT=1 prints the scores instead of asserting the floors.
class tst_ReactNativeStrokeEffect : public QObject
{
    Q_OBJECT
private slots:
    void coverage();
    void structure_data() { addRows(); }
    void structure();
    void render_data() { addRows(); }
    void render();

private:
    static void addRows();
};

struct StrokeRow {
    const char *file;
    // Fragments the components must contain, whitespace collapsed to one space
    QStringList fragments;
    // The SVG stroke path must come before the fill path (outside stroke
    // under the opaque fill)
    bool strokeBelowFill;
    // The exact omission report, one "layer '<name>': <attribute>" per line
    QStringList omissions;
    double floor;
    // The SVG stroke is the band of a pixel layer (an Svg above the Image),
    // not the outline of a shape with a fill
    bool pixelSvg = false;
};

static const QList<StrokeRow> &strokeRows()
{
    static const QList<StrokeRow> rows = {
        // Pixel layers: a View border
        { "effect/stroke_inside.psd", // Inside 5 px, red; measured 100.00
          { u"left: 30, top: 30, width: 140, height: 140, borderWidth: 5, borderColor: '#FF0000'"_s },
          false, {}, 98.5 },
        { "effect/stroke_center.psd", // Center 5 px on a full-canvas layer; measured 100.00
          { u"left: -2.5, top: -2.5, width: 205, height: 205, borderWidth: 5, borderColor: '#008000'"_s },
          false, {}, 98.5 },
        { "effect/stroke_outside.psd", // Outside 4 px, black; measured 100.00
          { u"left: 36, top: 36, width: 128, height: 128, borderWidth: 4, borderColor: '#000000'"_s },
          false, {}, 98.5 },
        { "effect/stroke_effect.psd", // Outside 3 px, red; measured 100.00
          { u"left: 47, top: 47, width: 206, height: 106, borderWidth: 3, borderColor: '#FF0000'"_s },
          false, {}, 98.5 },
        { "effect/multiple_effects.psd", // Outside 2 px, yellow, with a shadow; measured 27.91
          { u"left: 48, top: 48, width: 204, height: 104, borderWidth: 2, borderColor: '#FFFF00'"_s },
          false, { u"layer 'MultiEffect': color overlay effect"_s }, 26.4 },
        { "bevel/stroke_emboss.psd", // Outside 8 px on a full-canvas layer; measured 100.00
          { u"left: -8, top: -8, width: 216, height: 216, borderWidth: 8, borderColor: '#C89632'"_s },
          false, { u"layer 'StrokeEmboss': bevel and emboss effect"_s }, 98.5 },
        // A gradient stroke of a pixel layer: an Svg grown by the 5 px outside
        // band stroking the 200x200 rect 2.5 px out. Photoshop's band lies
        // outside the canvas, so the score does not see it; measured 100.00
        { "effect/stroke_gradient.psd",
          { u"<LinearGradient id=\"stroke"_s,
            u"d=\"M -2.5 -2.5 L 202.5 -2.5 L 202.5 202.5 L -2.5 202.5 L -2.5 -2.5 Z\" fill=\"none\" stroke=\"url(#stroke2)\" strokeWidth={5} strokeLinejoin=\"round\""_s },
          false, {}, 98.5, true },
        // Shape layers: the SVG stroke of the outline
        { "effect/stroke_gradient_smooth.psd", // Outside 12 px linear gradient, ellipse; measured 100.00
          { u"<LinearGradient id=\"stroke"_s,
            u"fill=\"none\" stroke=\"url(#stroke"_s,
            u"strokeWidth={24} strokeLinejoin=\"round\" />"_s },
          true, {}, 98.5 },
        { "effect/stroke_gradient_stripes.psd", // Inside 16 px linear gradient, rectangle; measured 100.00
          { u"<LinearGradient id=\"stroke"_s,
            u"<ClipPath id=\"strokeClip"_s,
            u"fill=\"none\" stroke=\"url(#stroke"_s,
            u"strokeWidth={32} strokeLinejoin=\"round\" clipPath=\"url(#strokeClip"_s },
          false, {}, 98.5 },
        { "effect/stroke_pattern_angle.psd", // Outside 16 px rotated pattern, ellipse; measured 99.97
          { u"<Pattern id=\"stroke"_s,
            u"href={require('../assets/images/pattern_"_s,
            u"fill=\"none\" stroke=\"url(#stroke"_s,
            u"strokeWidth={32} strokeLinejoin=\"round\" />"_s },
          true, {}, 98.4 },
    };
    return rows;
}

void tst_ReactNativeStrokeEffect::addRows()
{
    QTest::addColumn<int>("row");
    for (int i = 0; i < strokeRows().size(); ++i)
        QTest::newRow(strokeRows().at(i).file) << i;
}

static QString readComponents(const QString &exportDir)
{
    QString all;
    QDirIterator it(exportDir + u"/components"_s, { u"*.tsx"_s }, QDir::Files);
    while (it.hasNext()) {
        QFile f(it.next());
        if (f.open(QIODevice::ReadOnly | QIODevice::Text))
            all += QString::fromUtf8(f.readAll());
    }
    return all;
}

// The listed files exist in this psd-zoo checkout
void tst_ReactNativeStrokeEffect::coverage()
{
    const QString zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(zoo + u"/effect"_s))
        QSKIP("psd-zoo submodule is not checked out");
    for (const StrokeRow &r : strokeRows())
        QVERIFY2(QFileInfo::exists(zoo + u'/' + QString::fromLatin1(r.file)), r.file);
}

void tst_ReactNativeStrokeEffect::structure()
{
    QFETCH(int, row);
    const StrokeRow &r = strokeRows().at(row);
    const QString file = QString::fromLatin1(r.file);

    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR) + u'/' + file))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    // Export succeeds, the report file matches the report, no composite raster
    ReactNativeGuard::structure(file);
    if (QTest::currentTestFailed())
        return;

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(QStringLiteral(PSD_ZOO_DIR) + u'/' + file);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QTemporaryDir out;
    QVERIFY(out.isValid());
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    QVERIFY(plugin->exportTo(&model, out.path(), config));

    // Exactly the expected omissions: a drawn stroke is never reported
    const QString reported = ReactNativeReport::reported(plugin);
    QCOMPARE(reported, r.omissions.join(u'\n'));

    static const QRegularExpression space(u"\\s+"_s);
    const QString tsx = readComponents(out.path()).replace(space, u" "_s);
    QVERIFY2(!tsx.isEmpty(), "no components/*.tsx written");
    for (const QString &fragment : r.fragments)
        QVERIFY2(tsx.contains(fragment), qPrintable(u"missing: "_s + fragment));

    const bool svg = tsx.contains(u"stroke=\"url(#stroke"_s);
    if (svg && !r.pixelSvg) {
        // A shape draws its stroke effect as SVG geometry, never as a border
        QVERIFY(!tsx.contains(u"borderWidth:"_s));
        const qsizetype stroke = tsx.indexOf(u"stroke=\"url(#stroke"_s);
        const qsizetype fill = tsx.indexOf(u"fill=\"#"_s);
        QVERIFY(fill >= 0);
        QCOMPARE(stroke < fill, r.strokeBelowFill);
        if (r.strokeBelowFill)
            QVERIFY2(!tsx.contains(u"strokeMask"_s) && !tsx.contains(u"strokeClip"_s),
                     "an outside stroke under the opaque fill needs no mask");
    }
    if (r.fragments.isEmpty()) {
        // Left out: no border and no SVG stroke drawn instead
        QVERIFY(!tsx.contains(u"borderWidth:"_s));
        QVERIFY(!svg);
    }

    // Only the layers' own pixels and pattern tiles are images: one PNG per
    // image layer (the shapes write none) plus the pattern tiles
    int layerImages = 0;
    QDirIterator images(out.filePath(u"assets/images"_s), QDir::Files);
    while (images.hasNext()) {
        const QString name = QFileInfo(images.next()).fileName();
        if (!name.startsWith(u"pattern_"_s))
            ++layerImages;
    }
    int imageLayers = 0;
    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int i = 0; i < model.rowCount(parent); ++i) {
            const QModelIndex index = model.index(i, 0, parent);
            const auto *item = model.layerItem(index);
            if (!item)
                continue;
            if (item->type() == QPsdAbstractLayerItem::Folder)
                walk(index);
            else if (item->type() == QPsdAbstractLayerItem::Image)
                ++imageLayers;
        }
    };
    walk({});
    QVERIFY2(layerImages <= imageLayers,
             qPrintable(u"%1 images for %2 image layers"_s.arg(layerImages).arg(imageLayers)));
}

void tst_ReactNativeStrokeEffect::render()
{
    QFETCH(int, row);
    const StrokeRow &r = strokeRows().at(row);
    const QString file = QString::fromLatin1(r.file);
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR) + u'/' + file))
        QSKIP("psd-zoo submodule is not checked out");
    ReactNativeGuard::render(file, r.floor);
}

QTEST_MAIN(tst_ReactNativeStrokeEffect)
#include "tst_psdexporter_reactnative_stroke_effect.moc"
