// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "policyfixtures.h"

#include <QtPsdGui/QPsdAbstractLayerItem>

#include <QtCore/QDirIterator>
#include <functional>
#include <QtCore/QFile>
#include <QtCore/QMutex>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guard of the React Native exporter's circular and elliptical vector masks
// (src/plugins/psdexporter/reactnative/reactnative.cpp, shape case). A circle
// used to be a View with borderRadius, whose edge was lighter than the
// Photoshop composite; it is now an SVG Path of the exact ellipse (scaled by
// the export scale), antialiased like the rest of the Svg. Nothing is
// rasterized: no image is written for the masked layer, and what React Native
// cannot draw is not reported away. structure() needs no toolchain; render()
// QSKIPs without the capture toolchain (tools/reactnative_capture, found via
// $CONNECTED_DEPS_DIR/reactnative_capture). Ground truth is the Photoshop
// Image Data of the file only. QTPSD_REACTNATIVE_REPORT=1 prints measurements.
class tst_ReactNativeVectorMaskEllipse : public QObject
{
    Q_OBJECT
private slots:
    void structure_data() { addRows(); }
    void structure();
    void render_data() { addRows(); }
    void render();

private:
    static void addRows();
};

void tst_ReactNativeVectorMaskEllipse::addRows()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floorScore");
    QTest::addColumn<int>("maxDiff");
    QTest::addColumn<int>("maxOff");
    // measured: max difference / pixels off by more than 4 (before: 52 / 620 and 55 / 697 for the circle)
    const auto row = [](const char *file, int maxDiff, int maxOff) {
        QTest::newRow(file) << QString::fromLatin1(file) << 99.5 << maxDiff << maxOff;
    };
    row("mask/vector_mask_ellipse.psd", 40, 400);
    row("shape/circle.psd", 45, 420);
    row("shape/ellipse.psd", 35, 350);
}

// The omissions the exporter reports while exporting
static QMutex reportsMutex;
static QStringList reports;
static QtMessageHandler previousHandler = nullptr;
static void collectReports(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    if (type == QtWarningMsg && message.contains(u" exporter: layer '"_s)) {
        QMutexLocker locker(&reportsMutex);
        reports.append(message);
    }
    if (previousHandler)
        previousHandler(type, context, message);
}

static QString readComponents(const QString &exportDir)
{
    QString all;
    QDirIterator it(exportDir + u"/components"_s, { u"*.tsx"_s }, QDir::Files);
    while (it.hasNext()) {
        QFile f(it.next());
        if (f.open(QIODevice::ReadOnly | QIODevice::Text))
            all += QString::fromUtf8(f.readAll());
    }
    return all;
}

// Exports the PSD at path; returns the components, the reports in *reported
static QString exportPath(const QString &path, const QString &dir, QStringList *reported, bool *ok)
{
    *ok = false;
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(path);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    {
        QMutexLocker locker(&reportsMutex);
        reports.clear();
    }
    previousHandler = qInstallMessageHandler(collectReports);
    *ok = QPsdExporterPlugin::plugin("ReactNative")->exportTo(&model, dir, config);
    qInstallMessageHandler(previousHandler);
    previousHandler = nullptr;
    *reported = reports;
    return readComponents(dir);
}

void tst_ReactNativeVectorMaskEllipse::structure()
{
    QFETCH(QString, file);
    const QString path = QStringLiteral(PSD_ZOO_DIR) + u'/' + file;
    if (!QFileInfo::exists(path))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QStringList reported;
    bool exported = false;
    const QString tsx = exportPath(path, out.path(), &reported, &exported);
    QVERIFY(exported);
    QVERIFY2(!tsx.isEmpty(), "no components/*.tsx written");
    const QString allReports = reported.join(u'\n');

    // The masks of these files are drawn: none is reported as left out
    for (const QString &attribute : { u"layer mask"_s, u"vector mask"_s, u"ellipse"_s })
        QVERIFY2(!allReports.contains(attribute), qPrintable(allReports));

    // Nothing is rasterized from the composite, and every image written is
    // one the export refers to (a layer's own pixels or mask data)
    QDirIterator images(out.filePath(u"assets/images"_s), QDir::Files);
    while (images.hasNext()) {
        const QString name = QFileInfo(images.next()).fileName();
        QVERIFY2(!name.contains(u"_baked."_s) && name != u"merged.png"_s,
                 qPrintable(u"composite raster written: "_s + name));
        QVERIFY2(tsx.contains(u"require('../assets/images/"_s + name + u"')"_s), qPrintable(u"unused image "_s + name));
    }

    // The ellipse is an Svg Path of its exact geometry, not a rounded View
    QVERIFY2(tsx.contains(u"<Svg "_s), qPrintable(tsx));
    QVERIFY2(tsx.contains(u"<Path"_s) || tsx.contains(u"<Ellipse"_s), qPrintable(tsx));
    QVERIFY2(tsx.contains(u" C "_s) || tsx.contains(u"<Ellipse"_s), qPrintable(tsx));
    QVERIFY2(!tsx.contains(u"borderRadius"_s), qPrintable(tsx));
    // no image is written for the masked layer
    QVERIFY2(!allReports.contains(u"mask"_s), qPrintable(allReports));
    QCOMPARE(QDir(out.filePath(u"assets/images"_s)).entryList({ u"*.png"_s }, QDir::Files).size() <= 1, true);
}

void tst_ReactNativeVectorMaskEllipse::render()
{
    QFETCH(QString, file);
    QFETCH(double, floorScore);
    QFETCH(int, maxDiff);
    QFETCH(int, maxOff);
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

    // Per pixel, both over white (the screen's background)
    const QImage want = imageData.convertToFormat(QImage::Format_ARGB32);
    const QImage got = captured.convertToFormat(QImage::Format_ARGB32);
    const auto overWhite = [](QRgb c, int channel) {
        const int a = qAlpha(c);
        return (channel * a + 255 * (255 - a) + 127) / 255;
    };
    int worst = 0;
    int off = 0;
    QPoint worstAt;
    for (int y = 0; y < want.height(); ++y) {
        for (int x = 0; x < want.width(); ++x) {
            const QRgb a = want.pixel(x, y);
            const QRgb b = got.pixel(x, y);
            const int d = qMax(qAbs(overWhite(a, qRed(a)) - overWhite(b, qRed(b))),
                               qMax(qAbs(overWhite(a, qGreen(a)) - overWhite(b, qGreen(b))),
                                    qAbs(overWhite(a, qBlue(a)) - overWhite(b, qBlue(b)))));
            if (d > 4)
                ++off;
            if (d > worst) {
                worst = d;
                worstAt = QPoint(x, y);
            }
        }
    }
    const QString message = u"%1: score %2% (floor %3%), max difference %4 at (%5, %6) (bound %7), %8 pixels off by more than 4 (bound %9)"_s
                                .arg(file).arg(score, 0, 'f', 2).arg(floorScore)
                                .arg(worst).arg(worstAt.x()).arg(worstAt.y()).arg(maxDiff)
                                .arg(off).arg(maxOff);
    if (ReactNativeCapture::reportOnly()) {
        qInfo("%s", qPrintable(message));
        return;
    }
    QVERIFY2(score >= floorScore, qPrintable(message));
    QVERIFY2(worst <= maxDiff, qPrintable(message));
    QVERIFY2(off <= maxOff, qPrintable(message));
}


QTEST_MAIN(tst_ReactNativeVectorMaskEllipse)
#include "tst_psdexporter_reactnative_vector_mask_ellipse.moc"
