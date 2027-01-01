// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "policyfixtures.h"
#include "reactnativecapture.h"
#include "reactnativereport.h"

#include <QtPsdCore/QPsdLayerMaskAdjustmentLayerData>

#include <QtCore/QBuffer>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;
namespace PF = PolicyFixtures;

// Position of the React Native exporter's diamond gradient fill
// (svgGeometricGradientPaint() in
// src/plugins/psdexporter/reactnative/reactnative.cpp). The quadrants are the
// content of an SVG Pattern. Renderers disagree on where that content starts
// when the Pattern has an x or y (browsers: at the tile's corner; the native
// views of react-native-svg: at the origin of the user space), so the tile
// has to start at 0 0: with x = y = -8 the whole diamond was drawn 8 pixels
// left of and above Photoshop's.
//
// structure() and placement() need no toolchain. render() compares with the
// Photoshop Image Data of the psd-zoo files, the only ground truth.
// maskedPlacement() uses PsdWriter fixtures, which Photoshop has not
// rendered: it only checks that the two ways the exporter places the tile
// draw the same diamond. Both QSKIP without the capture toolchain
// (tools/reactnative_capture).
class tst_ReactNativeGradientDiamond : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void structure_data() { addRows(); }
    void structure();
    void render_data() { addRows(); }
    void render();
    void placement_data();
    void placement();
    void maskedPlacement();

private:
    static void addRows();
    QString writeFixture(const QString &name, quint8 density);

    QTemporaryDir m_dir;
};

// The attributes of the one Pattern of the export in dir, as written
static QString patternTag(const QString &dir, int *count)
{
    static const QRegularExpression re(u"<Pattern ([^>]*)>"_s);
    QString tag;
    *count = 0;
    QDirIterator it(dir + u"/components"_s, { u"*.tsx"_s }, QDir::Files);
    while (it.hasNext()) {
        QFile f(it.next());
        if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
            continue;
        const QString text = QString::fromUtf8(f.readAll());
        for (auto m = re.globalMatch(text); m.hasNext(); ++*count)
            tag = m.next().captured(1);
    }
    return tag;
}

static bool exportPsd(const QString &psd, const QString &dir, int scale, QString *reported)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size() * scale;
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    const bool ok = QDir().mkpath(dir) && plugin->exportTo(&model, dir, config);
    *reported = ReactNativeReport::reported(plugin);
    return ok;
}

// The largest difference of a channel in area (not the tolerant score:
// it forgives a diamond that is one pixel off)
static int maxDifference(const QImage &a, const QImage &b, const QRect &area)
{
    int result = 0;
    for (int y = area.top(); y <= area.bottom(); ++y) {
        for (int x = area.left(); x <= area.right(); ++x) {
            const QRgb p = a.pixel(x, y);
            const QRgb q = b.pixel(x, y);
            result = qMax(result, qMax(qAbs(qRed(p) - qRed(q)),
                                       qMax(qAbs(qGreen(p) - qGreen(q)), qAbs(qBlue(p) - qBlue(q)))));
        }
    }
    return result;
}

void tst_ReactNativeGradientDiamond::initTestCase()
{
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");
    QVERIFY(m_dir.isValid());
}

void tst_ReactNativeGradientDiamond::addRows()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floorScore");
    // Floors: the measured score (100.00 and 100.00; 94.69 and 97.26 with
    // the shifted tile) minus 1
    QTest::newRow("diamond") << u"fill/gradient_diamond.psd"_s << 99.0;
    QTest::newRow("perceptual") << u"fill/gradient_interp_perceptual_diamond.psd"_s << 99.0;
}

void tst_ReactNativeGradientDiamond::structure()
{
    QFETCH(QString, file);
    const QString psd = QStringLiteral(PSD_ZOO_DIR) + u'/' + file;
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString reported;
    QVERIFY(exportPsd(psd, out.path(), 1, &reported));
    QVERIFY2(!reported.contains(u"gradient fill"_s), qPrintable(reported));

    int count = 0;
    const QString tag = patternTag(out.path(), &count);
    QCOMPARE(count, 1);
    QVERIFY2(!tag.contains(u" x="_s) && !tag.contains(u" y="_s), qPrintable(tag));
    QVERIFY2(!tag.contains(u"patternTransform"_s), qPrintable(tag));

    // Native geometry: the only image is the Background pixel layer
    QDirIterator images(out.filePath(u"assets/images"_s), QDir::Files);
    while (images.hasNext())
        QCOMPARE(QFileInfo(images.next()).fileName(), u"background.png"_s);
}

void tst_ReactNativeGradientDiamond::render()
{
    QFETCH(QString, file);
    QFETCH(double, floorScore);
    QString reason;
    if (!ReactNativeCapture::toolchainAvailable(&reason))
        QSKIP(qPrintable(reason));

    const QImage imageData = ReactNativeCapture::decodeImageData(QStringLiteral(PSD_ZOO_DIR) + u'/' + file);
    QVERIFY2(!imageData.isNull(), "no Photoshop Image Data in the file");
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString error;
    const QImage captured = ReactNativeCapture::exportAndCapture(file, out.path(), &error);
    QVERIFY2(!captured.isNull(), qPrintable(error));
    QCOMPARE(captured.size(), imageData.size());

    const double score = ReactNativeCapture::compareImages(imageData, captured);
    const int difference = maxDifference(imageData, captured, imageData.rect());
    qInfo("%s: %.2f, largest channel difference %d", qPrintable(file), score, difference);
    if (ReactNativeCapture::reportOnly())
        return;
    QVERIFY2(score >= floorScore, qPrintable(u"%1 < floor %2"_s.arg(score, 0, 'f', 2).arg(floorScore)));
    QVERIFY2(difference <= 8, qPrintable(u"a channel differs by %1"_s.arg(difference)));
}

