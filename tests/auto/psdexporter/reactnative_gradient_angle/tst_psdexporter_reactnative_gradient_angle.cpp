// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "policyfixtures.h"
#include "reactnativecapture.h"
#include "reactnativereport.h"

#include <QtPsdCore/QPsdLayerMaskAdjustmentLayerData>
#include <QtPsdGui/QPsdShapeLayerItem>

#include <QtCore/QBuffer>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QProcess>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QConicalGradient>
#include <QtGui/QPen>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;
namespace PF = PolicyFixtures;

// The React Native exporter's angle gradient fills and strokes
// (svgGeometricGradientPaint() in
// src/plugins/psdexporter/reactnative/reactnative.cpp): a fan of wedges in an
// SVG Pattern.
// - The tile has to start at 0 0, as for the diamond (see
//   reactnative_gradient_diamond): with x = y = -8 the fan was drawn 8 pixels
//   left of and above Photoshop's.
// - The wedges have to reach far below each other: when each overlapped its
//   neighbour by half a degree only, the background showed through the
//   antialiased edges up to 70 pixels from the centre.
//
// fillStructure(), fillPlacement() and strokePlacement() need no toolchain.
// fillRender() compares with the Photoshop Image Data of the psd-zoo files,
// the only ground truth. No psd-zoo file has an angle gradient stroke:
// strokeRender() gives the shape of one an angle gradient pen and checks only
// that the sweep is centred where the pen's gradient is. The render tests
// QSKIP without the capture toolchain (tools/reactnative_capture).
class tst_ReactNativeGradientAngle : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void fillStructure_data() { addZooRows(); }
    void fillStructure();
    void fillRender_data() { addZooRows(); }
    void fillRender();
    void fillPlacement_data() { addPlacementRows(); }
    void fillPlacement();
    void strokePlacement_data() { addPlacementRows(); }
    void strokePlacement();
    void strokeRender();

private:
    static void addZooRows();
    static void addPlacementRows();
    void placement(bool stroke);
    QString writeFixture(const QString &name, quint8 density);

    QTemporaryDir m_dir;
};

static QString zooPath(const QString &file)
{
    return QStringLiteral(PSD_ZOO_DIR) + u'/' + file;
}

static QString readComponents(const QString &dir)
{
    QString all;
    QDirIterator it(dir + u"/components"_s, { u"*.tsx"_s }, QDir::Files);
    while (it.hasNext()) {
        QFile f(it.next());
        if (f.open(QIODevice::ReadOnly | QIODevice::Text))
            all += QString::fromUtf8(f.readAll());
    }
    static const QRegularExpression space(u"\\s+"_s);
    return all.replace(space, u" "_s);
}

// The attributes of the Patterns whose id starts with prefix, as written
static QStringList patternTags(const QString &tsx, const QString &prefix)
{
    static const QRegularExpression re(u"<Pattern ([^>]*)>"_s);
    QStringList tags;
    for (auto it = re.globalMatch(tsx); it.hasNext();) {
        const QString tag = it.next().captured(1);
        if (tag.contains(u"id=\"%1"_s.arg(prefix)))
            tags.append(tag);
    }
    return tags;
}

static bool hasOffset(const QString &tag)
{
    static const QRegularExpression re(u"(^| )[xy]="_s);
    return re.match(tag).hasMatch();
}

// Exports psd to dir; stroke gives its first shape layer a 10 px angle
// gradient pen: blue to yellow clockwise from straight up, around the centre
// of the layer rect
static bool exportPsd(const QString &psd, const QString &dir, int scale, bool stroke, QString *reported)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    if (stroke) {
        QPsdShapeLayerItem *shape = nullptr;
        for (int i = 0; i < model.rowCount({}) && !shape; ++i) {
            const auto *item = model.layerItem(model.index(i, 0, {}));
            if (item && item->type() == QPsdAbstractLayerItem::Shape)
                shape = const_cast<QPsdShapeLayerItem *>(static_cast<const QPsdShapeLayerItem *>(item));
        }
        if (!shape)
            return false;
        // (Qt's stops run counter-clockwise)
        QConicalGradient gradient(QRectF(QPointF(), QSizeF(shape->rect().size())).center(), 90);
        gradient.setStops({ { 0.0, QColor(Qt::yellow) }, { 1.0, QColor(Qt::blue) } });
        QPen pen(QBrush(gradient), 10);
        pen.setJoinStyle(Qt::MiterJoin);
        shape->setPen(pen);
        shape->setStrokeAlignment(QPsdShapeLayerItem::StrokeInside);
    }
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size() * scale;
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    const bool ok = QDir().mkpath(dir) && plugin->exportTo(&model, dir, config);
    *reported = ReactNativeReport::reported(plugin);
    return ok;
}

