// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QMutex>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guard of the React Native exporter's groups.
//
// A hidden layer or group stays in the tree with display: 'none'. A group
// takes its blend mode from the section divider (lsdk, else lsct), not from
// the layer record: pass-through emits nothing, the modes React Native has
// (mixBlendMode of React Native 0.82+, New Architecture) are native, and the
// rest are drawn Normal and reported as "layer '<name>': group blend mode
// <mode> unsupported, drawn Normal". The screen root and every artboard clip
// (overflow: 'hidden'); the root and a group that is not pass-through and
// holds blended layers are an isolation: 'isolate' backdrop. Nothing is
// rasterized from the composite.
//
// Each file is exported, rendered with scripts/reactnative2png.sh and scored
// against the file's Photoshop Image Data (the only ground truth) with the
// metric of tst_psdexporter_similarity. structure() needs no toolchain;
// render() QSKIPs without the capture toolchain (tools/reactnative_capture,
// found via $CONNECTED_DEPS_DIR/reactnative_capture). The floors are the
// measured scores minus about two points. react-native-web draws
// mixBlendMode and isolation, so a blend row also scores what a device with
// the New Architecture should draw. Per-layer blend modes of non-group
// layers are not covered here. QTPSD_REACTNATIVE_REPORT=1 prints the scores
// instead of asserting the floors.
class tst_ReactNativeGroups : public QObject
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

void tst_ReactNativeGroups::addRows()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QStringList>("contains");
    QTest::addColumn<QStringList>("absent");
    QTest::addColumn<QString>("omission");
    QTest::addColumn<double>("floorScore");
    // contains / absent: strings the export must / must not hold; omission: the
    // group blend mode warning that must be reported (empty: none may be)
    const auto row = [](const char *file, QStringList contains, QStringList absent, const char *omission, double floorScore) {
        QTest::newRow(file) << QString::fromLatin1(file) << contains << absent << QString::fromLatin1(omission) << floorScore;
    };
    // Files with no blend, hidden layer or artboard: plain groups, nothing
    // special in the export
    for (const char *file : { "group/blend_clipped.psd", "group/blend_normal.psd", "group/deep_nesting_10.psd",
                              "group/empty_group.psd", "group/group.psd", "group/group_closed.psd",
                              "group/many_groups.psd", "group/nested_groups.psd", "group/nesting_5_levels.psd",
                              "group/opacity.psd", "group/pass_through_group.psd", "group/siblings.psd",
                              "group/with_vector_mask.psd" })
        row(file, {}, { u"mixBlendMode"_s, u"display:"_s }, "", 98.0);          // 100.00

    // The group blend mode comes from the section divider and is native
    row("group/blend_multiply.psd", { u"mixBlendMode: 'multiply'"_s }, {}, "", 98.0);        // 100.00
    row("group/blend_mode.psd", { u"mixBlendMode: 'multiply'"_s }, {}, "", 98.0);            // 100.00
    row("group/nested_groups_blend.psd", { u"mixBlendMode: 'screen'"_s, u"mixBlendMode: 'multiply'"_s }, {}, "", 98.0); // 100.00
    // A pass-through group emits no blend mode. Its Multiply layer is a
    // per-layer blend (rn-blend), reported and drawn Normal for now.
    row("group/passthrough.psd", {}, { u"mixBlendMode"_s }, "", 49.0);                       // 51.00

    // Hidden layers and groups are display: 'none'
    row("layer/hidden.psd", { u"display: 'none'"_s }, {}, "", 98.0);                          // 100.00
    row("document/frame_hidden.psd", { u"display: 'none'"_s }, {}, "", 98.0);                 // 100.00
    row("layer_comp/comp.psd", { u"display: 'none'"_s }, {}, "", 98.0);  // 100.00
    row("layer_comp/comps.psd", { u"display: 'none'"_s }, {}, "", 98.0);  // 100.00

    // The root and artboards clip; a child of an artboard sits inside it
    row("document/artboard.psd", { u"overflow: 'hidden'"_s }, {}, "", 98.0);                  // 100.00
    row("document/artboard_bg_black.psd", { u"overflow: 'hidden'"_s }, {}, "", 98.0);         // 100.00
    row("document/artboards_two.psd", { u"overflow: 'hidden'"_s }, {}, "", 98.0);             // 100.00 (58.33 with the child offset of the second artboard)
    row("document/artboards_three_sizes.psd", { u"overflow: 'hidden'"_s }, {}, "", 98.0);     // 100.00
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

// The omissions the exporter reports while exporting
static QMutex reportsMutex;
static QStringList reports;
static QtMessageHandler previousHandler = nullptr;
static void collectReports(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    if (type == QtWarningMsg && message.startsWith(u"reactnative exporter: layer '"_s)) {
        QMutexLocker locker(&reportsMutex);
        reports.append(message);
    }
    if (previousHandler)
        previousHandler(type, context, message);
}

void tst_ReactNativeGroups::structure()
{
    QFETCH(QString, file);
    QFETCH(QStringList, contains);
    QFETCH(QStringList, absent);
    QFETCH(QString, omission);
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
    {
        QMutexLocker locker(&reportsMutex);
        reports.clear();
    }
    previousHandler = qInstallMessageHandler(collectReports);
    const bool exported = QPsdExporterPlugin::plugin("ReactNative")->exportTo(&model, out.path(), config);
    qInstallMessageHandler(previousHandler);
    previousHandler = nullptr;
    QVERIFY(exported);
    const QString reported = reports.join(u'\n');

    const QString tsx = readComponents(out.path());
    QVERIFY2(!tsx.isEmpty(), "no components/*.tsx written");
    QVERIFY2(!tsx.contains(u"< />"_s), "invalid empty element in the export");

    // Nothing is rasterized from the composite
    QDirIterator images(out.filePath(u"assets/images"_s), QDir::Files);
    while (images.hasNext()) {
        const QString name = QFileInfo(images.next()).fileName();
        QVERIFY2(!name.contains(u"_baked."_s) && name != u"merged.png"_s,
                 qPrintable(u"composite raster written: "_s + name));
    }

    for (const QString &s : contains)
        QVERIFY2(tsx.contains(s), qPrintable(u"missing in the export: "_s + s));
    for (const QString &s : absent)
        QVERIFY2(!tsx.contains(s), qPrintable(u"must not be in the export: "_s + s));
    if (omission.isEmpty())
        QVERIFY2(!reported.contains(u"group blend mode"_s), qPrintable(reported));
    else
        QVERIFY2(reported.contains(omission), qPrintable(u"not reported: "_s + omission + u"\nreported:\n"_s + reported));
}

void tst_ReactNativeGroups::render()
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

QTEST_MAIN(tst_ReactNativeGroups)
#include "tst_psdexporter_reactnative_groups.moc"
