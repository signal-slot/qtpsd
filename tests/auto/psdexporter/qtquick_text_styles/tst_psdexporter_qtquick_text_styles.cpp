// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QFontMetrics>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtQuick/QQuickView>
#include <QtTest/QtTest>

#include <cmath>
#include <tuple>

#include "../../shared/textface.h"

using namespace Qt::StringLiterals;

// Same metric as tst_psdexporter_similarity (percent), so the scores read
// like the similarity report.
static double compareImages(const QImage &img1, const QImage &img2)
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
        return { h, cmax > 0.0 ? (diff / cmax) : 0.0, cmax };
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
    auto ramp = [](double d) {
        return qBound(0.0, (d - rampStart) / (rampFull - rampStart), 1.0);
    };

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
            // One-pixel misalignment (hinting, rounding) is tolerated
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

static QImage overWhite(const QImage &image, const QSize &size)
{
    QImage ret(size, QImage::Format_ARGB32);
    ret.fill(Qt::white);
    QPainter p(&ret);
    p.drawImage(0, 0, image);
    return ret;
}

// Bounding box of the ink (pixels clearly darker than the white paper)
static QRect inkBox(const QImage &image)
{
    QRect box;
    for (int y = 0; y < image.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            if (qGray(line[x]) < 128)
                box |= QRect(x, y, 1, 1);
        }
    }
    return box;
}

// Text styles a single Qt Quick Text cannot draw as they are (horizontal
// and vertical scale, baseline shift, faux bold, color emoji), exported to
// Qt Quick and checked against facts decoded from the Photoshop-authored
// psd-zoo files and against the Photoshop-merged Image Data stored in them.
class tst_QtQuickTextStyles : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void horizontalScale();
    void verticalScale();
    void baselineShift();
    void fauxBold();
    void emoji();
    void paragraphRuns();

private:
    struct Export {
        QString dir;
        QString qml;
    };
    Export exportPsd(const QString &name, QTemporaryDir &out) const;
    // The run of the file's only text layer, as qtpsd decodes it
    QPsdTextLayerItem::Run textRun(const QString &name, QPointF *origin = nullptr) const;
    QImage imageData(const QString &name) const;
    QImage render(const QString &dir, const QSize &size) const;
    void compareInk(const QString &name, const QImage &rendered, double minimum) const;

    QString m_zoo;
};

// "key: value" lines of the first element of the given type in the QML,
// with the lines of its nested elements prefixed by "<nested type>/"
static QHash<QString, QString> element(const QString &qml, const QString &type)
{
    QHash<QString, QString> ret;
    const QStringList lines = qml.split(u'\n');
    qsizetype i = 0;
    while (i < lines.size() && lines.at(i).trimmed() != type + " {"_L1)
        ++i;
    QStringList nested;
    for (++i; i < lines.size(); ++i) {
        const QString line = lines.at(i).trimmed();
        if (line == "}"_L1) {
            if (nested.isEmpty())
                break;
            nested.removeLast();
            continue;
        }
        if (line.endsWith(" {"_L1)) {
            nested.append(line.chopped(2));
            continue;
        }
        const qsizetype colon = line.indexOf(u':');
        if (colon < 0)
            continue;
        const QString key = (nested.isEmpty() ? QString() : nested.join(u'/') + u'/') + line.left(colon);
        ret.insert(key, line.mid(colon + 1).trimmed());
    }
    return ret;
}

void tst_QtQuickTextStyles::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR "/text");
    if (!QFileInfo::exists(m_zoo + "/horizontal_scale.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

tst_QtQuickTextStyles::Export tst_QtQuickTextStyles::exportPsd(const QString &name, QTemporaryDir &out) const
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/" + name + ".psd");

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    Export ret;
    ret.dir = out.filePath(name);
    QDir().mkpath(ret.dir);
    if (!exporter->exportTo(&model, ret.dir, config))
        return {};
    QFile file(ret.dir + "/MainWindow.ui.qml");
    if (file.open(QIODevice::ReadOnly))
        ret.qml = QString::fromUtf8(file.readAll());
    return ret;
}

QPsdTextLayerItem::Run tst_QtQuickTextStyles::textRun(const QString &name, QPointF *origin) const
{
    QPsdGuiLayerTreeItemModel model;
    model.load(m_zoo + "/" + name + ".psd");
    for (int row = 0; row < model.rowCount(); ++row) {
        const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(model.index(row, 0)));
        if (text && !text->runs().isEmpty()) {
            if (origin)
                *origin = text->textOrigin();
            return text->runs().first();
        }
    }
    return {};
}

