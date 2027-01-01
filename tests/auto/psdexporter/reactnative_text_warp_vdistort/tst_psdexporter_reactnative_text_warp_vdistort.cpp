// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "reactnativereport.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtCore/QtEndian>
#include <QtGui/QFontDatabase>
#include <QtGui/QPainter>
#include <QtGui/QRawFont>
#include <QtGui/QTransform>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdGui/qpsdtextwarp.h>
#include <QtTest/QtTest>

#include <cmath>

using namespace Qt::StringLiterals;

// The vertical distortion of Photoshop's Warp Text in the React Native
// exporter (GlyphWarp and outputWarpedText() in
// src/plugins/psdexporter/reactnative/reactnative.cpp).
//
// The only Photoshop file with one is psd-zoo text_warp/vdistort.psd: Arc,
// bend 30, vertical distortion 50. QPsdTextWarp has no geometry for it; the
// exporter draws it as one live react-native-svg <Text> per character, placed
// by the Arc with each row of its control points scaled about its chord.
//
//  - placement() needs no toolchain: the glyphs of the file, and of copies
//    with other bends and distortions, lie on the warped baseline.
//  - omitted() needs no toolchain: what is not measured (another style, both
//    distortions, a vertical axis) keeps the flat <Text> and is reported as
//    "text warp".
//  - render() scores the capture against the file's Photoshop Image Data (the
//    only ground truth) with the metric of tst_psdexporter_similarity. It
//    QSKIPs without the capture toolchain (tools/reactnative_capture) or
//    Roboto. QTPSD_REACTNATIVE_REPORT=1 prints the numbers instead.
class tst_ReactNativeTextWarpVdistort : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void placement_data();
    void placement();
    void omitted_data();
    void omitted();
    void render();

private:
    QTemporaryDir m_dir;
};

void tst_ReactNativeTextWarpVdistort::initTestCase()
{
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR "/text_warp/vdistort.psd")))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");
    QVERIFY(m_dir.isValid());
}

static const QPsdTextLayerItem *findText(const QPsdExporterTreeItemModel &model, const QModelIndex &parent = {})
{
    for (int r = 0; r < model.rowCount(parent); ++r) {
        const QModelIndex index = model.index(r, 0, parent);
        const auto *item = model.layerItem(index);
        if (item && item->type() == QPsdAbstractLayerItem::Text)
            return static_cast<const QPsdTextLayerItem *>(item);
        if (const auto *found = findText(model, index))
            return found;
    }
    return nullptr;
}

// Sets a number ('doub') of the warp descriptor, in place
static bool setNumber(QByteArray *bytes, const QByteArray &key, double value)
{
    const QByteArray tag = key + "doub";
    char raw[8];
    qToBigEndian(value, raw);
    bool found = false;
    for (qsizetype at = bytes->indexOf(tag); at >= 0; at = bytes->indexOf(tag, at + tag.size())) {
        bytes->replace(at + tag.size(), 8, QByteArray(raw, 8));
        found = true;
    }
    return found;
}

struct Export
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    const QPsdTextLayerItem *text = nullptr;
    QStringList report;
    QString tsx;
    QStringList images;
};

static void exportFile(const QString &psd, const QString &out, Export *ret)
{
    ret->model.setSourceModel(&ret->guiModel);
    ret->model.load(psd);
    ret->text = findText(ret->model);
    QVERIFY2(ret->text, "no text layer");
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = ret->model.size();
    QVERIFY(QDir().mkpath(out));
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    QVERIFY(plugin->exportTo(&ret->model, out, config));
    const QString reported = ReactNativeReport::reported(plugin);
    QCOMPARE(ReactNativeReport::reportFile(out), reported);
    ret->report = reported.split(u'\n');
    QDirIterator components(out + u"/components"_s, { u"*.tsx"_s }, QDir::Files);
    while (components.hasNext()) {
        QFile f(components.next());
        QVERIFY(f.open(QIODevice::ReadOnly | QIODevice::Text));
        ret->tsx += QString::fromUtf8(f.readAll());
    }
    QVERIFY2(!ret->tsx.isEmpty(), "no components/*.tsx written");
    QDirIterator images(out + u"/assets/images"_s, QDir::Files);
    while (images.hasNext())
        ret->images += QFileInfo(images.next()).fileName();
    // Live text either way: no outlines, no raster of it
    QCOMPARE(ReactNativeReport::compositeRasters(out), QStringList());
    QVERIFY2(!ret->tsx.contains(u"<Path"_s) && !ret->tsx.contains(u"SvgImage"_s), "the text is not text elements");
    for (const QString &image : std::as_const(ret->images))
        QVERIFY2(!image.contains(ret->text->name(), Qt::CaseInsensitive), qPrintable(u"raster written: "_s + image));
}

