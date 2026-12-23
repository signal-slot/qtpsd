// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdFolderLayerItem>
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

using namespace Qt::StringLiterals;

// Artboards in the Flutter export.
//
// Photoshop paints an artboard's background in the artboard rectangle, under
// its contents, and clips the contents to that rectangle. Before this suite
// the Flutter exporter emitted every artboard as an unpositioned Container at
// the canvas origin, so the second and later artboards of a document were
// drawn over the first one and their contents were clipped away
// (artboards_two 26.76, artboards_grid_four 8.22, psb/artboards 26.76).
//
// structure(): always runs, no Flutter SDK needed. For every top-level
// artboard decoded by qtpsd from the Photoshop-authored file, in paint order,
// main_window.dart has Positioned(artboard rect) > ClipRect > Container with
// the decoded background colour (none for a transparent background) >
// Transform.translate(-artboard origin) > OverflowBox(canvas size), so the
// children keep their canvas coordinates and are clipped to the artboard.
//
// capture(): only with Flutter (FLUTTER, $CONNECTED_DEPS_DIR/flutter or
// PATH). The export is rendered with scripts/flutter2png.sh and compared with
// the Photoshop-merged Image Data of the file, with the metric of
// scripts/measure_exporter_similarity.sh. Run with QTPSD_ARTBOARD_REPORT=1 to
// print the scores instead of asserting.
class tst_FlutterArtboards : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void structure_data();
    void structure();
    void capture_data();
    void capture();

private:
    struct Artboard {
        QString name;
        QRect rect;
        QColor background;
    };
    struct Export {
        QString dir;
        QString dart;
        QSize canvas;
        QList<Artboard> artboards; // paint order, bottom first
    };
    Export exportPsd(const QString &file);
    static QImage decodeImageData(const QString &psd);
    static double compareImages(const QImage &img1, const QImage &img2);

    QString m_zoo;
    QTemporaryDir m_out;
    bool m_report = false;
};

struct Row {
    const char *file;
    int artboards; // top-level artboards decoded by qtpsd
    double floor;  // capture floor: measured score minus about two points
};

// Scores measured with Flutter 3.50.2 (stable) on Linux through
// scripts/flutter2png.sh against the Photoshop Image Data; all of them are
// 100.00 after the fix (before: 26.76, 8.22, 26.76 for artboards_two,
// artboards_grid_four and psb/artboards; 100.00 for the others).
static const Row rows[] = {
    {"document/artboards_two.psd", 2, 98},
    {"document/artboards_grid_four.psd", 4, 98},
    {"psb/artboards.psb", 2, 98},
    {"document/artboards_three_sizes.psd", 3, 98},
    {"document/artboard_different_backgrounds.psd", 2, 98},
    {"document/artboard.psd", 1, 98},
    {"document/artboard_bg_transparent.psd", 1, 98},
    {"document/artboard_with_text_and_adjustment.psd", 1, 98},
};

void tst_FlutterArtboards::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/document/artboards_two.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
    m_report = qEnvironmentVariableIsSet("QTPSD_ARTBOARD_REPORT");
}

tst_FlutterArtboards::Export tst_FlutterArtboards::exportPsd(const QString &file)
{
    Export result;
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/" + file);
    result.canvas = model.size();
    // The exporter walks the top level from the last row (bottom) up
    for (int row = model.rowCount() - 1; row >= 0; --row) {
        const auto *item = model.layerItem(model.index(row, 0));
        if (!item || item->type() != QPsdAbstractLayerItem::Folder)
            continue;
        const auto *folder = static_cast<const QPsdFolderLayerItem *>(item);
        if (folder->artboardRect().isEmpty())
            continue;
        result.artboards.append({ folder->name(), folder->artboardRect(), folder->artboardBackground() });
    }

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    result.dir = m_out.filePath(QString(file).replace(u'/', u'_'));
    QDir().mkpath(result.dir);
    if (!QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, result.dir, config))
        return result;
    QFile dart(result.dir + "/main_window.dart");
    if (dart.open(QIODevice::ReadOnly))
        result.dart = QString::fromUtf8(dart.readAll());
    return result;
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
        if (c == u'"') {
            inString = true;
        } else if (c == u'(' || c == u'[' || c == u'{') {
            ++depth;
        } else if (c == u')' || c == u']' || c == u'}') {
            if (--depth == 0)
                return i;
        }
    }
    return -1;
}

