// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/qpsdblend.h>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QCborMap>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QColor>
#include <QtGui/QImage>
#include <QtTest/QtTest>

#include <cmath>
#include <memory>

using namespace Qt::StringLiterals;

// Satin and inner glow on Flutter raster layers, drawn natively over the
// unbaked layer asset (QPsdExporterFlutterPlugin::outputInnerEffects()).
// The expected values are the effect parameters qtpsd decodes from the
// Photoshop-authored psd-zoo files (QPsdAbstractLayerItem::satin() and
// innerGlow()); how close the render comes to Photoshop's merged Image Data
// is floored by flutter_effects_score.
//
// Every filter and blend of the effect is a PsdLayerEffect (one saveLayer
// whose Paint carries blend mode, opacity, colour and image filter), never a
// ColorFiltered or ImageFiltered: their compositing layers escape an
// enclosing saveLayer, which drops the blend and the opacity.
class tst_FlutterInnerEffects : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void satin();
    void innerGlow_data();
    void innerGlow();

private:
    struct Export {
        QString dir;
        QString dart;
        QString block;          // the Positioned(...) of the effect layer
        QString asset;          // its asset file name
        const QPsdAbstractLayerItem *layer = nullptr;
        QList<QPsdExporterPlugin::UnsupportedAttribute> unsupported;
        std::shared_ptr<QPsdGuiLayerTreeItemModel> guiModel;
        std::shared_ptr<QPsdExporterTreeItemModel> model;
    };
    bool exportPsd(const QString &file, bool satin, Export *out);
    static void verifyCommon(const Export &e, const QCborMap &effect, QPsdBlend::Mode defaultMode);

    QString m_zoo;
    QTemporaryDir m_out;
};

struct FileNames : QPsdExporterPlugin
{
    using QPsdExporterPlugin::imageFileName;
};

void tst_FlutterInnerEffects::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/effect/satin.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

// Index of the bracket closing the one at open, or -1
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

// Every value of the named numeric argument `name:` in text
static QList<double> numArgs(const QString &text, const QString &name)
{
    QList<double> values;
    const QRegularExpression re(u"\\b%1: (-?[0-9.e+-]+)[,)]"_s.arg(name));
    for (auto it = re.globalMatch(text); it.hasNext();)
        values.append(it.next().captured(1).toDouble());
    return values;
}

static bool hasValue(const QList<double> &values, double expected)
{
    for (double v : values) {
        if (qAbs(v - expected) <= 0.01)
            return true;
    }
    return false;
}

static QString colorText(const QColor &c)
{
    return u"Color.fromARGB(%1, %2, %3, %4)"_s.arg(c.alpha()).arg(c.red()).arg(c.green()).arg(c.blue());
}

static QString flutterMode(QPsdBlend::Mode mode)
{
    switch (mode) {
    case QPsdBlend::Normal: return u"BlendMode.srcATop"_s;
    case QPsdBlend::Multiply: return u"BlendMode.multiply"_s;
    case QPsdBlend::Screen: return u"BlendMode.screen"_s;
    case QPsdBlend::Overlay: return u"BlendMode.overlay"_s;
    default: return {};
    }
}

bool tst_FlutterInnerEffects::exportPsd(const QString &file, bool satin, Export *out)
{
    const QString path = m_zoo + "/" + file + ".psd";
    if (!QFileInfo::exists(path))
        return false;
    out->guiModel = std::make_shared<QPsdGuiLayerTreeItemModel>();
    out->model = std::make_shared<QPsdExporterTreeItemModel>();
    auto &model = *out->model;
    model.setSourceModel(out->guiModel.get());
    model.load(path);

    // The topmost raster layer carrying the effect
    int row = -1;
    for (int i = 0; i < model.rowCount(); ++i) {
        const auto *item = model.layerItem(model.index(i, 0));
        if (item && item->type() == QPsdAbstractLayerItem::Image
            && !(satin ? item->satin() : item->innerGlow()).isEmpty()) {
            out->layer = item;
            row = i;
            break;
        }
    }
    if (!out->layer)
        return false;
    out->asset = FileNames::imageFileName(out->layer->name(), "PNG");

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    out->dir = m_out.filePath(QString(file).replace(u'/', u'_'));
    if (!QDir().mkpath(out->dir))
        return false;
    auto *exporter = QPsdExporterPlugin::plugin("Flutter");
    if (!exporter->exportTo(&model, out->dir, config))
        return false;
    out->unsupported = exporter->unsupportedAttributes();
    QFile dartFile(out->dir + "/main_window.dart");
    if (!dartFile.open(QIODevice::ReadOnly))
        return false;
    out->dart = QString::fromUtf8(dartFile.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));

    // The children of the document Stack are painted bottom-up, the model's
    // rows top-down: the layer's Positioned is the (rowCount - 1 - row)-th
    const int wanted = model.rowCount() - 1 - row;
    qsizetype pos = out->dart.indexOf("children: [");
    if (pos < 0)
        return false;
    pos += qsizetype(strlen("children: ["));
    for (int i = 0; i <= wanted; ++i) {
        pos = out->dart.indexOf("Positioned(", pos);
        if (pos < 0)
            return false;
        const qsizetype close = matchingBracket(out->dart, pos + qsizetype(strlen("Positioned")));
        if (close < 0)
            return false;
        if (i == wanted)
            out->block = out->dart.mid(pos, close - pos + 1);
        pos = close;
    }
    return !out->block.isEmpty();
}