void tst_ReactNativeTextWarpVdistort::placement_data()
{
    QTest::addColumn<double>("bend");
    QTest::addColumn<double>("distortion");
    QTest::newRow("file") << 30.0 << 50.0;
    // Not measured against Photoshop: the same formula
    QTest::newRow("half") << 30.0 << 25.0;
    QTest::newRow("top-wider") << 30.0 << -50.0;
    QTest::newRow("bend-down") << -30.0 << 50.0;
    QTest::newRow("no-bend") << 0.0 << 50.0;
}

void tst_ReactNativeTextWarpVdistort::placement()
{
    QFETCH(double, bend);
    QFETCH(double, distortion);
    QFile source(QStringLiteral(PSD_ZOO_DIR "/text_warp/vdistort.psd"));
    QVERIFY(source.open(QIODevice::ReadOnly));
    QByteArray bytes = source.readAll();
    QVERIFY(setNumber(&bytes, "warpValue"_ba, bend));
    QVERIFY(setNumber(&bytes, "warpPerspectiveOther"_ba, distortion));
    const QString base = m_dir.filePath(QString::fromLatin1(QTest::currentDataTag()));
    QFile patched(base + u".psd"_s);
    QVERIFY(patched.open(QIODevice::WriteOnly));
    QCOMPARE(patched.write(bytes), bytes.size());
    patched.close();

    Export result;
    exportFile(patched.fileName(), base, &result);
    if (QTest::currentTestFailed())
        return;
    const auto warp = result.text->textWarp();
    QCOMPARE(warp.style(), QPsdTextWarp::Style::Arc);
    QCOMPARE(warp.bend(), bend);
    QCOMPARE(warp.verticalDistortion(), distortion);
    QVERIFY(result.report.contains(u"layer 'VDISTORT': text warp glyph shape"_s));
    QVERIFY(!result.report.contains(u"layer 'VDISTORT': text warp"_s));
    QVERIFY2(!result.tsx.contains(u"<Text "_s), "a flat <Text> next to the glyphs");

    static const QRegularExpression svgRe(u"<Svg width=\\{(\\d+)\\} height=\\{(\\d+)\\} style=\\{styles\\.(\\w+)\\}>"_s);
    const auto svg = svgRe.match(result.tsx);
    QVERIFY2(svg.hasMatch(), "no Svg");
    const QRegularExpression styleRe(u"\\b%1: \\{[^}]*\\bleft: (-?\\d+),[^}]*\\btop: (-?\\d+),"_s.arg(svg.captured(3)));
    const auto style = styleRe.match(result.tsx);
    QVERIFY2(style.hasMatch(), "no position of the Svg");
    const QPointF svgOrigin(style.captured(1).toDouble(), style.captured(2).toDouble());

    // The warped baseline (y = 0 of text space): the patch of the Arc, its
    // rows scaled by 1 + d (2 j / 3 - 1) about the middle of their chords
    const QRectF box = warp.box();
    auto points = QPsdTextWarp(QPsdTextWarp::Style::Arc, bend, box).controlPoints();
    for (int j = 0; j < 4; ++j) {
        const QPointF middle = (points[j * 4] + points[j * 4 + 3]) / 2;
        for (int i = 0; i < 4; ++i)
            points[j * 4 + i] = middle + (points[j * 4 + i] - middle) * (1 + distortion / 100 * (2 * j / 3.0 - 1));
    }
    const auto lerp = [](const QPointF *p, int stride, qreal t) {
        QPointF q[4] = { p[0], p[stride], p[2 * stride], p[3 * stride] };
        for (int n = 3; n > 0; --n) {
            for (int i = 0; i < n; ++i)
                q[i] += (q[i + 1] - q[i]) * t;
        }
        return q[0];
    };
    const auto warped = [&](const QPointF &p) {
        QPointF column[4];
        for (int j = 0; j < 4; ++j)
            column[j] = lerp(points.constData() + j * 4, 1, (p.x() - box.left()) / box.width());
        return result.text->transform().map(lerp(column, 1, (p.y() - box.top()) / box.height()));
    };

    static const QRegularExpression glyphRe(
        u"<SvgText transform=\"matrix\\(([-0-9.]+) ([-0-9.]+) ([-0-9.]+) ([-0-9.]+) ([-0-9.]+) ([-0-9.]+)\\)\"[^>]*>\\{'([^']+)'\\}</SvgText>"_s);
    const QFont font = result.text->runs().first().font;
    // As in tst_psdexporter_reactnative_text_warp_glyphs: an affine map of a
    // cell cannot be exact where the warp curves, and without the layer's
    // font the cells are not those of its letters
    const bool layerFont = QFontDatabase::hasFamily(font.family());
    const qreal tolerance = font.pointSizeF() * (layerFont ? 0.2 : 0.3);
    QString drawn;
    qreal previousX = box.left() - 1;
    auto it = glyphRe.globalMatch(result.tsx);
    while (it.hasNext()) {
        const auto m = it.next();
        drawn += m.captured(7);
        const QTransform matrix(m.captured(1).toDouble(), m.captured(2).toDouble(), m.captured(3).toDouble(),
                                m.captured(4).toDouble(), m.captured(5).toDouble(), m.captured(6).toDouble());
        const QPointF origin = matrix.map(QPointF(0, 0)) + svgOrigin;
        qreal best = 1e9;
        qreal bestX = 0;
        for (int k = 0; k <= 2000; ++k) {
            const qreal x = box.left() + box.width() * k / 2000;
            const qreal distance = QLineF(origin, warped(QPointF(x, 0))).length();
            if (distance < best) {
                best = distance;
                bestX = x;
            }
        }
        QVERIFY2(best < tolerance, qPrintable(u"glyph %1 is %2 px off the warped baseline"_s.arg(drawn.size()).arg(best)));
        QVERIFY2(bestX > previousX, qPrintable(u"glyph %1 is not after the one before"_s.arg(drawn.size())));
        previousX = bestX;
    }
    QCOMPARE(drawn, u"VDISTORT"_s);
}

