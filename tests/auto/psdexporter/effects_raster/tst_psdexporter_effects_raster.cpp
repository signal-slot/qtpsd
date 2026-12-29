// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

#include <cmath>
#include <functional>
#include <tuple>

using namespace Qt::StringLiterals;

// Exports psd-zoo files whose look depends on satin or inner glow with the
// QtQuick exporter (Flutter draws them natively since flutter_inner_effects,
// so its rows were dropped), composites the written layer images at the
// positions the generated code places them, and scores the result against
// the Photoshop-merged Image Data stored in the same file. QtQuick draws
// both natively with ShaderEffects over the layer image (satin.frag,
// innerglow.frag), which this composite of the written images does not
// include. By the owner's no-rasterization policy of 2026-12-23
// (docs/export_policy.md) QPsdExporterPlugin::saveLayerImage()
// must not bake them into the layer images: the layer is still written as an
// image with its own pixels, and the export reports the omitted effect unless
// the exporter draws it natively. The score is only logged; its drop is the
// correct result of the policy.
//
// Ground truth is only the Photoshop-merged Image Data inside the psd-zoo
// files.

// Copied from tst_psdexporter_similarity.cpp so the scores read alike.
static double compareImages(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull()) {
        return 0.0;
    }

    QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    QImage b = img2.convertToFormat(QImage::Format_ARGB32);
    if (a.isNull() || b.isNull()) {
        return 0.0;
    }

    auto compositeOverWhite = [](int r, int g, int b, int alpha) -> std::tuple<int, int, int> {
        const int rr = (r * alpha + 255 * (255 - alpha)) / 255;
        const int gg = (g * alpha + 255 * (255 - alpha)) / 255;
        const int bb = (b * alpha + 255 * (255 - alpha)) / 255;
        return {rr, gg, bb};
    };

    auto rgbToHsv = [](int r, int g, int b) -> std::tuple<double, double, double> {
        const double rf = r / 255.0;
        const double gf = g / 255.0;
        const double bf = b / 255.0;

        const double cmax = qMax(qMax(rf, gf), bf);
        const double cmin = qMin(qMin(rf, gf), bf);
        const double diff = cmax - cmin;

        double h = 0.0;
        if (diff > 0.0) {
            if (cmax == rf) {
                h = 60.0 * fmod((gf - bf) / diff, 6.0);
            } else if (cmax == gf) {
                h = 60.0 * ((bf - rf) / diff + 2.0);
            } else {
                h = 60.0 * ((rf - gf) / diff + 4.0);
            }
        }
        if (h < 0.0) {
            h += 360.0;
        }

        const double s = cmax > 0.0 ? (diff / cmax) : 0.0;
        const double v = cmax;
        return {h, s, v};
    };

    auto pixelDist = [&](QRgb p1, QRgb p2) -> double {
        const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
        const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));

        const auto [h1, s1, v1] = rgbToHsv(cr1, cg1, cb1);
        const auto [h2, s2, v2] = rgbToHsv(cr2, cg2, cb2);

        double hDiff = qAbs(h1 - h2);
        if (hDiff > 180.0) {
            hDiff = 360.0 - hDiff;
        }
        hDiff /= 180.0;

        const double sDiff = qAbs(s1 - s2);
        const double vDiff = qAbs(v1 - v2);
        return qMax(hDiff * 0.3 + sDiff * 0.3 + vDiff * 0.4, vDiff);
    };

    constexpr double rampStart = 0.08;
    constexpr double rampFull = 0.30;
    auto ramp = [](double d) -> double {
        return qBound(0.0, (d - rampStart) / (rampFull - rampStart), 1.0);
    };

    const int w = a.width();
    const int h = a.height();
    QList<const QRgb *> linesA(h), linesB(h);
    for (int y = 0; y < h; ++y) {
        linesA[y] = reinterpret_cast<const QRgb *>(a.scanLine(y));
        linesB[y] = reinterpret_cast<const QRgb *>(b.scanLine(y));
    }

    double totalDiff = 0.0;
    qint64 pixelsWithContent = 0;

    for (int y = 0; y < h; ++y) {
        const QRgb *lineA = linesA[y];
        const QRgb *lineB = linesB[y];

        for (int x = 0; x < w; ++x) {
            const QRgb p1 = lineA[x];
            const QRgb p2 = lineB[x];

            const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
            const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));

            if (cr1 >= 250 && cg1 >= 250 && cb1 >= 250 &&
                cr2 >= 250 && cg2 >= 250 && cb2 >= 250) {
                continue;
            }

            ++pixelsWithContent;

            double d = pixelDist(p1, p2);
            if (d > rampStart) {
                for (int dy = -1; dy <= 1 && d > rampStart; ++dy) {
                    const int ny = y + dy;
                    if (ny < 0 || ny >= h)
                        continue;
                    for (int dx = -1; dx <= 1 && d > rampStart; ++dx) {
                        const int nx = x + dx;
                        if (nx < 0 || nx >= w || (dx == 0 && dy == 0))
                            continue;
                        d = qMin(d, pixelDist(p1, linesB[ny][nx]));
                        d = qMin(d, pixelDist(linesA[ny][nx], p2));
                    }
                }
            }

            totalDiff += ramp(d);
        }
    }

    if (pixelsWithContent == 0) {
        return 100.0;
    }

    return 100.0 * (1.0 - totalDiff / static_cast<double>(pixelsWithContent));
}

