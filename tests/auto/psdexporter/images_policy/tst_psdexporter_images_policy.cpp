// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Owner policy (2026-12-23): the Images exporter never paints a gradient
// overlay into the image it writes. It keeps the layer, writes its own
// pixels and reports "gradient overlay effect" with the layer name.

#include "policyfixtures.h"

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

namespace {

const QByteArray OverlayLayerName = "Overlay Pixel";
const QColor OverlayColor(200, 60, 40);
const QRect OverlayRect(20, 20, 100, 100);

// Pixel layer with an lfx2 gradient overlay (GrFl), black to white
QString writeGradientOverlay(const QString &dir, QString *error)
{
    using namespace PolicyFixtures;
    using namespace PolicyFixtures::detail;
    const auto grad = gradientFill(PolicyFixtures::GradientKind::Angle)
                              .value<QPsdDescriptor>().data().value("Grad");
    const QVariant grfl = var(descriptor("GrFl", {
        { "enab", true },
        { "present", true },
        { "showInDialog", true },
        { "Md  ", enumValue("BlnM", "Nrml") },
        { "Opct", unitFloat("#Prc", 100.0) },
        { "Grad", grad },
        { "Angl", unitFloat("#Ang", 90.0) },
        { "Type", enumValue("GrdT", "Lnr ") },
        { "Rvrs", false },
        { "Dthr", false },
        { "Algn", true },
        { "Scl ", unitFloat("#Prc", 100.0) },
        { "Ofst", var(descriptor("Pnt ", {
              { "Hrzn", unitFloat("#Prc", 0.0) },
              { "Vrtc", unitFloat("#Prc", 0.0) },
          })) },
    }));
    const Layer overlay = makeLayer(OverlayLayerName, OverlayRect, OverlayColor, {
        { "lyid", layerId(FeatureLayerId) },
        { "lfx2", effects({ { "GrFl", grfl } }) },
    });
    return write(dir, QStringLiteral("images_overlay.psd"), { pixelLayer(), overlay },
                 mergedImage(), error);
}

} // namespace

class tst_PsdExporterImagesPolicy : public QObject
{
    Q_OBJECT
private slots:
    void gradientOverlayNotPainted();
    void plainLayerNoReport();
    void scalingDoesNotPaintGradient();

private:
    bool runExport(const QString &psd, const QString &out, bool scaling);
};

bool tst_PsdExporterImagesPolicy::runExport(const QString &psd, const QString &out, bool scaling)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    auto *exporter = QPsdExporterPlugin::plugin("images");
    if (!exporter)
        return false;
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    config.imageScaling = scaling;
    return exporter->exportTo(&model, out, config);
}

static QByteArray readReport(const QString &dir)
{
    QFile f(QDir(dir).filePath(QPsdExporterPlugin::unsupportedReportFileName()));
    return f.open(QIODevice::ReadOnly) ? f.readAll().replace("\r\n", "\n") : QByteArray();
}

static void checkPixels(const QImage &image, const QColor &expected)
{
    QVERIFY(!image.isNull());
    const QImage argb = image.convertToFormat(QImage::Format_ARGB32);
    for (const QPoint p : { QPoint(0, 0), QPoint(argb.width() / 2, argb.height() / 2),
                            QPoint(argb.width() - 1, argb.height() - 1) })
        QCOMPARE(QColor::fromRgba(argb.pixel(p)), expected);
}

void tst_PsdExporterImagesPolicy::gradientOverlayNotPainted()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString error;
    const QString psd = writeGradientOverlay(tmp.filePath(u"psd"_s), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));
    const QString out = tmp.filePath(u"out"_s);
    QVERIFY(QDir().mkpath(out));

    QVERIFY(runExport(psd, out, false));

    // (a) the layer is kept, (b) with its own pixels
    const QString file = QDir(out).filePath(QString::fromLatin1(OverlayLayerName) + u".png"_s);
    QVERIFY(QFileInfo::exists(file));
    checkPixels(QImage(file), OverlayColor);
    // (c) the omission is reported
    const QByteArray report = readReport(out);
    QVERIFY2(report.contains(OverlayLayerName + "\tgradient overlay effect\n"), report.constData());
    // The plain layer next to it is written and not reported
    QVERIFY(QFileInfo::exists(QDir(out).filePath(QString::fromLatin1(PolicyFixtures::PixelLayerName) + u".png"_s)));
    QVERIFY(!report.contains(PolicyFixtures::PixelLayerName));
}

void tst_PsdExporterImagesPolicy::scalingDoesNotPaintGradient()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString error;
    const QString psd = writeGradientOverlay(tmp.filePath(u"psd"_s), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));
    const QString out = tmp.filePath(u"out"_s);
    QVERIFY(QDir().mkpath(out));

    QVERIFY(runExport(psd, out, true));

    const QString file = QDir(out).filePath(QString::fromLatin1(OverlayLayerName) + u".png"_s);
    QVERIFY(QFileInfo::exists(file));
    checkPixels(QImage(file), OverlayColor);
    QVERIFY(readReport(out).contains(OverlayLayerName + "\tgradient overlay effect\n"));
}

void tst_PsdExporterImagesPolicy::plainLayerNoReport()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString error;
    const QString psd = PolicyFixtures::detail::write(tmp.filePath(u"psd"_s), u"plain.psd"_s,
                                              { PolicyFixtures::detail::pixelLayer() },
                                              PolicyFixtures::detail::mergedImage(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));
    const QString out = tmp.filePath(u"out"_s);
    QVERIFY(QDir().mkpath(out));

    QVERIFY(runExport(psd, out, false));
    const QString file = QDir(out).filePath(QString::fromLatin1(PolicyFixtures::PixelLayerName) + u".png"_s);
    QVERIFY(QFileInfo::exists(file));
    checkPixels(QImage(file), PolicyFixtures::PixelLayerColor);
    QVERIFY(readReport(out).isEmpty());
}

QTEST_MAIN(tst_PsdExporterImagesPolicy)
#include "tst_psdexporter_images_policy.moc"
