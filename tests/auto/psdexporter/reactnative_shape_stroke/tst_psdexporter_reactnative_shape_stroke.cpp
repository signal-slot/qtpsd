// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "reactnativereport.h"
#include "reactnativeguard.h"

#include <QtPsdGui/QPsdShapeLayerItem>

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QConicalGradient>
#include <QtGui/QPainterPath>
#include <QtGui/QPen>
#include <QtTest/QtTest>

#include <functional>

using namespace Qt::StringLiterals;

// Guard of the React Native export of vector shape strokes (vstk).
//
// zoo*: every psd-zoo shape layer with an enabled vector stroke (5 files;
// the document/frame_* files carry a vstk block without a stroke). The
// export is asserted and, with the capture toolchain, scored against the
// Photoshop Image Data of the file (the only ground truth); floors are the
// measured score minus 1.5.
//
// variant*: stroke attributes no psd-zoo file has (dashes, caps, joins,
// alignment with dashes, stroke opacity over the fill, an angle gradient).
// They are set on the shape of shape/vector_stroke.psd (a 140 px square at
// 30,30 filled #6496C8 with a centred 3 px red stroke) through
// QPsdShapeLayerItem::setPen()/setStrokeAlignment(). There is no Photoshop
// composite for them, so only the generated code is asserted (what is drawn
// with which react-native-svg attribute, what is reported) and that the
// capture toolchain renders it; nothing is scored.
//
// How the exporter draws a vector stroke:
// - a solid, opaque (or inside) miter stroke of a rectangle is the border of
//   a View grown by the part of the stroke outside the path;
// - everything else is the SVG stroke of the outline: strokeDasharray /
//   strokeDashoffset (Photoshop's dashes are multiples of the line width),
//   strokeLinecap, strokeLinejoin, strokeOpacity; an inside stroke is the
//   stroke of twice the width clipped to the path (ClipPath), an outside one
//   lies under the opaque fill or is masked by the path (Mask); a linear or
//   radial gradient is an SVG gradient, an angle gradient a Pattern of
//   wedges, a pattern an SVG Pattern of the tile;
// - a filled rectangle with a shadow stays a View (an Svg has no boxShadow)
//   and what its border lacks is reported; a diamond gradient stroke is
//   reported ("gradient stroke"). Nothing is rasterized.
class tst_ReactNativeShapeStroke : public QObject
{
    Q_OBJECT
private slots:
    void zoo_data();
    void zoo();
    void zooRender_data() { zoo_data(); }
    void zooRender();
    void variant_data();
    void variant();
    void variantRender_data() { variant_data(); }
    void variantRender();
};

static QString zooPath(const QString &file)
{
    return QStringLiteral(PSD_ZOO_DIR) + u'/' + file;
}

static QString readComponents(const QString &exportDir)
{
    QString all;
    QDirIterator it(exportDir + u"/components"_s, { u"*.tsx"_s }, QDir::Files);
    while (it.hasNext()) {
        QFile f(it.next());
        if (f.open(QIODevice::ReadOnly | QIODevice::Text))
            all += QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    }
    static const QRegularExpression space(u"\\s+"_s);
    return all.replace(space, u" "_s);
}