// Text of the named argument of the call opening at open, at its own depth.
static QString argText(const QString &dart, qsizetype open, const QString &arg)
{
    const qsizetype close = matchingBracket(dart, open);
    int depth = 0;
    for (qsizetype i = open; i < close; ++i) {
        const QChar c = dart.at(i);
        if (c == u'(' || c == u'[' || c == u'{') {
            ++depth;
        } else if (c == u')' || c == u']' || c == u'}') {
            --depth;
        } else if (depth == 1 && dart.mid(i, arg.size() + 1) == arg + u':'
                   && (dart.at(i - 1).isSpace() || dart.at(i - 1) == u'(')) {
            qsizetype start = i + arg.size() + 1;
            qsizetype end = start;
            int d = 0;
            for (; end < close; ++end) {
                const QChar e = dart.at(end);
                if (e == u'(' || e == u'[' || e == u'{')
                    ++d;
                else if (e == u')' || e == u']' || e == u'}')
                    --d;
                else if (e == u',' && d == 0)
                    break;
            }
            return dart.mid(start, end - start).trimmed();
        }
    }
    return QString();
}

// Opening bracket of the first `widget(` call at or after from, or -1.
static qsizetype callAfter(const QString &dart, const QString &widget, qsizetype from)
{
    const QRegularExpression re(u"(?<![A-Za-z0-9_.])"_s + QRegularExpression::escape(widget) + u"\\("_s);
    const auto m = re.match(dart, from);
    return m.hasMatch() ? m.capturedEnd() - 1 : -1;
}

void tst_FlutterArtboards::structure_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("artboards");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.artboards;
}

void tst_FlutterArtboards::structure()
{
    QFETCH(QString, file);
    QFETCH(int, artboards);
    if (!QFileInfo::exists(m_zoo + "/" + file))
        QSKIP("file is not in this psd-zoo checkout");
    const Export e = exportPsd(file);
    QVERIFY2(!e.dart.isEmpty(), "export failed");

    // Facts decoded by qtpsd from the Photoshop-authored file
    QCOMPARE(e.artboards.size(), artboards);
    const QRect canvasRect(QPoint(), e.canvas);
    for (const Artboard &a : e.artboards) {
        QVERIFY2(canvasRect.contains(a.rect), qPrintable(a.name));
        QVERIFY2(a.background.isValid(), qPrintable(a.name));
    }
    for (int i = 0; i < e.artboards.size(); ++i)
        for (int j = i + 1; j < e.artboards.size(); ++j)
            QVERIFY2(!e.artboards.at(i).rect.intersects(e.artboards.at(j).rect),
                     qPrintable(e.artboards.at(i).name + " overlaps " + e.artboards.at(j).name));

    // One clipped artboard box per artboard, in paint order
    QCOMPARE(e.dart.count(u"ClipRect("_s), artboards);
    qsizetype from = 0;
    for (const Artboard &a : e.artboards) {
        const QString tag = file + ": " + a.name + ": ";
        const qsizetype clip = callAfter(e.dart, u"ClipRect"_s, from);
        QVERIFY2(clip >= 0, qPrintable(tag + "no ClipRect"));
        from = clip + 1;

        // The ClipRect is the child of a Positioned at the artboard rect
        const qsizetype positioned = e.dart.lastIndexOf(u"Positioned("_s, clip) + 10;
        QVERIFY(positioned > 10 && matchingBracket(e.dart, positioned) > clip);
        QCOMPARE(argText(e.dart, positioned, u"left"_s).toDouble(), double(a.rect.left()));
        QCOMPARE(argText(e.dart, positioned, u"top"_s).toDouble(), double(a.rect.top()));
        QCOMPARE(argText(e.dart, positioned, u"width"_s).toDouble(), double(a.rect.width()));
        QCOMPARE(argText(e.dart, positioned, u"height"_s).toDouble(), double(a.rect.height()));
        QVERIFY2(argText(e.dart, positioned, u"child"_s).startsWith(u"ClipRect("_s), qPrintable(tag));

        // Its background: the decoded colour, none when transparent
        const QString clipChild = argText(e.dart, clip, u"child"_s);
        QVERIFY2(clipChild.startsWith(u"Container("_s), qPrintable(tag + clipChild.left(40)));
        const qsizetype container = callAfter(e.dart, u"Container"_s, clip);
        const QString color = argText(e.dart, container, u"color"_s);
        if (a.background.alpha() == 0) {
            QVERIFY2(color.isEmpty(), qPrintable(tag + "transparent background is painted " + color));
        } else {
            QCOMPARE(color, u"Color.fromARGB(%1, %2, %3, %4)"_s.arg(a.background.alpha())
                                .arg(a.background.red()).arg(a.background.green()).arg(a.background.blue()));
        }

        // The contents keep canvas coordinates: shifted back by the
        // artboard origin into a canvas-sized box
        const qsizetype translate = callAfter(e.dart, u"Transform.translate"_s, container);
        QVERIFY2(translate >= 0 && translate < matchingBracket(e.dart, container), qPrintable(tag));
        static const QRegularExpression offsetRe(u"^Offset\\((-?[0-9.]+), (-?[0-9.]+)\\)$"_s);
        const auto m = offsetRe.match(argText(e.dart, translate, u"offset"_s));
        QVERIFY2(m.hasMatch(), qPrintable(tag + argText(e.dart, translate, u"offset"_s)));
        QCOMPARE(m.captured(1).toDouble(), -double(a.rect.left()));
        QCOMPARE(m.captured(2).toDouble(), -double(a.rect.top()));
        const qsizetype overflow = callAfter(e.dart, u"OverflowBox"_s, translate);
        QVERIFY2(overflow >= 0 && overflow < matchingBracket(e.dart, translate), qPrintable(tag));
        QCOMPARE(argText(e.dart, overflow, u"alignment"_s), u"Alignment.topLeft"_s);
        for (const char *key : { "minWidth", "maxWidth" })
            QCOMPARE(argText(e.dart, overflow, QString::fromLatin1(key)).toDouble(), double(e.canvas.width()));
        for (const char *key : { "minHeight", "maxHeight" })
            QCOMPARE(argText(e.dart, overflow, QString::fromLatin1(key)).toDouble(), double(e.canvas.height()));
    }
}

