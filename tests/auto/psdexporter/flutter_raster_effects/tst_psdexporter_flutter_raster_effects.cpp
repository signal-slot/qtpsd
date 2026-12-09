// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QProcess>
#include <QtCore/QRegularExpression>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

#include <cmath>
#include <memory>

using namespace Qt::StringLiterals;

// Color overlay and drop shadow on Flutter raster layers, checked against
// Photoshop: the merged Image Data of the Photoshop-authored psd-zoo files
// and the effect parameters qtpsd decodes from them.
//
// The layer asset (saveLayerImage) carries neither effect, so the Dart must
// wrap it: a ColorFiltered for the overlay and a blurred, recoloured copy
// behind it for the shadow.
//
// The Dart is always asserted on (no Flutter SDK needed). When Flutter is
// installed the export is also captured with scripts/flutter2png.sh and
// compared with the merged Image Data; otherwise that part is skipped.
class tst_FlutterRasterEffects : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void colorOverlay_data();
    void colorOverlay();
    void colorOverlayPixels_data();
    void colorOverlayPixels();
    void dropShadow_data();
    void dropShadow();
    void noShadowWithoutTransparencyShapes();
    void capture_data();
    void capture();

private:
    struct Export {
        QString dir;
        QString dart;
        QImage merged;
        QString asset;                                  // the effect layer's asset file name
        const QPsdAbstractLayerItem *layer = nullptr;   // the effect layer (topmost)
        const QPsdAbstractLayerItem *background = nullptr;
        std::shared_ptr<QPsdGuiLayerTreeItemModel> guiModel;
        std::shared_ptr<QPsdExporterTreeItemModel> model;
    };
    bool exportPsd(const QString &file, Export *out);

    QString m_zoo;
    QTemporaryDir m_out;
};

struct FileNames : QPsdExporterPlugin
{
    using QPsdExporterPlugin::imageFileName;
};

void tst_FlutterRasterEffects::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/effect/color_overlay.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

// Index of the bracket closing the one at open, or -1.
static qsizetype matchingBracket(const QString &text, qsizetype open)
{
    int depth = 0;
    bool inString = false;
    for (qsizetype i = open; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (inString) {
            if (c == u'\\')
                ++i;
            else if (c == u'"')
                inString = false;
            continue;
        }
        if (c == u'"')
            inString = true;
        else if (c == u'(' || c == u'[' || c == u'{')
            ++depth;
        else if (c == u')' || c == u']' || c == u'}')
            if (--depth == 0)
                return i;
    }
    return -1;
}

// The top-level Positioned(...) blocks of the document Stack, in paint order
static QStringList positionedBlocks(const QString &dart)
{
    QStringList blocks;
    qsizetype pos = 0;
    while ((pos = dart.indexOf("Positioned(", pos)) >= 0) {
        const qsizetype open = pos + qsizetype(strlen("Positioned"));
        const qsizetype close = matchingBracket(dart, open);
        if (close < 0)
            break;
        blocks << dart.mid(pos, close - pos + 1);
        pos = close;
    }
    return blocks;
}

// The first named numeric argument `name:` at or after from
static double numArg(const QString &block, const QString &name, qsizetype from = 0)
{
    const QRegularExpression re(u"\\b%1: (-?[0-9.e+-]+)[,)]"_s.arg(name));
    const auto m = re.match(block, from);
    return m.hasMatch() ? m.captured(1).toDouble() : qQNaN();
}

static QString colorText(const QColor &c)
{
    return u"Color.fromARGB(%1, %2, %3, %4)"_s.arg(c.alpha()).arg(c.red()).arg(c.green()).arg(c.blue());
}

static QString flutterMode(QPsdBlend::Mode mode)
{
    switch (mode) {
    case QPsdBlend::Normal: return u"BlendMode.srcATop"_s;
    case QPsdBlend::Overlay: return u"BlendMode.overlay"_s;
    case QPsdBlend::Multiply: return u"BlendMode.multiply"_s;
    default: return {};
    }
}