// Mean absolute per-channel difference, in percent of full scale, of the two
// images composited over white. Stricter than compareImages(): it has no
// dead zone, so a faint effect that is missing still costs points.
static double meanAbsoluteError(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull())
        return 100.0;
    const QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    const QImage b = img2.convertToFormat(QImage::Format_ARGB32);
    auto over = [](int c, int alpha) { return (c * alpha + 255 * (255 - alpha)) / 255; };
    qint64 total = 0;
    for (int y = 0; y < a.height(); ++y) {
        const QRgb *la = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const QRgb *lb = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        for (int x = 0; x < a.width(); ++x) {
            total += qAbs(over(qRed(la[x]), qAlpha(la[x])) - over(qRed(lb[x]), qAlpha(lb[x])));
            total += qAbs(over(qGreen(la[x]), qAlpha(la[x])) - over(qGreen(lb[x]), qAlpha(lb[x])));
            total += qAbs(over(qBlue(la[x]), qAlpha(la[x])) - over(qBlue(lb[x]), qAlpha(lb[x])));
        }
    }
    return 100.0 * double(total) / (3.0 * 255.0 * double(a.width()) * double(a.height()));
}

namespace {

// One layer image placed by the generated code
struct Placement {
    QString file;   // relative to the export directory
    QRect rect;     // canvas rect the image is drawn into
};

// QtQuick: flat `Image { ... }` blocks with literal x, y, width, height and
// source. Fails (empty list, *error set) on anything else, so a change in the
// emitted structure is noticed instead of silently mis-scored.
QList<Placement> parseQml(const QString &path, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        *error = u"cannot open "_s + path;
        return {};
    }
    QList<Placement> ret;
    int depth = 0;
    int imageDepth = -1;
    QHash<QString, QString> props;
    static const QRegularExpression prop(u"^(\\w+)\\s*:\\s*(.+)$"_s);
    while (!file.atEnd()) {
        const QString line = QString::fromUtf8(file.readLine()).trimmed();
        if (line.endsWith(u'{')) {
            ++depth;
            const QString type = line.chopped(1).trimmed();
            if (type == "Image"_L1) {
                if (imageDepth >= 0) {
                    *error = u"nested Image"_s;
                    return {};
                }
                imageDepth = depth;
                props.clear();
            } else if (depth > 1 && imageDepth < 0) {
                *error = u"unexpected element %1 in %2"_s.arg(type, path);
                return {};
            }
        } else if (line == "}"_L1) {
            if (depth == imageDepth) {
                bool okX, okY, okW, okH;
                const QRect r(props.value(u"x"_s).toInt(&okX), props.value(u"y"_s).toInt(&okY),
                              props.value(u"width"_s).toInt(&okW), props.value(u"height"_s).toInt(&okH));
                QString source = props.value(u"source"_s);
                if (!okX || !okY || !okW || !okH || !source.startsWith(u'"') || !source.endsWith(u'"')) {
                    *error = u"Image without literal geometry or source in "_s + path;
                    return {};
                }
                ret.append({ source.mid(1, source.size() - 2), r });
                imageDepth = -1;
            }
            --depth;
        } else if (depth == imageDepth) {
            const auto match = prop.match(line);
            if (match.hasMatch())
                props.insert(match.captured(1), match.captured(2).trimmed());
        }
    }
    return ret;
}

