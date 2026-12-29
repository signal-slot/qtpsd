// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Owner policy (2026-12-23): the SwiftUI and Images exporters keep the
// element, leave out the attribute they cannot express, report it with
// layer name + attribute (in memory and in unsupported_attributes.txt) and
// never generate an image for it.

#include "policyfixtures.h"

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;
namespace PF = PolicyFixtures;

namespace {

const QByteArray ImageEffectsName = "Images Effects Pixel";

// Pixel layer with an outer glow and a stroke effect
QString writeEffectsPixel(const QString &dir, QString *error)
{
    using namespace PF::detail;
    const Layer layer = makeLayer(ImageEffectsName, PF::FeatureRect, PF::MultiplyColor, {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "lfx2", effects({ { "OrGl", outerGlow() }, { "FrFX", stroke(Qt::red, 4.0) } }) },
    });
    return write(dir, u"images_effects.psd"_s, { pixelLayer(), layer }, mergedImage(), error);
}

} // namespace

class tst_PsdExporterSwiftUIImagesReport : public QObject
{
    Q_OBJECT
private slots:
    void swiftuiEffectsShape();
    void swiftuiDissolve();
    void imagesEffects();
    void imagesBlend();

private:
    struct Result {
        QStringList attributes;          // reported for the layer, in memory
        QStringList fileAttributes;      // lines of the report file for the layer
        QStringList otherLayers;         // layers reported besides it
        QString swift;
        QStringList files;               // every file under the output directory
    };
    bool run(const char *plugin, const QString &psd, const QString &layer, Result *r);
};

bool tst_PsdExporterSwiftUIImagesReport::run(const char *pluginName, const QString &psd,
                                             const QString &layer, Result *r)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    auto *plugin = QPsdExporterPlugin::plugin(pluginName);
    if (!plugin)
        return false;
    QTemporaryDir out;
    if (!out.isValid())
        return false;
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    if (!plugin->exportTo(&model, out.path(), config))
        return false;

    for (const auto &u : plugin->unsupportedAttributes()) {
        if (u.layerName == layer)
            r->attributes.append(u.attribute);
        else
            r->otherLayers.append(u.layerName);
    }
    QFile report(QDir(out.path()).filePath(QPsdExporterPlugin::unsupportedReportFileName()));
    if (!report.open(QIODevice::ReadOnly | QIODevice::Text))
        return false; // the report must be written
    for (const QString &line : QString::fromUtf8(report.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n")).split(u'\n', Qt::SkipEmptyParts)) {
        const auto fields = line.split(u'\t');
        if (fields.size() == 2 && fields.at(0) == layer)
            r->fileAttributes.append(fields.at(1));
    }
    QFile swift(QDir(out.path()).filePath(u"Views/MainView.swift"_s));
    if (swift.open(QIODevice::ReadOnly | QIODevice::Text))
        r->swift = QString::fromUtf8(swift.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    QDirIterator it(out.path(), QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        r->files.append(QDir(out.path()).relativeFilePath(it.next()));
    r->attributes.sort();
    r->fileAttributes.sort();
    return true;
}

void tst_PsdExporterSwiftUIImagesReport::swiftuiEffectsShape()
{
    QTemporaryDir tmp;
    QString error;
    const QString psd = PF::writeEffectsShape(tmp.path(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));
    Result r;
    QVERIFY(run("SwiftUI", psd, QString::fromLatin1(PF::EffectsShapeLayerName), &r));
    const QStringList expected = { u"outer glow effect"_s, u"stroke effect"_s };
    QCOMPARE(r.attributes, expected);
    QCOMPARE(r.fileAttributes, expected);
    // The shape stays a native view; no image is generated for it
    QVERIFY2(r.swift.contains(u"Rectangle"_s) || r.swift.contains(u"Shape"_s), qPrintable(r.swift));
    for (const QString &f : std::as_const(r.files))
        QVERIFY2(!f.contains(u"Effects_Shape"_s, Qt::CaseInsensitive) && !f.contains(u"baked"_s),
                 qPrintable(f));
    QVERIFY(!r.otherLayers.contains(QString::fromLatin1(PF::PixelLayerName)));
}

void tst_PsdExporterSwiftUIImagesReport::swiftuiDissolve()
{
    QTemporaryDir tmp;
    QString error;
    const QString psd = PF::writeDissolve(tmp.path(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));
    Result r;
    QVERIFY(run("SwiftUI", psd, QString::fromLatin1(PF::DissolveLayerName), &r));
    QVERIFY2(r.attributes.contains(u"blend mode Dissolve"_s), qPrintable(r.attributes.join(u',')));
    QCOMPARE(r.fileAttributes, r.attributes);
    // The layer stays an Image view backed by its own asset
    QVERIFY2(r.swift.contains(u"Image(\""_s), qPrintable(r.swift));
    QVERIFY(!r.files.filter(u"baked"_s).size());
}

void tst_PsdExporterSwiftUIImagesReport::imagesEffects()
{
    QTemporaryDir tmp;
    QString error;
    const QString psd = writeEffectsPixel(tmp.path(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));
    Result r;
    QVERIFY(run("images", psd, QString::fromLatin1(ImageEffectsName), &r));
    const QStringList expected = { u"outer glow effect"_s, u"stroke effect"_s };
    QCOMPARE(r.attributes, expected);
    QCOMPARE(r.fileAttributes, expected);
    // The layer's own pixels are written (the element is kept)...
    QVERIFY2(r.files.contains(QString::fromLatin1(ImageEffectsName) + u".png"_s),
             qPrintable(r.files.join(u',')));
    // ...and only the pixel layers' PNGs exist: no extra baked image
    QCOMPARE(r.files.filter(u".png"_s).size(), 2); // the pixel layer and this layer
    QVERIFY(!r.otherLayers.contains(QString::fromLatin1(PF::PixelLayerName)));
}

void tst_PsdExporterSwiftUIImagesReport::imagesBlend()
{
    QTemporaryDir tmp;
    QString error;
    const QString psd = PF::writeMultiplyBlend(tmp.path(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));
    Result r;
    QVERIFY(run("images", psd, QString::fromLatin1(PF::MultiplyLayerName), &r));
    const QStringList expected = { u"blend mode Multiply"_s };
    QCOMPARE(r.attributes, expected);
    QCOMPARE(r.fileAttributes, expected);
    QVERIFY(r.files.contains(QString::fromLatin1(PF::MultiplyLayerName) + u".png"_s));
}

QTEST_MAIN(tst_PsdExporterSwiftUIImagesReport)
#include "tst_psdexporter_swiftui_images_report.moc"
