// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Cross-exporter test of the owner's export policy of 2026-12-23: what a target
// cannot express natively stays unsupported. For every exporter (QtQuick with
// EffectMaker, QtQuick NoGPU, Qt for MCUs, Slint, LVGL, Flutter, React Native):
//
//  (a) elementKept         a layer with an attribute the exporter cannot
//                          express keeps its element in the generated code
//                          (and, where it has one, its supported fill colour)
//  (b) omissionReported    the omission is reported through
//                          QPsdExporterPlugin::reportUnsupported(): a warning
//                          naming the layer and the attribute, and a
//                          "layer<TAB>attribute" line in unsupported_attributes.txt
//  (c) noGeneratedImage    the export writes no image for that layer: the only
//                          images are those of the fixture's image layers
//  (d) noLayersWritesMerged a PSD without layers still writes its merged image;
//      noWholeScreenMerged a PSD with layers and a blend mode writes no
//                          whole-screen merged image (NoGPU and Qt for MCUs are
//                          the targets that used to do it; all are checked)
//  (e) hintMarkedLayerIsImage a layer a person marked for image export (Native
//                          Button + imageSource, as in export_hint_image) is
//                          still exported as an image
//
// The PSDs come from ../shared/policyfixtures.h (written with QPsdWriter). They
// are no ground truth: nothing here compares pixels with them. The attribute of
// each row is the one the exporter cannot express according to
// docs/export_unsupported_inventory.md and that it reports today.
//
// If a row fails, the exporter is at fault: report it, do not loosen the row.

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;

namespace {

QStringList g_warnings;
QtMessageHandler g_previous = nullptr;

void collectWarnings(QtMsgType type, const QMessageLogContext &context, const QString &msg)
{
    if (type == QtWarningMsg)
        g_warnings.append(msg);
    if (g_previous)
        g_previous(type, context, msg);
}

// How the generated code of an exporter spells an element
enum class Family { Qml, Slint, Lvgl, Flutter, ReactNative };

Family familyOf(PA::Exporter e)
{
    switch (e) {
    case PA::QtQuick:
    case PA::QtQuickNoGPU:
    case PA::QtForMCU: return Family::Qml;
    case PA::Slint: return Family::Slint;
    case PA::LVGL: return Family::Lvgl;
    case PA::Flutter: return Family::Flutter;
    case PA::ReactNative: return Family::ReactNative;
    }
    return Family::Qml;
}

// Kind of element the feature layer must stay
enum class Kind { Shape, Text, Image };

// Element of a shape layer: its rectangle as the exporter writes it
QString shapePattern(Family f, const QRect &r)
{
    const QString x = QString::number(r.x()), y = QString::number(r.y());
    const QString w = QString::number(r.width()), h = QString::number(r.height());
    switch (f) {
    case Family::Qml:
        return u"height: "_s + h + u"\\s+width: "_s + w + u"\\s+x: "_s + x + u"\\s+y: "_s + y + u"\\b"_s;
    case Family::Slint:
        return u"height: "_s + h + u"px;\\s+width: "_s + w + u"px;\\s+x: "_s + x + u"px;\\s+y: "_s + y + u"px;"_s;
    case Family::Lvgl:
        return u"lv_obj_set_pos\\((\\w+), "_s + x + u", "_s + y + u"\\);\\s*lv_obj_set_size\\(\\1, "_s
                + w + u", "_s + h + u"\\);"_s;
    case Family::Flutter:
        return u"Positioned\\(\\s*height: "_s + h + u",\\s*left: "_s + x + u",\\s*top: "_s + y
                + u",\\s*width: "_s + w + u",\\s*child: Container\\("_s;
    case Family::ReactNative:
        // a View of the rectangle, or (a shape with a native stroke) its
        // outline as a react-native-svg Path
        return u"(?:left: "_s + x + u",\\s*top: "_s + y + u",\\s*width: "_s + w + u",\\s*height: "_s + h
                + u",|d=\"M 0 0 L "_s + w + u" 0 L "_s + w + u' ' + h + u" L 0 "_s + h + u" L 0 0 Z\")"_s;
    }
    return {};
}

// A solid fill colour as the exporter writes it
QString colorPattern(Family f, const QColor &c)
{
    const QString hex = c.name(QColor::HexRgb).mid(1); // rrggbb, lower case
    switch (f) {
    case Family::Qml: return u"color: \"#ff"_s + hex + u'"';
    case Family::Slint: return u"background: #"_s + hex + u';';
    case Family::Lvgl: return u"lv_color_hex\\(0x"_s + hex + u"\\)"_s;
    case Family::Flutter:
        return u"Color\\.fromARGB\\(255, %1, %2, %3\\)"_s.arg(c.red()).arg(c.green()).arg(c.blue());
    case Family::ReactNative: return u"['\"]#"_s + hex.toUpper() + u"['\"]"_s; // style value or SVG attribute
    }
    return {};
}

// Element of a text layer showing `text`
QString textPattern(Family f, const QString &text)
{
    const QString t = QRegularExpression::escape(text);
    switch (f) {
    case Family::Qml:
    case Family::Slint: return u"Text\\s*\\{[^}]*text: \""_s + t + u'"';
    case Family::Lvgl: return u"lv_label_set_text\\(\\w+, \""_s + t + u"\"\\)"_s;
    case Family::Flutter: return u"Text\\(\\s*\""_s + t + u'"';
    case Family::ReactNative: return u"<Text[^>]*>\\{'"_s + t + u"'\\}</Text>"_s;
    }
    return {};
}

// Element of an image layer: a reference to its own image file
QString imagePattern(Family f, const QString &fileName)
{
    const QString n = QRegularExpression::escape(fileName);
    switch (f) {
    case Family::Qml: return u"source: \"images/"_s + n + u'"';
    case Family::Slint: return u"@image-url\\(\"images/"_s + n + u"\"\\)"_s;
    case Family::Lvgl: return u"\"A:images/"_s + n + u'"';
    case Family::Flutter: return u"\"assets/images/"_s + n + u'"';
    case Family::ReactNative: return u"require\\('\\.\\./assets/images/"_s + n + u"'\\)"_s;
    }
    return {};
}

// File name every exporter gives a layer's image: snake_case of the name
QString imageFileName(const QString &layerName)
{
    return layerName.toLower().replace(u' ', u'_') + u".png"_s;
}

bool hasMergedImage(const QStringList &images)
{
    for (const QString &i : images) {
        if (QFileInfo(i).fileName().contains(u"merged"_s, Qt::CaseInsensitive))
            return true;
    }
    return false;
}

QString toText(const QList<PA::UnsupportedEntry> &entries)
{
    QStringList lines;
    for (const auto &e : entries)
        lines << u'\'' + e.first + u"' / "_s + e.second;
    return lines.join(u"; "_s);
}

struct Feature {
    QString layer;
    Kind kind;
    QRect rect;        // Shape: its rectangle
    QColor fill;       // Shape: its supported solid fill (invalid: none)
    QStringList imageLayers; // image layers of the fixture (their images are allowed)
};

} // namespace

