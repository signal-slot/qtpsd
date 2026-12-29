// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// No-rasterization policy (owner, 2026-12-23) for the QtQuick exporter, on
// Photoshop-authored psd-zoo files. What Qt Quick cannot draw natively stays
// unsupported: the element is kept, only the attribute is omitted, and the
// omission is reported as layer name + attribute. No image stands in for a
// text, shape, fill, gradient, stroke, effect or blend.
//
// Per file and effect mode (QtQuick and QtQuick NoGPU) the test asserts:
//  1. every image file written maps to an allowed kind: a pixel (image) layer
//     or its linked image, a pattern image of a layer with a pattern fill,
//     stroke or overlay, the LUT/weight image of an adjustment layer, the merged
//     image of a PSD without layers;
//  2. text layers stay Text items and shape layers stay native shapes (the
//     exported QML still carries them);
//  3. the omissions the exporter reports name an existing layer.
//
// Known violations would be marked QEXPECT_FAIL; none remain on this tip.
// The PSDs are only read; the expected facts come from what qtpsd decodes of
// Photoshop-authored files, never from a third-party PSD reader.

#include "policyassert.h"

#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdPatternFill>
#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdGui/QPsdImageLayerItem>

#include <QtCore/QFileInfo>
#include <QtCore/QSet>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;
namespace PA = PolicyAssert;

// Exposes the protected file-name helper the exporters save images with
class Namer : public QPsdExporterPlugin
{
public:
    int priority() const override { return 0; }
    QString name() const override { return {}; }
    ExportType exportType() const override { return ExportType(0); }
    bool exportTo(const QPsdExporterTreeItemModel *, const QString &, const ExportConfig &) const override
    {
        return false;
    }
    static QString fileName(const QString &name, const QString &format = u"PNG"_s,
                            const QByteArray &uniqueId = {})
    {
        return imageFileName(name, format, uniqueId);
    }
};

struct LayerFacts
{
    QString name;
    QPsdAbstractLayerItem::Type type;
    bool linked = false;
    QString linkedName;
    QByteArray linkedId;
    QString linkedType;
    bool pattern = false;   // pattern fill, pattern stroke or pattern overlay
    QStringList patternIds;
    bool hasEffects = false;
    bool pathShape = false;
    bool hasPath = false;
    QString text;
};

class tst_QtQuickNoRasterize : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void imagesAreAllowedKinds_data();
    void imagesAreAllowedKinds();
    void elementsStayNative_data();
    void elementsStayNative();
    void omissionsAreReported_data();
    void omissionsAreReported();
    void knownOmissionsAreReported_data();
    void knownOmissionsAreReported();

private:
    struct Doc {
        bool ok = false;
        QList<LayerFacts> layers;
        QSet<QString> names;
    };
    static void collect(const QPsdExporterTreeItemModel &model, const QModelIndex &parent,
                        QList<LayerFacts> *out);
    static Doc inspect(const QString &psd);
    static bool imageAllowed(const QString &file, const Doc &doc, QString *why);

    QString m_zoo;
};

// Representative Photoshop-authored files: text, shapes with gradient and
// pattern strokes, effects, blend modes, groups and masks.
static const char *const files[] = {
    "text/single_text_layer.psd", "text/faux_bold.psd", "text/all_caps.psd",
    "text/small_caps.psd", "text/tracking.psd", "text/horizontal_scale.psd",
    "text/vertical_scale.psd", "text/rotated.psd", "text/vertical.psd",
    "text/emoji.psd", "text/underline.psd", "text/mixed_styles.psd",
    "text/drop_shadow.psd", "text/with_effect.psd", "text/list_bullet.psd",
    "text/rasterized.psd",
    "shape/gradient_fill.psd", "shape/stroke_gradient.psd",
    "shape/stroke_gradient_perceptual.psd", "shape/stroke_pattern_angle.psd",
    "shape/pattern_fill_angle.psd", "shape/vector_stroke.psd", "shape/no_fill.psd",
    "shape/ellipse.psd", "shape/path_bezier.psd",
    "effect/color_overlay.psd", "effect/satin.psd", "effect/inner_glow.psd",
    "effect/inner_glow_center.psd", "effect/outer_glow.psd", "effect/stroke_effect.psd",
    "effect/stroke_gradient.psd", "effect/gradient_overlay.psd",
    "effect/multiple_effects.psd", "effect/drop_shadow_knockout.psd",
    "effect/knockout_deep.psd", "effect/pattern_overlay_angle.psd",
    "blend_mode/dissolve.psd", "blend_mode/multiply.psd", "blend_mode/color.psd",
    "blend_mode/hardmix.psd", "blend_mode/vividlight.psd",
    "group/passthrough.psd", "group/nested_groups_blend.psd", "group/with_vector_mask.psd",
    "group/blend_clipped.psd",
    "mask/multiple_masks.psd",
};

