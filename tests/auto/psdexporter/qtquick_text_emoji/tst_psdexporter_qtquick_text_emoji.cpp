// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdCore/QPsdParser>

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickView>
#include <QtTest/QtTest>

#include <algorithm>
#include <cmath>
#include <functional>

#include "../../shared/textface.h"
#include "policyassert.h"

using namespace Qt::Literals::StringLiterals;

// Emoji text exported to Qt Quick. Expected
// values are facts decoded by qtpsd from the Photoshop-authored psd-zoo file
// (the runs and their font) and Photoshop's merged composite (Image Data)
// stored in the same files.
//
// No-rasterization policy (owner, 2026-12-23): warped and emoji text stay
// Text elements in QtQuick, QtQuick NoGPU and Qt for MCUs; no image is
// written for them. The warp is reported as "text warp"; emoji glyphs are
// reported only by Qt for MCUs, whose fonts cannot draw them.
class tst_QtQuickTextEmoji : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void emojiQml();
    void emojiRender();
    void warpedTextStaysText_data();
    void warpedTextStaysText();
    void emojiTextStaysText_data();
    void emojiTextStaysText();

private:
    QString exportPsd(const QString &name, QTemporaryDir &out) const;
    QImage imageData(const QString &name) const;
    static QString readQml(const QString &dir);
    static QImage render(const QString &dir, const QSize &size, QString *skipReason);
    static double compareImages(const QImage &img1, const QImage &img2);
    static QRect inkRect(const QImage &image);
    static QString qmlText(const QString &text);

    QString m_zoo;
};

void tst_QtQuickTextEmoji::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR "/text");
    if (!QFileInfo::exists(m_zoo + "/emoji.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

QString tst_QtQuickTextEmoji::exportPsd(const QString &name, QTemporaryDir &out) const
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/" + name + ".psd");

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    const QString to = out.filePath(name);
    QDir().mkpath(to);
    if (!exporter->exportTo(&model, to, config))
        return {};
    return to;
}

// Photoshop's merged composite (the Image Data) of a psd-zoo file, over white
QImage tst_QtQuickTextEmoji::imageData(const QString &name) const
{
    QPsdParser parser;
    parser.load(m_zoo + "/" + name + ".psd");
    const QImage decoded = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                      parser.colorModeData(), parser.iccProfile());
    if (decoded.isNull())
        return {};
    QImage flat(decoded.size(), QImage::Format_ARGB32);
    flat.fill(Qt::white);
    QPainter p(&flat);
    p.drawImage(0, 0, decoded);
    return flat;
}

QString tst_QtQuickTextEmoji::readQml(const QString &dir)
{
    QFile file(dir + "/MainWindow.ui.qml");
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll());
}

// Render the exported QML in process over white at `size`. Null (with
// `skipReason` set) when this environment cannot load or grab QML.
QImage tst_QtQuickTextEmoji::render(const QString &dir, const QSize &size, QString *skipReason)
{
    QQuickView view;
    view.setSource(QUrl::fromLocalFile(dir + "/MainWindow.ui.qml"));
    if (view.status() != QQuickView::Ready) {
        *skipReason = u"QML cannot be loaded in this environment"_s;
        return {};
    }
    view.setColor(Qt::white);
    view.resize(size);
    view.show();
    if (!QTest::qWaitForWindowExposed(&view)) {
        *skipReason = u"The QML window is not exposed in this environment"_s;
        return {};
    }
    const QImage grabbed = view.grabWindow();
    if (grabbed.isNull()) {
        *skipReason = u"Cannot grab the QML window in this environment"_s;
        return {};
    }
    QImage rendered(size, QImage::Format_ARGB32);
    rendered.fill(Qt::white);
    QPainter p(&rendered);
    p.drawImage(0, 0, grabbed);
    return rendered;
}