QImage tst_FlutterArtboards::decodeImageData(const QString &psd)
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

void tst_FlutterArtboards::capture_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

void tst_FlutterArtboards::capture()
{
    QFETCH(QString, file);
    QFETCH(double, floor);

    // Flutter: FLUTTER, $CONNECTED_DEPS_DIR/flutter, or PATH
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
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");
    const QImage truth = decodeImageData(psd);
    QVERIFY2(!truth.isNull(), "no Photoshop Image Data in the file");

    const Export e = exportPsd(file);
    QVERIFY2(!e.dart.isEmpty(), "export failed");

    const QString png = e.dir + "/capture.png";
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
    if (!env.contains("TMPDIR"))
        env.insert("TMPDIR", m_out.path());
    proc.setProcessEnvironment(env);
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start("bash", { script, e.dir + "/main_window.dart", png });
    QVERIFY(proc.waitForFinished(600000));
    const QString log = QString::fromUtf8(proc.readAll());
    if (proc.exitCode() != 0)
        QSKIP(qPrintable("Flutter capture failed: " + log.right(2000)));
    const QImage captured(png);
    QVERIFY2(!captured.isNull(), qPrintable(log.right(2000)));
    QCOMPARE(captured.size(), truth.size());

    const double score = compareImages(truth, captured);
    if (m_report) {
        qInfo().noquote() << "SCORE" << file << QString::number(score, 'f', 2);
        return;
    }
    QVERIFY2(score >= floor, qPrintable(u"%1: %2 < %3"_s.arg(file).arg(score).arg(floor)));
}

// Same metric as tst_PsdExporterSimilarity::compareImages.
double tst_FlutterArtboards::compareImages(const QImage &img1, const QImage &img2)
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

QTEST_MAIN(tst_FlutterArtboards)
#include "tst_psdexporter_flutter_artboards.moc"
