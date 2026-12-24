// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef POLICYFIXTURES_H
#define POLICYFIXTURES_H

// Small PSDs for the exporter tests of the no-rasterization policy
// (owner, 2026-12-23): each one carries a feature that some export targets
// cannot express natively, next to an ordinary pixel layer. The files are
// written with QPsdWriter (src/psdwriter) from layer records built here; no
// third-party PSD file or output is used.
//
// These files are NOT Photoshop-authored and are NO ground truth:
// - The merged image (Image Data section) of every layered fixture is a
//   plain white placeholder, not a composite of its layers.
// - The pixel cache of the shape and text layers (the layer channels
//   Photoshop fills with its own rendering) is left fully transparent, so
//   that nothing in these files can be mistaken for a Photoshop rendering.
//   The shapes and the text are defined by their vector / text data only.
// Never compare an export against anything in these files; use them only to
// check what an exporter keeps, reports and writes.
//
// Every document is 200 x 200 px, RGB, 8 bit, 3 channels, raw (uncompressed)
// channel data. Records are listed bottom-most first; every layered fixture
// has the ordinary pixel layer PixelLayerName at the bottom.
//
// Fixtures, file names and layer names (bottom to top):
//
//  (1) GradientShape   policy_gradient_diamond.psd / policy_gradient_angle.psd
//      "Policy Pixel"           pixel layer
//      "Policy Gradient Shape"  shape layer: gradient fill (GdFl, Type Dmnd
//                               or Angl, black to white) clipped by a vector
//                               mask (vmsk) rectangle 40,40 - 160,160
//  (2) EffectsShape    policy_effects_shape.psd
//      "Policy Pixel"           pixel layer
//      "Policy Effects Shape"   shape layer: solid fill (SoCo) + vector mask
//                               (vmsk) rectangle 50,50 - 150,150; lfx2 with an
//                               outer glow (OrGl, yellow, 10 px) and a stroke
//                               (FrFX, outside, 4 px, red)
//  (3) MultiplyBlend   policy_multiply.psd
//      "Policy Pixel"           pixel layer
//      "Policy Multiply"        pixel layer, blend mode Multiply, orange,
//                               rect 50,50 - 150,150, over "Policy Pixel"
//  (4) Dissolve        policy_dissolve.psd
//      "Policy Pixel"           pixel layer
//      "Policy Dissolve"        pixel layer, blend mode Dissolve, opacity 128
//                               (50 %: at 100 % with opaque pixels Dissolve
//                               shows no difference), rect 50,50 - 150,150
//  (5) TextStroke      policy_text_stroke.psd
//      "Policy Pixel"           pixel layer
//      "Policy Stroked Text"    text layer (TySh, text "Policy", font
//                               "ArialMT" 24 pt, blue, origin 40,100) with a
//                               stroke effect (lfx2 FrFX, outside, 2 px, red)
//  (6) Adjustment      policy_levels.psd
//      "Policy Pixel"           pixel layer
//      "Policy Levels"          Levels adjustment layer (levl; RGB input
//                               20..235, gamma 1.00), empty layer rect
//      QPsdWriter writes it like every other additional layer information
//      block (levl is serialized by the levl plugin), so it is available.
//  (7) NoLayers        policy_no_layers.psd
//      no layer at all: the merged image is the whole document (white with a
//      red square 50,50 - 150,150). This is the one fixture without the
//      ordinary pixel layer: a document without layers cannot have one.
//
// Common pixel layer: "Policy Pixel", the whole canvas, opaque
// rgb(90, 160, 230). Fixed layer ids (lyid): PixelLayerId (1) for it and
// FeatureLayerId (2) for the feature layer.
//
// What QPsdWriter cannot write: nothing the fixtures above need. QPsdWriter
// does not encode ZIP-compressed channels (only raw and RLE), so the
// fixtures use raw channel data. It has no API to render layer pixels or the
// merged composite itself: that is why the caches are transparent and the
// merged image is a placeholder (see above). No feature was faked.
//
// Format notes:
// - The shape layers are fill layers (GdFl / SoCo) with a vector mask (vmsk),
//   without vscg / vstk (the form of shape layers before Photoshop CS6);
//   qtpsd reads them as QPsdShapeLayerItem. They have no vector stroke (vstk).
// - QPsdLayerRecord has no setter for the order of its additional layer
//   information keys, so QPsdWriter writes them in hash order.
// - The text layer names the font "ArialMT"; where it is not installed, the
//   font mapper falls back to another face (a warning, not a failure).
// - The levl block has the 632-byte layout qtpsd's levl plugin reads.
//
// Usage:
//     QTemporaryDir dir;
//     const QString path = PolicyFixtures::writeEffectsShape(dir.path());
//     // empty path: writing failed (see the optional error argument)
//     const auto all = PolicyFixtures::writeAll(dir.path()); // id -> path

#include <QtPsdCore/qpsdblend.h>
#include <QtPsdCore/QPsdChannelImageData>
#include <QtPsdCore/QPsdChannelInfo>
#include <QtPsdCore/QPsdColorModeData>
#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdImageResources>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdLayerInfo>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdTypeToolObjectSetting>
#include <QtPsdCore/QPsdUnitFloat>
#include <QtPsdCore/QPsdVectorStrokeData>
#include <QtPsdWriter/QPsdWriter>

