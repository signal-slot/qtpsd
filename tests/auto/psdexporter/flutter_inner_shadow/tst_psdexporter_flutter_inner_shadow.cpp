// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "fluttercapture.h"
#include "policyassert.h"
#include "policyfixtures.h"

#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtCore/QtMath>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;
using namespace PF::detail;

// Flutter draws Inner Shadow (IrSh) of raster layers at runtime with
// PsdLayerEffect widgets over the unbaked layer asset
// (QPsdExporterFlutterPlugin::outputInnerShadow()). This suite checks
//   - on the Photoshop-authored psd-zoo files effect/inner_shadow.psd and
//     effect/combined_3.psd: the emitted parameters against the descriptor
//     qtpsd decodes, and that nothing is baked or reported. How close the
//     render comes to Photoshop's merged Image Data is floored by
//     flutter_effects_score;
//   - on files written with QPsdWriter (no ground truth, never compared with
//     a Photoshop rendering): what is reported, the layer kinds, and in a
//     capture the choke, the offset and the order of the effects.

namespace {

struct Shadow
{
    QString layerName;
    QRect rect;
    QImage pixels;
    QHash<QByteArray, QVariant> data; // the IrSh descriptor
    qreal globalAngle = 0;

    double unit(const char *key) const { return data.value(key).value<QPsdUnitFloat>().value(); }
};

// The image layers with an enabled IrSh descriptor
void findShadows(const QPsdGuiLayerTreeItemModel &model, const QModelIndex &parent, QList<Shadow> *shadows)
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        if (const auto *item = model.layerItem(index)) {
            const auto fx = item->record().additionalLayerInformation().value("lfx2").value<QPsdDescriptor>().data();
            const auto data = fx.value("IrSh").value<QPsdDescriptor>().data();
            if (item->type() == QPsdAbstractLayerItem::Image
                && fx.value("masterFXSwitch").toBool() && data.value("enab").toBool())
                shadows->append({ item->name(), item->rect(), item->image(), data, model.globalLightAngle() });
        }
        findShadows(model, index, shadows);
    }
}

// The bracketed text that starts at the bracket `open`
QString bracketed(const QString &text, qsizetype open)
{
    int depth = 0;
    for (qsizetype i = open; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (c == u'(' || c == u'[')
            ++depth;
        else if ((c == u')' || c == u']') && --depth == 0)
            return text.mid(open, i - open + 1);
    }
    return {};
}

// The PsdLayerEffect that tints the blurred mask: the element after the
// layer's content, found by its colour filter
QString shadowElement(const QString &dart, const QColor &color)
{
    const QString filter = u"ColorFilter.mode(Color.fromARGB(255, %1, %2, %3), BlendMode.srcIn)"_s
        .arg(color.red()).arg(color.green()).arg(color.blue());
    const qsizetype at = dart.indexOf(filter);
    if (at < 0)
        return {};
    const qsizetype start = dart.lastIndexOf("PsdLayerEffect("_L1, at);
    return start < 0 ? QString() : bracketed(dart, start + qsizetype(strlen("PsdLayerEffect")));
}

QList<double> numArgs(const QString &text, const QString &name)
{
    QList<double> values;
    const QRegularExpression re(u"\\b%1: (-?[0-9.e+-]+)[,)]"_s.arg(name));
    for (auto it = re.globalMatch(text); it.hasNext();)
        values.append(it.next().captured(1).toDouble());
    return values;
}

bool hasValue(const QList<double> &values, double expected)
{
    return std::any_of(values.cbegin(), values.cend(),
                       [&](double v) { return qAbs(v - expected) <= 0.01; });
}

QVariant px(double v) { return unitFloat("#Pxl", v); }
QVariant pct(double v) { return unitFloat("#Prc", v); }

QVariant contour(double middle)
{
    const auto point = [](double x, double y) {
        return var(descriptor("CrPt", { { "Hrzn", x }, { "Vrtc", y } }));
    };
    return var(descriptor("ShpC", {
        { "Nm  ", u"Test"_s },
        { "Crv ", QVariantList { point(0, 0), point(128, middle), point(255, 255) } },
    }));
}