static QStringList imageFiles(const QString &exportDir)
{
    QStringList names;
    QDirIterator it(exportDir + u"/assets/images"_s, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        names.append(QFileInfo(it.next()).fileName());
    names.sort();
    return names;
}

// ---- psd-zoo files ---------------------------------------------------------

struct ZooRow {
    const char *file;
    QStringList fragments; // of the components, whitespace collapsed
    QStringList omissions; // the exact report
    int patternImages;     // pattern tiles written besides background.png
    double floor;
};

static const QList<ZooRow> &zooRows()
{
    static const QList<ZooRow> rows = {
        // Centred 3 px red stroke of a filled square: a View border; measured 100.00
        { "shape/vector_stroke.psd",
          { u"left: 28.5, top: 28.5, width: 143, height: 143, backgroundColor: '#6496C8', borderWidth: 3, borderColor: '#FF0000'"_s },
          {}, 0, 98.5 },
        // The same stroke without a fill; measured 100.00
        { "shape/no_fill.psd",
          { u"left: 28.5, top: 28.5, width: 143, height: 143, borderWidth: 3, borderColor: '#FF0000'"_s },
          {}, 0, 98.5 },
        // Centred 5 px linear gradient stroke; measured 100.00
        { "shape/stroke_gradient.psd",
          { u"<LinearGradient id=\"stroke2\" gradientUnits=\"userSpaceOnUse\" x1={0} y1={74} x2={148} y2={74}>"_s,
            u"fill=\"#E6E6E6\" stroke=\"url(#stroke2)\" strokeWidth={5} strokeMiterlimit={100} />"_s },
          {}, 0, 98.5 },
        // Centred 14 px perceptual linear gradient stroke; measured 100.00
        { "shape/stroke_gradient_perceptual.psd",
          { u"<LinearGradient id=\"stroke2\" gradientUnits=\"userSpaceOnUse\" x1={0} y1={78} x2={156} y2={78}>"_s,
            u"fill=\"#F5F5F5\" stroke=\"url(#stroke2)\" strokeWidth={14} strokeMiterlimit={100} />"_s },
          {}, 0, 98.5 },
        // Centred 20 px pattern stroke of an ellipse, the pattern rotated; measured 99.95
        { "shape/stroke_pattern_angle.psd",
          { u"<Pattern id=\"stroke2\" patternUnits=\"userSpaceOnUse\" width={8} height={8} patternTransform=\"matrix(0.7071 -0.7071 0.7071 0.7071 -19 -18)\">"_s,
            u"href={require('../assets/images/pattern_"_s,
            u"fill=\"#FFFFFF\" stroke=\"url(#stroke2)\" strokeWidth={20} strokeMiterlimit={100} />"_s },
          {}, 1, 98.4 },
    };
    return rows;
}

void tst_ReactNativeShapeStroke::zoo_data()
{
    QTest::addColumn<int>("row");
    for (int i = 0; i < zooRows().size(); ++i)
        QTest::newRow(zooRows().at(i).file) << i;
}

void tst_ReactNativeShapeStroke::zoo()
{
    QFETCH(int, row);
    const ZooRow &r = zooRows().at(row);
    const QString file = QString::fromLatin1(r.file);
    if (!QFileInfo::exists(zooPath(file)))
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
    model.load(zooPath(file));
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QTemporaryDir out;
    QVERIFY(out.isValid());
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    QVERIFY(plugin->exportTo(&model, out.path(), config));

    QCOMPARE(ReactNativeReport::reported(plugin), r.omissions.join(u'\n'));
    const QString tsx = readComponents(out.path());
    for (const QString &fragment : r.fragments)
        QVERIFY2(tsx.contains(fragment), qPrintable(u"missing: %1\nin: %2"_s.arg(fragment, tsx)));

    // The background layer's pixels and the pattern tiles are the only images
    const QStringList images = imageFiles(out.path());
    QCOMPARE(images.size(), 1 + r.patternImages);
    for (const QString &name : images)
        QVERIFY2(name == u"background.png"_s || name.startsWith(u"pattern_"_s), qPrintable(name));
}

void tst_ReactNativeShapeStroke::zooRender()
{
    QFETCH(int, row);
    const ZooRow &r = zooRows().at(row);
    const QString file = QString::fromLatin1(r.file);
    if (!QFileInfo::exists(zooPath(file)))
        QSKIP("psd-zoo submodule is not checked out");
    ReactNativeGuard::render(file, r.floor);
}

// ---- variants of shape/vector_stroke.psd -----------------------------------

struct Variant {
    const char *name;
    std::function<void(QPsdShapeLayerItem *)> change;
    QStringList fragments; // the components must contain these
    QStringList absent;    // and none of these
    QStringList omissions; // the exact report
    // Pixels of the capture that tell the stroke is where the code puts it
    // (not a comparison with Photoshop): x, y, colour
    struct Probe { int x; int y; QRgb color; };
    QList<Probe> probes;
};

static QPen strokePen(const QPsdShapeLayerItem *shape)
{
    return shape->pen();
}

// The drop shadow of effect/drop_shadow.psd on the shape
static void addDropShadow(QPsdShapeLayerItem *shape)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zooPath(u"effect/drop_shadow.psd"_s));
    QVariant fx;
    QByteArray key;
    for (int i = 0; i < model.rowCount({}); ++i) {
        const auto info = model.layerItem(model.index(i, 0, {}))->record().additionalLayerInformation();
        for (const char *k : { "lmfx", "lfx2" }) {
            if (info.contains(k)) {
                fx = info.value(k);
                key = k;
            }
        }
    }
    QVERIFY(fx.isValid());
    QPsdLayerRecord record = shape->record();
    auto info = record.additionalLayerInformation();
    info.insert(key, fx);
    record.setAdditionalLayerInformation(info);
    shape->setRecord(record);
}