// Renders the export in dir (ReactNativeCapture::exportAndCapture() exports a
// file as it is, without the pen)
static QImage captureExport(const QString &dir, QString *error)
{
    const QString png = dir + u"/capture.png"_s;
    QString script = qEnvironmentVariable("QTPSD_REACTNATIVE_CAPTURE_SCRIPT");
    if (script.isEmpty())
        script = QStringLiteral(REACTNATIVE_CAPTURE_SCRIPT);
    QProcess process;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    if (!env.contains(u"TMPDIR"_s))
        env.insert(u"TMPDIR"_s, dir);
    process.setProcessEnvironment(env);
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(QStandardPaths::findExecutable(u"bash"_s), { script, dir, png });
    if (!process.waitForFinished(600000) || process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        *error = u"the capture failed:\n"_s + QString::fromUtf8(process.readAll().right(4000));
        return QImage();
    }
    return QImage(png);
}

void tst_ReactNativeGradientAngle::initTestCase()
{
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");
    QVERIFY(m_dir.isValid());
}

void tst_ReactNativeGradientAngle::addZooRows()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floorScore");
    // Floors: the measured score (100.00 and 100.00; 98.29 and 98.73 with the
    // shifted tile and the background showing through) minus 0.5
    QTest::newRow("angle") << u"fill/gradient_angle.psd"_s << 99.5;
    QTest::newRow("perceptual") << u"fill/gradient_interp_perceptual_angle.psd"_s << 99.5;
}

void tst_ReactNativeGradientAngle::fillStructure()
{
    QFETCH(QString, file);
    if (!QFileInfo::exists(zooPath(file)))
        QSKIP("psd-zoo submodule is not checked out");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString reported;
    QVERIFY(exportPsd(zooPath(file), out.path(), 1, false, &reported));
    QVERIFY2(!reported.contains(u"gradient fill"_s), qPrintable(reported));

    const QString tsx = readComponents(out.path());
    const QStringList tags = patternTags(tsx, u"fill"_s);
    QCOMPARE(tags.size(), 1);
    QVERIFY2(!hasOffset(tags.first()), qPrintable(tags.first()));
    QVERIFY2(!tags.first().contains(u"patternTransform"_s), qPrintable(tags.first()));

    // Native geometry: the only image is the Background pixel layer
    QVERIFY(!tsx.contains(u"<SvgImage"_s));
    QDirIterator images(out.filePath(u"assets/images"_s), QDir::Files);
    while (images.hasNext())
        QCOMPARE(QFileInfo(images.next()).fileName(), u"background.png"_s);
}

void tst_ReactNativeGradientAngle::fillRender()
{
    QFETCH(QString, file);
    QFETCH(double, floorScore);
    QString reason;
    if (!ReactNativeCapture::toolchainAvailable(&reason))
        QSKIP(qPrintable(reason));

    const QImage imageData = ReactNativeCapture::decodeImageData(zooPath(file));
    QVERIFY2(!imageData.isNull(), "no Photoshop Image Data in the file");
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString error;
    const QImage captured = ReactNativeCapture::exportAndCapture(file, out.path(), &error);
    QVERIFY2(!captured.isNull(), qPrintable(error));
    QCOMPARE(captured.size(), imageData.size());

    // The score forgives a fan that is one pixel off; the mean error and the
    // share of pixels with a channel more than 3% off do not
    const double score = ReactNativeCapture::compareImages(imageData, captured);
    qint64 sum = 0;
    int wrong = 0;
    for (int y = 0; y < imageData.height(); ++y) {
        for (int x = 0; x < imageData.width(); ++x) {
            const QRgb p = imageData.pixel(x, y);
            const QRgb q = captured.pixel(x, y);
            const int r = qAbs(qRed(p) - qRed(q));
            const int g = qAbs(qGreen(p) - qGreen(q));
            const int b = qAbs(qBlue(p) - qBlue(q));
            sum += r + g + b;
            wrong += qMax(r, qMax(g, b)) > 7;
        }
    }
    const double pixels = double(imageData.width()) * imageData.height();
    const double error100 = 100.0 * sum / (3 * 255 * pixels);
    const double wrong100 = 100.0 * wrong / pixels;
    qInfo("%s: %.2f, mean error %.3f%%, %.2f%% of the pixels wrong", qPrintable(file), score, error100, wrong100);
    if (ReactNativeCapture::reportOnly())
        return;
    QVERIFY2(score >= floorScore, qPrintable(u"%1 < floor %2"_s.arg(score, 0, 'f', 2).arg(floorScore)));
    // Measured 0.05% and 0.09%, 0.02% and 0.04%; were 2.70% and 3.06%, 26% and 28%
    QVERIFY2(error100 <= 0.3, qPrintable(u"mean error %1%"_s.arg(error100)));
    QVERIFY2(wrong100 <= 0.5, qPrintable(u"%1% of the pixels are wrong"_s.arg(wrong100)));
}