class tst_PsdExporterPolicy : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void cleanupTestCase();

    void elementKept_data() { unsupportedRows(); }
    void elementKept();
    void omissionReported_data() { unsupportedRows(); }
    void omissionReported();
    void noGeneratedImage_data() { unsupportedRows(); }
    void noGeneratedImage();

    void noLayersWritesMerged_data() { exporterRows(); }
    void noLayersWritesMerged();
    void noWholeScreenMerged_data();
    void noWholeScreenMerged();

    void hintMarkedLayerIsImage_data() { exporterRows(); }
    void hintMarkedLayerIsImage();

private:
    void unsupportedRows();
    void exporterRows();
    // Exports the row's fixture once per test function call
    PA::ExportResult exportRow(QTemporaryDir *out, QStringList *warnings = nullptr);

    QTemporaryDir m_psdDir;
    QMap<QString, QString> m_psds;
    QHash<QString, Feature> m_features; // fixture id -> feature layer
};

void tst_PsdExporterPolicy::initTestCase()
{
    QVERIFY(m_psdDir.isValid());
    QString error;
    m_psds = PF::writeAll(m_psdDir.path(), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));

    const QString pixel = QString::fromLatin1(PF::PixelLayerName);
    m_features.insert(QString::fromLatin1(PF::GradientDiamondId),
                      { QString::fromLatin1(PF::GradientShapeLayerName), Kind::Shape, PF::GradientShapeRect, {}, { pixel } });
    m_features.insert(QString::fromLatin1(PF::GradientAngleId),
                      { QString::fromLatin1(PF::GradientShapeLayerName), Kind::Shape, PF::GradientShapeRect, {}, { pixel } });
    m_features.insert(QString::fromLatin1(PF::EffectsShapeId),
                      { QString::fromLatin1(PF::EffectsShapeLayerName), Kind::Shape, PF::FeatureRect,
                        PF::EffectsShapeFillColor, { pixel } });
    m_features.insert(QString::fromLatin1(PF::TextStrokeId),
                      { QString::fromLatin1(PF::TextLayerName), Kind::Text, {}, {}, { pixel } });
    m_features.insert(QString::fromLatin1(PF::DissolveId),
                      { QString::fromLatin1(PF::DissolveLayerName), Kind::Image, {}, {},
                        { pixel, QString::fromLatin1(PF::DissolveLayerName) } });
    m_features.insert(QString::fromLatin1(PF::MultiplyId),
                      { QString::fromLatin1(PF::MultiplyLayerName), Kind::Image, {}, {},
                        { pixel, QString::fromLatin1(PF::MultiplyLayerName) } });

    g_previous = qInstallMessageHandler(collectWarnings);
}