static const QList<Variant> &variants()
{
    using Shape = QPsdShapeLayerItem;
    static const QString square = u"d=\"M 3 3 L 143 3 L 143 143 L 3 143 L 3 3 Z\""_s;
    static const QList<Variant> rows = {
        // Control: the stroke as it is in the file is a View border
        { "solid", [](Shape *) {},
          { u"backgroundColor: '#6496C8', borderWidth: 3, borderColor: '#FF0000'"_s },
          { u"<Svg"_s }, {} },
        // Dashes are multiples of the line width: 4 2 at 3 px is 12 6
        { "dashed", [](Shape *s) {
              QPen pen = strokePen(s);
              pen.setDashPattern({ 4, 2 });
              s->setPen(pen);
          },
          { u"<Svg width={146} height={146}"_s, square,
            u"fill=\"#6496C8\" stroke=\"#FF0000\" strokeWidth={3} strokeMiterlimit={100} strokeDasharray=\"12 6\" />"_s },
          { u"borderWidth"_s, u"strokeLinecap"_s, u"strokeLinejoin"_s }, {},
          // a dash and a gap on the top edge, the fill inside
          { { 36, 30, 0xffff0000 }, { 46, 30, 0xff6496c8 }, { 46, 28, 0xffffffff }, { 100, 100, 0xff6496c8 } } },
        { "dashed, round cap, offset", [](Shape *s) {
              QPen pen = strokePen(s);
              pen.setDashPattern({ 1, 2 });
              pen.setDashOffset(1);
              pen.setCapStyle(Qt::RoundCap);
              s->setPen(pen);
          },
          { u"stroke=\"#FF0000\" strokeWidth={3} strokeMiterlimit={100} strokeDashoffset={3} strokeLinecap=\"round\" strokeDasharray=\"3 6\" />"_s },
          { u"borderWidth"_s }, {} },
        { "dashed, square cap", [](Shape *s) {
              QPen pen = strokePen(s);
              pen.setDashPattern({ 2, 4 });
              pen.setCapStyle(Qt::SquareCap);
              s->setPen(pen);
          },
          { u"strokeWidth={3} strokeMiterlimit={100} strokeLinecap=\"square\" strokeDasharray=\"6 12\" />"_s },
          { u"borderWidth"_s }, {} },
        // A rectangle's round or bevel join is no View border
        { "round join", [](Shape *s) {
              QPen pen = strokePen(s);
              pen.setJoinStyle(Qt::RoundJoin);
              s->setPen(pen);
          },
          { square, u"fill=\"#6496C8\" stroke=\"#FF0000\" strokeWidth={3} strokeLinejoin=\"round\" />"_s },
          { u"borderWidth"_s, u"strokeDasharray"_s }, {} },
        { "bevel join", [](Shape *s) {
              QPen pen = strokePen(s);
              pen.setJoinStyle(Qt::BevelJoin);
              s->setPen(pen);
          },
          { u"fill=\"#6496C8\" stroke=\"#FF0000\" strokeWidth={3} strokeLinejoin=\"bevel\" />"_s },
          { u"borderWidth"_s }, {} },
        // Inside: twice the width clipped to the path, the dashes unchanged
        { "dashed inside", [](Shape *s) {
              QPen pen = strokePen(s);
              pen.setDashPattern({ 4, 2 });
              s->setPen(pen);
              s->setStrokeAlignment(Shape::StrokeInside);
          },
          { u"<ClipPath id=\"strokeClip2\"> <Path "_s + square + u" /> </ClipPath>"_s,
            u"fill=\"#6496C8\" /> <Path "_s + square,
            u"fill=\"none\" stroke=\"#FF0000\" strokeWidth={6} strokeMiterlimit={100} strokeDasharray=\"12 6\" clipPath=\"url(#strokeClip2)\" />"_s },
          { u"borderWidth"_s, u"<Mask"_s }, {},
          // the dash lies inside the path only
          { { 36, 31, 0xffff0000 }, { 36, 28, 0xffffffff }, { 46, 31, 0xff6496c8 }, { 31, 100, 0xffff0000 },
            { 28, 100, 0xffffffff } } },
        // Outside over an opaque fill: twice the width under the fill
        { "dashed outside", [](Shape *s) {
              QPen pen = strokePen(s);
              pen.setDashPattern({ 4, 2 });
              s->setPen(pen);
              s->setStrokeAlignment(Shape::StrokeOutside);
          },
          { u"fill=\"none\" stroke=\"#FF0000\" strokeWidth={6} strokeMiterlimit={100} strokeDasharray=\"12 6\" /> <Path "_s + square + u" fill=\"#6496C8\" />"_s },
          { u"borderWidth"_s, u"<Mask"_s, u"<ClipPath"_s }, {} },
        // Outside without a fill: the path's interior is masked out
        { "dashed outside, no fill", [](Shape *s) {
              QPen pen = strokePen(s);
              pen.setDashPattern({ 4, 2 });
              s->setPen(pen);
              s->setBrush(Qt::NoBrush);
              s->setStrokeAlignment(Shape::StrokeOutside);
          },
          { u"<Mask id=\"strokeMask2\" maskUnits=\"userSpaceOnUse\" x={0} y={0} width={146} height={146}>"_s,
            u"fill=\"none\" stroke=\"#FF0000\" strokeWidth={6} strokeMiterlimit={100} strokeDasharray=\"12 6\" mask=\"url(#strokeMask2)\" />"_s },
          { u"borderWidth"_s, u"<ClipPath"_s }, {},
          // all four sides are drawn (the mask covers the whole Svg), the
          // dashes run clockwise from the top left corner, nothing inside
          { { 36, 28, 0xffff0000 }, { 46, 28, 0xffffffff }, { 171, 40, 0xffff0000 },
            { 156, 171, 0xffff0000 }, { 28, 100, 0xffff0000 }, { 100, 100, 0xffffffff }, { 32, 32, 0xffffffff } } },
        // A translucent stroke outside the fill must not show the fill below
        // it, as a View's background below its border would
        { "half opacity, centre", [](Shape *s) {
              QPen pen = strokePen(s);
              QColor c = pen.color();
              c.setAlphaF(0.5);
              pen.setColor(c);
              s->setPen(pen);
          },
          { square, u"fill=\"#6496C8\" stroke=\"#FF0000\" strokeWidth={3} strokeOpacity={0.5} strokeMiterlimit={100} />"_s },
          { u"borderWidth"_s }, {} },
        { "half opacity, outside", [](Shape *s) {
              QPen pen = strokePen(s);
              QColor c = pen.color();
              c.setAlphaF(0.5);
              pen.setColor(c);
              s->setPen(pen);
              s->setStrokeAlignment(Shape::StrokeOutside);
          },
          { u"fill=\"none\" stroke=\"#FF0000\" strokeWidth={6} strokeOpacity={0.5} strokeMiterlimit={100} /> <Path "_s + square + u" fill=\"#6496C8\" />"_s },
          { u"borderWidth"_s }, {},
          // half red over white outside the path, the fill untouched inside
          { { 28, 100, 0xffff7f7f }, { 36, 28, 0xffff7f7f }, { 31, 100, 0xff6496c8 }, { 36, 31, 0xff6496c8 } } },
        // ... while an inside one lies over the fill: the View border
        { "half opacity, inside", [](Shape *s) {
              QPen pen = strokePen(s);
              QColor c = pen.color();
              c.setAlphaF(0.5);
              pen.setColor(c);
              s->setPen(pen);
              s->setStrokeAlignment(Shape::StrokeInside);
          },
          { u"left: 30, top: 30, width: 140, height: 140, backgroundColor: '#6496C8', borderWidth: 3, borderColor: 'rgba(255, 0, 0, 0.50)'"_s },
          { u"<Svg"_s }, {} },
        // An angle gradient: a Pattern of wedges around the centre, swept
        // clockwise from the angle (Qt's conical gradient runs the other way)
        { "angle gradient", [](Shape *s) {
              QConicalGradient g(QPointF(71.5, 71.5), 90);
              g.setStops({ { 0.0, QColor(Qt::blue) }, { 1.0, QColor(Qt::yellow) } });
              QPen pen = strokePen(s);
              pen.setWidthF(10);
              pen.setBrush(QBrush(g));
              s->setPen(pen);
          },
          { u"<Pattern id=\"stroke2\" patternUnits=\"userSpaceOnUse\""_s,
            u"stroke=\"url(#stroke2)\" strokeWidth={10} strokeMiterlimit={100} />"_s,
            // the first wedge (drawn last) starts at the angle (straight up)
            // in the colour of Qt's last stop
            u"<Path d=\"M72 72 L72 -108.3057 L75.1468 -108.2782 Z\" fill=\"#FFFF00\" /> </Pattern>"_s, u"fill=\"#0000FF\" />"_s },
          { u"borderWidth"_s, u"LinearGradient"_s, u"RadialGradient"_s }, {} },
        // Stripes: hard steps stay hard (two wedges of one colour each)
        { "angle gradient, stripes", [](Shape *s) {
              QConicalGradient g(QPointF(71.5, 71.5), 0);
              g.setStops({ { 0.0, QColor(Qt::blue) }, { 0.25 - 1e-5, QColor(Qt::blue) },
                           { 0.25 + 1e-5, QColor(Qt::yellow) }, { 1.0, QColor(Qt::yellow) } });
              QPen pen = strokePen(s);
              pen.setWidthF(10);
              pen.setBrush(QBrush(g));
              pen.setDashPattern({ 2, 1 });
              s->setPen(pen);
              s->setStrokeAlignment(Shape::StrokeInside);
          },
          { u"<Pattern id=\"stroke2\" patternUnits=\"userSpaceOnUse\""_s,
            // blue from the angle (to the right) a quarter turn counter-clockwise
            // (reaching 45 degrees back below the yellow wedge drawn over it)
            u"<Path d=\"M72 72 L-55.4954 -55.4954 L72 -108.3057 L199.4954 -55.4954 L252.3057 72 Z\" fill=\"#0000FF\" />"_s,
            u"L72 -108.3057 Z\" fill=\"#FFFF00\" /> </Pattern>"_s,
            u"stroke=\"url(#stroke2)\" strokeWidth={20} strokeMiterlimit={100} strokeDasharray=\"20 10\" clipPath=\"url(#strokeClip2)\" />"_s },
          { u"borderWidth"_s, u"fill=\"#FEFE01\""_s }, {} },
        // A diamond gradient stroke is pixels in QPsdShapeLayerItem: the
        // shape and its fill stay, the stroke is reported
        { "diamond gradient", [](Shape *s) {
              QImage texture(8, 8, QImage::Format_ARGB32);
              texture.fill(Qt::green);
              QPen pen = strokePen(s);
              pen.setBrush(QBrush(texture));
              s->setPen(pen);
          },
          { u"left: 30, top: 30, width: 140, height: 140, backgroundColor: '#6496C8', }"_s },
          { u"borderWidth"_s, u"stroke="_s }, { u"layer 'Stroked': gradient stroke"_s } },
        // A filled View with a shadow stays a View: its border has no dashes
        { "dashed with drop shadow", [](Shape *s) {
              addDropShadow(s);
              QPen pen = strokePen(s);
              pen.setDashPattern({ 4, 2 });
              s->setPen(pen);
          },
          { u"borderWidth: 3, borderColor: '#FF0000'"_s, u"boxShadow:"_s },
          { u"<Svg"_s }, { u"layer 'Stroked': dash pattern"_s } },
    };
    return rows;
}