// An angle gradient shape layer at PF::GradientShapeRect, away from the
// canvas origin, whose vector mask has the given density
QString tst_ReactNativeGradientAngle::writeFixture(const QString &name, quint8 density)
{
    using namespace PF::detail;
    Layer shape = makeLayer(PF::GradientShapeLayerName, PF::GradientShapeRect, QColor(), {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "GdFl", gradientFill(PF::GradientKind::Angle) },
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
// mask below full density shows the Svg there; in layer pixels, so the
// export scale applies to the translation
void tst_ReactNativeGradientAngle::addPlacementRows()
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

void tst_ReactNativeGradientAngle::placement(bool stroke)
{
    QFETCH(int, density);
    QFETCH(int, scale);
    QFETCH(QString, transform);
    const QString psd = writeFixture(u"placement.psd"_s, quint8(density));
    QVERIFY(!psd.isEmpty());
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString reported;
    QVERIFY(exportPsd(psd, out.path(), scale, stroke, &reported));
    QVERIFY2(!reported.contains(stroke ? u"gradient stroke"_s : u"gradient fill"_s), qPrintable(reported));
    const QStringList tags = patternTags(readComponents(out.path()), stroke ? u"stroke"_s : u"fill"_s);
    QCOMPARE(tags.size(), 1);
    QVERIFY2(!hasOffset(tags.first()), qPrintable(tags.first()));
    static const QRegularExpression re(u"patternTransform=\"([^\"]*)\""_s);
    QCOMPARE(re.match(tags.first()).captured(1), transform);
}

void tst_ReactNativeGradientAngle::fillPlacement()
{
    placement(false);
}

void tst_ReactNativeGradientAngle::strokePlacement()
{
    placement(true);
}

void tst_ReactNativeGradientAngle::strokeRender()
{
    QString reason;
    if (!ReactNativeCapture::toolchainAvailable(&reason))
        QSKIP(qPrintable(reason));

    // Both ways to place the tile: from the layer's corner and translated
    const QRect r = PF::GradientShapeRect;
    for (const int density : { 255, 128 }) {
        const QString psd = writeFixture(u"stroke%1.psd"_s.arg(density), quint8(density));
        QVERIFY(!psd.isEmpty());
        const QString dir = m_dir.filePath(u"stroke%1"_s.arg(density));
        QString reported;
        QVERIFY(exportPsd(psd, dir, 1, true, &reported));
        QString error;
        const QImage captured = captureExport(dir, &error);
        QVERIFY2(!captured.isNull(), qPrintable(error));

        // The seam, straight up from the centre of the layer, crosses the
        // top of the stroke: yellow left of it, blue right of it
        const int seam = r.x() + r.width() / 2;
        const int top = r.y() + 5;
        const QColor left = captured.pixelColor(seam - 2, top);
        const QColor right = captured.pixelColor(seam + 2, top);
        QVERIFY2(left.red() > 230 && left.green() > 230 && left.blue() < 25, qPrintable(left.name()));
        QVERIFY2(right.red() < 25 && right.green() < 25 && right.blue() > 230, qPrintable(right.name()));
        // Half way round, at the bottom: the middle of the ramp
        const QColor bottom = captured.pixelColor(seam, r.bottom() - 5);
        QVERIFY2(qAbs(bottom.red() - 128) <= 3 && qAbs(bottom.green() - 128) <= 3 && qAbs(bottom.blue() - 127) <= 3,
                 qPrintable(bottom.name()));
    }
}

QTEST_MAIN(tst_ReactNativeGradientAngle)
#include "tst_psdexporter_reactnative_gradient_angle.moc"