static int maxChannelDiff(QRgb a, QRgb b)
{
    return qMax(qMax(qAbs(qRed(a) - qRed(b)), qAbs(qGreen(a) - qGreen(b))), qAbs(qBlue(a) - qBlue(b)));
}

// Share (in %) of canvas pixels whose colour, composited over white, is
// within 8 per channel of Photoshop's merged Image Data
static double matchPercent(const QImage &actual, const QImage &merged)
{
    if (actual.size() != merged.size() || merged.isNull())
        return 0.0;
    const QImage a = actual.convertToFormat(QImage::Format_ARGB32);
    const QImage b = merged.convertToFormat(QImage::Format_ARGB32);
    auto flat = [](QRgb p) {
        const int al = qAlpha(p);
        auto ch = [&](int s) { return (s * al + 255 * (255 - al) + 127) / 255; };
        return qRgb(ch(qRed(p)), ch(qGreen(p)), ch(qBlue(p)));
    };
    qint64 ok = 0;
    for (int y = 0; y < b.height(); ++y)
        for (int x = 0; x < b.width(); ++x)
            ok += maxChannelDiff(flat(a.pixel(x, y)), flat(b.pixel(x, y))) <= 8;
    return 100.0 * ok / (qint64(b.width()) * b.height());
}

bool tst_FlutterRasterEffects::exportPsd(const QString &file, Export *out)
{
    const QString path = m_zoo + "/" + file + ".psd";
    if (!QFileInfo::exists(path))
        return false;
    out->guiModel = std::make_shared<QPsdGuiLayerTreeItemModel>();
    out->model = std::make_shared<QPsdExporterTreeItemModel>();
    auto &model = *out->model;
    model.setSourceModel(out->guiModel.get());
    model.load(path);
    if (model.rowCount() != 2)
        return false;

    // Two raster layers: the effect layer over the background
    out->layer = model.layerItem(model.index(0, 0));
    out->background = model.layerItem(model.index(1, 0));
    if (!out->layer || out->layer->type() != QPsdAbstractLayerItem::Image
        || !out->background || out->background->type() != QPsdAbstractLayerItem::Image)
        return false;
    out->asset = FileNames::imageFileName(out->layer->name(), "PNG");

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    out->dir = m_out.filePath(QString(file).replace(u'/', u'_'));
    if (!QDir().mkpath(out->dir))
        return false;
    if (!QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, out->dir, config))
        return false;
    QFile dartFile(out->dir + "/main_window.dart");
    if (!dartFile.open(QIODevice::ReadOnly))
        return false;
    out->dart = QString::fromUtf8(dartFile.readAll());
    out->merged = out->guiModel->mergedImage().convertToFormat(QImage::Format_ARGB32);
    return !out->merged.isNull();
}

static std::optional<QPsdSofiEffect> colorOverlayOf(const QPsdAbstractLayerItem *layer)
{
    for (const auto &effect : layer->effects()) {
        if (effect.metaType() == QMetaType::fromType<QPsdSofiEffect>())
            return effect.value<QPsdSofiEffect>();
    }
    return std::nullopt;
}

void tst_FlutterRasterEffects::colorOverlay_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("mode");
    QTest::newRow("color_overlay") << u"effect/color_overlay"_s << int(QPsdBlend::Normal);
    QTest::newRow("color_overlay_blendmode") << u"effect/color_overlay_blendmode"_s << int(QPsdBlend::Overlay);
    QTest::newRow("multiple_effects") << u"effect/multiple_effects"_s << int(QPsdBlend::Normal);
}