void tst_PsdExporterPolicy::cleanupTestCase()
{
    qInstallMessageHandler(g_previous);
}

// One row per exporter and unsupported attribute it reports today.
void tst_PsdExporterPolicy::unsupportedRows()
{
    QTest::addColumn<int>("exporter");
    QTest::addColumn<QString>("fixture");
    QTest::addColumn<QString>("attribute");

    const auto add = [](PA::Exporter e, const char *fixture, const QString &attribute) {
        QTest::addRow("%s %s", PA::label(e), qPrintable(attribute))
            << int(e) << QString::fromLatin1(fixture) << attribute;
    };

    for (const PA::Exporter e : PA::allExporters()) {
        // No exporter draws a diamond gradient natively (inventory: fills),
        // except LVGL for right angles (the fixture's 90 degrees): four
        // quadrant lv_obj with linear gradients, nothing to report; React
        // Native draws it as SVG quadrants with LinearGradients, Slint as
        // quadrants with linear gradients (slint_diamond); QtQuick
        // (GPU) with a ShaderEffect (qtquick_gradient_diamond), Flutter with
        // a FragmentProgram (flutter_diamond_native)
        if (e != PA::LVGL && e != PA::ReactNative && e != PA::QtQuick && e != PA::Flutter
            && e != PA::Slint)
            add(e, PF::GradientDiamondId, u"diamond gradient fill"_s);

        // Flutter draws the outer glow, the stroke effect and Dissolve
        // natively and reports none of them: no row. React Native draws the
        // stroke effect natively (react-native-svg), LVGL as the object's
        // outline, and the yellow outer glow as an additive shadow object
        // (lvgl_box_shadow). QtQuick (EffectMaker) draws Dissolve with a
        // shader, and so the outer glow (qtquick_outer_glow); NoGPU and Qt
        // for MCUs cannot.
        if (e != PA::Flutter) {
            // Slint draws it as a drop shadow without offset
            if (e != PA::QtQuick && e != PA::Slint && e != PA::LVGL)
                add(e, PF::EffectsShapeId, u"outer glow effect"_s);
            if (e != PA::ReactNative && e != PA::LVGL)
                add(e, PF::EffectsShapeId, u"stroke effect"_s);
            if (e != PA::QtQuick)
                add(e, PF::DissolveId, u"blend mode Dissolve"_s);
        }
        // Multiply: QtQuick (EffectMaker) blends natively, LVGL, Flutter and
        // React Native (mixBlendMode) draw it natively too, and Slint where
        // the colours beneath are known, as in this fixture
        // (slint_blend_adjust); the others cannot.
        if (e == PA::QtQuickNoGPU || e == PA::QtForMCU)
            add(e, PF::MultiplyId, u"blend mode Multiply"_s);
        // Stroke effect on text: the QML targets and Flutter draw an outline
        if (e == PA::Slint || e == PA::LVGL || e == PA::ReactNative)
            add(e, PF::TextStrokeId, u"stroke effect"_s);
        // Angle gradient: React Native draws it as SVG wedges, the others
        // have a conic gradient
    }
}

void tst_PsdExporterPolicy::exporterRows()
{
    QTest::addColumn<int>("exporter");
    for (const PA::Exporter e : PA::allExporters())
        QTest::newRow(PA::label(e)) << int(e);
}

PA::ExportResult tst_PsdExporterPolicy::exportRow(QTemporaryDir *out, QStringList *warnings)
{
    QFETCH(int, exporter);
    QFETCH(QString, fixture);
    g_warnings.clear();
    const PA::ExportResult r = PA::exportWith(PA::Exporter(exporter), m_psds.value(fixture), out);
    if (warnings)
        *warnings = g_warnings;
    return r;
}