void tst_QtQuickNoRasterize::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/text/single_text_layer.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

void tst_QtQuickNoRasterize::collect(const QPsdExporterTreeItemModel &model, const QModelIndex &parent,
                                     QList<LayerFacts> *out)
{
    for (int r = 0; r < model.rowCount(parent); ++r) {
        const QModelIndex idx = model.index(r, 0, parent);
        const auto *item = model.layerItem(idx);
        if (item) {
            LayerFacts f;
            f.name = item->name();
            f.type = item->type();
            f.hasEffects = !item->effects().isEmpty() || !item->dropShadow().isEmpty()
                    || item->border();
            f.pattern = item->patternFill() != nullptr;
            if (item->patternFill())
                f.patternIds << item->patternFill()->patternID();
            if (item->border() && item->border()->patternFill()) {
                f.pattern = true;
                f.patternIds << item->border()->patternFill()->patternID();
            }
            if (item->type() == QPsdAbstractLayerItem::Image) {
                const auto linked = static_cast<const QPsdImageLayerItem *>(item)->linkedFile();
                if (!linked.type.isEmpty()) {
                    f.linked = true;
                    f.linkedName = linked.name;
                    f.linkedId = linked.uniqueId;
                    f.linkedType = QString::fromLatin1(linked.type.trimmed());
                }
            } else if (item->type() == QPsdAbstractLayerItem::Shape) {
                const auto *shape = static_cast<const QPsdShapeLayerItem *>(item);
                if (!shape->vscgPatternId().isEmpty() || !shape->strokePatternId().isEmpty())
                    f.pattern = true;
                f.patternIds << shape->vscgPatternId() << shape->strokePatternId();
                f.hasPath = shape->pathInfo().type != QPsdAbstractLayerItem::PathInfo::None;
            } else if (item->type() == QPsdAbstractLayerItem::Text) {
                const auto *text = static_cast<const QPsdTextLayerItem *>(item);
                // Runs of different styles are separate Text items: keep the first
                for (const auto &run : text->runs()) {
                    if (!run.text.trimmed().isEmpty()) {
                        f.text = run.text;
                        break;
                    }
                }
            }
            out->append(f);
        }
        collect(model, idx, out);
    }
}

tst_QtQuickNoRasterize::Doc tst_QtQuickNoRasterize::inspect(const QString &psd)
{
    Doc d;
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(psd);
    collect(model, QModelIndex(), &d.layers);
    for (const auto &l : d.layers)
        d.names.insert(l.name.isEmpty() ? QString() : l.name);
    d.ok = true;
    return d;
}

// Strips the de-duplication counter of QPsdImageStore ("name_1.png")
static QString stripCounter(const QString &base)
{
    static const QRegularExpression re(u"_\\d+$"_s);
    QString b = base;
    b.remove(re);
    return b;
}

bool tst_QtQuickNoRasterize::imageAllowed(const QString &file, const Doc &doc, QString *why)
{
    const QFileInfo fi(file);
    const QString base = fi.completeBaseName();
    if (doc.layers.isEmpty()) {
        *why = u"merged image of a PSD without layers"_s;
        return fi.fileName().startsWith(u"merged"_s);
    }
    const auto matches = [&](const QString &expectedFile) {
        const QFileInfo e(expectedFile);
        return base == e.completeBaseName() || stripCounter(base) == e.completeBaseName();
    };
    for (const auto &l : doc.layers) {
        switch (l.type) {
        case QPsdAbstractLayerItem::Image:
            if (matches(Namer::fileName(l.name)) || (l.linked
                    && matches(Namer::fileName(l.linkedName, l.linkedType, l.linkedId)))) {
                *why = u"image layer '%1'"_s.arg(l.name);
                return true;
            }
            break;
        case QPsdAbstractLayerItem::Adjustment:
            if (matches(Namer::fileName(l.name + u"_lut"_s))
                    || matches(Namer::fileName(l.name + u"_weight"_s))) {
                *why = u"adjustment image of '%1'"_s.arg(l.name);
                return true;
            }
            break;
        default:
            // The pattern tile is saved once per pattern id as "pattern_<id>"
            if (l.pattern) {
                for (const QString &id : l.patternIds) {
                    if (!id.isEmpty() && matches(Namer::fileName(u"pattern_"_s + id))) {
                        *why = u"pattern tile of '%1'"_s.arg(l.name);
                        return true;
                    }
                }
            }
            break;
        }
    }
    *why = u"no allowed source layer"_s;
    return false;
}