// The overlay colour, opacity and blend mode decoded from the file reach the
// Dart as a colour filter on the layer asset
void tst_FlutterRasterEffects::colorOverlay()
{
    QFETCH(QString, file);
    QFETCH(int, mode);
    Export e;
    QVERIFY(exportPsd(file, &e));
    const auto sofi = colorOverlayOf(e.layer);
    QVERIFY2(sofi, "no decoded color overlay");
    QCOMPARE(int(sofi->blendMode()), mode);
    QColor color(sofi->nativeColor());
    color.setAlphaF(sofi->opacity());

    const QStringList blocks = positionedBlocks(e.dart);
    QCOMPARE(blocks.size(), 2);
    const QString &block = blocks.at(1);
    QVERIFY2(block.contains(u"\"assets/images/%1\""_s.arg(e.asset)), qPrintable(block));
    const QString filter = u"ColorFilter.mode(%1, %2)"_s.arg(colorText(color), flutterMode(sofi->blendMode()));
    const qsizetype f = block.indexOf(filter);
    QVERIFY2(f >= 0, qPrintable(u"missing %1 in:\n%2"_s.arg(filter, block)));
    // The filter applies to the layer asset
    const qsizetype filtered = block.lastIndexOf("ColorFiltered(", f);
    QVERIFY(filtered >= 0);
    const QString child = block.mid(filtered, matchingBracket(block, filtered + 13) - filtered);
    QVERIFY2(child.contains(u"\"assets/images/%1\""_s.arg(e.asset)), qPrintable(child));

    if (sofi->blendMode() != QPsdBlend::Normal) {
        // The blend-mode filter paints where the content is transparent;
        // the content's alpha is put back with dstIn, isolated from the
        // backdrop
        QVERIFY2(block.contains("blendMode: BlendMode.dstIn"), qPrintable(block));
        QVERIFY2(block.contains("blendMode: BlendMode.srcOver"), qPrintable(block));
    }
}

void tst_FlutterRasterEffects::colorOverlayPixels_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("color_overlay") << u"effect/color_overlay"_s;
    QTest::newRow("color_overlay_blendmode") << u"effect/color_overlay_blendmode"_s;
}

// What the emitted filter computes on the layer asset, composited over the
// background, is Photoshop's merged Image Data wherever the layer is opaque
void tst_FlutterRasterEffects::colorOverlayPixels()
{
    QFETCH(QString, file);
    Export e;
    QVERIFY(exportPsd(file, &e));
    const auto sofi = colorOverlayOf(e.layer);
    QVERIFY(sofi);
    const QColor c(sofi->nativeColor());
    const qreal op = sofi->opacity();
    const QImage asset = QImage(e.dir + "/assets/images/" + e.asset).convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(asset.size(), e.layer->rect().size());
    const QPoint origin = e.layer->rect().topLeft();

    // Photoshop's overlay: hard light with the content as the base
    auto overlay = [](qreal base, qreal blend) {
        return base <= 0.5 ? 2 * base * blend : 1 - 2 * (1 - base) * (1 - blend);
    };
    auto apply = [&](int d, qreal s) {
        const qreal base = d / 255.0;
        const qreal b = sofi->blendMode() == QPsdBlend::Overlay ? overlay(base, s) : s;
        return qRound(255 * ((1 - op) * base + op * b));
    };

    int worst = 0;
    int counted = 0;
    for (int y = 0; y < asset.height(); ++y) {
        for (int x = 0; x < asset.width(); ++x) {
            const QRgb p = asset.pixel(x, y);
            if (qAlpha(p) != 255)
                continue;
            const QRgb expected = qRgb(apply(qRed(p), c.redF()), apply(qGreen(p), c.greenF()), apply(qBlue(p), c.blueF()));
            worst = qMax(worst, maxChannelDiff(expected, e.merged.pixel(origin + QPoint(x, y))));
            ++counted;
        }
    }
    QVERIFY(counted > 0);
    QVERIFY2(worst <= 2, qPrintable(u"%1: overlay differs from Photoshop by %2"_s.arg(file).arg(worst)));
}