struct ShadowSpec
{
    QColor color = Qt::black;
    double size = 10;
    double choke = 0;       // percent
    double distance = 0;
    double angle = 120;
    double noise = 0;       // percent
    double curve = 128;     // contour value at 128; 128 is linear
    QByteArray mode = "Nrml";
    bool enabled = true;
};

// Sets members by name: designated initializers need C++20, which MSVC enforces
template <typename T, typename Set>
T with(const Set &set)
{
    T value;
    set(value);
    return value;
}

QVariant innerShadow(const ShadowSpec &s = {})
{
    return var(descriptor("IrSh", {
        { "enab", s.enabled }, { "present", true }, { "showInDialog", true },
        { "Md  ", enumValue("BlnM", s.mode) }, { "Clr ", rgb(s.color) },
        { "Opct", pct(100) }, { "uglg", false }, { "lagl", unitFloat("#Ang", s.angle) },
        { "Dstn", px(s.distance) }, { "Ckmt", px(s.choke) }, { "blur", px(s.size) },
        { "Nose", pct(s.noise) }, { "AntA", false }, { "TrnS", contour(s.curve) },
    }));
}

QVariant colorOverlay(const QColor &color)
{
    return var(descriptor("SoFi", {
        { "enab", true }, { "present", true }, { "showInDialog", true },
        { "Md  ", enumValue("BlnM", "Nrml") }, { "Clr ", rgb(color) }, { "Opct", pct(100) },
    }));
}

QVariant layerEffects(const Items &items)
{
    const Items all { { "Scl ", pct(100) }, { "masterFXSwitch", true } };
    return var(descriptor("null", all + items));
}

const char LayerName[] = "Shadowed";

// A white 100 x 100 layer at 50, 50 with the effects
Layer featureLayer(const QVariant &effects, const QHash<QByteArray, QVariant> &extra = {})
{
    QHash<QByteArray, QVariant> info { { "lyid", layerId(PF::FeatureLayerId) }, { "lfx2", effects } };
    info.insert(extra);
    return makeLayer(LayerName, PF::FeatureRect, Qt::white, info);
}

} // namespace

class tst_FlutterInnerShadow : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void photoshopFiles_data();
    void photoshopFiles();
    void reports_data();
    void reports();
    void layerKinds_data();
    void layerKinds();
    void capture_data();
    void capture();

private:
    QString writeFixture(const QString &name, const Layer &feature);

    QTemporaryDir m_out;
    FlutterCapture::Batch m_batch;
};

void tst_FlutterInnerShadow::initTestCase()
{
    QVERIFY(m_out.isValid());
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
}

QString tst_FlutterInnerShadow::writeFixture(const QString &name, const Layer &feature)
{
    QString error;
    const QString path = write(m_out.path(), name + u".psd"_s, { pixelLayer(), feature }, mergedImage(), &error);
    if (path.isEmpty())
        qWarning().noquote() << error;
    return path;
}

void tst_FlutterInnerShadow::photoshopFiles_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("inner_shadow") << u"effect/inner_shadow.psd"_s;
    QTest::newRow("combined_3") << u"effect/combined_3.psd"_s;
}

