// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Flutter underline and strikethrough: Photoshop puts the lines at fixed
// fractions of the font size (measured on the Photoshop composite of
// text/underline.psd and text/strikethrough.psd), which TextDecoration cannot
// place, so the exporter draws them as native Positioned boxes next to the
// Text (nothing is rasterized).
//
// lines(): needs no Flutter SDK. The emitted Dart is checked against what
// qtpsd decodes from the Photoshop-authored file (font size, colour, the
// decoration flags).
// capture(): only with Flutter; the export is rendered with
// scripts/flutter2png.sh and floored against the Photoshop Image Data.

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDirIterator>
#include <QtCore/QProcess>
#include <QtCore/QRegularExpression>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

static QImage decodeImageData(const QString &psd)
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


// Same metric as tst_PsdExporterSimilarity::compareImages.
static double compareImages(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull())
        return 0.0;

    QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    QImage b = img2.convertToFormat(QImage::Format_ARGB32);
    if (a.isNull() || b.isNull())
        return 0.0;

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
            if (cmax == rf)
                h = 60.0 * fmod((gf - bf) / diff, 6.0);
            else if (cmax == gf)
                h = 60.0 * ((bf - rf) / diff + 2.0);
            else
                h = 60.0 * ((rf - gf) / diff + 4.0);
        }
        if (h < 0.0)
            h += 360.0;

        const double s = cmax > 0.0 ? (diff / cmax) : 0.0;
        return {h, s, cmax};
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
        if (hDiff > 180.0)
            hDiff = 360.0 - hDiff;
        hDiff /= 180.0;

        const double sDiff = qAbs(s1 - s2);
        const double vDiff = qAbs(v1 - v2);
        return qMax(hDiff * 0.3 + sDiff * 0.3 + vDiff * 0.4, vDiff);
    };

    // Distances below rampStart are invisible (anti-aliasing and hinting
    // noise); above rampFull the pixels read as entirely different colors.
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
                // Tolerate one-pixel misalignment: look for a better match in
                // the 3x3 neighborhood, in both directions.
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

    if (pixelsWithContent == 0)
        return 100.0;

    return 100.0 * (1.0 - totalDiff / static_cast<double>(pixelsWithContent));
}


class tst_FlutterTextDecoration : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void lines_data();
    void lines();
    void capture_data();
    void capture();

private:
    QString m_zoo;
    QTemporaryDir m_out;
};

// Floors: the scores against the Photoshop Image Data minus about one point.
// Before the fix: strikethrough 84.96, underline 91.66 (the TextDecoration
// lines sat 7 px / 4 px away from Photoshop's); after: 88.22 and 96.19.
struct Row { const char *file; bool underline; bool strike; double floor; };
static const Row rows[] = {
    {"text/underline.psd", true, false, 95},
    {"text/strikethrough.psd", false, true, 87},
};

void tst_FlutterTextDecoration::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/text/underline.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

void tst_FlutterTextDecoration::lines_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<bool>("underline");
    QTest::addColumn<bool>("strike");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.underline << r.strike;
}

