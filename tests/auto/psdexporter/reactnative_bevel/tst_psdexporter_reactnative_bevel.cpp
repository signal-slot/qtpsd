// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "reactnativereport.h"

#include <QtCore/QDirIterator>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Bevel and emboss in the React Native exporter (psd-zoo/bevel).
//
// React Native has no bump lighting. The part of a bevel inside the layer
// box (all of an inner bevel, the inner half of an emboss or pillow emboss)
// is approximated by two inset boxShadow entries on the layer's View: the
// highlight colour offset away from the light, so that it shows on the edges
// facing it, and the shadow colour offset towards the light, both sized
// from the bevel size. That approximation is reported ("bevel and emboss
// effect approximation"), and so is everything it does not draw: depth and
// altitude (always), the outer half of an emboss or pillow emboss, technique,
// soften, gloss contour, contour, texture, and a highlight or shadow blend
// that is not Normal in its colour. An outer bevel and a stroke emboss lie
// outside the layer box: nothing is drawn and the whole effect is reported.
// Nothing is rasterized.
//
// structure() checks the export (no toolchain needed); render() scores the
// capture of scripts/reactnative2png.sh against the Photoshop-merged Image
// Data of the file (the only ground truth) with the metric of
// tst_psdexporter_similarity, and QSKIPs without the toolchain of
// tools/reactnative_capture. Floors are the measured score minus 1.5 (the
// score before the approximation in parentheses).
// QTPSD_REACTNATIVE_REPORT=1 prints the scores instead of asserting them.
class tst_ReactNativeBevel : public QObject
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

void tst_ReactNativeBevel::addRows()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");
    // The inset boxShadow entries of the bevel ("" when none is drawn)
    QTest::addColumn<QString>("insets");
    // The bevel omissions reported for the layer, in order
    QTest::addColumn<QStringList>("omissions");
    QTest::addColumn<double>("floorScore");

    const QString inner5 =
        u"{ offsetX: 0, offsetY: 3, blurRadius: 3, spreadDistance: 0, color: 'rgba(255, 255, 255, 0.75)', inset: true }, "
        "{ offsetX: 0, offsetY: -3.6, blurRadius: 2, spreadDistance: 0, color: 'rgba(0, 0, 0, 0.75)', inset: true }"_s;
    const QStringList approximated = {
        u"bevel and emboss effect approximation"_s,
        u"bevel and emboss effect depth"_s,
        u"bevel and emboss effect altitude"_s,
    };
    const auto row = [](const char *file, const char *layer, const QString &insets, const QStringList &omissions, double floorScore) {
        QTest::newRow(file) << QString::fromLatin1(file) << QString::fromLatin1(layer) << insets << omissions << floorScore;
    };

    // Inner bevel, light from 90°, size 5: highlight on the top edge, shadow
    // on the bottom edge
    row("bevel/chisel_hard.psd", "ChiselHard", inner5, approximated, 98.3); // 99.80 (97.82)
    row("bevel/chisel_soft.psd", "ChiselSoft", inner5, approximated, 98.3); // 99.80 (97.82)
    row("bevel/emboss.psd", "Bevel Layer", inner5, approximated, 98.3); // 99.82 (95.93)
    row("bevel/texture.psd", "BevelTexture", inner5, approximated, 98.3); // 99.80 (97.82)
    // Emboss, size 8: the inner half (size 4) is drawn, the outer one reported
    row("bevel/emboss_style.psd", "Emboss",
        u"{ offsetX: 0, offsetY: 2.4, blurRadius: 2.4, spreadDistance: 0, color: 'rgba(255, 255, 255, 0.75)', inset: true }, "
        "{ offsetX: 0, offsetY: -2.88, blurRadius: 1.6, spreadDistance: 0, color: 'rgba(0, 0, 0, 0.75)', inset: true }"_s,
        QStringList{ u"bevel and emboss effect emboss outer half"_s } + approximated, 98.5); // 100.00 (98.64)
    // Pillow emboss, size 5: the inner half (size 2.5) is drawn
    row("bevel/pillow.psd", "Pillow",
        u"{ offsetX: 0, offsetY: 1.5, blurRadius: 1.5, spreadDistance: 0, color: 'rgba(255, 255, 255, 0.75)', inset: true }, "
        "{ offsetX: 0, offsetY: -1.8, blurRadius: 1, spreadDistance: 0, color: 'rgba(0, 0, 0, 0.75)', inset: true }"_s,
        QStringList{ u"bevel and emboss effect pillow emboss outer half"_s } + approximated, 98.5); // 100.00 (99.17)
    // Outside the layer box: nothing drawn, the whole effect reported
    row("bevel/outer.psd", "OuterBevel", QString(), { u"bevel and emboss effect"_s }, 98.5); // 100.00
    row("bevel/stroke_emboss.psd", "StrokeEmboss", QString(), { u"bevel and emboss effect"_s }, 98.5); // 100.00
}

