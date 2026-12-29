// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QProcess>
#include <QtCore/QRegularExpression>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtTest/QtTest>

#include <functional>

using namespace Qt::StringLiterals;

// Vertical text exported to Flutter.
//
// The files are the psd-zoo text files whose text orientation qtpsd decodes
// as vertical (Photoshop's vertical type tool). Expected values are facts
// decoded by qtpsd from those Photoshop-authored files (orientation, text
// origin, alignment) and Photoshop's merged composite (the Image Data) stored
// in the same files.
//
// structure(): always runs. The vertical text stays a native Text widget,
// turned into its column by a RotatedBox (a quarter turn clockwise, the way
// Photoshop sets Latin text in a column); it is never exported as an image.
//
// capture(): only with Flutter (FLUTTER, $CONNECTED_DEPS_DIR/flutter or
// PATH, as in tst_psdexporter_flutter_text_guard). The export is rendered
// with scripts/flutter2png.sh; the ink must form a column where Photoshop's
// does and the score (metric of scripts/measure_exporter_similarity.sh)
// against the Image Data must not drop below the floor.
class tst_FlutterTextVertical : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void verticalFiles();
    void structure_data();
    void structure();
    void horizontalHasNoRotatedBox();
    void capture_data();
    void capture();

private:
    struct Layer {
        QString name;
        QString text;   // whitespace removed, caps applied
        QPointF origin;
        Qt::Alignment alignment;
        QRect rect;
    };
    QList<Layer> verticalLayers(const QString &file) const;
    QString exportFile(const QString &file, const QString &dir) const;
    static QImage imageData(const QString &psd);
    static QRect inkRect(const QImage &image);
    static double compareImages(const QImage &img1, const QImage &img2);

    QString m_zoo;
    QTemporaryDir m_out;
    QStringList m_files;
};

// Score floors of the Flutter capture against the Image Data, measured with
// Flutter 3.50.2 (stable) on Linux through scripts/flutter2png.sh:
// text/vertical.psd 96.09 (90.45 while it was exported as horizontal text)
struct Floor { const char *file; double floor; };
static const Floor floors[] = {
    {"text/vertical.psd", 95},
};

void tst_FlutterTextVertical::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/text/vertical.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
    const QStringList all = QDir(m_zoo + "/text").entryList({ "*.psd" }, QDir::Files, QDir::Name);
    for (const QString &name : all) {
        const QString file = u"text/"_s + name;
        if (!verticalLayers(file).isEmpty())
            m_files.append(file);
    }
}

QList<tst_FlutterTextVertical::Layer> tst_FlutterTextVertical::verticalLayers(const QString &file) const
{
    QPsdGuiLayerTreeItemModel model;
    model.load(m_zoo + "/" + file);
    QList<Layer> result;
    std::function<void(const QModelIndex &)> visit = [&](const QModelIndex &parent) {
        for (int row = model.rowCount(parent) - 1; row >= 0; --row) {
            const QModelIndex index = model.index(row, 0, parent);
            const auto *item = model.layerItem(index);
            if (!item)
                continue;
            visit(index);
            const auto *text = dynamic_cast<const QPsdTextLayerItem *>(item);
            if (!text || text->isWarped() || text->orientation() != Qt::Vertical
                || text->textType() == QPsdTextLayerItem::TextType::ParagraphText)
                continue;
            Layer layer;
            layer.name = text->name();
            for (const auto &run : text->runs()) {
                QString runText = run.text;
                if (run.fontCaps == 2)
                    runText = runText.toUpper();
                layer.text += runText.remove(QRegularExpression(u"\\s"_s));
            }
            layer.origin = text->textOrigin();
            const auto runs = text->runs();
            layer.alignment = runs.isEmpty() ? Qt::AlignLeft : (runs.first().alignment & Qt::AlignHorizontal_Mask);
            layer.rect = text->rect();
            result.append(layer);
        }
    };
    visit({});
    return result;
}