QImage tst_QtQuickTextStyles::imageData(const QString &name) const
{
    QPsdParser parser;
    parser.load(m_zoo + "/" + name + ".psd");
    const QImage image = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                    parser.colorModeData(), parser.iccProfile());
    return image.isNull() ? image : overWhite(image, image.size());
}

// In-process render on the platform of the test (offscreen: software
// scene graph, grayscale text)
QImage tst_QtQuickTextStyles::render(const QString &dir, const QSize &size) const
{
    QQuickView view;
    view.setSource(QUrl::fromLocalFile(dir + "/MainWindow.ui.qml"));
    if (view.status() != QQuickView::Ready)
        return {};
    view.setColor(Qt::white);
    view.resize(size);
    view.show();
    if (!QTest::qWaitForWindowExposed(&view))
        return {};
    const QImage grabbed = view.grabWindow();
    return grabbed.isNull() ? grabbed : overWhite(grabbed, size);
}

// The text lands where Photoshop drew it, as wide and as high: the ink
// width and height within 5% and the glyph top within 2 px of the
// Photoshop-merged Image Data, and the whole image scores at least minimum
void tst_QtQuickTextStyles::compareInk(const QString &name, const QImage &rendered, double minimum) const
{
    const QImage truth = imageData(name);
    QVERIFY(!truth.isNull());
    QCOMPARE(rendered.size(), truth.size());
    if (qEnvironmentVariableIsSet("QTPSD_TEST_DUMP")) {
        const QString dump = qEnvironmentVariable("QTPSD_TEST_DUMP");
        rendered.save(dump + "/" + name + ".png");
        truth.save(dump + "/" + name + ".truth.png");
    }
    const QRect ink = inkBox(rendered);
    const QRect truthInk = inkBox(truth);
    qInfo().noquote() << name << "ink" << ink << "Photoshop" << truthInk;
    QVERIFY(!truthInk.isEmpty());
    QVERIFY2(qAbs(ink.width() - truthInk.width()) <= truthInk.width() * 0.05,
             qPrintable(u"ink width %1, Photoshop %2"_s.arg(ink.width()).arg(truthInk.width())));
    QVERIFY2(qAbs(ink.height() - truthInk.height()) <= std::max(2.0, truthInk.height() * 0.05),
             qPrintable(u"ink height %1, Photoshop %2"_s.arg(ink.height()).arg(truthInk.height())));
    QVERIFY2(qAbs(ink.top() - truthInk.top()) <= 2,
             qPrintable(u"glyph top %1, Photoshop %2"_s.arg(ink.top()).arg(truthInk.top())));
    QVERIFY2(qAbs(ink.left() - truthInk.left()) <= 2,
             qPrintable(u"ink left %1, Photoshop %2"_s.arg(ink.left()).arg(truthInk.left())));
    const double s = compareImages(rendered, truth);
    qInfo().noquote() << name << "similarity" << QString::number(s, 'f', 2);
    QVERIFY2(s >= minimum, qPrintable(u"%1: %2 < %3"_s.arg(name).arg(s, 0, 'f', 2).arg(minimum)));
}

// 150% horizontal scale: the Text is stretched by a Scale about its left
// edge, at the run's font size
void tst_QtQuickTextStyles::horizontalScale()
{
    const auto run = textRun(u"horizontal_scale"_s);
    QCOMPARE(run.horizontalScale, 1.5);
    QCOMPARE(run.verticalScale, 1.0);

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const auto exported = exportPsd(u"horizontal_scale"_s, out);
    QVERIFY(!exported.qml.isEmpty());
    // The floors were measured with the faces of TextFace::measuredFaces
    QPSD_REQUIRE_FACES(TextFace::qmlMismatch(exported.dir, m_zoo + "/horizontal_scale.psd"_L1,
                                             TextFace::measuredFaces(true)));
    const auto text = element(exported.qml, u"Text"_s);
    QCOMPARE(text.value(u"font.pixelSize"_s), QString::number(qRound(run.font.pointSizeF())));
    QCOMPARE(text.value(u"transform: Scale/xScale"_s), u"1.5"_s);
    QVERIFY(!text.contains(u"transform: Scale/yScale"_s));

    const QImage truth = imageData(u"horizontal_scale"_s);
    const QImage rendered = render(exported.dir, truth.size());
    if (rendered.isNull())
        QSKIP("Cannot render QML in this environment");
    compareInk(u"horizontal_scale"_s, rendered, 94.0);
}