void tst_ReactNativeTextWarpVdistort::omitted_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("horizontal");
    QTest::addColumn<double>("vertical");
    QTest::addColumn<bool>("verticalAxis");
    QTest::newRow("other-style") << u"flag"_s << 0.0 << 50.0 << false;
    QTest::newRow("both-distortions") << u"vdistort"_s << 50.0 << 50.0 << false;
    QTest::newRow("vertical-axis") << u"vdistort"_s << 0.0 << 50.0 << true;
}

void tst_ReactNativeTextWarpVdistort::omitted()
{
    QFETCH(QString, file);
    QFETCH(double, horizontal);
    QFETCH(double, vertical);
    QFETCH(bool, verticalAxis);
    QFile source(QStringLiteral(PSD_ZOO_DIR "/text_warp/%1.psd").arg(file));
    QVERIFY(source.open(QIODevice::ReadOnly));
    QByteArray bytes = source.readAll();
    QVERIFY(setNumber(&bytes, "warpPerspective"_ba, horizontal));
    QVERIFY(setNumber(&bytes, "warpPerspectiveOther"_ba, vertical));
    if (verticalAxis) {
        // warpRotate: enum Ornt Hrzn, each id of four characters after a
        // length of 0
        const QByteArray zero(4, '\0');
        const QByteArray horizontalAxis = "warpRotateenum" + zero + "Ornt" + zero + "Hrzn";
        QVERIFY(bytes.contains(horizontalAxis));
        bytes.replace(horizontalAxis, "warpRotateenum" + zero + "Ornt" + zero + "Vrtc");
    }
    const QString base = m_dir.filePath(QString::fromLatin1(QTest::currentDataTag()));
    QFile patched(base + u".psd"_s);
    QVERIFY(patched.open(QIODevice::WriteOnly));
    QCOMPARE(patched.write(bytes), bytes.size());
    patched.close();

    Export result;
    exportFile(patched.fileName(), base, &result);
    if (QTest::currentTestFailed())
        return;
    const auto warp = result.text->textWarp();
    QCOMPARE(warp.horizontalDistortion(), horizontal);
    QCOMPARE(warp.verticalDistortion(), vertical);
    QCOMPARE(warp.orientation(), verticalAxis ? Qt::Vertical : Qt::Horizontal);
    QVERIFY(result.report.contains(u"layer '%1': text warp"_s.arg(result.text->name())));
    QVERIFY(!result.report.contains(u"layer '%1': text warp glyph shape"_s.arg(result.text->name())));
    QCOMPARE(result.tsx.count(u"<Text "_s), 1);
    QVERIFY(!result.tsx.contains(u"SvgText"_s));
}