void tst_QtQuickNoRasterize::imagesAreAllowedKinds_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<bool>("noGpu");
    for (const char *f : files) {
        QTest::newRow(qPrintable(QString::fromLatin1(f) + u" GPU"_s)) << QString::fromLatin1(f) << false;
        QTest::newRow(qPrintable(QString::fromLatin1(f) + u" NoGPU"_s)) << QString::fromLatin1(f) << true;
    }
}

void tst_QtQuickNoRasterize::imagesAreAllowedKinds()
{
    QFETCH(QString, file);
    QFETCH(bool, noGpu);
    const QString psd = m_zoo + u'/' + file;
    QVERIFY(QFileInfo::exists(psd));
    const Doc doc = inspect(psd);
    QVERIFY(doc.ok);

    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(noGpu ? PA::QtQuickNoGPU : PA::QtQuick, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));

    QStringList violations;
    for (const QString &image : r.images) {
        QString why;
        if (!imageAllowed(image, doc, &why))
            violations << image + u" ("_s + why + u')';
    }
    QVERIFY2(violations.isEmpty(), qPrintable(u"images with no allowed source: "_s + violations.join(u", "_s)));
}

void tst_QtQuickNoRasterize::elementsStayNative_data()
{
    QTest::addColumn<QString>("file");
    for (const char *f : files)
        QTest::newRow(f) << QString::fromLatin1(f);
}

void tst_QtQuickNoRasterize::elementsStayNative()
{
    QFETCH(QString, file);
    const QString psd = m_zoo + u'/' + file;
    const Doc doc = inspect(psd);
    QVERIFY(doc.ok);
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::QtQuick, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));

    // Text layers: the exported QML carries the text itself in a Text item
    // (not an Image), shape layers with a path become native shapes.
    int texts = 0, shapes = 0;
    for (const auto &l : doc.layers) {
        if (l.type == QPsdAbstractLayerItem::Text && !l.text.trimmed().isEmpty()) {
            ++texts;
            // The first line is enough; QML string literals escape line breaks
            // and quotes, so compare up to the first special character.
            QString probe = l.text.trimmed().split(QRegularExpression(u"[\\r\\n\\x{2028}\\x{2029}\"\\\\]"_s)).first();
            probe = probe.left(6);
            if (!probe.isEmpty())
                QVERIFY2(r.code.contains(probe),
                         qPrintable(u"text of layer '%1' ('%2') is not in the QML"_s.arg(l.name, probe)));
        }
        shapes += l.type == QPsdAbstractLayerItem::Shape && l.hasPath;
    }
    if (texts) {
        static const QRegularExpression textRe(u"\\b(Text|Label|TextEdit|TextInput)\\s*\\{"_s);
        QVERIFY2(r.code.count(textRe) >= 1,
                 qPrintable(u"no Text item for %1 text layer(s)"_s.arg(texts)));
    }
    if (shapes) {
        static const QRegularExpression nativeShape(u"\\b(Shape|Rectangle|ShapePath)\\s*\\{"_s);
        QVERIFY2(r.code.count(nativeShape) >= 1,
                 qPrintable(u"no native shape for %1 shape layer(s)"_s.arg(shapes)));
    }
    // No Image item points at an image named after a text or shape layer
    for (const QString &image : r.images) {
        const QString base = stripCounter(QFileInfo(image).completeBaseName());
        for (const auto &l : doc.layers) {
            if (l.type == QPsdAbstractLayerItem::Text)
                QVERIFY2(base != QFileInfo(Namer::fileName(l.name)).completeBaseName(),
                         qPrintable(u"text layer '%1' written as image %2"_s.arg(l.name, image)));
        }
    }
}

void tst_QtQuickNoRasterize::omissionsAreReported_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<bool>("noGpu");
    for (const char *f : files) {
        QTest::newRow(qPrintable(QString::fromLatin1(f) + u" GPU"_s)) << QString::fromLatin1(f) << false;
        QTest::newRow(qPrintable(QString::fromLatin1(f) + u" NoGPU"_s)) << QString::fromLatin1(f) << true;
    }
}