// Bounding box of the ink (pixels clearly darker than the white background)
QRect tst_QtQuickTextEmoji::inkRect(const QImage &image)
{
    const QImage img = image.convertToFormat(QImage::Format_ARGB32);
    int left = img.width(), top = img.height(), right = -1, bottom = -1;
    for (int y = 0; y < img.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x) {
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

QString tst_QtQuickTextEmoji::qmlText(const QString &text)
{
    QString t = text;
    t.replace(u'\\', "\\\\"_L1).replace(u'"', "\\\""_L1);
    return t;
}

static const QPsdTextLayerItem *firstText(const QPsdGuiLayerTreeItemModel &model, const QModelIndex &parent = {})
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        if (const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(index)))
            return text;
        if (const auto *text = firstText(model, index))
            return text;
    }
    return nullptr;
}

// text/emoji.psd: qtpsd resolves the emoji runs to a colour emoji family
void tst_QtQuickTextEmoji::emojiQml()
{
    QPsdGuiLayerTreeItemModel model;
    model.load(m_zoo + "/emoji.psd");
    const QPsdTextLayerItem *text = firstText(model);
    QVERIFY(text);

    QString emojiFamily;
    QStringList emojiTexts;
    for (const auto &run : text->runs()) {
        if (run.originalFontName.contains("Emoji"_L1, Qt::CaseInsensitive)
            && !run.text.trimmed().isEmpty()) {
            emojiTexts << run.text.trimmed();
            if (run.font.family().contains("Emoji"_L1, Qt::CaseInsensitive))
                emojiFamily = run.font.family();
        }
    }
    if (emojiTexts.isEmpty())
        QSKIP("text/emoji.psd decodes no emoji run");
    if (emojiFamily.isEmpty())
        QSKIP("No colour emoji font is installed");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd(u"emoji"_s, out);
    QVERIFY(!dir.isEmpty());
    const QString qml = readQml(dir);
    QVERIFY(!qml.isEmpty());
    // The emoji stay characters of a Text in the emoji family; no image
    // of Photoshop's raster stands in for them (the one Image is the
    // background layer)
    QVERIFY2(qml.count("Image {"_L1) == 1, "emoji text exported as an Image");
    QVERIFY2(qml.contains(u"font.family: \"%1\""_s.arg(emojiFamily)),
             "emoji not exported in the emoji family");
    for (const QString &t : std::as_const(emojiTexts))
        QVERIFY2(qml.contains(qmlText(t)), qPrintable(t));
}

// The render against Photoshop's merged composite
void tst_QtQuickTextEmoji::emojiRender()
{
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd(u"emoji"_s, out);
    QVERIFY(!dir.isEmpty());
    // The floor was measured with the faces of TextFace::measuredFaces
    QPSD_REQUIRE_FACES(TextFace::qmlMismatch(dir, m_zoo + "/emoji.psd"_L1,
                                             TextFace::measuredFaces(false)));
    const QImage truth = imageData(u"emoji"_s);
    QVERIFY(!truth.isNull());
    QString skipReason;
    const QImage rendered = render(dir, truth.size(), &skipReason);
    if (rendered.isNull())
        QSKIP(qPrintable(skipReason));
    const double score = compareImages(truth, rendered);
    qInfo() << "emoji similarity" << score;
    // The emoji are drawn by the font fallback, not from Photoshop's raster
    // (no-rasterization policy, owner 2026-12-23), at Photoshop's em of the
    // colour bitmap font: 99.74 offscreen, 99.13 on xcb
    QVERIFY2(score >= 98.5, qPrintable(QString::number(score)));
}

namespace PA = PolicyAssert;

static void addQmlTargets()
{
    QTest::addColumn<int>("exporter");
    for (PA::Exporter e : { PA::QtQuick, PA::QtQuickNoGPU, PA::QtForMCU })
        QTest::newRow(PA::label(e)) << int(e);
}