void tst_ReactNativeShapeStroke::variant_data()
{
    QTest::addColumn<int>("row");
    for (int i = 0; i < variants().size(); ++i)
        QTest::newRow(variants().at(i).name) << i;
}

// Loads shape/vector_stroke.psd into model and applies the variant's change
static void loadVariant(QPsdExporterTreeItemModel *model, const Variant &v, QString *layerName)
{
    model->load(zooPath(u"shape/vector_stroke.psd"_s));
    QPsdShapeLayerItem *shape = nullptr;
    for (int i = 0; i < model->rowCount({}); ++i) {
        const auto *item = model->layerItem(model->index(i, 0, {}));
        if (item && item->type() == QPsdAbstractLayerItem::Shape)
            shape = const_cast<QPsdShapeLayerItem *>(static_cast<const QPsdShapeLayerItem *>(item));
    }
    QVERIFY(shape);
    QCOMPARE(shape->pen().widthF(), 3.0);
    QCOMPARE(shape->strokeAlignment(), QPsdShapeLayerItem::StrokeCenter);
    *layerName = shape->name();
    v.change(shape);
}

void tst_ReactNativeShapeStroke::variant()
{
    QFETCH(int, row);
    const Variant &v = variants().at(row);
    if (!QFileInfo::exists(zooPath(u"shape/vector_stroke.psd"_s)))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    QString layerName;
    loadVariant(&model, v, &layerName);
    if (QTest::currentTestFailed())
        return;

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QTemporaryDir out;
    QVERIFY(out.isValid());
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    QVERIFY(plugin->exportTo(&model, out.path(), config));

    // Exactly the expected omissions, in the report and in the report file
    QStringList omissions = v.omissions;
    for (QString &o : omissions)
        o.replace(u"'Stroked'"_s, u"'%1'"_s.arg(layerName));
    const QString reported = ReactNativeReport::reported(plugin);
    QCOMPARE(reported, omissions.join(u'\n'));
    const QString reportFile = ReactNativeReport::reportFile(out.path());
    QCOMPARE(reportFile.isNull(), reported.isEmpty());
    QCOMPARE(reportFile, reported);

    const QString tsx = readComponents(out.path());
    if (qEnvironmentVariableIntValue("QTPSD_REACTNATIVE_REPORT"))
        qInfo().noquote() << v.name << tsx;
    for (const QString &fragment : v.fragments)
        QVERIFY2(tsx.contains(fragment), qPrintable(u"missing: %1\nin: %2"_s.arg(fragment, tsx)));
    for (const QString &fragment : v.absent)
        QVERIFY2(!tsx.contains(fragment), qPrintable(u"unexpected: %1\nin: %2"_s.arg(fragment, tsx)));

    // Never an image for the stroke: only the background layer's pixels
    QCOMPARE(imageFiles(out.path()), QStringList { u"background.png"_s });
    QCOMPARE(ReactNativeReport::compositeRasters(out.path()), QStringList());
}