// 200% vertical scale: the glyphs are rasterized at the scaled size (a
// yScale would stretch the bitmaps of native text) and narrowed back to the
// run's width by xScale = horizontal / vertical scale
void tst_QtQuickTextStyles::verticalScale()
{
    const auto run = textRun(u"vertical_scale"_s);
    QCOMPARE(run.horizontalScale, 1.0);
    QCOMPARE(run.verticalScale, 2.0);

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const auto exported = exportPsd(u"vertical_scale"_s, out);
    QVERIFY(!exported.qml.isEmpty());
    // The floors were measured with the faces of TextFace::measuredFaces
    QPSD_REQUIRE_FACES(TextFace::qmlMismatch(exported.dir, m_zoo + "/vertical_scale.psd"_L1,
                                             TextFace::measuredFaces(true)));
    const auto text = element(exported.qml, u"Text"_s);
    QCOMPARE(text.value(u"font.pixelSize"_s), QString::number(qRound(run.font.pointSizeF() * 2)));
    QCOMPARE(text.value(u"transform: Scale/xScale"_s), u"0.5"_s);
    QVERIFY(!text.contains(u"transform: Scale/yScale"_s));

    const QImage truth = imageData(u"vertical_scale"_s);
    const QImage rendered = render(exported.dir, truth.size());
    if (rendered.isNull())
        QSKIP("Cannot render QML in this environment");
    compareInk(u"vertical_scale"_s, rendered, 94.5);
}

// Baseline shift of 10 px up: the Text's baseline lies 10 px above the
// text origin
void tst_QtQuickTextStyles::baselineShift()
{
    QPointF origin;
    const auto run = textRun(u"baseline_shift"_s, &origin);
    QCOMPARE(run.baselineShift, 10.0);

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const auto exported = exportPsd(u"baseline_shift"_s, out);
    QVERIFY(!exported.qml.isEmpty());
    // The floors were measured with the faces of TextFace::measuredFaces
    QPSD_REQUIRE_FACES(TextFace::qmlMismatch(exported.dir, m_zoo + "/baseline_shift.psd"_L1,
                                             TextFace::measuredFaces(true)));
    const auto text = element(exported.qml, u"Text"_s);
    QFont font = run.font;
    font.setPixelSize(qRound(run.font.pointSizeF()));
    const QFontMetrics fm(font);
    // The single line fills the Text: its baseline is at the ascent
    QCOMPARE(text.value(u"y"_s).toDouble() + fm.ascent(), std::round(origin.y()) - 10);

    const QImage truth = imageData(u"baseline_shift"_s);
    const QImage rendered = render(exported.dir, truth.size());
    if (rendered.isNull())
        QSKIP("Cannot render QML in this environment");
    compareInk(u"baseline_shift"_s, rendered, 95.0);
}

// Faux bold keeps the regular face and strokes it lightly: Text.Outline in
// a faint copy of the text color (the full 1 px outline is heavier than
// Photoshop's stroke)
void tst_QtQuickTextStyles::fauxBold()
{
    const auto run = textRun(u"faux_bold"_s);
    QVERIFY(run.fauxBold);
    QCOMPARE(run.font.weight(), QFont::Normal);

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const auto exported = exportPsd(u"faux_bold"_s, out);
    QVERIFY(!exported.qml.isEmpty());
    // The floors were measured with the faces of TextFace::measuredFaces
    QPSD_REQUIRE_FACES(TextFace::qmlMismatch(exported.dir, m_zoo + "/faux_bold.psd"_L1,
                                             TextFace::measuredFaces(true)));
    const auto text = element(exported.qml, u"Text"_s);
    QVERIFY(!text.contains(u"font.bold"_s));
    QVERIFY(!text.contains(u"font.weight"_s));
    QCOMPARE(text.value(u"style"_s), u"Text.Outline"_s);
    QString styleColor = text.value(u"styleColor"_s);
    styleColor.remove(u'"');
    const QColor outline = QColor::fromString(styleColor);
    QVERIFY(outline.isValid());
    QCOMPARE(outline.rgb(), run.color.rgb());
    QVERIFY2(outline.alphaF() > 0.1 * run.color.alphaF() && outline.alphaF() < 0.3 * run.color.alphaF(),
             qPrintable(styleColor));

    const QImage truth = imageData(u"faux_bold"_s);
    const QImage rendered = render(exported.dir, truth.size());
    if (rendered.isNull())
        QSKIP("Cannot render QML in this environment");
    compareInk(u"faux_bold"_s, rendered, 97.0);
}