// A diamond shape layer at PF::GradientShapeRect, away from the canvas
// origin, whose vector mask has the given density
QString tst_ReactNativeGradientDiamond::writeFixture(const QString &name, quint8 density)
{
    using namespace PF::detail;
    Layer shape = makeLayer(PF::GradientShapeLayerName, PF::GradientShapeRect, QColor(), {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "GdFl", gradientFill(PF::GradientKind::Diamond) },
        { "vmsk", rectangleVectorMask(PF::GradientShapeRect) },
    });
    if (density < 255) {
        // Layer mask section: an empty rect, default colour 255 (no user mask), flags
        // (parameters follow), the vector mask density
        QByteArray data = QByteArray(16, '\0') + char(0xff) + char(0x10) + char(0x04) + char(density);
        data.prepend(u32(quint32(data.size())));
        QBuffer buffer(&data);
        buffer.open(QIODevice::ReadOnly);
        shape.record.setLayerMaskAdjustmentLayerData(QPsdLayerMaskAdjustmentLayerData(&buffer));
    }
    QString error;
    const QString psd = write(m_dir.path(), name, { pixelLayer(), shape }, mergedImage(), &error);
    if (psd.isEmpty())
        qWarning() << error;
    return psd;
}

// The tile starts at the layer's corner, or at the canvas' when a vector
// mask below full density shows the fill there; in layer pixels, so the
// export scale applies to the translation
void tst_ReactNativeGradientDiamond::placement_data()
{
    QTest::addColumn<int>("density");
    QTest::addColumn<int>("scale");
    QTest::addColumn<QString>("transform");
    const int x = PF::GradientShapeRect.x() + 8;
    const int y = PF::GradientShapeRect.y() + 8;
    QTest::newRow("full density") << 255 << 1 << QString();
    QTest::newRow("full density, scaled") << 255 << 2 << u"matrix(2 0 0 2 0 0)"_s;
    QTest::newRow("half density") << 128 << 1 << u"matrix(1 0 0 1 %1 %2)"_s.arg(-x).arg(-y);
    QTest::newRow("half density, scaled") << 128 << 2 << u"matrix(2 0 0 2 %1 %2)"_s.arg(-2 * x).arg(-2 * y);
}

void tst_ReactNativeGradientDiamond::placement()
{
    QFETCH(int, density);
    QFETCH(int, scale);
    QFETCH(QString, transform);
    const QString psd = writeFixture(u"placement.psd"_s, quint8(density));
    QVERIFY(!psd.isEmpty());
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString reported;
    QVERIFY(exportPsd(psd, out.path(), scale, &reported));
    int count = 0;
    const QString tag = patternTag(out.path(), &count);
    QCOMPARE(count, 1);
    QVERIFY2(!tag.contains(u" x="_s) && !tag.contains(u" y="_s), qPrintable(tag));
    static const QRegularExpression re(u"patternTransform=\"([^\"]*)\""_s);
    QCOMPARE(re.match(tag).captured(1), transform);
}

void tst_ReactNativeGradientDiamond::maskedPlacement()
{
    QString reason;
    if (!ReactNativeCapture::toolchainAvailable(&reason))
        QSKIP(qPrintable(reason));

    QImage captures[2];
    for (int i = 0; i < 2; ++i) {
        const QString psd = writeFixture(i == 0 ? u"full.psd"_s : u"half.psd"_s, i == 0 ? 255 : 128);
        QVERIFY(!psd.isEmpty());
        QString error;
        // (takes a path relative to psd-zoo)
        captures[i] = ReactNativeCapture::exportAndCapture(QDir(QStringLiteral(PSD_ZOO_DIR)).relativeFilePath(psd),
                                                           m_dir.path(), &error);
        QVERIFY2(!captures[i].isNull(), qPrintable(error));
    }
    QCOMPARE(captures[0].size(), captures[1].size());
    // Inside the path, clear of its edge
    const QRect inside = PF::GradientShapeRect.adjusted(2, 2, -2, -2);
    const int difference = maxDifference(captures[0], captures[1], inside);
    QVERIFY2(difference <= 2, qPrintable(u"a channel differs by %1"_s.arg(difference)));
    // The fixtures do show a gradient there, centred on the layer
    const QPoint center = PF::GradientShapeRect.topLeft()
        + QPoint(PF::GradientShapeRect.width() / 2, PF::GradientShapeRect.height() / 2);
    QVERIFY(captures[0].pixel(center) != captures[0].pixel(center + QPoint(20, 0)));
    for (const QPoint &d : { QPoint(20, 0), QPoint(0, 20), QPoint(15, 15) }) {
        const QRgb a = captures[1].pixel(center + d);
        const QRgb b = captures[1].pixel(center - d);
        QVERIFY(qAbs(qRed(a) - qRed(b)) <= 3 && qAbs(qGreen(a) - qGreen(b)) <= 3 && qAbs(qBlue(a) - qBlue(b)) <= 3);
    }
}

QTEST_MAIN(tst_ReactNativeGradientDiamond)
#include "tst_psdexporter_reactnative_gradient_diamond.moc"