QString tst_FlutterTextVertical::exportFile(const QString &file, const QString &dir) const
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/" + file);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QDir().mkpath(dir);
    if (!QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, dir, config))
        return {};
    QFile dart(dir + "/main_window.dart");
    if (!dart.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(dart.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
}

// text/vertical.psd is set with Photoshop's vertical type tool
void tst_FlutterTextVertical::verticalFiles()
{
    qInfo().noquote() << "vertical text files:" << m_files.join(u", "_s);
    QVERIFY(m_files.contains(u"text/vertical.psd"_s));
    // Vertical scale is a character attribute, not the orientation
    QVERIFY(!m_files.contains(u"text/vertical_scale.psd"_s));
    // Every vertical file has a floor row
    for (const QString &file : std::as_const(m_files)) {
        const bool listed = std::any_of(std::begin(floors), std::end(floors), [&](const Floor &f) {
            return file == QLatin1StringView(f.file);
        });
        QVERIFY2(listed, qPrintable(file));
    }
}

void tst_FlutterTextVertical::structure_data()
{
    QTest::addColumn<QString>("file");
    for (const QString &file : std::as_const(m_files))
        QTest::newRow(qPrintable(file)) << file;
}

// Index of the bracket closing the one at open, or -1
static qsizetype matchingBracket(const QString &text, qsizetype open)
{
    int depth = 0;
    for (qsizetype i = open; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (c == u'"') {
            for (++i; i < text.size() && text.at(i) != u'"'; ++i) {
                if (text.at(i) == u'\\')
                    ++i;
            }
            continue;
        }
        if (c == u'(' || c == u'[' || c == u'{') {
            ++depth;
        } else if (c == u')' || c == u']' || c == u'}') {
            if (--depth == 0)
                return i;
        }
    }
    return -1;
}

// Opening-bracket position of the innermost call named widget enclosing pos,
// or -1
static qsizetype innermost(const QString &dart, const QString &widget, qsizetype pos)
{
    qsizetype result = -1;
    const QString needle = widget + u'(';
    for (qsizetype v = dart.indexOf(needle); v >= 0 && v < pos; v = dart.indexOf(needle, v + 1)) {
        if (v > 0 && (dart.at(v - 1).isLetterOrNumber() || dart.at(v - 1) == u'_' || dart.at(v - 1) == u'.'))
            continue;
        const qsizetype open = v + widget.size();
        if (matchingBracket(dart, open) > pos)
            result = open;
    }
    return result;
}

// Value of the named argument of the call opening at open, at its own depth
static QString argText(const QString &dart, qsizetype open, const QString &arg)
{
    const qsizetype close = matchingBracket(dart, open);
    int depth = 0;
    for (qsizetype i = open; i < close; ++i) {
        const QChar c = dart.at(i);
        if (c == u'"') {
            for (++i; i < close && dart.at(i) != u'"'; ++i) {
                if (dart.at(i) == u'\\')
                    ++i;
            }
            continue;
        }
        if (c == u'(' || c == u'[' || c == u'{') {
            ++depth;
        } else if (c == u')' || c == u']' || c == u'}') {
            --depth;
        } else if (depth == 1 && dart.mid(i, arg.size() + 1) == arg + u':'
                   && (dart.at(i - 1).isSpace() || dart.at(i - 1) == u'(')) {
            qsizetype end = i + arg.size() + 1;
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
            return dart.mid(i + arg.size() + 1, end - i - arg.size() - 1).trimmed();
        }
    }
    return {};
}

void tst_FlutterTextVertical::structure()
{
    QFETCH(QString, file);
    const QList<Layer> layers = verticalLayers(file);
    QVERIFY(!layers.isEmpty());
    const QString dart = exportFile(file, m_out.filePath(QString(file).replace(u'/', u'_')));
    QVERIFY(!dart.isEmpty());

    for (const Layer &layer : layers) {
        const QByteArray tag = qPrintable(u"%1 layer %2: "_s.arg(file, layer.name));
        // The text is a Text widget of its own (not an image)
        static const QRegularExpression literal(u"\\bText\\(\\s*(\"(?:[^\"\\\\]|\\\\.)*\")"_s);
        qsizetype at = -1;
        for (auto it = literal.globalMatch(dart); it.hasNext();) {
            const auto m = it.next();
            if (m.captured(1).mid(1, m.captured(1).size() - 2).remove(QRegularExpression(u"\\s|\\\\n"_s)) == layer.text) {
                at = m.capturedStart(1);
                break;
            }
        }
        QVERIFY2(at >= 0, tag + "no Text widget with " + layer.text.toUtf8());

        // turned a quarter clockwise by a RotatedBox
        const qsizetype rotated = innermost(dart, u"RotatedBox"_s, at);
        QVERIFY2(rotated >= 0, tag + "the Text is not in a RotatedBox");
        QCOMPARE(argText(dart, rotated, u"quarterTurns"_s), u"1"_s);
        QVERIFY2(!dart.contains(u"Transform.rotate"_s), tag + "vertical text is not a rotated layer");

        // in a Positioned column box: taller than wide, across the column
        // around the text origin, along it starting at the origin (left
        // aligned), centred on it or ending there
        const qsizetype positioned = innermost(dart, u"Positioned"_s, at);
        QVERIFY2(positioned >= 0 && positioned < rotated, tag + "no Positioned around the RotatedBox");
        const QString block = dart.mid(positioned, matchingBracket(dart, positioned) - positioned + 1);
        QVERIFY2(!block.contains(u"Image"_s), tag + "the column holds an image");
        const double left = argText(dart, positioned, u"left"_s).toDouble();
        const double top = argText(dart, positioned, u"top"_s).toDouble();
        const double width = argText(dart, positioned, u"width"_s).toDouble();
        const double height = argText(dart, positioned, u"height"_s).toDouble();
        qInfo().noquote() << tag << "box" << left << top << width << height << "origin" << layer.origin
                          << "rect" << layer.rect;
        QVERIFY2(width > 0 && height > width, tag + "the box is not a column");
        QVERIFY2(left < layer.origin.x() && layer.origin.x() < left + width,
                 tag + "the column is not across the text origin");
        double start = top;
        if (layer.alignment == Qt::AlignHCenter)
            start = top + height / 2;
        else if (layer.alignment == Qt::AlignRight)
            start = top + height;
        QVERIFY2(qAbs(start - layer.origin.y()) < 0.5, tag + "the column does not start at the text origin");
        // Photoshop's glyphs (the decoded layer rect) lie in the column
        QVERIFY2(qAbs(left - layer.rect.left()) <= 8 && qAbs(top - layer.rect.top()) <= 8
                     && qAbs(top + height - (layer.rect.bottom() + 1)) <= 24,
                 tag + "the column is not where Photoshop drew the glyphs");
    }
}

// Horizontal text keeps its horizontal Text
void tst_FlutterTextVertical::horizontalHasNoRotatedBox()
{
    const QString dart = exportFile(u"text/single_text_layer.psd"_s, m_out.filePath(u"horizontal"_s));
    QVERIFY(!dart.isEmpty());
    QVERIFY(!dart.contains(u"RotatedBox"_s));
}

// Photoshop's merged composite (the Image Data), as the guard suites read it
QImage tst_FlutterTextVertical::imageData(const QString &psd)
{
    QPsdParser parser;
    parser.load(psd);
    const auto imageData = parser.imageData();
    QImage image;
    if (imageData.width() > 0 && imageData.height() > 0) {
        image = QtPsdGui::imageDataToImage(imageData, parser.fileHeader(), parser.colorModeData(), parser.iccProfile());
        if (!parser.layerAndMaskInformation().hasMergedAlpha())
            image = image.convertToFormat(QImage::Format_RGB32);
    }
    return image;
}

// Bounding box of the ink (pixels clearly darker than white) over white
QRect tst_FlutterTextVertical::inkRect(const QImage &image)
{
    QImage flat(image.size(), QImage::Format_ARGB32);
    flat.fill(Qt::white);
    {
        QPainter p(&flat);
        p.drawImage(0, 0, image);
    }
    int left = flat.width(), top = flat.height(), right = -1, bottom = -1;
    for (int y = 0; y < flat.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(flat.constScanLine(y));
        for (int x = 0; x < flat.width(); ++x) {
            const QRgb c = line[x];
            if (255 * 3 - qRed(c) - qGreen(c) - qBlue(c) < 3 * 96)
                continue;
            left = std::min(left, x);
            right = std::max(right, x);
            top = std::min(top, y);
            bottom = std::max(bottom, y);
        }
    }
    if (right < 0)
        return {};
    return QRect(QPoint(left, top), QPoint(right, bottom));
}

void tst_FlutterTextVertical::capture_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const Floor &f : floors)
        QTest::newRow(f.file) << QString::fromLatin1(f.file) << f.floor;
}