#include <QtCore/QBuffer>
#include <QtCore/QCborArray>
#include <QtCore/QCborMap>
#include <QtGui/QColor>
#include <QtCore/QDir>
#include <QtCore/QMap>
#include <QtCore/QRect>
#include <QtCore/QStringEncoder>
#include <QtCore/QtEndian>

namespace PolicyFixtures {

// Document
inline constexpr int CanvasWidth = 200;
inline constexpr int CanvasHeight = 200;

// Layer names (fixed; tests search for them)
inline constexpr char PixelLayerName[] = "Policy Pixel";
inline constexpr char GradientShapeLayerName[] = "Policy Gradient Shape";
inline constexpr char EffectsShapeLayerName[] = "Policy Effects Shape";
inline constexpr char MultiplyLayerName[] = "Policy Multiply";
inline constexpr char DissolveLayerName[] = "Policy Dissolve";
inline constexpr char TextLayerName[] = "Policy Stroked Text";
inline constexpr char LevelsLayerName[] = "Policy Levels";

// Layer ids (lyid)
inline constexpr quint32 PixelLayerId = 1;
inline constexpr quint32 FeatureLayerId = 2;

// Text of the text layer
inline constexpr char TextContent[] = "Policy";

// Geometry and colours
inline const QRect GradientShapeRect(QPoint(40, 40), QPoint(159, 159));
inline const QRect FeatureRect(QPoint(50, 50), QPoint(149, 149));
inline const QColor PixelLayerColor(90, 160, 230);
inline const QColor MultiplyColor(255, 160, 0);
inline const QColor DissolveColor(0, 200, 80);
inline const QColor EffectsShapeFillColor(40, 80, 200);
inline const QColor NoLayersSquareColor(255, 0, 0);

// Fixture ids (keys of writeAll())
inline constexpr char GradientDiamondId[] = "gradient_diamond";
inline constexpr char GradientAngleId[] = "gradient_angle";
inline constexpr char EffectsShapeId[] = "effects_shape";
inline constexpr char MultiplyId[] = "multiply";
inline constexpr char DissolveId[] = "dissolve";
inline constexpr char TextStrokeId[] = "text_stroke";
inline constexpr char LevelsId[] = "levels";
inline constexpr char NoLayersId[] = "no_layers";

// Extra fixtures (not part of writeAll()): the writers below take the file
// name from the caller
inline constexpr char StrokeShapeLayerName[] = "Policy Stroke Shape";
inline constexpr char CustomTextLayerName[] = "Policy Custom Text";

enum class GradientKind { Diamond, Angle };

namespace detail {

using namespace Qt::Literals::StringLiterals;

using Items = QList<QPair<QByteArray, QVariant>>;

// A descriptor with its items in the given order
inline QPsdDescriptor descriptor(const QByteArray &classID, const Items &items)
{
    QPsdDescriptor d;
    d.setName(QString());
    d.setClassID(classID);
    QHash<QByteArray, QVariant> data;
    QList<QByteArray> order;
    for (const auto &item : items) {
        data.insert(item.first, item.second);
        order.append(item.first);
    }
    d.setData(data);
    d.setKeyOrder(order);
    return d;
}

inline QVariant var(const QPsdDescriptor &d) { return QVariant::fromValue(d); }

inline QVariant enumValue(const QByteArray &type, const QByteArray &value)
{
    QPsdEnum e;
    e.setType(type);
    e.setValue(value);
    return QVariant::fromValue(e);
}

inline QVariant unitFloat(const QByteArray &unit, double value)
{
    return QVariant::fromValue(QPsdUnitFloat(unit, value));
}

inline QVariant rgb(const QColor &c)
{
    return var(descriptor("RGBC", {
        { "Rd  ", double(c.red()) },
        { "Grn ", double(c.green()) },
        { "Bl  ", double(c.blue()) },
    }));
}

inline QByteArray u32(quint32 v)
{
    const quint32 be = qToBigEndian(v);
    return QByteArray(reinterpret_cast<const char *>(&be), 4);
}

inline QByteArray u16(quint16 v)
{
    const quint16 be = qToBigEndian(v);
    return QByteArray(reinterpret_cast<const char *>(&be), 2);
}

// 8.24 fixed point path number (fraction of the document size)
inline QByteArray pathNumber(double v)
{
    const qint32 fixed = qint32(qRound64(v * (1 << 24)));
    return u32(quint32(fixed));
}

// vmsk payload: one closed rectangle subpath, coordinates relative to the
// document like Photoshop writes them
inline QByteArray rectangleVectorMask(const QRect &r)
{
    const QRectF rf(r.left(), r.top(), r.width(), r.height());
    auto record = [](quint16 type, const QByteArray &body) {
        QByteArray b = u16(type) + body;
        b.append(QByteArray(26 - b.size(), '\0'));
        return b;
    };
    QByteArray out = u32(3) + u32(0); // version 3, flags 0
    out += record(6, {});              // path fill rule record
    out += record(8, u16(0));          // initial fill rule record
    // closed subpath length record: 4 knots, operation -1 (none), flags 0
    out += record(0, u16(4) + u16(0xffff) + u16(0));
    const QPointF corners[4] = {
        rf.topLeft(), rf.topRight(), rf.bottomRight(), rf.bottomLeft()
    };
    for (const QPointF &p : corners) {
        const double x = p.x() / CanvasWidth;
        const double y = p.y() / CanvasHeight;
        const QByteArray point = pathNumber(y) + pathNumber(x);
        // linked knot: preceding, anchor, leaving control points (vert, horiz)
        out += record(1, point + point + point);
    }
    return out;
}

inline QVariant layerId(quint32 id) { return u32(id); }

// A layer record with its channel data: opaque `color` over `rect`, or a
// fully transparent cache when `color` is invalid
struct Layer {
    QPsdLayerRecord record;
    QPsdChannelImageData channels;
};

inline Layer makeLayer(const QByteArray &name, const QRect &rect, const QColor &color,
                       const QHash<QByteArray, QVariant> &ali,
                       QPsdBlend::Mode blendMode = QPsdBlend::Normal, quint8 opacity = 255)
{
    Layer layer;
    layer.record.setName(name);
    layer.record.setRect(rect);
    layer.record.setBlendMode(blendMode);
    layer.record.setOpacity(opacity);
    layer.record.setClipping(QPsdLayerRecord::Base);
    layer.record.setFlags(0x08);
    layer.record.setAdditionalLayerInformation(ali);

    const qsizetype pixels = qsizetype(rect.width()) * rect.height();
    const QList<QPair<QPsdChannelInfo::ChannelID, char>> planes = {
        { QPsdChannelInfo::TransparencyMask, char(color.isValid() ? 255 : 0) },
        { QPsdChannelInfo::Red, char(color.isValid() ? color.red() : 0) },
        { QPsdChannelInfo::Green, char(color.isValid() ? color.green() : 0) },
        { QPsdChannelInfo::Blue, char(color.isValid() ? color.blue() : 0) },
    };
    QList<QPsdChannelInfo> infos;
    for (const auto &plane : planes) {
        QPsdChannelInfo info;
        info.setId(plane.first);
        info.setLength(quint32(2 + pixels));
        infos.append(info);
        layer.channels.setChannelData(plane.first, QByteArray(pixels, plane.second));
        layer.channels.setChannelCompression(plane.first, QPsdChannelImageData::RawData);
    }
    layer.record.setChannelInfo(infos);
    return layer;
}

inline Layer pixelLayer()
{
    return makeLayer(PixelLayerName, QRect(0, 0, CanvasWidth, CanvasHeight), PixelLayerColor,
                     { { "lyid", layerId(PixelLayerId) } });
}

inline QPsdFileHeader header()
{
    QPsdFileHeader h;
    h.setVersion(1);
    h.setChannels(3);
    h.setWidth(CanvasWidth);
    h.setHeight(CanvasHeight);
    h.setDepth(8);
    h.setColorMode(QPsdFileHeader::RGB);
    return h;
}

// Planar RGB merged image: white, with `square` filled in `squareColor`
// when `square` is not empty
inline QPsdImageData mergedImage(const QRect &square = {}, const QColor &squareColor = {})
{
    const int n = CanvasWidth * CanvasHeight;
    QByteArray planes(3 * n, char(255));
    if (!square.isEmpty()) {
        const int values[3] = { squareColor.red(), squareColor.green(), squareColor.blue() };
        for (int c = 0; c < 3; ++c) {
            for (int y = square.top(); y <= square.bottom(); ++y) {
                for (int x = square.left(); x <= square.right(); ++x)
                    planes[c * n + y * CanvasWidth + x] = char(values[c]);
            }
        }
    }
    QPsdImageData image;
    image.setWidth(CanvasWidth);
    image.setHeight(CanvasHeight);
    image.setOpacity(255);
    image.setImageData(planes);
    return image;
}

inline QString write(const QString &dir, const QString &fileName, const QList<Layer> &layers,
                     const QPsdImageData &merged, QString *error)
{
    QList<QPsdLayerRecord> records;
    QList<QPsdChannelImageData> channels;
    for (const auto &layer : layers) {
        records.append(layer.record);
        channels.append(layer.channels);
    }
    QPsdLayerInfo layerInfo;
    layerInfo.setRecords(records);
    layerInfo.setChannelImageData(channels);
    layerInfo.setHasMergedAlpha(false);
    QPsdLayerAndMaskInformation info;
    info.setLayerInfo(layerInfo);

    QPsdWriter writer;
    writer.setFileHeader(header());
    writer.setColorModeData(QPsdColorModeData());
    writer.setImageResources(QPsdImageResources());
    writer.setLayerAndMaskInformation(info);
    writer.setImageData(merged);
    writer.setUseRawBytes(false);

    if (!QDir().mkpath(dir)) {
        if (error)
            *error = QStringLiteral("cannot create %1").arg(dir);
        return {};
    }
    const QString path = QDir(dir).filePath(fileName);
    if (!writer.write(path)) {
        if (error)
            *error = writer.errorString();
        return {};
    }
    return path;
}

// Black to white gradient as Photoshop stores it in a GdFl descriptor
inline QVariant gradientFill(GradientKind kind)
{
    const auto stop = [](const QColor &c, int location) {
        return var(descriptor("Clrt", {
            { "Clr ", rgb(c) },
            { "Type", enumValue("Clry", "UsrS") },
            { "Lctn", location },
            { "Mdpn", 50 },
        }));
    };
    const auto opacity = [](int location) {
        return var(descriptor("TrnS", {
            { "Opct", unitFloat("#Prc", 100.0) },
            { "Lctn", location },
            { "Mdpn", 50 },
        }));
    };
    const QPsdDescriptor grad = descriptor("Grdn", {
        { "Nm  ", QStringLiteral("Black, White") },
        { "GrdF", enumValue("GrdF", "CstS") },
        { "Intr", 4096.0 },
        { "Clrs", QVariantList { stop(Qt::black, 0), stop(Qt::white, 4096) } },
        { "Trns", QVariantList { opacity(0), opacity(4096) } },
    });
    return var(descriptor("null", {
        { "Grad", var(grad) },
        { "Angl", unitFloat("#Ang", 90.0) },
        { "Type", enumValue("GrdT", kind == GradientKind::Diamond ? "Dmnd" : "Angl") },
        { "Algn", true },
        { "Scl ", unitFloat("#Prc", 100.0) },
        { "Ofst", var(descriptor("Pnt ", {
              { "Hrzn", unitFloat("#Prc", 0.0) },
              { "Vrtc", unitFloat("#Prc", 0.0) },
          })) },
    }));
}

inline QVariant stroke(const QColor &color, double size)
{
    return var(descriptor("FrFX", {
        { "enab", true },
        { "present", true },
        { "showInDialog", true },
        { "Styl", enumValue("FStl", "OutF") },
        { "PntT", enumValue("FrFl", "SClr") },
        { "Md  ", enumValue("BlnM", "Nrml") },
        { "Opct", unitFloat("#Prc", 100.0) },
        { "Sz  ", unitFloat("#Pxl", size) },
        { "Clr ", rgb(color) },
        { "overprint", false },
    }));
}

inline QVariant outerGlow()
{
    const QVariant curve = var(descriptor("ShpC", {
        { "Nm  ", QStringLiteral("Linear") },
        { "Crv ", QVariantList {
              var(descriptor("CrPt", { { "Hrzn", 0.0 }, { "Vrtc", 0.0 } })),
              var(descriptor("CrPt", { { "Hrzn", 255.0 }, { "Vrtc", 255.0 } })),
          } },
    }));
    return var(descriptor("OrGl", {
        { "enab", true },
        { "present", true },
        { "showInDialog", true },
        { "Md  ", enumValue("BlnM", "Scrn") },
        { "Clr ", rgb(QColor(255, 255, 0)) },
        { "Opct", unitFloat("#Prc", 75.0) },
        { "GlwT", enumValue("BETE", "SfBL") },
        { "Ckmt", unitFloat("#Pxl", 0.0) },
        { "blur", unitFloat("#Pxl", 10.0) },
        { "Nose", unitFloat("#Prc", 0.0) },
        { "ShdN", unitFloat("#Prc", 0.0) },
        { "AntA", false },
        { "TrnS", curve },
        { "Inpr", unitFloat("#Prc", 50.0) },
    }));
}

inline QVariant effects(const Items &fx)
{
    Items items = {
        { "Scl ", unitFloat("#Prc", 100.0) },
        { "masterFXSwitch", true },
    };
    items.append(fx);
    return var(descriptor("null", items));
}

// EngineData text the way Photoshop writes it: strings are UTF-16BE with a
// byte order mark, doubles carry a decimal point
inline void engineValue(QByteArray &out, const QCborValue &value, int indent);

inline void engineMap(QByteArray &out, const QCborMap &map, int indent)
{
    const QByteArray pad(indent, '\t');
    out += pad + "<<\n";
    for (auto it = map.constBegin(); it != map.constEnd(); ++it) {
        out += pad + "\t/" + it.key().toString().toLatin1() + "\n";
        engineValue(out, it.value(), indent + 1);
    }
    out += pad + ">>\n";
}

inline void engineValue(QByteArray &out, const QCborValue &value, int indent)
{
    const QByteArray pad(indent, '\t');
    switch (value.type()) {
    case QCborValue::Map:
        engineMap(out, value.toMap(), indent);
        break;
    case QCborValue::Array:
        out += pad + "[\n";
        for (const auto &item : value.toArray())
            engineValue(out, item, indent + 1);
        out += pad + "]\n";
        break;
    case QCborValue::String: {
        QStringEncoder encoder(QStringEncoder::Utf16BE);
        const QByteArray utf16 = encoder.encode(value.toString());
        QByteArray escaped;
        for (const char ch : utf16) {
            if (ch == '(' || ch == ')' || ch == '\\')
                escaped += '\\';
            escaped += ch;
        }
        out += pad + "(\xFE\xFF" + escaped + ")\n";
        break;
    }
    case QCborValue::True:
        out += pad + "true\n";
        break;
    case QCborValue::False:
        out += pad + "false\n";
        break;
    case QCborValue::Integer:
        out += pad + QByteArray::number(value.toInteger()) + "\n";
        break;
    case QCborValue::Double: {
        QByteArray number = QByteArray::number(value.toDouble(), 'g', 15);
        if (!number.contains('.'))
            number += ".0";
        out += pad + number + "\n";
        break;
    }
    default:
        break;
    }
}

inline QByteArray engineData(const QString &text, const QString &fontName, double fontSize,
                             const QColor &color)
{
    const QCborArray fill { 1.0, color.redF(), color.greenF(), color.blueF() };
    const QCborMap fillColor { { u"Type"_s, 1 }, { u"Values"_s, fill } };
    const QCborMap styleData {
        { u"Font"_s, 0 },
        { u"FontSize"_s, fontSize },
        { u"AutoKerning"_s, true },
        { u"FillColor"_s, fillColor },
    };
    const qint64 length = text.size() + 1; // the text ends with '\r'
    const QCborMap engineDict {
        { u"Editor"_s, QCborMap { { u"Text"_s, text + u'\r' } } },
        { u"ParagraphRun"_s, QCborMap {
              { u"RunArray"_s, QCborArray { QCborMap {
                    { u"ParagraphSheet"_s, QCborMap {
                          { u"DefaultStyleSheet"_s, 0 },
                          { u"Properties"_s, QCborMap { { u"Justification"_s, 0 } } },
                      } },
                } } },
              { u"RunLengthArray"_s, QCborArray { length } },
              { u"IsJoinable"_s, 1 },
          } },
        { u"StyleRun"_s, QCborMap {
              { u"RunArray"_s, QCborArray { QCborMap {
                    { u"StyleSheet"_s, QCborMap { { u"StyleSheetData"_s, styleData } } },
                } } },
              { u"RunLengthArray"_s, QCborArray { length } },
              { u"IsJoinable"_s, 2 },
          } },
        { u"AntiAlias"_s, 4 },
        { u"UseFractionalGlyphWidths"_s, true },
    };
    const QCborMap resources {
        { u"FontSet"_s, QCborArray { QCborMap {
              { u"Name"_s, fontName },
              { u"Script"_s, 0 },
              { u"FontType"_s, 1 },
              { u"Synthetic"_s, 0 },
          } } },
        { u"StyleSheetSet"_s, QCborArray { QCborMap {
              { u"Name"_s, u"Normal RGB"_s },
              { u"StyleSheetData"_s, styleData },
          } } },
    };
    const QCborMap root {
        { u"EngineDict"_s, engineDict },
        { u"ResourceDict"_s, resources },
        { u"DocumentResources"_s, resources },
    };
    QByteArray out = "\n\n";
    engineMap(out, root, 0);
    return out;
}

inline QVariant typeTool(const QString &text, const QPointF &origin, const QRectF &bounds)
{
    const auto box = [&](const QByteArray &classID) {
        return var(descriptor(classID, {
            { "Left", unitFloat("#Pnt", bounds.left()) },
            { "Top ", unitFloat("#Pnt", bounds.top()) },
            { "Rght", unitFloat("#Pnt", bounds.right()) },
            { "Btom", unitFloat("#Pnt", bounds.bottom()) },
        }));
    };
    const QPsdDescriptor textData = descriptor("TxLr", {
        { "Txt ", text },
        { "textGridding", enumValue("textGridding", "None") },
        { "Ornt", enumValue("Ornt", "Hrzn") },
        { "AntA", enumValue("Annt", "antiAliasSharp") },
        { "bounds", box("bounds") },
        { "boundingBox", box("boundingBox") },
        { "TextIndex", 0 },
        { "EngineData", engineData(text, QStringLiteral("ArialMT"), 24.0, QColor(20, 60, 220)) },
    });
    const QPsdDescriptor warpData = descriptor("warp", {
        { "warpStyle", enumValue("warpStyle", "warpNone") },
        { "warpValue", 0.0 },
        { "warpPerspective", 0.0 },
        { "warpPerspectiveOther", 0.0 },
        { "warpRotate", enumValue("Ornt", "Hrzn") },
    });
    QPsdTypeToolObjectSetting tysh;
    tysh.setTransform({ 1.0, 0.0, 0.0, 1.0, origin.x(), origin.y() });
    tysh.setTextData(textData);
    tysh.setWarpData(warpData);
    tysh.setRectF(bounds);
    return QVariant::fromValue(tysh);
}

} // namespace detail

// (1) Shape layer with an angle or diamond gradient fill
inline QString writeGradientShape(const QString &dir, GradientKind kind = GradientKind::Diamond,
                                  QString *error = nullptr)
{
    using namespace detail;
    const Layer shape = makeLayer(GradientShapeLayerName, GradientShapeRect, QColor(), {
        { "lyid", layerId(FeatureLayerId) },
        { "GdFl", gradientFill(kind) },
        { "vmsk", rectangleVectorMask(GradientShapeRect) },
    });
    const QString fileName = kind == GradientKind::Diamond
            ? QStringLiteral("policy_gradient_diamond.psd")
            : QStringLiteral("policy_gradient_angle.psd");
    return write(dir, fileName, { pixelLayer(), shape }, mergedImage(), error);
}

// (2) Shape layer with an outer glow and a stroke effect
inline QString writeEffectsShape(const QString &dir, QString *error = nullptr)
{
    using namespace detail;
    const QVariant soco = var(descriptor("null", { { "Clr ", rgb(EffectsShapeFillColor) } }));
    const Layer shape = makeLayer(EffectsShapeLayerName, FeatureRect, QColor(), {
        { "lyid", layerId(FeatureLayerId) },
        { "SoCo", soco },
        { "vmsk", rectangleVectorMask(FeatureRect) },
        { "lfx2", effects({ { "OrGl", outerGlow() }, { "FrFX", stroke(Qt::red, 4.0) } }) },
    });
    return write(dir, QStringLiteral("policy_effects_shape.psd"), { pixelLayer(), shape },
                 mergedImage(), error);
}

// (3) Pixel layer in Multiply over another pixel layer
inline QString writeMultiplyBlend(const QString &dir, QString *error = nullptr)
{
    using namespace detail;
    const Layer top = makeLayer(MultiplyLayerName, FeatureRect, MultiplyColor,
                                { { "lyid", layerId(FeatureLayerId) } },
                                QPsdBlend::Multiply);
    return write(dir, QStringLiteral("policy_multiply.psd"), { pixelLayer(), top },
                 mergedImage(), error);
}

// (4) Pixel layer in Dissolve (opacity 50 %)
inline QString writeDissolve(const QString &dir, QString *error = nullptr)
{
    using namespace detail;
    const Layer top = makeLayer(DissolveLayerName, FeatureRect, DissolveColor,
                                { { "lyid", layerId(FeatureLayerId) } },
                                QPsdBlend::Dissolve, 128);
    return write(dir, QStringLiteral("policy_dissolve.psd"), { pixelLayer(), top },
                 mergedImage(), error);
}

// (5) Text layer with a stroke effect
inline QString writeTextStroke(const QString &dir, QString *error = nullptr)
{
    using namespace detail;
    const QPointF origin(40, 100);
    const QRectF bounds(QPointF(0, -24), QPointF(120, 6));
    const QRect rect = bounds.translated(origin).toAlignedRect();
    const Layer text = makeLayer(TextLayerName, rect, QColor(), {
        { "lyid", layerId(FeatureLayerId) },
        { "TySh", typeTool(QString::fromLatin1(TextContent), origin, bounds) },
        { "lfx2", effects({ { "FrFX", stroke(Qt::red, 2.0) } }) },
    });
    return write(dir, QStringLiteral("policy_text_stroke.psd"), { pixelLayer(), text },
                 mergedImage(), error);
}

// (6) Levels adjustment layer
inline QString writeAdjustment(const QString &dir, QString *error = nullptr)
{
    using namespace detail;
    const auto levels = [](int shadowIn, int highlightIn) {
        return QVariantMap {
            { QStringLiteral("shadowInput"), shadowIn },
            { QStringLiteral("highlightInput"), highlightIn },
            { QStringLiteral("shadowOutput"), 0 },
            { QStringLiteral("highlightOutput"), 255 },
            { QStringLiteral("midtoneInput"), 100 }, // gamma 1.00
        };
    };
    const QVariantMap levl {
        { QStringLiteral("rgb"), levels(20, 235) },
        { QStringLiteral("red"), levels(0, 255) },
        { QStringLiteral("green"), levels(0, 255) },
        { QStringLiteral("blue"), levels(0, 255) },
    };
    Layer adjustment = makeLayer(LevelsLayerName, QRect(), QColor(), {
        { "lyid", layerId(FeatureLayerId) },
        { "levl", levl },
    });
    // Photoshop: bit 4, pixel data irrelevant to the appearance
    adjustment.record.setFlags(0x18);
    return write(dir, QStringLiteral("policy_levels.psd"), { pixelLayer(), adjustment },
                 mergedImage(), error);
}

// (7) Document without layers: the merged image only
inline QString writeNoLayers(const QString &dir, QString *error = nullptr)
{
    using namespace detail;
    return write(dir, QStringLiteral("policy_no_layers.psd"), {},
                 mergedImage(FeatureRect, NoLayersSquareColor), error);
}

// Every fixture, keyed by its id (GradientDiamondId, ...). A fixture that
// cannot be written is missing from the map; `error` then names it.
inline QMap<QString, QString> writeAll(const QString &dir, QString *error = nullptr)
{
    QMap<QString, QString> paths;
    auto add = [&](const char *id, const QString &path, const QString &problem) {
        if (path.isEmpty()) {
            if (error)
                *error += QStringLiteral("%1: %2\n").arg(QLatin1StringView(id), problem);
            return;
        }
        paths.insert(QString::fromLatin1(id), path);
    };
    QString e;
    add(GradientDiamondId, writeGradientShape(dir, GradientKind::Diamond, &e), e);
    add(GradientAngleId, writeGradientShape(dir, GradientKind::Angle, &e), e);
    add(EffectsShapeId, writeEffectsShape(dir, &e), e);
    add(MultiplyId, writeMultiplyBlend(dir, &e), e);
    add(DissolveId, writeDissolve(dir, &e), e);
    add(TextStrokeId, writeTextStroke(dir, &e), e);
    add(LevelsId, writeAdjustment(dir, &e), e);
    add(NoLayersId, writeNoLayers(dir, &e), e);
    return paths;
}


// ---------------------------------------------------------------------------
// Extra writers (not in writeAll()): vector stroke (vstk), fill opacity (iOpa)
// and custom text. Same conventions as above: generated data only, pixel
// caches transparent, merged image a placeholder.

// Options of writeStrokeShape(). A vstk is written when `vectorStroke` is set.
struct StrokeShapeOptions {
    bool colorOverlay = false;   // lfx2 SoFi; makes fill opacity a separate value
    quint8 fillOpacity = 255;    // iOpa is written when not 255
    bool vectorStroke = false;   // write a vstk
    bool dashed = false;         // vstk dash set 4,2
    double strokeWidth = 4.0;    // vstk width in px
    QColor strokeColor = Qt::red;
};

// Options of writeCustomText()
struct CustomTextOptions {
    QString text = QString::fromLatin1(TextContent);
    double tracking = 0.0;       // style Tracking, written when not 0
    double leading = 0.0;        // style Leading, written when > 0 (AutoLeading false)
    bool paragraph = false;      // box text: Rendered/Shapes/Children BoxBounds
    double fontSize = 24.0;
    QColor color = QColor(20, 60, 220);
};

namespace detail {

// A 'vstk' value: the strokeStyle descriptor serialized like the file section
inline QVariant vectorStroke(const StrokeShapeOptions &o)
{
    const QVariantList dashes = o.dashed
            ? QVariantList { unitFloat("#Nne", 4.0), unitFloat("#Nne", 2.0) }
            : QVariantList {};
    const QPsdDescriptor d = descriptor("strokeStyle", {
        { "strokeStyleVersion", 2 },
        { "strokeEnabled", true },
        { "fillEnabled", true },
        { "strokeStyleLineWidth", unitFloat("#Pxl", o.strokeWidth) },
        { "strokeStyleLineDashOffset", unitFloat("#Pnt", 0.0) },
        { "strokeStyleMiterLimit", 100.0 },
        { "strokeStyleLineCapType", enumValue("strokeStyleLineCapType", "strokeStyleButtCap") },
        { "strokeStyleLineJoinType", enumValue("strokeStyleLineJoinType", "strokeStyleMiterJoin") },
        { "strokeStyleLineAlignment", enumValue("strokeStyleLineAlignment", "strokeStyleAlignInside") },
        { "strokeStyleScaleLock", false },
        { "strokeStyleStrokeAdjust", false },
        { "strokeStyleLineDashSet", dashes },
        { "strokeStyleBlendMode", enumValue("BlnM", "Nrml") },
        { "strokeStyleOpacity", unitFloat("#Prc", 100.0) },
        { "strokeStyleContent", var(descriptor("solidColorLayer", { { "Clr ", rgb(o.strokeColor) } })) },
        { "strokeStyleResolution", 72.0 },
    });
    QByteArray bytes = u32(16); // version
    QBuffer out(&bytes);
    out.open(QIODevice::Append);
    d.write(&out);
    out.close();
    QBuffer in(&bytes);
    in.open(QIODevice::ReadOnly);
    return QVariant::fromValue(QPsdVectorStrokeData(&in, quint32(bytes.size())));
}

inline QVariant customTypeTool(const CustomTextOptions &o, const QPointF &origin,
                               const QRectF &bounds)
{
    const QCborArray fill { 1.0, o.color.redF(), o.color.greenF(), o.color.blueF() };
    const QCborMap fillColor { { u"Type"_s, 1 }, { u"Values"_s, fill } };
    QCborMap styleData {
        { u"Font"_s, 0 },
        { u"FontSize"_s, o.fontSize },
        { u"AutoKerning"_s, true },
        { u"FillColor"_s, fillColor },
    };
    if (o.tracking != 0.0)
        styleData.insert(u"Tracking"_s, o.tracking);
    if (o.leading > 0.0) {
        styleData.insert(u"AutoLeading"_s, false);
        styleData.insert(u"Leading"_s, o.leading);
    }
    const qint64 length = o.text.size() + 1;
    QCborMap engineDict {
        { u"Editor"_s, QCborMap { { u"Text"_s, o.text + u'\r' } } },
        { u"ParagraphRun"_s, QCborMap {
              { u"RunArray"_s, QCborArray { QCborMap {
                    { u"ParagraphSheet"_s, QCborMap {
                          { u"DefaultStyleSheet"_s, 0 },
                          { u"Properties"_s, QCborMap { { u"Justification"_s, 0 } } },
                      } },
                } } },
              { u"RunLengthArray"_s, QCborArray { length } },
              { u"IsJoinable"_s, 1 },
          } },
        { u"StyleRun"_s, QCborMap {
              { u"RunArray"_s, QCborArray { QCborMap {
                    { u"StyleSheet"_s, QCborMap { { u"StyleSheetData"_s, styleData } } },
                } } },
              { u"RunLengthArray"_s, QCborArray { length } },
              { u"IsJoinable"_s, 2 },
          } },
        { u"AntiAlias"_s, 4 },
        { u"UseFractionalGlyphWidths"_s, true },
    };
    if (o.paragraph) {
        const QCborMap child {
            { u"ShapeType"_s, 1 },
            { u"Cookie"_s, QCborMap { { u"Photoshop"_s, QCborMap {
                  { u"BoxBounds"_s, QCborArray { bounds.left(), bounds.top(), bounds.right(), bounds.bottom() } },
              } } } },
        };
        engineDict.insert(u"Rendered"_s, QCborMap { { u"Shapes"_s, QCborMap {
            { u"Children"_s, QCborArray { child } },
        } } });
    }
    const QCborMap resources {
        { u"FontSet"_s, QCborArray { QCborMap {
              { u"Name"_s, u"ArialMT"_s },
              { u"Script"_s, 0 },
              { u"FontType"_s, 1 },
              { u"Synthetic"_s, 0 },
          } } },
        { u"StyleSheetSet"_s, QCborArray { QCborMap {
              { u"Name"_s, u"Normal RGB"_s },
              { u"StyleSheetData"_s, styleData },
          } } },
    };
    const QCborMap root {
        { u"EngineDict"_s, engineDict },
        { u"ResourceDict"_s, resources },
        { u"DocumentResources"_s, resources },
    };
    QByteArray engine = "\n\n";
    engineMap(engine, root, 0);

    const auto box = [&](const QByteArray &classID) {
        return var(descriptor(classID, {
            { "Left", unitFloat("#Pnt", bounds.left()) },
            { "Top ", unitFloat("#Pnt", bounds.top()) },
            { "Rght", unitFloat("#Pnt", bounds.right()) },
            { "Btom", unitFloat("#Pnt", bounds.bottom()) },
        }));
    };
    const QPsdDescriptor textData = descriptor("TxLr", {
        { "Txt ", o.text },
        { "textGridding", enumValue("textGridding", "None") },
        { "Ornt", enumValue("Ornt", "Hrzn") },
        { "AntA", enumValue("Annt", "antiAliasSharp") },
        { "bounds", box("bounds") },
        { "boundingBox", box("boundingBox") },
        { "TextIndex", 0 },
        { "EngineData", engine },
    });
    const QPsdDescriptor warpData = descriptor("warp", {
        { "warpStyle", enumValue("warpStyle", "warpNone") },
        { "warpValue", 0.0 },
        { "warpPerspective", 0.0 },
        { "warpPerspectiveOther", 0.0 },
        { "warpRotate", enumValue("Ornt", "Hrzn") },
    });
    QPsdTypeToolObjectSetting tysh;
    tysh.setTransform({ 1.0, 0.0, 0.0, 1.0, origin.x(), origin.y() });
    tysh.setTextData(textData);
    tysh.setWarpData(warpData);
    tysh.setRectF(bounds);
    return QVariant::fromValue(tysh);
}

} // namespace detail

// Shape layer StrokeShapeLayerName (solid fill + vector mask FeatureRect) over
// the pixel layer, with the options' colour overlay, fill opacity (iOpa) and
// vector stroke (vstk)
inline QString writeStrokeShape(const QString &dir, const QString &fileName,
                                const StrokeShapeOptions &options = {}, QString *error = nullptr)
{
    using namespace detail;
    QHash<QByteArray, QVariant> ali {
        { "lyid", layerId(FeatureLayerId) },
        { "SoCo", var(descriptor("null", { { "Clr ", rgb(EffectsShapeFillColor) } })) },
        { "vmsk", rectangleVectorMask(FeatureRect) },
    };
    if (options.colorOverlay)
        ali.insert("lfx2", effects({ { "SoFi", var(descriptor("SoFi", {
            { "enab", true },
            { "present", true },
            { "showInDialog", true },
            { "Md  ", enumValue("BlnM", "Nrml") },
            { "Opct", unitFloat("#Prc", 100.0) },
            { "Clr ", rgb(Qt::green) },
        })) } }));
    if (options.fillOpacity != 255)
        ali.insert("iOpa", QVariant::fromValue(options.fillOpacity));
    if (options.vectorStroke)
        ali.insert("vstk", vectorStroke(options));
    const Layer shape = makeLayer(StrokeShapeLayerName, FeatureRect, QColor(), ali);
    return write(dir, fileName, { pixelLayer(), shape }, mergedImage(), error);
}

// Text layer CustomTextLayerName with the options' text, tracking, leading and
// paragraph (box) form, over the pixel layer
inline QString writeCustomText(const QString &dir, const QString &fileName,
                               const CustomTextOptions &options = {}, QString *error = nullptr)
{
    using namespace detail;
    const QPointF origin(40, 100);
    const QRectF bounds(QPointF(0, -24), QPointF(120, 6));
    const QRect rect = bounds.translated(origin).toAlignedRect();
    const Layer text = makeLayer(CustomTextLayerName, rect, QColor(), {
        { "lyid", layerId(FeatureLayerId) },
        { "TySh", customTypeTool(options, origin, bounds) },
    });
    return write(dir, fileName, { pixelLayer(), text }, mergedImage(), error);
}

} // namespace PolicyFixtures

#endif // POLICYFIXTURES_H