static QString readComponents(const QString &exportDir)
{
    QString all;
    QDirIterator it(exportDir + u"/components"_s, { u"*.tsx"_s }, QDir::Files);
    while (it.hasNext()) {
        QFile f(it.next());
        if (f.open(QIODevice::ReadOnly | QIODevice::Text))
            all += QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    }
    return all;
}

void tst_ReactNativeBevel::structure()
{
    QFETCH(QString, file);
    QFETCH(QString, layer);
    QFETCH(QString, insets);
    QFETCH(QStringList, omissions);
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR) + u'/' + file))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(QStringLiteral(PSD_ZOO_DIR) + u'/' + file);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QTemporaryDir out;
    QVERIFY(out.isValid());
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    QVERIFY(plugin->exportTo(&model, out.path(), config));

    // Every omission is reported once and written to the report file
    const QString reported = ReactNativeReport::reported(plugin);
    QCOMPARE(ReactNativeReport::reportFile(out.path()), reported);
    // Nothing is rasterized from the Photoshop-merged composite
    QCOMPARE(ReactNativeReport::compositeRasters(out.path()), QStringList());

    // The bevel omissions of the layer, nothing more about the bevel
    QStringList bevelReports;
    const QString prefix = u"layer '%1': "_s.arg(layer);
    for (const QString &line : reported.split(u'\n', Qt::SkipEmptyParts)) {
        if (line.contains(u"bevel and emboss"_s)) {
            QVERIFY2(line.startsWith(prefix), qPrintable(line));
            bevelReports.append(line.mid(prefix.size()));
        }
    }
    QCOMPARE(bevelReports, omissions);

    // The layer itself stays its own image (the layer pixels, not a bake)
    // with the bevel as inset boxShadows of a View of its box
    const QString tsx = readComponents(out.path());
    QVERIFY2(!tsx.isEmpty(), "no components/*.tsx written");
    if (insets.isEmpty()) {
        QVERIFY2(!tsx.contains(u"inset: true"_s), "a bevel outside the layer box was drawn");
    } else {
        QVERIFY2(tsx.contains(u"boxShadow: [%1],"_s.arg(insets)),
                 qPrintable(u"no bevel boxShadow [%1] in\n%2"_s.arg(insets, tsx)));
    }
    static const QRegularExpression requireRe(u"require\\('\\.\\./assets/images/([^']+)'\\)"_s);
    auto it = requireRe.globalMatch(tsx);
    int images = 0;
    while (it.hasNext()) {
        const QString name = it.next().captured(1);
        QVERIFY2(QFileInfo::exists(out.filePath(u"assets/images/"_s + name)), qPrintable(name));
        ++images;
    }
    // background.png and the bevelled layer's own pixels
    QCOMPARE(images, 2);
}

void tst_ReactNativeBevel::render()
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
    if (ReactNativeCapture::reportOnly()) {
        qInfo("%s: %.2f", qPrintable(file), score);
        return;
    }
    QVERIFY2(score >= floorScore, qPrintable(u"%1: %2% < floor %3%"_s.arg(file).arg(score, 0, 'f', 2).arg(floorScore)));
}

QTEST_MAIN(tst_ReactNativeBevel)
#include "tst_psdexporter_reactnative_bevel.moc"