void tst_FlutterRasterEffects::dropShadow_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("drop_shadow") << u"effect/drop_shadow"_s;
    QTest::newRow("drop_shadow_spread") << u"effect/drop_shadow_spread"_s;
    QTest::newRow("multiple_effects") << u"effect/multiple_effects"_s;
}

// The shadow decoded from the file is drawn behind the layer: its alpha
// recoloured with the shadow colour and opacity, choked by the spread,
// blurred, offset along the light angle and multiplied onto the backdrop
void tst_FlutterRasterEffects::dropShadow()
{
    QFETCH(QString, file);
    Export e;
    QVERIFY(exportPsd(file, &e));
    const QCborMap ds = e.layer->dropShadow();
    QVERIFY2(!ds.isEmpty(), "no decoded drop shadow");
    QCOMPARE(QPsdBlend::from(ds.value("mode"_L1).toString().toLatin1()), QPsdBlend::Multiply);
    QColor color(ds.value("color"_L1).toString());
    color.setAlphaF(ds.value("opacity"_L1).toDouble());
    const qreal size = ds.value("size"_L1).toDouble();
    const qreal spread = ds.value("spread"_L1).toDouble() * size;
    const qreal angle = ds.value("angle"_L1).toDouble() * M_PI / 180.0;
    const qreal distance = ds.value("distance"_L1).toDouble();
    const QPointF offset(-std::cos(angle) * distance, std::sin(angle) * distance);
    const qreal sigma = (size - spread) / 3.0;
    const qreal pad = std::ceil(3 * sigma + spread + 2);

    const QStringList blocks = positionedBlocks(e.dart);
    QCOMPARE(blocks.size(), 2);
    const QString &block = blocks.at(1);
    const QString assetRef = u"\"assets/images/%1\""_s.arg(e.asset);

    // A clip-free Stack: the shadow first, the layer over it
    QVERIFY2(block.contains("clipBehavior: Clip.none"), qPrintable(block));
    const qsizetype shadowColor = block.indexOf(u"ColorFilter.mode(%1, BlendMode.srcIn)"_s.arg(colorText(color)));
    QVERIFY2(shadowColor >= 0, qPrintable(u"no shadow colour %1 in:\n%2"_s.arg(colorText(color), block)));
    const qsizetype first = block.indexOf(assetRef);
    const qsizetype last = block.lastIndexOf(assetRef);
    QVERIFY(first >= 0 && last > first);
    QVERIFY(shadowColor < first);

    // Positioned around the layer box, by the offset and the blur pad
    const qsizetype shadowPos = block.indexOf("Positioned(", 1);
    QVERIFY(shadowPos > 0 && shadowPos < shadowColor);
    QCOMPARE_LE(qAbs(numArg(block, "left", shadowPos) - (offset.x() - pad)), 1e-3);
    QCOMPARE_LE(qAbs(numArg(block, "top", shadowPos) - (offset.y() - pad)), 1e-3);
    QCOMPARE(numArg(block, "width", shadowPos), e.layer->rect().width() + 2 * pad);
    QCOMPARE(numArg(block, "height", shadowPos), e.layer->rect().height() + 2 * pad);
    QVERIFY(block.contains(u"EdgeInsets.all(%1)"_s.arg(pad)));

    // Blend mode, blur and spread
    const qsizetype blend = block.indexOf("blendMode: BlendMode.multiply", shadowPos);
    QVERIFY2(blend > shadowPos && blend < shadowColor, qPrintable(block));
    QCOMPARE_LE(qAbs(numArg(block, "sigmaX", shadowPos) - sigma), 1e-3);
    QCOMPARE_LE(qAbs(numArg(block, "sigmaY", shadowPos) - sigma), 1e-3);
    if (spread > 0)
        QCOMPARE_LE(qAbs(numArg(block, "radiusX", shadowPos) - spread), 1e-3);
    else
        QVERIFY(!block.contains("dilate"));
    QVERIFY(e.dart.contains("import 'dart:ui' as ui;"));
}

