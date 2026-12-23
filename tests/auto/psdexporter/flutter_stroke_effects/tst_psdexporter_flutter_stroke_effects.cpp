// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QProcess>
#include <QtCore/QRegularExpression>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

#include <cmath>
#include <tuple>

using namespace Qt::StringLiterals;

// Guards the Flutter export of stroke layer effects (FrFX). A gradient
// stroke on a shape layer (effect/stroke_gradient_stripes, _smooth) used to be
// dropped (60.87% and 76.25% against the Photoshop Image Data). The stroke is
// drawn natively by the QtPsdStroke widget (qtpsd_stroke.dart: the layer
// outline stroked with a Flutter gradient or colour); it is never baked into
// an image asset.
//
// Without Flutter (always run): the facts qtpsd decodes from the Photoshop-
// authored files (an enabled gradient stroke on a shape layer), and that
// main_window.dart draws it with QtPsdStroke and a gradient, with no stroke
// image in assets/images.
//
// With Flutter (QSKIP otherwise): captured with scripts/flutter2png.sh and
// compared with the Photoshop-merged Image Data using the metric of
// tst_psdexporter_similarity. Floors are the measured score minus two
// points. Set QTPSD_FLUTTER_STROKE_REPORT=1 to print the scores instead of
// asserting.
class tst_FlutterStrokeEffects : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void gradientStrokeExport_data();
    void gradientStrokeExport();
    void capture_data();
    void capture();

private:
    bool exportFile(const QString &file, QString *dir);
    static double compareImages(const QImage &img1, const QImage &img2);
    static QImage decodeImageData(const QString &psd);
    static QString readFile(const QString &path);

    QString m_zoo;
    QTemporaryDir m_out;
    QString m_flutter;
    bool m_report = false;
};

struct StrokeFile
{
    const char *file;
    double minimum;
};

// Floors: measured with Flutter 3.50.2 (flutter_tester) minus two points.
// The gradient files measured 100.00 (before 60.87 and 76.25); the solid
// stroke files and effect/stroke_gradient (an image layer) stay at 100.00.
static const StrokeFile strokeFiles[] = {
    {"effect/stroke_gradient_stripes.psd", 98},
    {"effect/stroke_gradient_smooth.psd", 98},
    {"effect/stroke_inside.psd", 98},
    {"effect/stroke_outside.psd", 98},
    {"effect/stroke_center.psd", 98},
    {"effect/stroke_gradient.psd", 98},
};

QString tst_FlutterStrokeEffects::readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    return QString::fromUtf8(file.readAll().replace("\r\n", "\n"));
}

bool tst_FlutterStrokeEffects::exportFile(const QString &file, QString *dir)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/" + file);
    if (model.rowCount() <= 0)
        return false;
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    *dir = m_out.filePath(QString(file).replace(u'/', u'_').replace(u".psd"_s, QString()));
    if (!QDir().mkpath(*dir))
        return false;
    return QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, *dir, config);
}

QImage tst_FlutterStrokeEffects::decodeImageData(const QString &psd)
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
double tst_FlutterStrokeEffects::compareImages(const QImage &img1, const QImage &img2)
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

void tst_FlutterStrokeEffects::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/effect/stroke_gradient_stripes.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
    m_report = qEnvironmentVariableIsSet("QTPSD_FLUTTER_STROKE_REPORT");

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

void tst_FlutterStrokeEffects::gradientStrokeExport_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("method");
    QTest::newRow("stripes") << u"effect/stroke_gradient_stripes.psd"_s << u"Strp"_s;
    QTest::newRow("smooth") << u"effect/stroke_gradient_smooth.psd"_s << u"Smoo"_s;
}