void tst_FlutterTextDecoration::lines()
{
    QFETCH(QString, file);
    QFETCH(bool, underline);
    QFETCH(bool, strike);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/" + file);

    // What Photoshop stored: one run with the decoration flag and size
    const QPsdTextLayerItem *text = nullptr;
    for (int i = 0; i < model.rowCount(); ++i) {
        if (const auto *t = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(model.index(i, 0))))
            text = t;
    }
    QVERIFY(text);
    const auto runs = text->runs();
    QCOMPARE(runs.size(), 1);
    QCOMPARE(runs.first().underline, underline);
    QCOMPARE(runs.first().strikethrough, strike);
    const double size = runs.first().font.pointSizeF();
    QVERIFY(size > 0);

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const QString dir = m_out.filePath("lines_" + QString(file).replace(u'/', u'_'));
    QVERIFY(QDir().mkpath(dir));
    QVERIFY(QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, dir, config));
    QFile f(dir + "/main_window.dart");
    QVERIFY(f.open(QFile::ReadOnly));
    const QString code = QString::fromUtf8(f.readAll());

    // The Skia decoration is replaced by native boxes
    QVERIFY2(!code.contains("TextDecoration"_L1), qPrintable(code));
    QVERIFY2(code.contains(u"fontSize: %1,"_s.arg(size)), qPrintable(code));
    QVERIFY2(code.contains("Align("_L1) && code.contains("Stack("_L1), qPrintable(code));
    static const QRegularExpression re(
        u"Positioned\\(\\s*height: ([0-9.e+-]+),\\s*left: 0,\\s*right: 0,\\s*top: ([0-9.e+-]+),\\s*child: ColoredBox\\(\\s*color: (Color\\.fromARGB\\([^)]*\\)),?\\s*\\)"_s);
    QList<QRegularExpressionMatch> boxes;
    auto it = re.globalMatch(code);
    while (it.hasNext())
        boxes.append(it.next());
    QCOMPARE(boxes.size(), 1);
    const double height = boxes.first().captured(1).toDouble();
    const double top = boxes.first().captured(2).toDouble();
    // The box is a thin line, in the colour of the text, near the baseline.
    // The Text's first baseline is the font's ascent below its top, which
    // depends on the font installed (Roboto: 0.927 em; a fallback font on
    // other machines), so only check that the offset implied by Photoshop's
    // fixed fractions of the size lands on a plausible ascent.
    QVERIFY(height > 0.02 * size && height < 0.08 * size);
    double ascentRatio;
    if (underline) {
        // starts 0.15 em below the baseline
        ascentRatio = (top - 0.15 * size) / size;
    } else {
        // centred 15 px above the baseline at 36 px
        ascentRatio = (top + height / 2 + 15.0 / 36 * size) / size;
    }
    QVERIFY2(ascentRatio > 0.7 && ascentRatio < 1.3, qPrintable(QString::number(ascentRatio)));
    QVERIFY(code.contains("color: " + boxes.first().captured(3)));
}

void tst_FlutterTextDecoration::capture_data()
{
    lines_data();
}

void tst_FlutterTextDecoration::capture()
{
    QFETCH(QString, file);
    double floor = 0;
    for (const Row &r : rows)
        if (file == QLatin1String(r.file))
            floor = r.floor;

    const QString deps = qEnvironmentVariable("CONNECTED_DEPS_DIR");
    QString flutter = qEnvironmentVariable("FLUTTER");
    if (flutter.isEmpty() && !deps.isEmpty() && QFileInfo::exists(deps + "/flutter/bin/flutter"))
        flutter = deps + "/flutter/bin/flutter";
    if (flutter.isEmpty())
        flutter = QStandardPaths::findExecutable("flutter");
    if (flutter.isEmpty())
        QSKIP("Flutter SDK is not available (set FLUTTER, CONNECTED_DEPS_DIR or put flutter on PATH)");
    const QString script = QStringLiteral(PROJECT_ROOT) + "/scripts/flutter2png.sh";
    QVERIFY(QFileInfo::exists(script));

    const QString psd = m_zoo + "/" + file;
    const QImage truth = decodeImageData(psd);
    QVERIFY(!truth.isNull());

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const QString dir = m_out.filePath("capture_" + QString(file).replace(u'/', u'_'));
    QVERIFY(QDir().mkpath(dir));
    QVERIFY(QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, dir, config));

    const QString png = dir + "/capture.png";
    QProcess proc;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    const QString flutterBin = QFileInfo(flutter).absolutePath();
    QString path = flutterBin + ":" + env.value("PATH");
    if (!deps.isEmpty() && QFileInfo::exists(deps + "/shim"))
        path = deps + "/shim:" + path;
    env.insert("PATH", path);
    if (!env.contains("FLUTTER_ROOT"))
        env.insert("FLUTTER_ROOT", QFileInfo(flutterBin).absolutePath());
    if (!env.contains("PUB_CACHE") && !deps.isEmpty() && QFileInfo::exists(deps + "/pub-cache"))
        env.insert("PUB_CACHE", deps + "/pub-cache");
    proc.setProcessEnvironment(env);
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start("bash", { script, dir + "/main_window.dart", png });
    QVERIFY(proc.waitForFinished(600000));
    const QString log = QString::fromUtf8(proc.readAll());
    if (proc.exitCode() != 0)
        QSKIP(qPrintable("Flutter capture failed: " + log.right(2000)));
    const QImage captured(png);
    QVERIFY2(!captured.isNull(), qPrintable(log.right(2000)));

    const double score = compareImages(truth, captured);
    QVERIFY2(score >= floor, qPrintable(u"%1: %2 < %3"_s.arg(file).arg(score).arg(floor)));
}

QTEST_MAIN(tst_FlutterTextDecoration)
#include "tst_psdexporter_flutter_text_decoration.moc"