// Flutter: a Stack of `Positioned(left:, top:, width:, height:,
// child: Image.asset("..."))`, possibly nested in other Positioned/SizedBox
// widgets whose offsets are not used by these documents (checked below).
[[maybe_unused]] QList<Placement> parseDart(const QString &path, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        *error = u"cannot open "_s + path;
        return {};
    }
    const QString text = QString::fromUtf8(file.readAll());
    static const QRegularExpression positioned(
        u"Positioned\\(\\s*height:\\s*(\\d+),\\s*left:\\s*(-?\\d+),\\s*top:\\s*(-?\\d+),\\s*width:\\s*(\\d+),"
        "\\s*child:\\s*Image\\.asset\\(\\s*\"([^\"]+)\""_s);
    QList<Placement> ret;
    auto it = positioned.globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        ret.append({ m.captured(5),
                     QRect(m.captured(2).toInt(), m.captured(3).toInt(),
                           m.captured(4).toInt(), m.captured(1).toInt()) });
    }
    if (ret.size() != text.count("Image.asset("_L1)) {
        *error = u"Image.asset outside a plain Positioned in "_s + path;
        return {};
    }
    if (text.count("Positioned("_L1) != ret.size()) {
        *error = u"nested Positioned in "_s + path;
        return {};
    }
    return ret;
}

QImage composite(const QString &dir, const QList<Placement> &placements, const QSize &size,
                 QString *error)
{
    QImage canvas(size, QImage::Format_ARGB32_Premultiplied);
    canvas.fill(Qt::transparent);
    QPainter p(&canvas);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    for (const auto &placement : placements) {
        const QImage image(dir + u"/"_s + placement.file);
        if (image.isNull()) {
            *error = u"cannot read "_s + placement.file;
            return {};
        }
        p.drawImage(placement.rect, image);
    }
    p.end();
    return canvas;
}

} // namespace

class tst_PsdExporterEffectsRaster : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void effects_data();
    void effects();

private:
    QString m_zoo;
};

void tst_PsdExporterEffectsRaster::initTestCase()
{
    m_zoo = QFINDTESTDATA("../../3rdparty/psd-zoo/");
}

// Scores (similarity / mean absolute error, both in percent; same for both
// exporters) with the effects baked, before the policy, were
//   effect/satin               99.95 / 0.34
//   effect/inner_glow_center   94.27 / 6.48
// and with the effects left out of the layer images, as now,
// 12.9 / 17.0 and 15.3 / 29.0.
void tst_PsdExporterEffectsRaster::effects_data()
{
    QTest::addColumn<QString>("psd");
    QTest::addColumn<QString>("plugin");
    QTest::addColumn<QString>("mainFile");
    QTest::addColumn<QString>("attribute");
    QTest::addColumn<bool>("drawnNatively");

    // qtQuickDrawn: QtQuick draws the effect natively (a ShaderEffect over
    // the unbaked layer image), so it must not be reported there
    auto row = [](const char *psd, const QString &attribute, bool qtQuickDrawn = false) {
        QTest::addRow("%s QtQuick", psd) << QString::fromLatin1(psd) << u"QtQuick"_s
                                         << u"MainWindow.ui.qml"_s << attribute << qtQuickDrawn;
        // Flutter draws satin and inner glow natively over the unbaked layer
        // asset (flutter_inner_effects), so it has no row here
    };
    // tests/auto/psdexporter/qtquick_satin and qtquick_inner_glow cover the
    // QtQuick shaders
    row("effect/satin.psd", u"satin effect"_s, true);
    row("effect/inner_glow_center.psd", u"inner glow effect"_s, true);
}

