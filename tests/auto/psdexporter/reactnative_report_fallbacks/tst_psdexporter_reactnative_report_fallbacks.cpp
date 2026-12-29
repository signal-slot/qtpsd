// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The React Native exporter reports what it leaves out (owner policy of
// 2026-12-23): a vector mask feather or density applies to the fill only, so
// the stroke is reported; effects of an unreadable lfx2 are reported as
// "layer effects"; a drop shadow knocked out by "Transparency Shapes Layer"
// is deliberately neither drawn nor reported (Photoshop draws nothing).
// The defensive reports of outputSvgFill() / outputSvgStroke() (an empty
// gradient LUT, an unsavable pattern) cannot be reached from a readable file.

#include "policyfixtures.h"
#include "reactnativereport.h"

#include <QtPsdCore/QPsdLayerMaskAdjustmentLayerData>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QBuffer>
#include <QtCore/QDirIterator>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;
namespace PF = PolicyFixtures;

namespace {

// A layer mask section with vector mask parameters: density or feather
QPsdLayerMaskAdjustmentLayerData vectorMaskParameters(quint8 density, double feather)
{
    QByteArray data(16, '\0');            // rect
    data.append(char(0));                 // default colour
    data.append(char(0x10));              // flags: parameters
    if (feather > 0) {
        data.append(char(0x08));
        QByteArray f(8, '\0');
        quint64 bits;
        memcpy(&bits, &feather, sizeof(bits));
        qToBigEndian(bits, f.data());
        data.append(f);
    } else {
        data.append(char(0x04));
        data.append(char(density));
    }
    QByteArray section(4, '\0');
    qToBigEndian(quint32(data.size()), section.data());
    section.append(data);
    QBuffer buffer(&section);
    buffer.open(QIODevice::ReadOnly);
    return QPsdLayerMaskAdjustmentLayerData(&buffer);
}

PF::StrokeShapeOptions strokeOptions()
{
    PF::StrokeShapeOptions options;
    options.vectorStroke = true;
    return options;
}

QString writeMaskedStroke(const QString &dir, quint8 density, double feather)
{
    using namespace PF::detail;
    Layer shape = makeLayer(PF::StrokeShapeLayerName, PF::FeatureRect, QColor(), {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "SoCo", var(descriptor("null", { { "Clr ", rgb(PF::EffectsShapeFillColor) } })) },
        { "vmsk", rectangleVectorMask(PF::FeatureRect) },
        { "vstk", vectorStroke(strokeOptions()) },
    });
    shape.record.setLayerMaskAdjustmentLayerData(vectorMaskParameters(density, feather));
    return write(dir, u"masked_stroke.psd"_s, { pixelLayer(), shape }, mergedImage(), nullptr);
}

QString writeBadEffects(const QString &dir)
{
    using namespace PF::detail;
    const Layer shape = makeLayer(PF::EffectsShapeLayerName, PF::FeatureRect, QColor(), {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "SoCo", var(descriptor("null", { { "Clr ", rgb(PF::EffectsShapeFillColor) } })) },
        { "vmsk", rectangleVectorMask(PF::FeatureRect) },
        { "lfx2", effects({ { "OrGl", outerGlow() } }) },
    });
    const QString path = write(dir, u"bad_effects.psd"_s, { pixelLayer(), shape }, mergedImage(), nullptr);
    // The lfx2 reader skips a block of another object effects version
    // (it gives no descriptor): set the version after "lfx2" and its length
    QFile file(path);
    if (!file.open(QIODevice::ReadWrite))
        return {};
    QByteArray bytes = file.readAll();
    const qsizetype key = bytes.indexOf("lfx2");
    if (key < 0)
        return {};
    bytes[key + 4 + 4 + 3] = char(1);
    file.seek(0);
    file.write(bytes);
    return path;
}

