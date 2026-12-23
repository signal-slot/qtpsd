// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QMutex>
#include <QtCore/QProcess>
#include <QtCore/QRegularExpression>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

#include <cmath>
#include <functional>
#include <memory>
#include <tuple>

using namespace Qt::StringLiterals;

// Guards the native Flutter export of stroke layer effects (FrFX).
//
// A solid stroke is drawn by Flutter itself: a Border.all with the stroke's
// colour, width and strokeAlign (inside, centre, outside) over the layer's
// box. A gradient or pattern stroke has no native Flutter counterpart (a
// BorderSide and a Paint stroke are one colour): the layer stays, the stroke
// is left out and reported as
//   Flutter exporter: layer '<layer>': <attribute> is not supported and was omitted
// No stroke is ever rasterized into an asset.
//
// The psd-zoo files are Photoshop-authored; every expected value (colour,
// size, position, fill type) is what qtpsd decodes from them. psd-zoo has
// solid strokes only on opaque rectangular raster layers; its shape layers
// carry only gradient and pattern strokes.
//
// With Flutter (QSKIP otherwise) the export is captured with
// scripts/flutter2png.sh and compared with the Photoshop-merged Image Data
// using the metric of tst_psdexporter_similarity. Set
// QTPSD_FLUTTER_STROKE_REPORT=1 to print the scores instead of asserting.
class tst_FlutterStrokeEffectsNative : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void cleanupTestCase();
    void solidStroke_data();
    void solidStroke();
    void unsupportedStroke_data();
    void unsupportedStroke();
    void noStrokeAssets_data();
    void noStrokeAssets();
    void capture_data();
    void capture();

private:
    struct Doc {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
    };
    struct Result {
        bool ok = false;
        QString dir;
        QString dart;
        QStringList warnings;
        // visible, non-folder layers with an enabled stroke effect
        QList<const QPsdAbstractLayerItem *> stroked;
        QList<const QPsdAbstractLayerItem *> leaves;
    };
    Result exportPsd(Doc *doc, const QString &file);
    static double compareImages(const QImage &img1, const QImage &img2);
    static QImage decodeImageData(const QString &psd);

    QString m_zoo;
    QTemporaryDir m_out;
    QString m_flutter;
    bool m_report = false;
};

namespace {
QMutex warningsMutex;
QStringList *capturedWarnings = nullptr;
QtMessageHandler previousHandler = nullptr;

void captureHandler(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    {
        QMutexLocker locker(&warningsMutex);
        if (capturedWarnings && type == QtWarningMsg)
            capturedWarnings->append(message);
    }
    if (previousHandler)
        previousHandler(type, context, message);
}

QString color(const QColor &c)
{
    return u"Color.fromARGB(%1, %2, %3, %4)"_s.arg(c.alpha()).arg(c.red()).arg(c.green()).arg(c.blue());
}

QString strokeAlign(QPsdBorder::Position position)
{
    switch (position) {
    case QPsdBorder::Outer: return u"BorderSide.strokeAlignOutside"_s;
    case QPsdBorder::Center: return u"BorderSide.strokeAlignCenter"_s;
    case QPsdBorder::Inner: return u"BorderSide.strokeAlignInside"_s;
    }
    return {};
}

QString report(const QString &layer, const QString &attribute)
{
    return u"Flutter exporter: layer '%1': %2 is not supported and was omitted"_s.arg(layer, attribute);
}

// imageFileName() is protected; expose it to name the layer assets
struct FileNames : QPsdExporterPlugin
{
    using QPsdExporterPlugin::imageFileName;
};

struct CaptureFile
{
    const char *file;
    double minimum;
};

// Measured with Flutter 3.50.2 (flutter_tester), floors two points below
static const CaptureFile captureFiles[] = {
    {"effect/stroke_inside.psd", 98},
    {"effect/stroke_outside.psd", 98},
    {"effect/stroke_center.psd", 98},
    {"effect/stroke_effect.psd", 98},
};
} // namespace