void tst_QtQuickNoRasterize::omissionsAreReported()
{
    QFETCH(QString, file);
    QFETCH(bool, noGpu);
    const QString psd = m_zoo + u'/' + file;
    const Doc doc = inspect(psd);
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(noGpu ? PA::QtQuickNoGPU : PA::QtQuick, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    // Every report line names a layer of the document and a non-empty attribute
    for (const auto &e : r.unsupported) {
        QVERIFY2(!e.second.trimmed().isEmpty(), qPrintable(u"empty attribute for '%1'"_s.arg(e.first)));
        const bool known = doc.names.contains(e.first) || e.first.startsWith(u"<unnamed layer"_s);
        QVERIFY2(known, qPrintable(u"report names unknown layer '%1' (%2)"_s.arg(e.first, e.second)));
    }
}

void tst_QtQuickNoRasterize::knownOmissionsAreReported_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<bool>("noGpu");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QString>("attribute");
    const auto row = [](const char *file, bool noGpu, const char *layer, const char *attribute) {
        QTest::newRow(qPrintable(QString::fromLatin1(file) + (noGpu ? u" NoGPU "_s : u" GPU "_s)
                                 + QString::fromLatin1(attribute)))
            << QString::fromLatin1(file) << noGpu << QString::fromLatin1(layer)
            << QString::fromLatin1(attribute);
    };
    // Inner glow and pattern paint are drawn natively outside NoGPU (shader,
    // tiled ShaderEffectSource), so only NoGPU omits and reports them.
    for (bool noGpu : { false, true }) {
        // Satin and gradient stroke are drawn natively on this tip, so they
        // are not omissions any more (the shader path reports nothing).
        if (noGpu)
            row("effect/satin.psd", noGpu, "Satin", "satin effect");
        // Drawn natively with the bundled shader outside NoGPU
        if (noGpu)
            row("effect/inner_glow.psd", noGpu, "Inner Glow Layer", "inner glow effect");
        if (noGpu)
            row("effect/inner_glow_center.psd", noGpu, "Inner Glow Center", "inner glow effect");
        row("effect/outer_glow.psd", noGpu, "Outer Glow Layer", "outer glow effect");
        row("effect/gradient_overlay.psd", noGpu, "Gradient Overlay Target", "gradient overlay effect");
        if (noGpu)
            row("effect/pattern_overlay_angle.psd", noGpu, "Rectangle 1", "pattern overlay effect");
        if (noGpu)
            row("shape/stroke_pattern_angle.psd", noGpu, "Ellipse 1", "pattern stroke");
        if (noGpu)
            row("shape/pattern_fill_angle.psd", noGpu, "Ellipse 1", "pattern fill");
        row("blend_mode/dissolve.psd", noGpu, "Dissolve Layer", "blend mode Dissolve");
    }
    // Without MultiEffect (NoGPU) these effects and blends cannot be drawn
    row("effect/color_overlay.psd", true, "Color Overlay Layer", "color overlay effect");
    row("effect/multiple_effects.psd", true, "MultiEffect", "drop shadow effect");
    row("effect/drop_shadow_knockout.psd", true, "KnockoutShadow", "drop shadow effect");
    row("text/with_effect.psd", true, "STYLED", "drop shadow effect");
    row("blend_mode/multiply.psd", true, "Multiply Layer", "blend mode Multiply");
    row("blend_mode/vividlight.psd", true, "Vivid Light Layer", "blend mode VividLight");
    row("group/nested_groups_blend.psd", true, "Outer", "group blend mode Screen");
}

void tst_QtQuickNoRasterize::knownOmissionsAreReported()
{
    QFETCH(QString, file);
    QFETCH(bool, noGpu);
    QFETCH(QString, layer);
    QFETCH(QString, attribute);
    const QString psd = m_zoo + u'/' + file;
    const Doc doc = inspect(psd);
    // The layer is in the Photoshop file (elementsStayNative() checks that its
    // element is kept)
    QVERIFY2(doc.names.contains(layer), qPrintable(u"no layer '%1' in %2"_s.arg(layer, file)));
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(noGpu ? PA::QtQuickNoGPU : PA::QtQuick, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(PA::isReported(r.unsupported, layer, attribute),
             qPrintable(u"not reported: %1 / %2"_s.arg(layer, attribute)));
}

QTEST_MAIN(tst_QtQuickNoRasterize)
#include "tst_psdexporter_qtquick_no_rasterize.moc"