// What both effects share: drawn by the widget, not baked, not reported,
// coloured and blended as decoded
void tst_FlutterInnerEffects::verifyCommon(const Export &e, const QCborMap &effect, QPsdBlend::Mode defaultMode)
{
    const QString &block = e.block;
    // The asset holds the layer's own pixels; the effect is not baked
    const QImage asset(e.dir + "/assets/images/" + e.asset);
    QVERIFY2(!asset.isNull(), qPrintable(e.asset));
    QCOMPARE(asset.convertToFormat(QImage::Format_ARGB32), e.layer->image().convertToFormat(QImage::Format_ARGB32));
    QVERIFY2(block.contains(u"\"assets/images/%1\""_s.arg(e.asset)), qPrintable(block));
    const QStringList files = QDir(e.dir + "/assets/images").entryList(QDir::Files);
    for (const QString &f : files)
        QVERIFY2(!f.contains(u"baked"_s) && !f.startsWith(u"merged"_s), qPrintable(f));

    // Drawn with saveLayer Paints, never with compositing-layer widgets
    QVERIFY2(e.dart.contains("class PsdLayerEffect extends SingleChildRenderObjectWidget"), "PsdLayerEffect is not emitted");
    QVERIFY2(block.contains("PsdLayerEffect("), qPrintable(block));
    QVERIFY2(!block.contains("ColorFiltered(") && !block.contains("ImageFiltered("), qPrintable(block));
    QVERIFY(e.dart.contains("import 'dart:ui' as ui;"));

    // The effect colour, opacity and blend mode decoded from the file
    const QColor color(effect.value("color"_L1).toString());
    QVERIFY(color.isValid());
    const QString colorFilter = u"ColorFilter.mode(%1, BlendMode.srcIn)"_s.arg(colorText(color));
    QVERIFY2(block.contains(colorFilter), qPrintable(u"missing %1 in:\n%2"_s.arg(colorFilter, block)));
    QPsdBlend::Mode mode = QPsdBlend::from(effect.value("mode"_L1).toString().toLatin1());
    if (mode == QPsdBlend::Invalid)
        mode = defaultMode;
    const QString blend = flutterMode(mode);
    QVERIFY2(!blend.isEmpty(), "the file's blend mode has no row in flutterMode()");
    QVERIFY2(block.contains(u"blendMode: %1,"_s.arg(blend)), qPrintable(u"missing %1 in:\n%2"_s.arg(blend, block)));
    const double opacity = effect.value("opacity"_L1).toDouble();
    QVERIFY(opacity > 0 && opacity <= 1);
    if (opacity < 1)
        QVERIFY2(hasValue(numArgs(block, u"opacity"_s), opacity), qPrintable(block));
    if (mode != QPsdBlend::Normal) {
        // The content's alpha is put back after a blend that paints outside it
        QVERIFY2(block.contains("blendMode: BlendMode.dstIn,"), qPrintable(block));
    }
}