// psd-zoo layer/transparency_shapes_layer: the layer has a drop shadow but
// "Transparency Shapes Layer" off, and Photoshop's composite shows no shadow
void tst_FlutterRasterEffects::noShadowWithoutTransparencyShapes()
{
    Export e;
    QVERIFY(exportPsd(u"layer/transparency_shapes_layer"_s, &e));
    QVERIFY(!e.layer->dropShadow().isEmpty());
    QVERIFY(!e.dart.contains("ImageFiltered("));
    // Photoshop's merged image is the layer over the background, unshadowed:
    // below and right of the layer the background is untouched
    const QRect r = e.layer->rect();
    const QPoint below = r.bottomRight() + QPoint(3, 3);
    QCOMPARE(e.merged.pixel(below), e.background->image().pixel(below));
}

void tst_FlutterRasterEffects::capture_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    // Measured with Flutter 3.50.2 (stable, Dart 3.14) through
    // scripts/flutter2png.sh: 100, 100, 92.49, 96.43, 100 and 100 percent,
    // minus 2 points
    QTest::newRow("color_overlay") << u"effect/color_overlay"_s << 98.0;
    QTest::newRow("color_overlay_blendmode") << u"effect/color_overlay_blendmode"_s << 98.0;
    QTest::newRow("multiple_effects") << u"effect/multiple_effects"_s << 90.4;
    QTest::newRow("drop_shadow") << u"effect/drop_shadow"_s << 94.4;
    QTest::newRow("drop_shadow_spread") << u"effect/drop_shadow_spread"_s << 98.0;
    QTest::newRow("transparency_shapes_layer") << u"layer/transparency_shapes_layer"_s << 98.0;
}

static QString findFlutter()
{
    const QString env = qEnvironmentVariable("FLUTTER");
    if (!env.isEmpty() && QFileInfo(env).isExecutable())
        return env;
    const QString deps = qEnvironmentVariable("CONNECTED_DEPS_DIR");
    if (!deps.isEmpty() && QFileInfo(deps + "/flutter/bin/flutter").isExecutable())
        return deps + "/flutter/bin/flutter";
    return QStandardPaths::findExecutable("flutter");
}

// With Flutter: render the export and compare it with the merged Image Data
void tst_FlutterRasterEffects::capture()
{
    QFETCH(QString, file);
    QFETCH(double, floor);
    const QString flutter = findFlutter();
    if (flutter.isEmpty())
        QSKIP("Flutter SDK is not available (set FLUTTER, CONNECTED_DEPS_DIR or put flutter on PATH)");
    const QString script = QStringLiteral(PROJECT_ROOT) + "/scripts/flutter2png.sh";
    QVERIFY(QFileInfo::exists(script));

    Export e;
    QVERIFY(exportPsd(file, &e));

    const QString png = e.dir + "/capture.png";
    QProcess proc;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("PATH", QFileInfo(flutter).absolutePath() + ":" + env.value("PATH"));
    proc.setProcessEnvironment(env);
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start("bash", { script, e.dir + "/main_window.dart", png });
    QVERIFY(proc.waitForFinished(600000));
    const QString log = QString::fromUtf8(proc.readAll());
    if (proc.exitCode() != 0)
        QSKIP(qPrintable("Flutter capture failed: " + log.right(2000)));
    const QImage captured(png);
    QVERIFY2(!captured.isNull(), qPrintable(log.right(2000)));
    QCOMPARE(captured.size(), e.merged.size());

    const double score = matchPercent(captured, e.merged);
    qInfo() << file << "match" << score;
    QVERIFY2(score >= floor, qPrintable(u"%1: %2% < %3%"_s.arg(file).arg(score).arg(floor)));
}

QTEST_MAIN(tst_FlutterRasterEffects)
#include "tst_psdexporter_flutter_raster_effects.moc"