// The generated code of every variant is valid and renders: the capture
// works and, where a stroke is drawn, the capture differs from the shape
// without its stroke. No score: there is no Photoshop composite of a variant.
void tst_ReactNativeShapeStroke::variantRender()
{
    QFETCH(int, row);
    const Variant &v = variants().at(row);
    QString reason;
    if (!ReactNativeCapture::toolchainAvailable(&reason))
        QSKIP(qPrintable(reason));
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const auto capture = [&](const Variant &variant, const QString &name) {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&guiModel);
        QString layerName;
        loadVariant(&model, variant, &layerName);
        QPsdExporterPlugin::ExportConfig config;
        config.targetSize = model.size();
        const QString dir = out.filePath(name);
        if (!QDir().mkpath(dir) || !QPsdExporterPlugin::plugin("ReactNative")->exportTo(&model, dir, config))
            return QImage();
        const QString png = dir + u"/capture.png"_s;
        QString script = qEnvironmentVariable("QTPSD_REACTNATIVE_CAPTURE_SCRIPT");
        if (script.isEmpty())
            script = QStringLiteral(REACTNATIVE_CAPTURE_SCRIPT);
        QProcess process;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        if (!env.contains(u"TMPDIR"_s))
            env.insert(u"TMPDIR"_s, out.path());
        process.setProcessEnvironment(env);
        process.setProcessChannelMode(QProcess::MergedChannels);
        process.start(QStandardPaths::findExecutable(u"bash"_s), { script, dir, png });
        if (!process.waitForFinished(600000) || process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
            qWarning().noquote() << process.readAll().right(4000);
            return QImage();
        }
        if (const QString keep = qEnvironmentVariable("QTPSD_REACTNATIVE_KEEP"); !keep.isEmpty()) {
            QDir().mkpath(keep);
            QFile::copy(png, keep + u'/' + QString(name).replace(u' ', u'_').remove(u',') + u".png"_s);
        }
        return QImage(png);
    };

    const QImage drawn = capture(v, QString::fromLatin1(v.name));
    QVERIFY2(!drawn.isNull(), "the capture failed");
    QCOMPARE(drawn.size(), QSize(200, 200));

    const Variant noStroke = { "no stroke", [&](QPsdShapeLayerItem *s) {
                                  v.change(s);
                                  s->setPen(Qt::NoPen);
                              }, {}, {}, {} };
    const QImage plain = capture(noStroke, u"no stroke"_s);
    QVERIFY2(!plain.isNull(), "the capture without the stroke failed");
    const bool strokeDrawn = !v.fragments.isEmpty() && !v.omissions.contains(u"layer 'Stroked': gradient stroke"_s);
    QCOMPARE(drawn != plain, strokeDrawn);
    for (const auto &probe : v.probes) {
        const QRgb pixel = drawn.pixel(probe.x, probe.y);
        QVERIFY2(pixel == probe.color, qPrintable(u"pixel %1,%2 is %3, expected %4"_s.arg(probe.x).arg(probe.y)
                                                      .arg(pixel, 8, 16, QLatin1Char('0')).arg(probe.color, 8, 16, QLatin1Char('0'))));
    }
}

QTEST_MAIN(tst_ReactNativeShapeStroke)
#include "tst_psdexporter_reactnative_shape_stroke.moc"