// (a)
void tst_PsdExporterPolicy::elementKept()
{
    QFETCH(int, exporter);
    QFETCH(QString, fixture);
    QTemporaryDir out;
    const PA::ExportResult r = exportRow(&out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(!r.code.isEmpty(), "no generated code");

    const Family f = familyOf(PA::Exporter(exporter));
    const Feature feature = m_features.value(fixture);
    QStringList patterns;
    switch (feature.kind) {
    case Kind::Shape:
        patterns << shapePattern(f, feature.rect);
        if (feature.fill.isValid()) // the supported attribute stays
            patterns << colorPattern(f, feature.fill);
        break;
    case Kind::Text:
        patterns << textPattern(f, QString::fromLatin1(PF::TextContent));
        break;
    case Kind::Image:
        patterns << imagePattern(f, imageFileName(feature.layer));
        break;
    }
    for (const QString &p : std::as_const(patterns)) {
        const QRegularExpression re(p);
        QVERIFY2(re.isValid(), qPrintable(re.errorString()));
        QVERIFY2(re.match(r.code).hasMatch(),
                 qPrintable(u"element of '"_s + feature.layer + u"' not kept (no match for "_s + p
                            + u") in:\n"_s + r.code));
    }
}

// (b)
void tst_PsdExporterPolicy::omissionReported()
{
    QFETCH(QString, fixture);
    QFETCH(QString, attribute);
    QTemporaryDir out;
    QStringList warnings;
    const PA::ExportResult r = exportRow(&out, &warnings);
    QVERIFY2(r.ok, qPrintable(r.error));
    const QString layer = m_features.value(fixture).layer;

    // The report file has the exact line
    QFile file(QDir(r.dir).filePath(QPsdExporterPlugin::unsupportedReportFileName()));
    QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(file.fileName() + u" not written"_s));
    const QStringList lines = QString::fromUtf8(file.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n")).split(u'\n', Qt::SkipEmptyParts);
    QVERIFY2(lines.contains(layer + u'\t' + attribute),
             qPrintable(u"no line '"_s + layer + u"\\t"_s + attribute + u"' in:\n"_s + lines.join(u'\n')));
    QVERIFY(PA::isReported(r.unsupported, layer, attribute));

    // The warning names the layer and the attribute
    bool warned = false;
    for (const QString &w : std::as_const(warnings)) {
        warned = warned || (w.contains(u"exporter"_s) && w.contains(u'\'' + layer + u'\'')
                            && w.contains(attribute) && w.contains(u"not supported"_s));
    }
    QVERIFY2(warned, qPrintable(u"no warning for '"_s + layer + u"' / "_s + attribute + u" in:\n"_s
                                + warnings.join(u'\n')));
}

// (c)
void tst_PsdExporterPolicy::noGeneratedImage()
{
    QFETCH(QString, fixture);
    QTemporaryDir out;
    const PA::ExportResult r = exportRow(&out);
    QVERIFY2(r.ok, qPrintable(r.error));
    const Feature feature = m_features.value(fixture);

    // Only the images of the fixture's image layers, one file each at most
    QSet<QString> allowed;
    for (const QString &layer : feature.imageLayers)
        allowed.insert(imageFileName(layer));
    QSet<QString> seen;
    for (const QString &image : r.images) {
        const QString name = QFileInfo(image).fileName();
        QVERIFY2(allowed.contains(name),
                 qPrintable(u"generated image '"_s + image + u"' (allowed: image layers only); report: "_s
                            + toText(r.unsupported)));
        QVERIFY2(!seen.contains(name), qPrintable(u"image written twice: "_s + image));
        seen.insert(name);
    }
    QVERIFY2(!hasMergedImage(r.images), qPrintable(r.images.join(u", "_s)));
}

// (d) the merged image of a PSD without layers is kept
void tst_PsdExporterPolicy::noLayersWritesMerged()
{
    QFETCH(int, exporter);
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::Exporter(exporter),
                                              m_psds.value(QString::fromLatin1(PF::NoLayersId)), &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(r.images.size(), 1);
    QVERIFY2(hasMergedImage(r.images), qPrintable(r.images.join(u", "_s)));
    const QImage merged(QDir(r.dir).filePath(r.images.first()));
    QVERIFY2(!merged.isNull(), qPrintable(r.images.first()));
    QCOMPARE(merged.size(), QSize(PF::CanvasWidth, PF::CanvasHeight));
    // The code shows it
    QVERIFY2(r.code.contains(QFileInfo(r.images.first()).fileName()), qPrintable(r.code));
}

// (d) no whole-screen merged image for a PSD with layers and a blend mode
void tst_PsdExporterPolicy::noWholeScreenMerged_data()
{
    QTest::addColumn<int>("exporter");
    QTest::addColumn<QString>("fixture");
    for (const PA::Exporter e : PA::allExporters()) {
        QTest::addRow("%s multiply", PA::label(e)) << int(e) << QString::fromLatin1(PF::MultiplyId);
        QTest::addRow("%s dissolve", PA::label(e)) << int(e) << QString::fromLatin1(PF::DissolveId);
    }
}

void tst_PsdExporterPolicy::noWholeScreenMerged()
{
    QFETCH(int, exporter);
    QFETCH(QString, fixture);
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::Exporter(exporter), m_psds.value(fixture), &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(!hasMergedImage(r.images), qPrintable(r.images.join(u", "_s)));
    // Both layers stay elements of their own
    const Family f = familyOf(PA::Exporter(exporter));
    const Feature feature = m_features.value(fixture);
    for (const QString &layer : feature.imageLayers) {
        const QRegularExpression re(imagePattern(f, imageFileName(layer)));
        QVERIFY2(re.match(r.code).hasMatch(), qPrintable(layer + u" is no element in:\n"_s + r.code));
    }
}

// (e) Native Button whose imageSource is the effects shape: the shape is
// exported as the button's image although nothing else of it may be baked.
void tst_PsdExporterPolicy::hintMarkedLayerIsImage()
{
    QFETCH(int, exporter);
    const auto which = PA::Exporter(exporter);
    const QString marked = QString::fromLatin1(PF::EffectsShapeLayerName);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_psds.value(QString::fromLatin1(PF::EffectsShapeId)));
    bool marking = false;
    for (int i = 0; i < model.rowCount({}); ++i) {
        const QModelIndex index = model.index(i, 0, {});
        const auto *item = model.layerItem(index);
        QVERIFY(item);
        if (item->name() == marked)
            QCOMPARE(item->type(), QPsdAbstractLayerItem::Shape);
        if (item->name() != QLatin1StringView(PF::PixelLayerName))
            continue;
        // What a person sets in the exporter UI: Native, Button, Image = the shape
        auto hint = model.layerHint(index);
        hint.type = QPsdExporterTreeItemModel::ExportHint::Native;
        hint.baseElement = QPsdExporterTreeItemModel::ExportHint::Button;
        hint.id = u"policyButton"_s;
        hint.imageSource = marked;
        model.setLayerHint(index, hint);
        marking = true;
    }
    QVERIFY(marking);

    auto *plugin = QPsdExporterPlugin::plugin(PA::pluginKey(which));
    QVERIFY(plugin);
    // Plugins are shared instances: put the effect mode back afterwards
    const bool setsMode = which == PA::QtQuick || which == PA::QtQuickNoGPU;
    const QVariant previousMode = setsMode ? plugin->property("effectMode") : QVariant();
    if (setsMode)
        QVERIFY(plugin->setProperty("effectMode", which == PA::QtQuickNoGPU ? "NoGPU" : "EffectMaker"));
    QTemporaryDir out;
    out.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const bool ok = plugin->exportTo(&model, out.path(), config);
    if (setsMode)
        plugin->setProperty("effectMode", previousMode);
    QVERIFY(ok);

    const QString fileName = imageFileName(marked);
    const QStringList images = PA::listImageFiles(out.path());
    QString written;
    for (const QString &image : images) {
        if (QFileInfo(image).fileName() == fileName)
            written = image;
    }
    QVERIFY2(!written.isEmpty(), qPrintable(marked + u": no image written; images: "_s + images.join(u", "_s)));
    const QImage image(QDir(out.path()).filePath(written));
    QVERIFY2(!image.isNull() && !image.size().isEmpty(), qPrintable(written));

    const QString code = PA::readGeneratedCode(out.path());
    // QML puts it in the button's icon.source; the others in an image element
    const QRegularExpression re(imagePattern(familyOf(which), fileName));
    QVERIFY2(re.match(code).hasMatch(), qPrintable(marked + u" is not used as an image in:\n"_s + code));
}

QTEST_MAIN(tst_PsdExporterPolicy)
#include "tst_psdexporter_policy.moc"