QString writeKnockedOutShadow(const QString &dir)
{
    using namespace PF::detail;
    const QVariant shadow = var(descriptor("DrSh", {
        { "enab", true },
        { "present", true },
        { "showInDialog", true },
        { "Md  ", enumValue("BlnM", "Mltp") },
        { "Clr ", rgb(Qt::black) },
        { "Opct", unitFloat("#Prc", 75.0) },
        { "uglg", true },
        { "lagl", unitFloat("#Ang", 120.0) },
        { "Dstn", unitFloat("#Pxl", 5.0) },
        { "Ckmt", unitFloat("#Pxl", 0.0) },
        { "blur", unitFloat("#Pxl", 5.0) },
        { "Nose", unitFloat("#Prc", 0.0) },
        { "AntA", false },
        { "layerConceals", true },
    }));
    const Layer shape = makeLayer(PF::EffectsShapeLayerName, PF::FeatureRect, QColor(), {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "SoCo", var(descriptor("null", { { "Clr ", rgb(PF::EffectsShapeFillColor) } })) },
        { "vmsk", rectangleVectorMask(PF::FeatureRect) },
        { "tsly", QVariant::fromValue<quint8>(0) },
        { "lfx2", effects({ { "DrSh", shadow } }) },
    });
    return write(dir, u"knockout.psd"_s, { pixelLayer(), shape }, mergedImage(), nullptr);
}

} // namespace

class tst_ReactNativeReportFallbacks : public QObject
{
    Q_OBJECT
private slots:
    void vectorMaskFeatherStroke();
    void vectorMaskDensityStroke();
    void unreadableEffects();
    void knockoutShadowIsIntentional();

private:
    struct Result {
        QString reported;
        QString reportFile;
        QString tsx;
    };
    bool run(const QString &psd, Result *r);
};

bool tst_ReactNativeReportFallbacks::run(const QString &psd, Result *r)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    QTemporaryDir out;
    if (!plugin || !out.isValid())
        return false;
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    if (!plugin->exportTo(&model, out.path(), config))
        return false;
    r->reported = ReactNativeReport::reported(plugin);
    r->reportFile = ReactNativeReport::reportFile(out.path());
    QDirIterator it(out.filePath(u"components"_s), { u"*.tsx"_s }, QDir::Files);
    while (it.hasNext()) {
        QFile f(it.next());
        if (f.open(QIODevice::ReadOnly))
            r->tsx += QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    }
    return true;
}

void tst_ReactNativeReportFallbacks::vectorMaskFeatherStroke()
{
    QTemporaryDir dir;
    Result r;
    QVERIFY(run(writeMaskedStroke(dir.path(), 255, 4.0), &r));
    const QString line = u"layer '%1': stroke vector mask feather"_s.arg(QLatin1StringView(PF::StrokeShapeLayerName));
    QVERIFY2(r.reported.split(u'\n').contains(line), qPrintable(r.reported));
    QVERIFY2(r.reportFile.split(u'\n').contains(line), qPrintable(r.reportFile));
}

void tst_ReactNativeReportFallbacks::vectorMaskDensityStroke()
{
    QTemporaryDir dir;
    Result r;
    QVERIFY(run(writeMaskedStroke(dir.path(), 128, 0), &r));
    const QString line = u"layer '%1': stroke vector mask density"_s.arg(QLatin1StringView(PF::StrokeShapeLayerName));
    QVERIFY2(r.reported.split(u'\n').contains(line), qPrintable(r.reported));
    QVERIFY2(r.reportFile.split(u'\n').contains(line), qPrintable(r.reportFile));
}

void tst_ReactNativeReportFallbacks::unreadableEffects()
{
    QTemporaryDir dir;
    Result r;
    QVERIFY(run(writeBadEffects(dir.path()), &r));
    const QString line = u"layer '%1': layer effects"_s.arg(QLatin1StringView(PF::EffectsShapeLayerName));
    QVERIFY2(r.reported.split(u'\n').contains(line), qPrintable(r.reported));
    QVERIFY2(r.reportFile.split(u'\n').contains(line), qPrintable(r.reportFile));
}

void tst_ReactNativeReportFallbacks::knockoutShadowIsIntentional()
{
    QTemporaryDir dir;
    Result r;
    QVERIFY(run(writeKnockedOutShadow(dir.path()), &r));
    // Photoshop draws no shadow here: neither drawn nor reported
    QVERIFY2(!r.tsx.contains(u"boxShadow"_s), qPrintable(r.tsx));
    QVERIFY2(!r.reported.contains(u"drop shadow"_s), qPrintable(r.reported));
}

QTEST_MAIN(tst_ReactNativeReportFallbacks)
#include "tst_psdexporter_reactnative_report_fallbacks.moc"
