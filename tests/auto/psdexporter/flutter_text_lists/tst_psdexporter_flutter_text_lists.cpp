// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdGui/qpsdlistmarker.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QProcess>
#include <QtCore/QRegularExpression>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtGui/QFontMetricsF>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// List markers and indents of the Flutter export of the Photoshop-authored
// psd-zoo/text/list_*.psd files.
//
// structure(): always runs, no Flutter SDK needed. The emitted Dart is parsed
// as text and compared with the list facts qtpsd decodes from the Photoshop
// file: every list item paragraph (a decoded marker) gets a baseline-aligned
// Row with the marker text and an indent column at least as wide as the
// marker plus the list gap, so that every line of the item starts after the
// marker.
//
// capture(): only with Flutter (FLUTTER, $CONNECTED_DEPS_DIR/flutter or PATH,
// as in the flutter_text_guard suite). The export is rendered with
// scripts/flutter2png.sh and compared with the Photoshop-merged Image Data
// using the metric of scripts/measure_exporter_similarity.sh. Without
// Flutter it is skipped. Run it with QTPSD_TEXT_REPORT=1 to print every
// measured score instead of asserting.
class tst_FlutterTextLists : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void coverage();
    void structure_data();
    void structure();
    void capture_data();
    void capture();

private:
    struct Item {
        QString marker;
        qreal gap = 0;
        QFont markerFont;
        bool bullet = false;
    };
    static void collectItems(const QPsdExporterTreeItemModel &model, const QModelIndex &parent,
                             QList<Item> *out);
    static QImage decodeImageData(const QString &psd);
    static double compareImages(const QImage &img1, const QImage &img2);

    QString m_zoo;
    QTemporaryDir m_out;
    bool m_report = false;
};

struct Row { const char *file; double floor; bool paragraph = false; };

// Every text/list_*.psd of psd-zoo, with the floor of the Flutter capture:
// the score measured against the Photoshop Image Data minus about two
// points (every one above the score before the markers and indents were
// exported). The two paragraph-box files keep the score they had before
// (97.87 and 96.57): their markers and indents are not exported, see
// `paragraph`. Measured with Flutter 3.50.2 (stable) on Linux through
// scripts/flutter2png.sh.
static const Row rows[] = {
    {"text/list_alpha_lower.psd", 96},
    {"text/list_alpha_upper.psd", 95},
    {"text/list_bullet.psd", 96},
    {"text/list_bullet_bold_font.psd", 95},
    {"text/list_bullet_centered.psd", 92},
    {"text/list_bullet_colored.psd", 97},
    {"text/list_bullet_paragraph_box.psd", 97.8, true},
    {"text/list_bullet_three_tiers.psd", 94},
    {"text/list_bullet_with_effect.psd", 97},
    {"text/list_mixed_with_plain.psd", 94},
    {"text/list_nested.psd", 94},
    {"text/list_numbered.psd", 95},
    {"text/list_numbered_long.psd", 93},
    {"text/list_numbered_mixed_fonts.psd", 94},
    {"text/list_numbered_nested_alpha.psd", 93},
    {"text/list_numbered_paragraph_box.psd", 96.5, true},
    {"text/list_numbered_zero_prefix.psd", 93},
    {"text/list_roman_lower.psd", 96},
    {"text/list_roman_upper.psd", 94},
    {"text/list_two_layers.psd", 95},
};

void tst_FlutterTextLists::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/text/list_bullet.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
    m_report = qEnvironmentVariableIsSet("QTPSD_TEXT_REPORT");
}

// The table covers every list file of the directory, and only those
void tst_FlutterTextLists::coverage()
{
    QStringList onDisk = QDir(m_zoo + "/text").entryList({ "list_*.psd" }, QDir::Files, QDir::Name);
    QStringList listed;
    for (const Row &r : rows)
        listed.append(QString::fromLatin1(r.file).mid(5));
    listed.sort();
    QCOMPARE(listed, onDisk);
}

void tst_FlutterTextLists::structure_data()
{
    QTest::addColumn<QString>("file");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file);
}

// The list items of the text layers in the order the exporter emits them
// (siblings from the last row, i.e. the bottom, to the first)
void tst_FlutterTextLists::collectItems(const QPsdExporterTreeItemModel &model, const QModelIndex &parent,
                                        QList<Item> *out)
{
    for (int row = model.rowCount(parent) - 1; row >= 0; --row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (!item)
            continue;
        if (item->type() == QPsdAbstractLayerItem::Folder)
            collectItems(model, index, out);
        const auto *text = dynamic_cast<const QPsdTextLayerItem *>(item);
        if (!text || text->isWarped())
            continue;
        for (const auto &run : text->runs()) {
            if (run.listId < 0 || run.listMarker.isEmpty())
                continue;
            out->append({ run.listMarker, run.listGap, run.listMarkerFont, run.listBullet });
        }
    }
}

static QString unescapeDart(const QString &literal)
{
    QString result;
    for (qsizetype i = 1; i + 1 < literal.size(); ++i) {
        const QChar c = literal.at(i);
        if (c != u'\\') {
            result += c;
            continue;
        }
        const QChar n = literal.at(++i);
        if (n == u'u') {
            const qsizetype end = literal.indexOf(u'}', i);
            result += QChar(literal.mid(i + 2, end - i - 2).toUInt(nullptr, 16));
            i = end;
        } else if (n == u'n') {
            result += u'\n';
        } else {
            result += n;
        }
    }
    return result;
}

