// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdPatternFill>
#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QScopeGuard>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtQuick/QQuickView>
#include <QtQuick/QQuickWindow>
#include <QtTest/QtTest>

#include <cmath>
#include <tuple>

using namespace Qt::Literals::StringLiterals;

// Pattern paint on QtQuick vector shapes (a path): the pattern fill (vscg),
// the pattern vector stroke (vstk), the pattern overlay effect and the
// pattern stroke effect (FrFX) of the Photoshop-authored psd-zoo files. Only
// the pattern tile is exported as an image (its pixels are the decoded
// pattern's); it is tiled natively by a ShapePath fill item (a
// ShaderEffectSource of the tile wrapping with Repeat) whose fillTransform
// carries the decoded pattern angle and scale, and the ShapePath is the area
// the paint covers (the shape, the stroke outline or the stroke-effect ring).
// The layer itself is never rendered into an image, and no pattern attribute
// is reported any more. In NoGPU mode the pattern stays left out and
// reported.
//
// The render is scored against the Photoshop-merged composite (Image Data)
// decoded by qtpsd, with the metric of scripts/measure_exporter_similarity.sh.
// The software scene graph (the offscreen platform) has no texture fills and
// paints the pattern's mean colour instead; the GL floors need a real scene
// graph, e.g.
//   QT_QPA_PLATFORM=xcb xvfb-run -a tst_psdexporter_qtquick_pattern_path
// with Mesa OpenGL, and are skipped on the software backend.

// Same metric as tests/auto/psdexporter/similarity (percent).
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

    // Perceptual distance between two composited pixels: HSV blend, but a
    // brightness-only gap counts on its own so a blank render over a flat
    // design cannot hide behind the weighting.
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

    // Distances below rampStart are invisible (anti-aliasing and hinting
    // noise); above rampFull the pixels read as entirely different colors.
    // In between, similarity degrades linearly instead of falling off a
    // hard threshold cliff, so slight tone shifts lose points gradually.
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
                // Tolerate one-pixel misalignment (font hinting, rounding):
                // look for a better match in the 3x3 neighborhood, in both
                // directions so missing and extra content still count.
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

enum Kind { Fill, Stroke, Overlay, Border };

struct Row {
    const char *file;    // psd-zoo path without .psd
    Kind kind;
    double angle;        // degrees, as authored (psd-zoo/scripts/gen_modern2.psjs)
    double scale;        // factor, as authored
    double softwareMinimum;
    double glMinimum;
};

// Floors: measured scores minus about one point. GL (xvfb-run, Mesa
// llvmpipe): 99.97, 99.96, 99.96, 99.97. Software (offscreen), where the
// pattern stays left out: 59.87, 89.45, 1.36, 91.27, the scores of the
// export before the patterns were drawn
// (scripts/measure_exporter_similarity.sh --exporters qtquick).
static const Row rows[] = {
    {"shape/pattern_fill_angle", Fill, 30.0, 1.0, 58.8, 98.9},
    {"shape/stroke_pattern_angle", Stroke, 45.0, 0.5, 88.4, 98.9},
    {"effect/pattern_overlay_angle", Overlay, 30.0, 1.0, 0.3, 98.9},
    {"effect/stroke_pattern_angle", Border, 45.0, 1.0, 90.2, 98.9},
};

struct PatternFacts {
    const QPsdShapeLayerItem *shape = nullptr;
    QString patternId;
    double angle = 0;
    double scale = 1;
};

// The shape layer with a path that carries the row's pattern paint, and the
// pattern as qtpsd decodes it, depth first
static PatternFacts findPattern(const QPsdExporterTreeItemModel &model, Kind kind,
                                const QModelIndex &parent = {})
{
    for (int i = 0; i < model.rowCount(parent); ++i) {
        const QModelIndex index = model.index(i, 0, parent);
        const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model.layerItem(index));
        if (shape && shape->pathInfo().type != QPsdAbstractLayerItem::PathInfo::None) {
            PatternFacts facts;
            facts.shape = shape;
            switch (kind) {
            case Fill:
                facts.patternId = shape->vscgPatternId();
                facts.angle = shape->vscgPatternAngle();
                facts.scale = shape->vscgPatternScale();
                break;
            case Stroke:
                if (shape->pen().style() != Qt::NoPen) {
                    facts.patternId = shape->strokePatternId();
                    facts.angle = shape->strokePatternAngle();
                    facts.scale = shape->strokePatternScale();
                }
                break;
            case Overlay:
                if (const QPsdPatternFill *pf = shape->patternFill()) {
                    facts.patternId = pf->patternID();
                    facts.angle = pf->angle();
                    facts.scale = pf->scale() / 100.0;
                }
                break;
            case Border:
                for (const QPsdBorder *b : shape->borders()) {
                    if (b && b->isEnable() && b->fillType() == QPsdBorder::Pattern && b->patternFill()) {
                        facts.patternId = b->patternFill()->patternID();
                        facts.angle = b->patternFill()->angle();
                        facts.scale = b->patternFill()->scale() / 100.0;
                        break;
                    }
                }
                break;
            }
            if (!facts.patternId.isEmpty())
                return facts;
        }
        const PatternFacts found = findPattern(model, kind, index);
        if (found.shape)
            return found;
    }
    return {};
}