void tst_ReactNativeTextWarpVdistort::render()
{
    QString reason;
    if (!ReactNativeCapture::toolchainAvailable(&reason))
        QSKIP(qPrintable(reason));
    if (!QFontDatabase::hasFamily(u"Roboto"_s))
        QSKIP("Roboto is not installed; the renderer would substitute another face");

    const QString file = u"text_warp/vdistort.psd"_s;
    const QImage imageData = ReactNativeCapture::decodeImageData(QStringLiteral(PSD_ZOO_DIR) + u'/' + file);
    QVERIFY2(!imageData.isNull(), "no Photoshop Image Data in the file");
    QString error;
    const QImage captured = ReactNativeCapture::exportAndCapture(file, m_dir.path(), &error);
    QVERIFY2(!captured.isNull(), qPrintable(error));
    QCOMPARE(captured.size(), imageData.size());

    const double score = ReactNativeCapture::compareImages(imageData, captured);
    // The score searches 3x3 pixels; the plain mean absolute error (0..255
    // per channel, over white) does not
    const auto flatten = [](const QImage &image) {
        QImage flat(image.size(), QImage::Format_RGB32);
        flat.fill(Qt::white);
        QPainter painter(&flat);
        painter.drawImage(0, 0, image);
        return flat;
    };
    const QImage a = flatten(imageData);
    const QImage b = flatten(captured);
    double sum = 0;
    for (int y = 0; y < a.height(); ++y) {
        for (int x = 0; x < a.width(); ++x) {
            const QRgb p = a.pixel(x, y);
            const QRgb q = b.pixel(x, y);
            sum += std::abs(qRed(p) - qRed(q)) + std::abs(qGreen(p) - qGreen(q)) + std::abs(qBlue(p) - qBlue(q));
        }
    }
    const double error255 = sum / (3.0 * a.width() * a.height());
    if (ReactNativeCapture::reportOnly()) {
        qInfo("%s: %.2f, mean absolute error %.2f", qPrintable(file), score, error255);
        return;
    }
    // Measured 98.33 and 1.22 (flat text: 68.05 and 6.00); the floor is the
    // score minus 1.5, the limit the error plus a third
    QVERIFY2(score >= 96.8, qPrintable(u"%1% < floor 96.8%"_s.arg(score, 0, 'f', 2)));
    QVERIFY2(error255 <= 1.6, qPrintable(u"mean absolute error %1 > 1.6"_s.arg(error255, 0, 'f', 2)));
}

QTEST_MAIN(tst_ReactNativeTextWarpVdistort)
#include "tst_psdexporter_reactnative_text_warp_vdistort.moc"