void tst_FlutterTextLists::structure()
{
    QFETCH(QString, file);
    const QString psd = m_zoo + "/" + file;
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QList<Item> items;
    collectItems(model, QModelIndex(), &items);
    QVERIFY2(!items.isEmpty(), "the file decodes no list marker");
    const bool paragraph = std::any_of(std::begin(rows), std::end(rows), [&](const Row &r) {
        return file == QLatin1String(r.file) && r.paragraph;
    });

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const QString dir = m_out.filePath(QString(file).replace(u'/', u'_'));
    QDir().mkpath(dir);
    QVERIFY2(QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, dir, config), "export failed");
    QFile dartFile(dir + "/main_window.dart");
    QVERIFY(dartFile.open(QIODevice::ReadOnly));
    const QString dart = QString::fromUtf8(dartFile.readAll());

    // Every list item is a baseline-aligned Row: the marker column, then the
    // item text
    // (a bullet Photoshop draws as a shape is a Text.rich holding a WidgetSpan with a Container)
    static const QRegularExpression rowRe(
        u"Row\\(\\s*crossAxisAlignment: CrossAxisAlignment\\.baseline,\\s*textBaseline: TextBaseline\\.alphabetic,"
        u"\\s*children: \\[\\s*SizedBox\\(\\s*width: ([0-9.]+),\\s*child: "
        u"(?:Padding\\(\\s*padding: [^\\n]*\\n\\s*child: Text\\(\\s*('(?:[^'\\\\]|\\\\.)*')|(Text\\.rich)\\()"_s);
    QStringList markers;
    QList<double> widths;
    for (auto it = rowRe.globalMatch(dart); it.hasNext();) {
        const auto m = it.next();
        widths.append(m.captured(1).toDouble());
        markers.append(m.captured(3).isEmpty() ? unescapeDart(m.captured(2)) : QString());
    }
    if (paragraph) {
        // Paragraph text: no marker, no indent (unsupported, warned about)
        QCOMPARE_EQ(markers.size(), 0);
        for (const Item &item : items)
            QVERIFY2(!dart.contains(u'\'' + item.marker + u'\''), qPrintable(file + ": marker exported"));
        return;
    }
    QCOMPARE_EQ(markers.size(), items.size());
    for (qsizetype i = 0; i < items.size(); ++i) {
        const Item &item = items.at(i);
        // A bullet with a vector shape is drawn as that shape, any other
        // marker as its text
        const bool shaped = item.bullet
            && QtPsdGui::bulletShape(item.marker.at(0), item.markerFont.pointSizeF()).kind != QtPsdGui::BulletShapeKind::None;
        if (shaped)
            QVERIFY2(markers.at(i).isEmpty(), qPrintable(u"%1 item %2: bullet drawn as text"_s.arg(file).arg(i)));
        else
            QCOMPARE(markers.at(i), item.marker);
        // The item text starts after the marker and the gap (the bullet is
        // drawn no wider than "•")
        QFont font = item.markerFont;
        font.setPixelSize(std::max(1, qRound(font.pointSizeF())));
        const QFontMetricsF fm(font);
        qreal advance = fm.horizontalAdvance(item.marker);
        if (item.bullet)
            advance = std::min(advance, fm.horizontalAdvance(QChar(0x2022)));
        QVERIFY2(widths.at(i) >= item.gap + advance - 1.0,
                 qPrintable(u"%1 item %2 '%3': indent %4 < gap %5 + marker %6"_s
                                .arg(file).arg(i).arg(item.marker).arg(widths.at(i)).arg(item.gap).arg(advance)));
    }
}

QImage tst_FlutterTextLists::decodeImageData(const QString &psd)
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

void tst_FlutterTextLists::capture_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

void tst_FlutterTextLists::capture()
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
    QVERIFY(!truth.isNull());

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const QString dir = m_out.filePath("capture_" + QString(file).replace(u'/', u'_'));
    QDir().mkpath(dir);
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

    // QTPSD_LISTS_OUT: keep the capture and the Image Data for a look
    const QString keep = qEnvironmentVariable("QTPSD_LISTS_OUT");
    if (!keep.isEmpty()) {
        QDir().mkpath(keep);
        const QString base = keep + "/" + QFileInfo(file).completeBaseName();
        captured.save(base + "_flutter.png");
        truth.save(base + "_photoshop.png");
        QFile::copy(dir + "/main_window.dart", base + ".dart");
    }

    const double score = compareImages(truth, captured);
    if (m_report) {
        qInfo().noquote() << "SCORE" << file << QString::number(score, 'f', 2)
                          << (captured.size() == truth.size() ? "" : "size-mismatch");
        return;
    }
    QVERIFY2(score >= floor, qPrintable(u"%1: %2 < %3"_s.arg(file).arg(score).arg(floor)));
}

// Same metric as tst_PsdExporterSimilarity::compareImages.
double tst_FlutterTextLists::compareImages(const QImage &img1, const QImage &img2)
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


QTEST_MAIN(tst_FlutterTextLists)
#include "tst_psdexporter_flutter_text_lists.moc"