void tst_PsdExporterEffectsRaster::effects()
{
    QFETCH(QString, psd);
    QFETCH(QString, plugin);
    QFETCH(QString, mainFile);
    QFETCH(QString, attribute);
    QFETCH(bool, drawnNatively);

    if (m_zoo.isEmpty())
        QSKIP("psd-zoo submodule is not checked out");
    const QString psdPath = m_zoo + u"/"_s + psd;
    QVERIFY2(QFileInfo::exists(psdPath), qPrintable(psdPath));

    QImage expected;
    {
        QPsdParser parser;
        parser.load(psdPath);
        expected = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                              parser.colorModeData(), parser.iccProfile());
    }
    QVERIFY2(!expected.isNull(), "Image Data could not be decoded");

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString outDir = tmp.path();

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psdPath);
    QCOMPARE(model.size(), expected.size());

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin(plugin.toLatin1());
    QVERIFY2(exporter, qPrintable(plugin));
    QVERIFY(exporter->exportTo(&model, outDir, config));

    QString error;
    const QString main = outDir + u"/"_s + mainFile;
    const QList<Placement> placements = mainFile.endsWith(".qml"_L1) ? parseQml(main, &error)
                                                                     : parseDart(main, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(!placements.isEmpty());

    const QImage rendered = composite(outDir, placements, model.size(), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));

    const double score = compareImages(expected, rendered);
    const double mae = meanAbsoluteError(expected, rendered);
    qInfo().noquote() << plugin << psd << "score" << QString::number(score, 'f', 2)
                      << "mean error" << QString::number(mae, 'f', 2);
    // The layer carrying the effect is still written as an image at its own
    // rect, with the layer's own pixels and no effect baked in.
    const QPsdAbstractLayerItem *effectLayer = nullptr;
    std::function<void(const QModelIndex &)> find = [&](const QModelIndex &parent) {
        for (int row = 0; row < model.rowCount(parent); ++row) {
            const QModelIndex index = model.index(row, 0, parent);
            const auto *item = model.layerItem(index);
            if (item && (!item->satin().isEmpty() || !item->innerGlow().isEmpty()))
                effectLayer = item;
            find(index);
        }
    };
    find({});
    QVERIFY2(effectLayer, "no layer with satin or inner glow");
    // Several images may share the layer's rect (the background covers the
    // canvas too): take the one named after the layer
    const QString fileStem = effectLayer->name().toLower().replace(u' ', u'_');
    const auto placed = std::find_if(placements.cbegin(), placements.cend(), [&](const Placement &p) {
        return p.rect == effectLayer->rect()
                && QFileInfo(p.file).completeBaseName().toLower() == fileStem;
    });
    QVERIFY2(placed != placements.cend(), "the effect layer is not placed as an image");
    const QImage written = QImage(outDir + u"/"_s + placed->file).convertToFormat(QImage::Format_ARGB32);
    const QImage raw = effectLayer->image().convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(written.size(), raw.size());
    QVERIFY2(written == raw, "the effect was baked into the layer image");

    // ... and the omitted effect is reported with the layer's name (an
    // effect the target draws natively is not)
    const QPsdExporterPlugin::UnsupportedAttribute omitted { effectLayer->name(), attribute };
    if (drawnNatively) {
        QVERIFY2(!exporter->unsupportedAttributes().contains(omitted),
                 qPrintable(u"'%1' of layer '%2' is drawn but reported"_s.arg(attribute, effectLayer->name())));
    } else {
        QVERIFY2(exporter->unsupportedAttributes().contains(omitted),
                 qPrintable(u"'%1' of layer '%2' is not reported"_s.arg(attribute, effectLayer->name())));
    }
}

QTEST_MAIN(tst_PsdExporterEffectsRaster)
#include "tst_psdexporter_effects_raster.moc"