void tst_FlutterStrokeEffectsNative::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/effect/stroke_inside.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
    m_report = qEnvironmentVariableIsSet("QTPSD_FLUTTER_STROKE_REPORT");
    previousHandler = qInstallMessageHandler(captureHandler);

    // Same lookup as flutter_blend: FLUTTER, PATH, the dependency cache,
    // then FLUTTER_ROOT
    m_flutter = qEnvironmentVariable("FLUTTER");
    if (m_flutter.isEmpty())
        m_flutter = QStandardPaths::findExecutable(u"flutter"_s);
    if (m_flutter.isEmpty()) {
        const QString deps = qEnvironmentVariable("CONNECTED_DEPS_DIR");
        if (!deps.isEmpty() && QFileInfo::exists(deps + "/flutter/bin/flutter"))
            m_flutter = deps + "/flutter/bin/flutter";
    }
    const QString root = qEnvironmentVariable("FLUTTER_ROOT");
    if (m_flutter.isEmpty() && !root.isEmpty() && QFileInfo::exists(root + "/bin/flutter"))
        m_flutter = root + "/bin/flutter";
}

void tst_FlutterStrokeEffectsNative::cleanupTestCase()
{
    qInstallMessageHandler(previousHandler);
}

tst_FlutterStrokeEffectsNative::Result tst_FlutterStrokeEffectsNative::exportPsd(Doc *doc, const QString &file)
{
    Result r;
    doc->model.setSourceModel(&doc->guiModel);
    doc->model.load(m_zoo + "/" + file);

    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int row = 0; row < doc->model.rowCount(parent); ++row) {
            const QModelIndex index = doc->model.index(row, 0, parent);
            const auto *item = doc->model.layerItem(index);
            if (!item || !item->isVisible())
                continue;
            if (item->type() == QPsdAbstractLayerItem::Folder) {
                walk(index);
                continue;
            }
            if (item->type() == QPsdAbstractLayerItem::Adjustment)
                continue;
            r.leaves.append(item);
            for (const auto *border : item->borders()) {
                if (border->isEnable() && border->size() > 0) {
                    r.stroked.append(item);
                    break;
                }
            }
        }
    };
    walk({});

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = doc->model.size();
    r.dir = m_out.filePath(QString(file).replace(u'/', u'_').replace(u".psd"_s, QString()));
    QDir(r.dir).removeRecursively();
    QDir().mkpath(r.dir);

    QStringList warnings;
    {
        QMutexLocker locker(&warningsMutex);
        capturedWarnings = &warnings;
    }
    r.ok = QPsdExporterPlugin::plugin("Flutter")->exportTo(&doc->model, r.dir, config);
    {
        QMutexLocker locker(&warningsMutex);
        capturedWarnings = nullptr;
    }
    r.warnings = warnings;

    QFile dart(r.dir + "/main_window.dart");
    if (dart.open(QIODevice::ReadOnly))
        r.dart = QString::fromUtf8(dart.readAll());
    return r;
}

void tst_FlutterStrokeEffectsNative::solidStroke_data()
{
    QTest::addColumn<QString>("file");
    for (const char *f : { "effect/stroke_inside.psd", "effect/stroke_outside.psd",
                           "effect/stroke_center.psd", "effect/stroke_effect.psd",
                           "effect/multiple_effects.psd", "bevel/stroke_emboss.psd" })
        QTest::newRow(f) << QString::fromLatin1(f);
}