static QString textLayerName(const QString &psd)
{
    QPsdGuiLayerTreeItemModel model;
    model.load(psd);
    const QPsdTextLayerItem *text = firstText(model);
    return text ? text->name() : QString();
}

static int countImageLayers(const QPsdGuiLayerTreeItemModel &model, const QModelIndex &parent = {})
{
    int count = 0;
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        if (const auto *item = model.layerItem(index); item && item->type() == QPsdAbstractLayerItem::Image)
            ++count;
        count += countImageLayers(model, index);
    }
    return count;
}

// The image files and Image elements of the export are those of the image
// layers (e.g. a background) only: none is written for the text layer
static void verifyNoTextImage(const PolicyAssert::ExportResult &r, const QString &psd)
{
    QPsdGuiLayerTreeItemModel model;
    model.load(psd);
    const int imageLayers = countImageLayers(model);
    QVERIFY2(r.images.size() <= imageLayers, qPrintable(r.images.join(u',')));
    QVERIFY2(r.code.count("Image {"_L1) <= imageLayers, qPrintable(r.code));
}

void tst_QtQuickTextEmoji::warpedTextStaysText_data()
{
    addQmlTargets();
}

// text_warp/arc.psd: the warped text stays a Text and no image is written.
// Qt Quick bends the Text at runtime with a ShaderEffect (see
// tst_psdexporter_qtquick_text_warp); NoGPU and Qt for MCUs, which run no
// shader, report the warp
void tst_QtQuickTextEmoji::warpedTextStaysText()
{
    QFETCH(int, exporter);
    const QString psd = QStringLiteral(PSD_ZOO_DIR "/text_warp/arc.psd");
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");
    const QString name = textLayerName(psd);
    QVERIFY(!name.isEmpty());

    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::Exporter(exporter), psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(r.code.contains("Text {"_L1), qPrintable(r.code));
    verifyNoTextImage(r, psd);
    if (QTest::currentTestFailed())
        return;
    if (exporter == int(PA::QtQuick)) {
        QVERIFY2(r.code.contains(u"vertexShader: \"textwarp.vert.qsb\""_s), qPrintable(r.code));
        QVERIFY2(!PA::isReported(r.unsupported, name, u"text warp"_s), qPrintable(name));
    } else {
        QVERIFY2(!r.code.contains(u"textwarp"_s), qPrintable(r.code));
        QVERIFY2(PA::isReported(r.unsupported, name, u"text warp"_s), qPrintable(name));
    }
}

void tst_QtQuickTextEmoji::emojiTextStaysText_data()
{
    addQmlTargets();
}

// text/emoji.psd: the emoji text stays a Text with its characters and no
// image is written. Only Qt for MCUs reports the emoji glyphs.
void tst_QtQuickTextEmoji::emojiTextStaysText()
{
    QFETCH(int, exporter);
    const QString psd = m_zoo + "/emoji.psd"_L1;
    const QString name = textLayerName(psd);
    QVERIFY(!name.isEmpty());

    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::Exporter(exporter), psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(r.code.contains("Text {"_L1), qPrintable(r.code));
    verifyNoTextImage(r, psd);
    if (QTest::currentTestFailed())
        return;
    // Some emoji character of the PSD is in the code
    static const QRegularExpression emoji(u"[\\x{1F000}-\\x{1FAFF}\\x{2600}-\\x{27BF}]"_s);
    QVERIFY2(r.code.contains(emoji), qPrintable(r.code));
    QCOMPARE(PA::isReported(r.unsupported, name, u"emoji glyphs"_s), exporter == PA::QtForMCU);
    QVERIFY(!PA::isReported(r.unsupported, name, u"text warp"_s));
}

// Same metric as tst_PsdExporterSimilarity::compareImages.
double tst_QtQuickTextEmoji::compareImages(const QImage &img1, const QImage &img2)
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

QTEST_MAIN(tst_QtQuickTextEmoji)
#include "tst_psdexporter_qtquick_text_emoji.moc"