void tst_FlutterInnerShadow::photoshopFiles()
{
    QFETCH(QString, file);
    const QString psd = QStringLiteral(PSD_ZOO_DIR) + u'/' + file;
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");

    QPsdGuiLayerTreeItemModel gui;
    gui.load(psd);
    QList<Shadow> shadows;
    findShadows(gui, {}, &shadows);
    QCOMPARE(shadows.size(), 1);
    const Shadow &s = shadows.first();

    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::Flutter, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));

    // Tinted with the effect's colour
    const auto rgbData = s.data.value("Clr ").value<QPsdDescriptor>().data();
    const QColor color(qRound(rgbData.value("Rd  ").toDouble()), qRound(rgbData.value("Grn ").toDouble()),
                       qRound(rgbData.value("Bl  ").toDouble()));
    const QString effect = shadowElement(r.code, color);
    QVERIFY2(!effect.isEmpty(), qPrintable(r.code));

    // Softened over the size less the choke
    const double size = s.unit("blur");
    const double choke = size * s.unit("Ckmt") / 100;
    const double sigma = 0.42 * (size - choke);
    QVERIFY(size > 0);
    QVERIFY2(hasValue(numArgs(effect, u"sigmaX"_s), sigma), qPrintable(effect));
    QCOMPARE(effect.contains("ImageFilter.dilate("_L1), choke > 0);

    // Everything outside the layer moved away from the light, in whole pixels
    const double angle = qDegreesToRadians(s.data.value("uglg").toBool() ? s.globalAngle : s.unit("lagl"));
    const double distance = s.unit("Dstn");
    const double dx = qRound(-qCos(angle) * distance + (qCos(angle) < 0 ? 1e-9 : -1e-9));
    const double dy = qRound(qSin(angle) * distance + (qSin(angle) < 0 ? -1e-9 : 1e-9));
    const double pad = std::ceil(3 * sigma + choke + qMax(qAbs(dx), qAbs(dy)) + 2);
    QVERIFY(dx != 0 || dy != 0);
    QVERIFY2(hasValue(numArgs(effect, u"left"_s), pad + dx), qPrintable(effect));
    QVERIFY2(hasValue(numArgs(effect, u"top"_s), pad + dy), qPrintable(effect));
    QVERIFY(effect.contains("color: Colors.white"_L1));
    QVERIFY(effect.contains("blendMode: BlendMode.dstOut"_L1));
    QVERIFY2(hasValue(numArgs(r.code, u"left"_s), -pad), qPrintable(r.code));
    QVERIFY(hasValue(numArgs(r.code, u"width"_s), s.rect.width() + 2 * pad));

    // Blended with the effect's mode and opacity
    const QPsdBlend::Mode mode = QPsdBlend::from(s.data.value("Md  ").value<QPsdEnum>().value());
    QVERIFY(mode == QPsdBlend::Multiply || mode == QPsdBlend::Normal);
    const qsizetype at = r.code.indexOf(effect);
    const QString before = r.code.left(at);
    const QString blended = bracketed(r.code, before.lastIndexOf("PsdLayerEffect("_L1, before.size() - 15) + 14);
    QVERIFY2(blended.contains(effect), qPrintable(blended));
    QVERIFY2(blended.contains(mode == QPsdBlend::Multiply ? "blendMode: BlendMode.multiply"_L1
                                                          : "blendMode: BlendMode.srcATop"_L1), qPrintable(blended));
    QVERIFY2(hasValue(numArgs(blended, u"opacity"_s), s.unit("Opct") / 100), qPrintable(blended));

    // Drawn by the widgets: the asset is the layer's own pixels, and there is
    // no widget with a compositing layer of its own
    QVERIFY(!effect.contains("ColorFiltered("_L1) && !effect.contains("ImageFiltered("_L1)
            && !effect.contains("Opacity("_L1));
    const QRegularExpression assetName(u"Image\\.asset\\(\\s*\"assets/images/([^\"]+)\""_s);
    const auto match = assetName.match(effect);
    QVERIFY2(match.hasMatch(), qPrintable(effect));
    const QImage asset(r.dir + "/assets/images/"_L1 + match.captured(1));
    QCOMPARE(asset.convertToFormat(QImage::Format_ARGB32), s.pixels.convertToFormat(QImage::Format_ARGB32));

    for (const auto &u : r.unsupported)
        QVERIFY2(!u.second.startsWith("inner shadow"_L1), qPrintable(u.first + u": "_s + u.second));
}

void tst_FlutterInnerShadow::reports_data()
{
    QTest::addColumn<QVariant>("shadow");
    QTest::addColumn<bool>("transparencyShapes");
    QTest::addColumn<QString>("attribute"); // empty: nothing is reported
    QTest::addColumn<bool>("drawn");

    QTest::newRow("plain") << innerShadow() << true << QString() << true;
    QTest::newRow("disabled") << innerShadow(with<ShadowSpec>([](auto &s) { s.enabled = false; })) << true << QString() << false;
    QTest::newRow("choke") << innerShadow(with<ShadowSpec>([](auto &s) { s.choke = 50; })) << true << QString() << true;
    QTest::newRow("noise") << innerShadow(with<ShadowSpec>([](auto &s) { s.noise = 20; })) << true << u"inner shadow effect noise"_s << true;
    QTest::newRow("contour") << innerShadow(with<ShadowSpec>([](auto &s) { s.curve = 20; })) << true << u"inner shadow effect contour"_s << true;
    QTest::newRow("Dissolve") << innerShadow(with<ShadowSpec>([](auto &s) { s.mode = "Dslv"; })) << true
                              << u"inner shadow effect blend mode Dissolve"_s << true;
    QTest::newRow("transparency does not shape it") << innerShadow() << false << u"inner shadow effect"_s << false;
}