// A solid stroke on an opaque rectangular raster layer: a Border.all over
// the layer's box with the decoded colour, width and alignment
void tst_FlutterStrokeEffectsNative::solidStroke()
{
    QFETCH(QString, file);
    Doc doc;
    const Result r = exportPsd(&doc, file);
    QVERIFY2(r.ok, "Flutter export failed");
    QVERIFY(!r.dart.isEmpty());
    QVERIFY2(!r.stroked.isEmpty(), "no enabled stroke decoded from the Photoshop file");

    int checked = 0;
    for (const auto *item : r.stroked) {
        // Facts of the Photoshop-authored file this case is about
        QCOMPARE(item->type(), QPsdAbstractLayerItem::Image);
        const QImage image = item->image().convertToFormat(QImage::Format_ARGB32);
        QVERIFY(!image.isNull());
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                QCOMPARE(qAlpha(image.pixel(x, y)), 255);

        for (const auto *border : item->borders()) {
            if (!border->isEnable() || border->size() <= 0)
                continue;
            QCOMPARE(border->fillType(), QPsdBorder::Solid);
            ++checked;
            QColor c = border->color();
            c.setAlphaF(c.alphaF() * border->opacity());

            // Positioned(height, left, top, width, child: Container(decoration:
            // BoxDecoration(border: Border.all(color, strokeAlign, width), ...)))
            static const QRegularExpression re(uR"re(Positioned\(\s*height: ([-0-9.]+),\s*left: ([-0-9.]+),\s*top: ([-0-9.]+),\s*width: ([-0-9.]+),\s*child: Container\(\s*decoration: BoxDecoration\(\s*(?:borderRadius: [^\n]+\s*)?border: Border\.all\(\s*color: (Color\.fromARGB\([0-9, ]+\)),\s*strokeAlign: (BorderSide\.\w+),\s*width: ([0-9.]+),)re"_s);
            const auto m = re.match(r.dart);
            QVERIFY2(m.hasMatch(), qPrintable(u"no native Border.all stroke in:\n"_s + r.dart.left(3000)));
            QCOMPARE(m.captured(5), color(c));
            QCOMPARE(m.captured(6), strokeAlign(border->position()));
            QCOMPARE(m.captured(7).toDouble(), double(border->size()));
            // Over the whole layer box (the layer's Positioned is outside)
            QCOMPARE(m.captured(2).toDouble(), 0.0);
            QCOMPARE(m.captured(3).toDouble(), 0.0);
            QCOMPARE(m.captured(4).toDouble(), double(item->rect().width()));
            QCOMPARE(m.captured(1).toDouble(), double(item->rect().height()));
        }
        for (const QString &w : r.warnings)
            QVERIFY2(!w.contains(u"layer '%1'"_s.arg(item->name())) || !w.contains("stroke effect"),
                     qPrintable(w));
    }
    QVERIFY(checked > 0);
}

void tst_FlutterStrokeEffectsNative::unsupportedStroke_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("fillType");
    QTest::addColumn<QString>("attribute");
    QTest::newRow("gradient on an image layer") << u"effect/stroke_gradient.psd"_s
                                                << int(QPsdBorder::Gradient) << u"gradient stroke effect"_s;
    QTest::newRow("gradient on an ellipse") << u"effect/stroke_gradient_smooth.psd"_s
                                            << int(QPsdBorder::Gradient) << u"gradient stroke effect"_s;
    QTest::newRow("gradient on a rectangle") << u"effect/stroke_gradient_stripes.psd"_s
                                             << int(QPsdBorder::Gradient) << u"gradient stroke effect"_s;
    QTest::newRow("pattern on an ellipse") << u"effect/stroke_pattern_angle.psd"_s
                                           << int(QPsdBorder::Pattern) << u"pattern stroke effect"_s;
}

// Gradient and pattern strokes have no native Flutter counterpart: the
// layer stays, the stroke is omitted and reported
void tst_FlutterStrokeEffectsNative::unsupportedStroke()
{
    QFETCH(QString, file);
    QFETCH(int, fillType);
    QFETCH(QString, attribute);
    Doc doc;
    const Result r = exportPsd(&doc, file);
    QVERIFY2(r.ok, "Flutter export failed");
    QVERIFY2(!r.stroked.isEmpty(), "no enabled stroke decoded from the Photoshop file");

    for (const auto *item : r.stroked) {
        const QPsdBorder *border = item->border();
        QVERIFY(border);
        QCOMPARE(int(border->fillType()), fillType);
        QVERIFY2(r.warnings.contains(report(item->name(), attribute)),
                 qPrintable(u"not reported: %1\nwarnings: %2"_s.arg(report(item->name(), attribute), r.warnings.join(u'\n'))));
    }
    // Nothing is drawn for the stroke
    QVERIFY2(!r.dart.contains("strokeAlign"), "an unsupported stroke was drawn as a solid border");
    // The layers stay: every visible layer has its Positioned
    QVERIFY2(r.dart.count("Positioned(") >= r.leaves.size(),
             qPrintable(u"%1 visible layers but only %2 Positioned"_s.arg(r.leaves.size()).arg(r.dart.count("Positioned("))));
}