// psd-zoo effect/satin: the alpha moved both ways along the angle by the
// distance, xor'ed, blurred, inverted, coloured and multiplied
void tst_FlutterInnerEffects::satin()
{
    Export e;
    QVERIFY(exportPsd(u"effect/satin"_s, true, &e));
    const QCborMap satin = e.layer->satin();
    verifyCommon(e, satin, QPsdBlend::Multiply);
    if (QTest::currentTestFailed())
        return;
    const QString &block = e.block;

    const double size = satin.value("size"_L1).toDouble();
    const double distance = satin.value("distance"_L1).toDouble();
    const double angle = satin.value("angle"_L1).toDouble() * M_PI / 180.0;
    QVERIFY(size > 0 && distance > 0);
    const double r = std::round(size / 2);
    const double sigma = std::sqrt(2 * r * (r + 1) / 3);
    const double pad = std::ceil(3 * sigma + distance + 2);
    const double dx = std::cos(angle) * distance;
    const double dy = -std::sin(angle) * distance;

    // The padded box around the layer
    const QRect rect = e.layer->rect();
    QVERIFY2(hasValue(numArgs(block, u"left"_s), -pad), qPrintable(block));
    QVERIFY(hasValue(numArgs(block, u"width"_s), rect.width() + 2 * pad));
    QVERIFY(hasValue(numArgs(block, u"height"_s), rect.height() + 2 * pad));
    // The two moved copies of the alpha, the second xor'ed onto the first
    const auto lefts = numArgs(block, u"left"_s);
    const auto tops = numArgs(block, u"top"_s);
    QVERIFY2(hasValue(lefts, pad + dx) && hasValue(tops, pad + dy), qPrintable(block));
    QVERIFY2(hasValue(lefts, pad - dx) && hasValue(tops, pad - dy), qPrintable(block));
    QVERIFY(block.contains("blendMode: BlendMode.xor,"));
    // Blurred like QPsdView's two box blurs of radius size / 2
    QVERIFY2(hasValue(numArgs(block, u"sigmaX"_s), sigma), qPrintable(block));
    QVERIFY(block.contains("tileMode: TileMode.decal"));
    // Inverted: white minus the band
    QCOMPARE(satin.value("invert"_L1).toBool(), true);
    QVERIFY(block.contains("color: Colors.white,"));
    QVERIFY(block.contains("blendMode: BlendMode.dstOut,"));

    // Drawn, so not reported
    for (const auto &u : std::as_const(e.unsupported))
        QVERIFY2(!u.attribute.startsWith(u"satin effect"_s), qPrintable(u.layerName + u": "_s + u.attribute));
}

void tst_FlutterInnerEffects::innerGlow_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<bool>("center");
    QTest::newRow("edge") << u"effect/inner_glow"_s << false;
    QTest::newRow("center") << u"effect/inner_glow_center"_s << true;
}

// psd-zoo effect/inner_glow and inner_glow_center: the blurred inverted alpha
// (edge source, stretched by the 50 % range and the choke) or the blurred
// alpha (center source), coloured and screened onto the layer
void tst_FlutterInnerEffects::innerGlow()
{
    QFETCH(QString, file);
    QFETCH(bool, center);
    Export e;
    QVERIFY(exportPsd(file, false, &e));
    const QCborMap glow = e.layer->innerGlow();
    QCOMPARE(glow.value("center"_L1).toBool(), center);
    verifyCommon(e, glow, QPsdBlend::Screen);
    if (QTest::currentTestFailed())
        return;
    const QString &block = e.block;

    const double size = glow.value("size"_L1).toDouble();
    QVERIFY(size > 0);
    const double sigma = size * (center ? 0.41 : 0.45);
    const double pad = std::ceil(3 * sigma + 2);
    QVERIFY2(hasValue(numArgs(block, u"sigmaX"_s), sigma), qPrintable(block));
    QVERIFY2(hasValue(numArgs(block, u"left"_s), -pad), qPrintable(block));
    QVERIFY(hasValue(numArgs(block, u"width"_s), e.layer->rect().width() + 2 * pad));
    QVERIFY(!block.contains("BlendMode.xor"));
    if (center) {
        // The alpha itself, blurred: no inversion, no stretch
        QVERIFY2(!block.contains("Colors.white") && !block.contains("BlendMode.dstOut"), qPrintable(block));
        QVERIFY(!block.contains("ColorFilter.matrix"));
    } else {
        // 1 - alpha over the padded box, blurred and stretched
        QVERIFY(block.contains("color: Colors.white,"));
        QVERIFY(block.contains("blendMode: BlendMode.dstOut,"));
        const double choke = glow.value("choke"_L1).toDouble() / 100;
        const QRegularExpression matrix(uR"(ColorFilter\.matrix\(<double>\[1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, ([0-9.]+), 0\]\))"_s);
        const auto m = matrix.match(block);
        QVERIFY2(m.hasMatch(), qPrintable(block));
        QCOMPARE_LE(qAbs(m.captured(1).toDouble() - 2 / (1 - choke)), 1e-3);
    }

    for (const auto &u : std::as_const(e.unsupported))
        QVERIFY2(u.attribute != u"inner glow effect"_s, qPrintable(u.layerName + u": "_s + u.attribute));
}

QTEST_MAIN(tst_FlutterInnerEffects)
#include "tst_psdexporter_flutter_inner_effects.moc"