static const char *kindName(Kind kind)
{
    switch (kind) {
    case Fill: return "fill";
    case Stroke: return "stroke";
    case Overlay: return "overlay";
    case Border: return "border0";
    }
    return "";
}

static QString readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
}

static QList<QPsdExporterPlugin::UnsupportedAttribute> patternReports(const QPsdExporterPlugin *exporter)
{
    QList<QPsdExporterPlugin::UnsupportedAttribute> reports;
    for (const auto &attribute : exporter->unsupportedAttributes()) {
        if (attribute.attribute.contains("pattern"_L1))
            reports.append(attribute);
    }
    return reports;
}

class tst_QtQuickPatternPath : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void patternPaint_data();
    void patternPaint();

private:
    QString m_zoo;
    bool m_software = false;
};

void tst_QtQuickPatternPath::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/shape/pattern_fill_angle.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));

    // The platform plugin picks the software backend when it has no GL, but
    // only once a window exists, so create one before asking.
    { QQuickWindow probe; }
    m_software = QQuickWindow::sceneGraphBackend() == "software"_L1
        || qEnvironmentVariable("QT_QUICK_BACKEND") == "software"_L1;
}

void tst_QtQuickPatternPath::patternPaint_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("kind");
    QTest::addColumn<double>("angle");
    QTest::addColumn<double>("scale");
    QTest::addColumn<double>("softwareMinimum");
    QTest::addColumn<double>("glMinimum");
    for (const Row &row : rows) {
        QTest::newRow(row.file) << QString::fromLatin1(row.file) << int(row.kind) << row.angle
                                << row.scale << row.softwareMinimum << row.glMinimum;
    }
}