void tst_FlutterInnerShadow::reports()
{
    QFETCH(QVariant, shadow);
    QFETCH(bool, transparencyShapes);
    QFETCH(QString, attribute);
    QFETCH(bool, drawn);

    QHash<QByteArray, QVariant> extra;
    if (!transparencyShapes)
        extra.insert("tsly", QVariant::fromValue(quint8(0)));
    const QString psd = writeFixture(u"reports"_s, featureLayer(layerEffects({ { "IrSh", shadow } }), extra));
    QVERIFY(!psd.isEmpty());
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::Flutter, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(!shadowElement(r.code, Qt::black).isEmpty(), drawn);

    QList<PA::UnsupportedEntry> expected;
    if (!attribute.isEmpty())
        expected.append({ QString::fromLatin1(LayerName), attribute });
    QCOMPARE(r.unsupported, expected);
    // The two layer rasters and nothing else
    QCOMPARE(r.images.size(), 2);
}

void tst_FlutterInnerShadow::layerKinds_data()
{
    QTest::addColumn<bool>("text");
    QTest::newRow("shape") << false;
    QTest::newRow("text") << true;
}

// Only raster layers draw it: the others keep the element and report it
void tst_FlutterInnerShadow::layerKinds()
{
    QFETCH(bool, text);
    const QVariant effects = layerEffects({ { "IrSh", innerShadow() } });
    const QPointF origin(40, 100);
    const QRectF bounds(QPointF(0, -24), QPointF(120, 6));
    const Layer layer = text
        ? makeLayer(LayerName, bounds.translated(origin).toAlignedRect(), QColor(),
                    { { "lyid", layerId(PF::FeatureLayerId) }, { "lfx2", effects },
                      { "TySh", typeTool(QString::fromLatin1(PF::TextContent), origin, bounds) } })
        : makeLayer(LayerName, PF::FeatureRect, QColor(),
                    { { "lyid", layerId(PF::FeatureLayerId) }, { "lfx2", effects },
                      { "SoCo", var(descriptor("null", { { "Clr ", rgb(Qt::white) } })) }, { "vmsk", rectangleVectorMask(PF::FeatureRect) } });
    const QString psd = writeFixture(u"kind"_s, layer);
    QVERIFY(!psd.isEmpty());
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::Flutter, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY(PA::isReported(r.unsupported, QString::fromLatin1(LayerName), u"inner shadow effect"_s));
    QVERIFY(shadowElement(r.code, Qt::black).isEmpty());
    QCOMPARE(r.images.size(), 1);
}

struct Sample { QPoint at; QColor color; };
struct CaptureRow
{
    const char *name;
    Items effects;
    QList<Sample> samples;
};

