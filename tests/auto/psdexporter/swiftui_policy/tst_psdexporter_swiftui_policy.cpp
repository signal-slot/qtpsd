// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "policyfixtures.h"

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// No-rasterization policy (owner, 2026-12-23) for SwiftUI image layers: the
// gradient overlay effect is not painted into the image asset. The layer
// stays an Image with its own pixels and the omission is reported. Only the
// generated Swift text and the asset files are checked.
class tst_SwiftUIPolicy : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void gradientOverlay();
    void plainImageNotReported();
};

namespace {

constexpr char OverlayLayerName[] = "Overlay Image";
const QColor OverlayLayerColor(90, 160, 230);
const QRect OverlayRect(QPoint(20, 20), QPoint(119, 119));

// Image layer, optionally with an enabled gradient overlay (lfx2 GrFl,
// black to white)
QString writeImage(const QString &dir, bool gradientOverlay)
{
    using namespace PolicyFixtures::detail;
    QHash<QByteArray, QVariant> ali = { { "lyid", layerId(PolicyFixtures::PixelLayerId) } };
    if (gradientOverlay) {
        const QVariant grad = gradientFill(PolicyFixtures::GradientKind::Diamond)
                                      .value<QPsdDescriptor>().data().value("Grad");
        const QVariant grfl = var(descriptor("GrFl", {
            { "enab", true },
            { "present", true },
            { "showInDialog", true },
            { "Md  ", enumValue("BlnM", "Nrml") },
            { "Opct", unitFloat("#Prc", 100.0) },
            { "Grad", grad },
            { "Angl", unitFloat("#Ang", 0.0) },
            { "Type", enumValue("GrdT", "Lnr ") },
            { "Rvrs", false },
            { "Algn", true },
            { "Scl ", unitFloat("#Prc", 100.0) },
            { "Ofst", var(descriptor("Pnt ", { { "Hrzn", unitFloat("#Prc", 0.0) }, { "Vrtc", unitFloat("#Prc", 0.0) } })) },
        }));
        ali.insert("lfx2", effects({ { "GrFl", grfl } }));
    }
    const Layer layer = makeLayer(OverlayLayerName, OverlayRect, OverlayLayerColor, ali);
    return write(dir, u"overlay.psd"_s, { layer }, mergedImage(), nullptr);
}

struct Export {
    bool ok = false;
    QString swift;
    QList<QImage> assets;
    QString reportFile;
};

Export exportPsd(const QString &psd, const QString &out)
{
    Export result;
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    auto *exporter = QPsdExporterPlugin::plugin("SwiftUI");
    if (!exporter)
        return result;
    QDir().mkpath(out);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    result.ok = exporter->exportTo(&model, out, config);
    QDirIterator it(out, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        if (path.endsWith(".swift"_L1)) {
            QFile f(path);
            if (f.open(QIODevice::ReadOnly))
                result.swift += QString::fromUtf8(f.readAll());
        } else if (path.endsWith(".png"_L1)) {
            result.assets.append(QImage(path));
        }
    }
    QFile report(QDir(out).filePath(QPsdExporterPlugin::unsupportedReportFileName()));
    if (report.open(QIODevice::ReadOnly))
        result.reportFile = QString::fromUtf8(report.readAll());
    return result;
}

} // namespace

void tst_SwiftUIPolicy::initTestCase()
{
    QVERIFY(QPsdExporterPlugin::keys().contains("SwiftUI"));
}

void tst_SwiftUIPolicy::gradientOverlay()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString psd = writeImage(tmp.path(), true);
    QVERIFY(!psd.isEmpty());

    const QString layer = QString::fromLatin1(OverlayLayerName);
    // The warning may carry a leading decoration, so match its text only
    QTest::ignoreMessage(QtWarningMsg,
        QRegularExpression(QRegularExpression::escape(
            u"SwiftUI exporter: layer '%1': gradient overlay effect is not supported and was omitted"_s.arg(layer))));
    const Export out = exportPsd(psd, tmp.filePath(u"out"_s));
    QVERIFY(out.ok);

    // (a) the layer is kept as an Image element
    QVERIFY2(out.swift.contains(u"Image("_s), qPrintable(out.swift));

    // (b) the asset holds the layer's own pixels, no gradient
    QCOMPARE(out.assets.size(), 1);
    const QImage asset = out.assets.first().convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!asset.isNull());
    for (const QPoint p : { QPoint(0, 0), QPoint(asset.width() / 2, asset.height() / 2),
                            QPoint(asset.width() - 1, asset.height() - 1),
                            QPoint(asset.width() - 1, 0) })
        QCOMPARE(asset.pixelColor(p), OverlayLayerColor);

    // (c) reported with the layer name
    QVERIFY2(out.reportFile.contains(layer + u"\tgradient overlay effect"_s),
             qPrintable(out.reportFile));
}

void tst_SwiftUIPolicy::plainImageNotReported()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString psd = writeImage(tmp.path(), false);
    QVERIFY(!psd.isEmpty());
    const Export out = exportPsd(psd, tmp.filePath(u"out"_s));
    QVERIFY(out.ok);
    QVERIFY(out.swift.contains(u"Image("_s));
    QCOMPARE(out.assets.size(), 1);
    QVERIFY(!out.reportFile.contains(u"gradient overlay effect"_s));
}

QTEST_MAIN(tst_SwiftUIPolicy)
#include "tst_psdexporter_swiftui_policy.moc"