void tst_FlutterStrokeEffectsNative::noStrokeAssets_data()
{
    QTest::addColumn<QString>("file");
    for (const char *f : { "effect/stroke_inside.psd", "effect/stroke_outside.psd",
                           "effect/stroke_center.psd", "effect/stroke_effect.psd",
                           "effect/stroke_gradient.psd", "effect/stroke_gradient_smooth.psd",
                           "effect/stroke_gradient_stripes.psd", "effect/stroke_pattern_angle.psd",
                           "effect/multiple_effects.psd", "bevel/stroke_emboss.psd" })
        QTest::newRow(f) << QString::fromLatin1(f);
}

// Every PNG the export writes is a layer's own raster (or another kept
// input such as a pattern tile); none is a stroke
void tst_FlutterStrokeEffectsNative::noStrokeAssets()
{
    QFETCH(QString, file);
    Doc doc;
    const Result r = exportPsd(&doc, file);
    QVERIFY(r.ok);
    QSet<QString> allowed;
    for (const auto *item : r.leaves) {
        for (const QString &suffix : { QString(), u"_pattern"_s })
            allowed.insert(FileNames::imageFileName(item->name() + suffix, "PNG"));
    }
    const QStringList assets = QDir(r.dir + "/assets/images").entryList(QDir::Files);
    for (const QString &asset : assets) {
        QVERIFY2(!asset.contains("stroke", Qt::CaseInsensitive) || allowed.contains(asset),
                 qPrintable(asset));
        QVERIFY2(allowed.contains(asset), qPrintable(u"unexpected asset %1"_s.arg(asset)));
    }
    QVERIFY(assets.size() <= r.leaves.size() * 2);
}

QImage tst_FlutterStrokeEffectsNative::decodeImageData(const QString &psd)
{
    QPsdParser parser;
    parser.load(psd);
    const auto header = parser.fileHeader();
    const auto imageData = parser.imageData();
    QImage image;
    if (imageData.width() > 0 && imageData.height() > 0) {
        image = QtPsdGui::imageDataToImage(imageData, header, parser.colorModeData(), parser.iccProfile());
        if (!parser.layerAndMaskInformation().hasMergedAlpha())
            image = image.convertToFormat(QImage::Format_RGB32);
    }
    return image;
}

// Same metric as tst_psdexporter_similarity::compareImages
double tst_FlutterStrokeEffectsNative::compareImages(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull())
        return 0.0;
    const QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    const QImage b = img2.convertToFormat(QImage::Format_ARGB32);

    auto compositeOverWhite = [](int r, int g, int b, int alpha) -> std::tuple<int, int, int> {
        return { (r * alpha + 255 * (255 - alpha)) / 255,
                 (g * alpha + 255 * (255 - alpha)) / 255,
                 (b * alpha + 255 * (255 - alpha)) / 255 };
    };
    auto rgbToHsv = [](int r, int g, int b) -> std::tuple<double, double, double> {
        const double rf = r / 255.0, gf = g / 255.0, bf = b / 255.0;
        const double cmax = qMax(qMax(rf, gf), bf);
        const double cmin = qMin(qMin(rf, gf), bf);
        const double diff = cmax - cmin;
        double h = 0.0;
        if (diff > 0.0) {
            if (cmax == rf)
                h = 60.0 * fmod((gf - bf) / diff, 6.0);
            else if (cmax == gf)
                h = 60.0 * ((bf - rf) / diff + 2.0);
            else
                h = 60.0 * ((rf - gf) / diff + 4.0);
        }
        if (h < 0.0)
            h += 360.0;
        return { h, cmax > 0.0 ? diff / cmax : 0.0, cmax };
    };
    auto pixelDist = [&](QRgb p1, QRgb p2) -> double {
        const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
        const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));
        const auto [h1, s1, v1] = rgbToHsv(cr1, cg1, cb1);
        const auto [h2, s2, v2] = rgbToHsv(cr2, cg2, cb2);
        double hDiff = qAbs(h1 - h2);
        if (hDiff > 180.0)
            hDiff = 360.0 - hDiff;
        hDiff /= 180.0;
        const double vDiff = qAbs(v1 - v2);
        return qMax(hDiff * 0.3 + qAbs(s1 - s2) * 0.3 + vDiff * 0.4, vDiff);
    };
    constexpr double rampStart = 0.08;
    constexpr double rampFull = 0.30;
    auto ramp = [](double d) { return qBound(0.0, (d - rampStart) / (rampFull - rampStart), 1.0); };

    const int w = a.width();
    const int h = a.height();
    double totalDiff = 0.0;
    qint64 pixelsWithContent = 0;
    for (int y = 0; y < h; ++y) {
        const QRgb *lineA = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const QRgb *lineB = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgb p1 = lineA[x];
            const QRgb p2 = lineB[x];
            const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
            const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));
            if (cr1 >= 250 && cg1 >= 250 && cb1 >= 250 && cr2 >= 250 && cg2 >= 250 && cb2 >= 250)
                continue;
            ++pixelsWithContent;
            double d = pixelDist(p1, p2);
            for (int dy = -1; dy <= 1 && d > rampStart; ++dy) {
                const int ny = y + dy;
                if (ny < 0 || ny >= h)
                    continue;
                const QRgb *nA = reinterpret_cast<const QRgb *>(a.constScanLine(ny));
                const QRgb *nB = reinterpret_cast<const QRgb *>(b.constScanLine(ny));
                for (int dx = -1; dx <= 1 && d > rampStart; ++dx) {
                    const int nx = x + dx;
                    if (nx < 0 || nx >= w || (dx == 0 && dy == 0))
                        continue;
                    d = qMin(d, pixelDist(p1, nB[nx]));
                    d = qMin(d, pixelDist(nA[nx], p2));
                }
            }
            totalDiff += ramp(d);
        }
    }
    if (pixelsWithContent == 0)
        return 100.0;
    return 100.0 * (1.0 - totalDiff / static_cast<double>(pixelsWithContent));
}