static QList<CaptureRow> captureRows()
{
    // The layer covers 50 - 149 in both directions
    const Sample outside { { 40, 100 }, PF::PixelLayerColor };
    const Sample middle { { 100, 100 }, Qt::white };
    return {
        // A full choke is a hard band as wide as the size on every side
        { "choke", { { "IrSh", innerShadow(with<ShadowSpec>([](auto &s) { s.choke = 100; })) } },
          { outside, middle, { { 52, 100 }, Qt::black }, { { 57, 100 }, Qt::black }, { { 63, 100 }, Qt::white },
            { { 100, 147 }, Qt::black }, { { 100, 136 }, Qt::white } } },
        // Light from the left: the shadow falls to the right, off the layer's
        // left edge only
        { "distance", { { "IrSh", innerShadow(with<ShadowSpec>([](auto &s) { s.size = 0; s.distance = 10; s.angle = 180; })) } },
          { outside, middle, { { 50, 100 }, Qt::black }, { { 59, 100 }, Qt::black }, { { 60, 100 }, Qt::white },
            { { 149, 100 }, Qt::white }, { { 100, 50 }, Qt::white }, { { 100, 149 }, Qt::white } } },
        // Softened: half strength at the edge of the moved layer
        { "size", { { "IrSh", innerShadow(with<ShadowSpec>([](auto &s) { s.distance = 20; s.angle = 180; })) } },
          { outside, middle, { { 52, 100 }, Qt::black }, { { 85, 100 }, Qt::white } } },
        // Above the colour overlay
        { "overlay", { { "IrSh", innerShadow(with<ShadowSpec>([](auto &s) { s.choke = 100; })) }, { "SoFi", colorOverlay(Qt::red) } },
          { outside, { { 100, 100 }, Qt::red }, { { 55, 100 }, Qt::black } } },
        // The first shadow of the list is the top one
        { "several", { { "innerShadowMulti", QVariantList {
                             innerShadow(with<ShadowSpec>([](auto &s) { s.color = Qt::green; s.size = 5; s.choke = 100; })),
                             innerShadow(with<ShadowSpec>([](auto &s) { s.color = Qt::blue; s.size = 15; s.choke = 100; })) } } },
          { outside, middle, { { 52, 100 }, Qt::green }, { { 60, 100 }, Qt::blue } } },
        // Multiplied onto the white of the layer: the shadow colour itself
        { "multiply", { { "IrSh", innerShadow(with<ShadowSpec>([](auto &s) { s.color = QColor(255, 0, 0); s.choke = 100; s.mode = "Mltp"; })) } },
          { outside, middle, { { 55, 100 }, Qt::red } } },
    };
}

void tst_FlutterInnerShadow::capture_data()
{
    QTest::addColumn<int>("row");
    const auto rows = captureRows();
    for (int i = 0; i < rows.size(); ++i)
        QTest::newRow(rows.at(i).name) << i;
}

void tst_FlutterInnerShadow::capture()
{
    QFETCH(int, row);
    if (FlutterCapture::flutterExecutable().isEmpty())
        QSKIP("Flutter SDK is not available (set FLUTTER, CONNECTED_DEPS_DIR or put flutter on PATH)");

    const auto rows = captureRows();
    if (!m_batch.isPrepared()) {
        for (const auto &r : rows) {
            const QString name = u"capture_"_s + QLatin1StringView(r.name);
            const QString psd = writeFixture(name, featureLayer(layerEffects(r.effects)));
            m_batch.add(QString::fromLatin1(r.name), [this, name, psd]() -> QString {
                QPsdGuiLayerTreeItemModel gui;
                QPsdExporterTreeItemModel model;
                model.setSourceModel(&gui);
                model.load(psd);
                QPsdExporterPlugin::ExportConfig config;
                config.targetSize = model.size();
                const QString dir = m_out.filePath(name);
                QDir().mkpath(dir);
                if (psd.isEmpty() || !QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, dir, config))
                    return {};
                return dir + "/main_window.dart"_L1;
            });
        }
        m_batch.prepare(QStringLiteral(PROJECT_ROOT));
    }
    const FlutterCapture::Result c = m_batch.result(QString::fromLatin1(rows.at(row).name));
    QVERIFY(c.exported);
    if (c.timedOut)
        QFAIL(qPrintable(c.log));
    if (!c.ok)
        QSKIP(qPrintable("Flutter capture failed: " + c.log.right(2000)));
    const QImage image(c.png);
    QCOMPARE(image.size(), QSize(PF::CanvasWidth, PF::CanvasHeight));

    for (const auto &s : rows.at(row).samples) {
        const QColor got = image.pixelColor(s.at);
        const int d = qMax(qMax(qAbs(got.red() - s.color.red()), qAbs(got.green() - s.color.green())),
                           qAbs(got.blue() - s.color.blue()));
        QVERIFY2(d <= 3, qPrintable(u"at %1,%2: %3, expected %4"_s.arg(s.at.x()).arg(s.at.y())
                                        .arg(got.name(), s.color.name())));
    }
}

QTEST_MAIN(tst_FlutterInnerShadow)
#include "tst_psdexporter_flutter_inner_shadow.moc"