// Color emoji: Photoshop draws them from NotoColorEmoji-SVG, which no Text
// can use, so the layer's own raster is exported as an Image
void tst_QtQuickTextStyles::emoji()
{
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const auto exported = exportPsd(u"emoji"_s, out);
    QVERIFY(!exported.qml.isEmpty());
    // The floors were measured with the faces of TextFace::measuredFaces
    QPSD_REQUIRE_FACES(TextFace::qmlMismatch(exported.dir, m_zoo + "/emoji.psd"_L1,
                                             TextFace::measuredFaces(true)));
    QVERIFY(!exported.qml.contains(u"Text {"_s));
    // The first Image is the background; the text layer follows it
    static const QRegularExpression imageSource(u"Image \\{[^}]*source: \"(images/[^\"]+)\"[^}]*\\}"_s);
    QStringList sources;
    for (auto it = imageSource.globalMatch(exported.qml); it.hasNext();)
        sources.append(it.next().captured(1));
    QCOMPARE(sources.size(), 2);
    const QImage layer(exported.dir + "/" + sources.last());
    QVERIFY(!layer.isNull());
    // The raster carries the colors of the emoji
    bool colored = false;
    for (int y = 0; y < layer.height() && !colored; ++y) {
        for (int x = 0; x < layer.width() && !colored; ++x) {
            const QColor c = layer.pixelColor(x, y);
            colored = c.alpha() > 128 && c.hsvSaturation() > 128;
        }
    }
    QVERIFY(colored);

    const QImage truth = imageData(u"emoji"_s);
    const QImage rendered = render(exported.dir, truth.size());
    if (rendered.isNull())
        QSKIP("Cannot render QML in this environment");
    if (qEnvironmentVariableIsSet("QTPSD_TEST_DUMP"))
        rendered.save(qEnvironmentVariable("QTPSD_TEST_DUMP") + "/emoji.png");
    const double s = compareImages(rendered, truth);
    qInfo().noquote() << "emoji similarity" << QString::number(s, 'f', 2);
    QVERIFY2(s >= 99.0, qPrintable(QString::number(s, 'f', 2)));
}

// Paragraph text with several runs: only the whitespace around the whole
// text is trimmed, so the line break that ends each run (a paragraph of
// its own) starts a new row instead of joining the runs on one line
void tst_QtQuickTextStyles::paragraphRuns()
{
    QPsdGuiLayerTreeItemModel model;
    model.load(m_zoo + "/list_bullet_paragraph_box.psd");
    const QPsdTextLayerItem *item = nullptr;
    for (int row = 0; row < model.rowCount() && !item; ++row)
        item = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(model.index(row, 0)));
    QVERIFY(item);
    QCOMPARE(item->textType(), QPsdTextLayerItem::TextType::ParagraphText);
    const auto runs = item->runs();
    QCOMPARE(runs.size(), 3);

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const auto exported = exportPsd(u"list_bullet_paragraph_box"_s, out);
    QVERIFY(!exported.qml.isEmpty());
    QCOMPARE(exported.qml.count(u"RowLayout {"_s), runs.size());
    static const QRegularExpression textValue(u"\\btext: \"([^\"]*)\""_s);
    QStringList texts;
    for (auto it = textValue.globalMatch(exported.qml); it.hasNext();)
        texts.append(it.next().captured(1));
    QStringList expected;
    for (const auto &run : runs)
        expected.append(run.text.trimmed());
    QCOMPARE(texts, expected);
}

QTEST_MAIN(tst_QtQuickTextStyles)
#include "tst_psdexporter_qtquick_text_styles.moc"