void tst_FlutterStrokeEffectsNative::capture_data()
{
    QTest::addColumn<int>("index");
    for (int i = 0; i < int(std::size(captureFiles)); ++i)
        QTest::newRow(captureFiles[i].file) << i;
}

void tst_FlutterStrokeEffectsNative::capture()
{
    if (m_flutter.isEmpty())
        QSKIP("Flutter is not installed (set FLUTTER, or flutter in PATH, FLUTTER_ROOT or $CONNECTED_DEPS_DIR/flutter)");
    const QString bash = QStandardPaths::findExecutable(u"bash"_s);
    if (bash.isEmpty())
        QSKIP("bash is not available to run scripts/flutter2png.sh");
    QFETCH(int, index);
    const CaptureFile &cf = captureFiles[index];
    const QString psd = m_zoo + "/" + cf.file;

    const QImage imageData = decodeImageData(psd);
    QVERIFY2(!imageData.isNull(), "no Photoshop Image Data in the file");

    Doc doc;
    const Result r = exportPsd(&doc, QLatin1StringView(cf.file));
    QVERIFY(r.ok);
    const QString png = r.dir + "/capture.png";

    QProcess process;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(u"PATH"_s, QFileInfo(m_flutter).absolutePath() + QDir::listSeparator() + env.value(u"PATH"_s));
    if (!env.contains(u"TMPDIR"_s))
        env.insert(u"TMPDIR"_s, m_out.path());
    process.setProcessEnvironment(env);
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(bash, { QStringLiteral(FLUTTER_CAPTURE_SCRIPT), r.dir + "/main_window.dart", png });
    QVERIFY(process.waitForStarted());
    QVERIFY2(process.waitForFinished(600000), "flutter2png.sh timed out");
    const QByteArray log = process.readAll();
    QVERIFY2(process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0, log.right(4000).constData());

    const QImage captured(png);
    QVERIFY2(!captured.isNull(), "no capture");
    QCOMPARE(captured.size(), imageData.size());

    const double score = compareImages(imageData, captured);
    if (m_report) {
        qInfo("%s: %.2f", cf.file, score);
        return;
    }
    QVERIFY2(score >= cf.minimum,
             qPrintable(u"%1: %2% < floor %3%"_s.arg(QLatin1StringView(cf.file)).arg(score, 0, 'f', 2).arg(cf.minimum)));
}

QTEST_MAIN(tst_FlutterStrokeEffectsNative)
#include "tst_psdexporter_flutter_stroke_effects_native.moc"
