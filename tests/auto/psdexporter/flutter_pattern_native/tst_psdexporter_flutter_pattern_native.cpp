// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdPatternFill>
#include <QtPsdGui/QPsdShapeLayerItem>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

#include <cmath>
#include <functional>

using namespace Qt::StringLiterals;

// Guards the native Flutter export of Photoshop patterns: the pattern fill of
// shape and fill layers (vscg / PtFl), the pattern vector stroke (vstk), the
// Pattern Overlay effect (lfx2 patternFill) on shapes and the pattern stroke
// effect (FrFX). Each is painted by QtPsdPattern (qtpsd_pattern.dart): only
// the pattern tile is written as an asset, and an ImageShader repeats it
// with the pattern's scale and angle, anchored at the document origin. No
// layer is rendered to an image and the pattern is no longer reported as
// omitted.
//
// Every expected value is what qtpsd decodes from the Photoshop-authored
// psd-zoo files (the pattern tile, its scale, angle and phase, the layer
// rect, the stroke width). The scores against Photoshop's merged composite
// are guarded by flutter_fills_score, flutter_effects_score,
// flutter_guard_psb and flutter_misc_score.
class tst_FlutterPatternNative : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void nativePattern_data();
    void nativePattern();

private:
    QString m_zoo;
    QTemporaryDir m_out;
};

class FileNames : public QPsdExporterPlugin
{
public:
    using QPsdExporterPlugin::imageFileName;
};

enum Kind { Fill, Stroke, Overlay, StrokeEffect };

struct Expected
{
    const QPsdAbstractLayerItem *layer = nullptr;
    QString patternId;
    qreal scale = 1;     // 1.0 is 100%
    qreal angle = 0;     // degrees, counterclockwise
    QPointF phase;
    qreal strokeWidth = 0;
    QString attribute;   // what used to be reported
};

static void collect(const QPsdGuiLayerTreeItemModel &model, const QModelIndex &parent,
                    QList<const QPsdAbstractLayerItem *> *out)
{
    for (int r = 0; r < model.rowCount(parent); ++r) {
        const QModelIndex index = model.index(r, 0, parent);
        if (const auto *item = model.layerItem(index))
            out->append(item);
        collect(model, index, out);
    }
}

static std::optional<Expected> decode(const QPsdAbstractLayerItem *item, Kind kind)
{
    if (!item || !item->isVisible())
        return std::nullopt;
    Expected e;
    e.layer = item;
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(item);
    switch (kind) {
    case Fill:
        if (!shape || shape->vscgPatternId().isEmpty())
            return std::nullopt;
        e.patternId = shape->vscgPatternId();
        e.scale = shape->vscgPatternScale();
        e.angle = shape->vscgPatternAngle();
        e.attribute = u"pattern fill"_s;
        break;
    case Stroke:
        if (!shape || shape->strokePatternId().isEmpty() || shape->pen().style() == Qt::NoPen)
            return std::nullopt;
        e.patternId = shape->strokePatternId();
        e.scale = shape->strokePatternScale();
        e.angle = shape->strokePatternAngle();
        e.phase = shape->strokePatternPhase();
        e.strokeWidth = qMax<qreal>(1, shape->pen().widthF());
        e.attribute = u"pattern stroke"_s;
        break;
    case Overlay:
        if (!shape || !item->patternFill() || item->patternFill()->opacity() <= 0)
            return std::nullopt;
        e.patternId = item->patternFill()->patternID();
        e.scale = item->patternFill()->scale() / 100.0;
        e.angle = item->patternFill()->angle();
        e.phase = item->patternFill()->phase();
        e.attribute = u"pattern overlay effect"_s;
        break;
    case StrokeEffect: {
        const QPsdBorder *found = nullptr;
        for (const QPsdBorder *b : item->borders()) {
            if (b && b->isEnable() && b->size() > 0 && b->opacity() > 0
                && b->fillType() == QPsdBorder::Pattern && b->patternFill())
                found = b;
        }
        if (!found)
            return std::nullopt;
        e.patternId = found->patternFill()->patternID();
        e.scale = found->patternFill()->scale() / 100.0;
        e.angle = found->patternFill()->angle();
        e.phase = found->patternFill()->phase();
        e.strokeWidth = found->size();
        e.attribute = u"pattern stroke effect"_s;
        break; }
    }
    return e;
}

void tst_FlutterPatternNative::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/fill/pattern.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