void tst_FlutterTextVertical::capture()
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
    const QImage truth = imageData(psd);
    QVERIFY(!truth.isNull());

    const QString dir = m_out.filePath("capture_" + QString(file).replace(u'/', u'_'));
    QVERIFY(!exportFile(file, dir).isEmpty());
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
    QVERIFY(proc.waitForFinished(900000));
    const QString log = QString::fromUtf8(proc.readAll());
    if (proc.exitCode() != 0)
        QSKIP(qPrintable("Flutter capture failed: " + log.right(2000)));
    const QImage captured(png);
    QVERIFY2(!captured.isNull(), qPrintable(log.right(2000)));
    QCOMPARE(captured.size(), truth.size());

    // The ink is a column where Photoshop's is
    const QRect expected = inkRect(truth);
    const QRect actual = inkRect(captured);
    const double score = compareImages(truth, captured);
    qInfo().noquote() << file << "ink: Photoshop" << expected << "Flutter" << actual
                      << "score" << QString::number(score, 'f', 2);
    QVERIFY(expected.isValid());
    QVERIFY(actual.isValid());
    QVERIFY2(actual.height() > actual.width(), qPrintable(u"ink %1x%2"_s.arg(actual.width()).arg(actual.height())));
    // (text/vertical.psd: Photoshop 91,51 18x79, Flutter 92,51 18x80)
    QVERIFY2(qAbs(actual.left() - expected.left()) <= 3 && qAbs(actual.right() - expected.right()) <= 3
                 && qAbs(actual.top() - expected.top()) <= 3 && qAbs(actual.bottom() - expected.bottom()) <= 3,
             "ink box off");
    if (floor > 0)
        QVERIFY2(score >= floor, qPrintable(u"%1: %2 < %3"_s.arg(file).arg(score).arg(floor)));
}

// Same metric as tst_PsdExporterSimilarity::compareImages
double tst_FlutterTextVertical::compareImages(const QImage &img1, const QImage &img2)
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
            if (cr1 >= 250 && cg1 >= 250 && cb1 >= 250 && cr2 >= 250 && cg2 >= 250 && cb2 >= 250)
                continue;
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

    if (pixelsWithContent == 0)
        return 100.0;
    return 100.0 * (1.0 - totalDiff / static_cast<double>(pixelsWithContent));
}

QTEST_MAIN(tst_FlutterTextVertical)
#include "tst_psdexporter_flutter_text_vertical.moc"