void tst_QtQuickPatternPath::patternPaint()
{
    QFETCH(QString, file);
    QFETCH(int, kind);
    QFETCH(double, angle);
    QFETCH(double, scale);
    QFETCH(double, softwareMinimum);
    QFETCH(double, glMinimum);

    const QString psdPath = m_zoo + "/" + file + ".psd";
    QVERIFY2(QFileInfo::exists(psdPath), qPrintable(psdPath));

    QImage truth;
    {
        QPsdParser parser;
        parser.load(psdPath);
        truth = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                           parser.colorModeData(), parser.iccProfile());
    }
    QVERIFY2(!truth.isNull(), "Image Data could not be decoded");

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psdPath);
    QCOMPARE(model.size(), truth.size());

    // The file really carries the pattern paint, as authored
    const PatternFacts facts = findPattern(model, Kind(kind));
    QVERIFY2(facts.shape, "no shape layer with a path and this pattern paint");
    QCOMPARE(facts.angle, angle);
    QCOMPARE(facts.scale, scale);
    const QImage pattern = guiModel.patternImage(facts.patternId);
    QVERIFY(!pattern.isNull());

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    QVERIFY(exporter);
    // The plugin instance is shared: put its mode back afterwards
    const QVariant previousMode = exporter->property("effectMode");
    const auto restoreMode = qScopeGuard([&] { exporter->setProperty("effectMode", previousMode); });

    // NoGPU leaves the pattern out and reports it: these are the images the
    // export writes without the pattern
    const QString noGpuDir = out.filePath(u"nogpu"_s);
    QVERIFY(exporter->setProperty("effectMode", u"NoGPU"_s));
    QVERIFY(QDir().mkpath(noGpuDir));
    QVERIFY(exporter->exportTo(&model, noGpuDir, config));
    QVERIFY2(!patternReports(exporter).isEmpty(), "NoGPU should report the pattern it leaves out");
    QVERIFY(!readFile(noGpuDir + "/MainWindow.ui.qml").contains(u"fillItem"_s));
    const QStringList baseImages = QDir(noGpuDir + "/images").entryList(QDir::Files);

    const QString dir = out.filePath(u"gpu"_s);
    QVERIFY(exporter->setProperty("effectMode", u"EffectMaker"_s));
    QVERIFY(QDir().mkpath(dir));
    QVERIFY(exporter->exportTo(&model, dir, config));

    // No pattern attribute is reported any more
    const auto reports = patternReports(exporter);
    QVERIFY2(reports.isEmpty(), qPrintable(reports.isEmpty() ? QString()
                                           : reports.first().layerName + u": "_s + reports.first().attribute));

    // Only the tile is added: one more image, the decoded pattern itself
    const QStringList images = QDir(dir + "/images").entryList(QDir::Files);
    QCOMPARE(images.size(), baseImages.size() + 1);
    const QString qml = readFile(dir + "/MainWindow.ui.qml");
    const QString id = u"_pattern_%1_%2"_s.arg(QLatin1StringView(kindName(Kind(kind)))).arg(facts.shape->id());
    const QRegularExpression tileRe(u"id: %1_tile\\n\\s*source: \"images/([^\"]+)\""_s.arg(id));
    const auto tileMatch = tileRe.match(qml);
    QVERIFY2(tileMatch.hasMatch(), qPrintable(qml));
    QVERIFY(images.contains(tileMatch.captured(1)));
    const QImage tile(dir + "/images/" + tileMatch.captured(1));
    QCOMPARE(tile.size(), pattern.size());
    QCOMPARE(tile.convertToFormat(QImage::Format_ARGB32), pattern.convertToFormat(QImage::Format_ARGB32));
    for (const QString &image : images) {
        if (image != tileMatch.captured(1))
            QVERIFY2(baseImages.contains(image), qPrintable(image));
    }

    // Tiled natively, with the decoded angle (Photoshop turns patterns
    // counterclockwise) and scale
    QVERIFY(qml.contains(u"wrapMode: ShaderEffectSource.Repeat"_s));
    QVERIFY(qml.contains(u"fillItem: %1\n"_s.arg(id)));
    const QRegularExpression transformRe(u"fillItem: %1\\n(?:\\s*fillRule: [^\\n]+\\n)?\\s*fillTransform: ([^\\n]+)\\n"_s.arg(id));
    const auto transformMatch = transformRe.match(qml);
    QVERIFY2(transformMatch.hasMatch(), qPrintable(qml));
    const QString transform = transformMatch.captured(1);
    QVERIFY2(transform.contains(u"PlanarTransform.fromRotate(%1)"_s.arg(-facts.angle)), qPrintable(transform));
    if (facts.scale != 1.0)
        QVERIFY2(transform.contains(u"PlanarTransform.fromScale(%1, %1)"_s.arg(facts.scale)), qPrintable(transform));
    else
        QVERIFY2(!transform.contains(u"fromScale"_s), qPrintable(transform));

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(dir + "/MainWindow.ui.qml"));
    if (view.status() != QQuickView::Ready)
        QSKIP("QML cannot be loaded in this environment");
    view.setColor(Qt::white);
    view.resize(truth.size());
    view.show();
    QTRY_VERIFY(view.isExposed());
    const QImage grabbed = view.grabWindow();
    if (grabbed.isNull())
        QSKIP("Cannot grab the QML window in this environment");

    QImage rendered(truth.size(), QImage::Format_ARGB32);
    rendered.fill(Qt::white);
    {
        QPainter p(&rendered);
        p.drawImage(0, 0, grabbed);
    }
    if (qEnvironmentVariableIsSet("QTPSD_TEST_DUMP"))
        rendered.save(qEnvironmentVariable("QTPSD_TEST_DUMP") + "/" + QString(file).replace(u'/', u'_') + ".png");

    const double minimum = m_software ? softwareMinimum : glMinimum;
    const double score = compareImages(truth, rendered);
    qInfo().noquote() << "SCORE" << (m_software ? "software" : "gl") << file << QString::number(score, 'f', 2);
    QVERIFY2(score >= minimum,
             qPrintable(u"%1: %2%% is below the floor %3%%"_s.arg(file).arg(score, 0, 'f', 2).arg(minimum, 0, 'f', 2)));
}

QTEST_MAIN(tst_QtQuickPatternPath)
#include "tst_psdexporter_qtquick_pattern_path.moc"