void tst_FlutterStrokeEffects::gradientStrokeExport()
{
    QFETCH(QString, file);
    QFETCH(QString, method);

    // Facts decoded from the Photoshop-authored file: a visible shape layer
    // with an enabled, gradient-filled stroke effect
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/" + file);
    const QPsdBorder *border = nullptr;
    for (int row = 0; row < model.rowCount(); ++row) {
        const auto *item = model.layerItem(model.index(row, 0));
        if (item && item->isVisible() && item->type() == QPsdAbstractLayerItem::Shape && item->border()
            && item->border()->isEnable())
            border = item->border();
    }
    QVERIFY2(border, "no visible shape layer with a stroke effect");
    QCOMPARE(border->fillType(), QPsdBorder::Gradient);
    QVERIFY(border->size() > 0);
    QCOMPARE(border->gradientMethod(), method);

    QString dir;
    QVERIFY(exportFile(file, &dir));
    const QString dart = readFile(dir + "/main_window.dart");
    QVERIFY(!dart.isEmpty());
    // Drawn natively: the QtPsdStroke widget with a Flutter gradient of the
    // stroke's size and no stroke image next to the background
    QVERIFY2(dart.contains("QtPsdStroke("), qPrintable(dart));
    QVERIFY2(dart.contains("LinearGradient("), qPrintable(dart));
    QVERIFY2(dart.contains(u"width: %1,"_s.arg(border->size())), qPrintable(dart));
    QVERIFY(QFileInfo::exists(dir + "/qtpsd_stroke.dart"));
    const auto images = QDir(dir + "/assets/images").entryList(QDir::Files);
    QCOMPARE(images, QStringList { u"background.png"_s });
}

void tst_FlutterStrokeEffects::capture_data()
{
    QTest::addColumn<int>("index");
    for (int i = 0; i < int(std::size(strokeFiles)); ++i)
        QTest::newRow(strokeFiles[i].file) << i;
}

void tst_FlutterStrokeEffects::capture()
{
    if (m_flutter.isEmpty())
        QSKIP("Flutter is not installed (set FLUTTER, or flutter in PATH, FLUTTER_ROOT or $CONNECTED_DEPS_DIR/flutter)");
    const QString bash = QStandardPaths::findExecutable(u"bash"_s);
    if (bash.isEmpty())
        QSKIP("bash is not available to run scripts/flutter2png.sh");
    QFETCH(int, index);
    const StrokeFile &pf = strokeFiles[index];
    const QString psd = m_zoo + "/" + pf.file;

    const QImage imageData = decodeImageData(psd);
    QVERIFY2(!imageData.isNull(), "no Photoshop Image Data in the file");

    QString dir;
    QVERIFY(exportFile(QLatin1StringView(pf.file), &dir));
    const QString png = dir + "/capture.png";

    QProcess process;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(u"PATH"_s, QFileInfo(m_flutter).absolutePath() + QDir::listSeparator() + env.value(u"PATH"_s));
    if (!env.contains(u"TMPDIR"_s))
        env.insert(u"TMPDIR"_s, m_out.path());
    process.setProcessEnvironment(env);
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(bash, { QStringLiteral(FLUTTER_CAPTURE_SCRIPT), dir + "/main_window.dart", png });
    QVERIFY(process.waitForStarted());
    QVERIFY2(process.waitForFinished(600000), "flutter2png.sh timed out");
    const QByteArray log = process.readAll();
    QVERIFY2(process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0, log.right(4000).constData());

    const QImage captured(png);
    QVERIFY2(!captured.isNull(), "no capture");
    QCOMPARE(captured.size(), imageData.size());

    const double score = compareImages(imageData, captured);
    if (m_report) {
        qInfo("%s: %.2f", pf.file, score);
        return;
    }
    QVERIFY2(score >= pf.minimum,
             qPrintable(u"%1: %2% < floor %3%"_s.arg(QLatin1StringView(pf.file)).arg(score, 0, 'f', 2).arg(pf.minimum)));
}

QTEST_MAIN(tst_FlutterStrokeEffects)
#include "tst_psdexporter_flutter_stroke_effects.moc"