void tst_FlutterPatternNative::nativePattern_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("kind");
    QTest::newRow("fill/pattern") << u"fill/pattern.psd"_s << int(Fill);
    QTest::newRow("fill/pattern_angle_0") << u"fill/pattern_angle_0.psd"_s << int(Fill);
    QTest::newRow("fill/pattern_angle_30") << u"fill/pattern_angle_30.psd"_s << int(Fill);
    QTest::newRow("fill/pattern_angle_45_scale_50") << u"fill/pattern_angle_45_scale_50.psd"_s << int(Fill);
    QTest::newRow("fill/pattern_angle_negative_scale_200") << u"fill/pattern_angle_negative_scale_200.psd"_s << int(Fill);
    QTest::newRow("shape/pattern_fill_angle") << u"shape/pattern_fill_angle.psd"_s << int(Fill);
    QTest::newRow("psb/pattern_fill") << u"psb/pattern_fill.psb"_s << int(Fill);
    QTest::newRow("shape/stroke_pattern_angle") << u"shape/stroke_pattern_angle.psd"_s << int(Stroke);
    QTest::newRow("effect/pattern_overlay_angle") << u"effect/pattern_overlay_angle.psd"_s << int(Overlay);
    QTest::newRow("effect/stroke_pattern_angle") << u"effect/stroke_pattern_angle.psd"_s << int(StrokeEffect);
}

void tst_FlutterPatternNative::nativePattern()
{
    QFETCH(QString, file);
    QFETCH(int, kind);
    if (!QFileInfo::exists(m_zoo + "/" + file))
        QSKIP("file is not in the psd-zoo checkout");

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/" + file);
    QVERIFY(model.rowCount() > 0);
    QList<const QPsdAbstractLayerItem *> layers;
    collect(guiModel, {}, &layers);

    // The patterned layers decoded from the Photoshop file, with known tiles
    QList<Expected> expected;
    for (const auto *item : std::as_const(layers)) {
        if (const auto e = decode(item, Kind(kind))) {
            QVERIFY2(!guiModel.patternImage(e->patternId).isNull(),
                     qPrintable(u"pattern of '%1' not resolved"_s.arg(item->name())));
            expected.append(*e);
        }
    }
    QVERIFY2(!expected.isEmpty(), "no visible patterned layer decoded from the Photoshop file");

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const QString dir = m_out.filePath(QString(file).replace(u'/', u'_').replace(u'.', u'_'));
    QVERIFY(QDir().mkpath(dir));
    auto *exporter = QPsdExporterPlugin::plugin("Flutter");
    QVERIFY(exporter->exportTo(&model, dir, config));

    // 1. the pattern is no longer reported as omitted
    const auto reported = exporter->unsupportedAttributes();
    for (const auto &e : std::as_const(expected)) {
        QVERIFY2(!reported.contains(QPsdExporterPlugin::UnsupportedAttribute{ e.layer->name(), e.attribute }),
                 qPrintable(u"'%1': %2 still reported"_s.arg(e.layer->name(), e.attribute)));
    }

    QFile dartFile(dir + "/main_window.dart");
    QVERIFY(dartFile.open(QIODevice::ReadOnly));
    const QString dart = QString::fromUtf8(dartFile.readAll());
    QVERIFY(QFileInfo::exists(dir + "/qtpsd_pattern.dart"));
    QVERIFY(dart.contains("import './qtpsd_pattern.dart';"));

    // 2. the written images are the file's image layers and the pattern
    //    tiles, each tile exactly the decoded pattern (same size, same
    //    pixels): nothing is rendered
    QStringList imageLayers;
    for (const auto *item : std::as_const(layers)) {
        if (item->type() == QPsdAbstractLayerItem::Image)
            imageLayers << FileNames::imageFileName(item->name(), u"PNG"_s);
    }
    QList<QImage> tiles;
    for (const auto &e : std::as_const(expected))
        tiles.append(guiModel.patternImage(e.patternId).convertToFormat(QImage::Format_ARGB32));
    const QDir assetDir(dir + "/assets/images"_L1);
    const auto isTile = [&](const QString &asset, QImage *matched) {
        const QImage image = QImage(assetDir.filePath(asset)).convertToFormat(QImage::Format_ARGB32);
        for (const QImage &tile : std::as_const(tiles)) {
            if (image.size() == tile.size() && image == tile) {
                if (matched)
                    *matched = tile;
                return true;
            }
        }
        return false;
    };
    for (const QString &asset : assetDir.entryList(QDir::Files)) {
        if (imageLayers.contains(asset))
            continue;
        QVERIFY2(asset.endsWith(u"_pattern.png"_s) || asset.contains(u"_pattern_"_s),
                 qPrintable(u"generated image "_s + asset));
        QVERIFY2(isTile(asset, nullptr), qPrintable(asset + u" is not a decoded pattern tile"_s));
    }

    // 3. a QtPsdPattern per patterned layer: its asset is the tile, its
    //    ImageShader matrix carries the decoded scale and angle and anchors
    //    the tiling at the document origin
    // The widget's own properties come before the path (the last one)
    static const QRegularExpression assetRe1(uR"re(^\s*asset:\s*"assets/images/([^"]+)")re"_s,
                                             QRegularExpression::MultilineOption);
    static const QRegularExpression matrixRe(uR"re(matrix:\s*const <double>\[([^\]]*)\])re"_s);
    struct Block { QString asset; QList<double> m; QString text; };
    QList<Block> blocks;
    for (qsizetype at = dart.indexOf("QtPsdPattern("_L1); at >= 0; at = dart.indexOf("QtPsdPattern("_L1, at + 1)) {
        qsizetype end = dart.indexOf("QtPsdPattern("_L1, at + 1);
        Block b;
        b.text = dart.mid(at, end < 0 ? -1 : end - at);
        const auto am = assetRe1.match(b.text);
        const auto mm = matrixRe.match(b.text);
        QVERIFY2(am.hasMatch() && mm.hasMatch(), qPrintable(b.text.left(600)));
        b.asset = am.captured(1);
        for (const QString &v : mm.captured(1).split(u','))
            b.m.append(v.trimmed().toDouble());
        QCOMPARE(b.m.size(), 16);
        blocks.append(b);
    }
    QVERIFY2(!blocks.isEmpty(), qPrintable(u"no QtPsdPattern in:\n"_s + dart.left(3000)));

    static const QRegularExpression strokeRe(uR"re(strokeWidth:\s*([-0-9.e]+))re"_s);
    for (const auto &e : std::as_const(expected)) {
        const QImage tile = guiModel.patternImage(e.patternId).convertToFormat(QImage::Format_ARGB32);
        const qreal sx = (e.scale > 0 && e.scale != 1.0) ? qMax(1, qRound(tile.width() * e.scale)) / qreal(tile.width()) : 1.0;
        const qreal sy = (e.scale > 0 && e.scale != 1.0) ? qMax(1, qRound(tile.height() * e.scale)) / qreal(tile.height()) : 1.0;
        const qreal a = qDegreesToRadians(e.angle);
        // Tile origin: the document origin in layer coordinates, moved by
        // the phase turned with the pattern
        const QPointF origin = -QPointF(e.layer->rect().topLeft())
            + QPointF(e.phase.x() * std::cos(a) + e.phase.y() * std::sin(a),
                      -e.phase.x() * std::sin(a) + e.phase.y() * std::cos(a));
        bool found = false;
        QString seen;
        for (const Block &b : std::as_const(blocks)) {
            QImage matched;
            if (!isTile(b.asset, &matched) || matched != tile)
                continue;
            const auto &m = b.m;
            const double scaleX = std::hypot(m[0], m[1]);
            const double scaleY = std::hypot(m[4], m[5]);
            // Photoshop turns the pattern counterclockwise (y down)
            const double angle = qRadiansToDegrees(std::atan2(-m[1], m[0]));
            double dAngle = std::fmod(std::abs(angle - e.angle), 360.0);
            dAngle = std::min(dAngle, 360.0 - dAngle);
            seen += u"\n  %1: scale %2 x %3, angle %4, origin %5, %6"_s
                .arg(b.asset).arg(scaleX).arg(scaleY).arg(angle).arg(m[12]).arg(m[13]);
            if (std::abs(scaleX - sx) > 1e-4 || std::abs(scaleY - sy) > 1e-4 || dAngle > 1e-3
                || std::abs(m[12] - origin.x()) > 1e-3 || std::abs(m[13] - origin.y()) > 1e-3)
                continue;
            if (e.strokeWidth > 0) {
                const auto sm = strokeRe.match(b.text);
                if (!sm.hasMatch() || std::abs(sm.captured(1).toDouble() - e.strokeWidth) > 1e-3)
                    continue;
            }
            found = true;
        }
        QVERIFY2(found, qPrintable(u"'%1': no QtPsdPattern with scale %2, angle %3, origin %4, %5; seen:%6"_s
                                   .arg(e.layer->name()).arg(sx).arg(e.angle)
                                   .arg(origin.x()).arg(origin.y()).arg(seen)));
    }

    // 4. the layers are never drawn from a rendered image of themselves
    static const QRegularExpression assetRe(uR"re(Image\.asset\(\s*"assets/images/([^"]+)")re"_s);
    for (auto it = assetRe.globalMatch(dart); it.hasNext();) {
        const QString ref = it.next().captured(1);
        QVERIFY2(imageLayers.contains(ref), qPrintable(u"Image.asset of a generated image "_s + ref));
    }
}

QTEST_MAIN(tst_FlutterPatternNative)
#include "tst_psdexporter_flutter_pattern_native.moc"
