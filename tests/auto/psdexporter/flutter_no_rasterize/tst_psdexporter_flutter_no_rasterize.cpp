// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// No-rasterization policy (owner, 2026-12-23) for the Flutter exporter: what
// Flutter cannot express natively stays unsupported. The element is kept, only
// the unsupported attribute is omitted and every omission is reported as
// layer name + attribute. Images are written only for image layers, linked
// images, pattern fills, adjustment LUT/weight images, the merged image of a
// PSD without layers and layers marked as image by export hint; layer-mask
// channel images count as mask data.
//
// The files are Photoshop-authored psd-zoo files. The facts asserted (layer
// types, names, visibility) are the ones qtpsd decodes from them. The test
// checks the export only, so it needs no Flutter SDK.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdImageLayerItem>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QSet>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

class tst_PsdExporterFlutterNoRasterize : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void keepsElementsAndReports_data();
    void keepsElementsAndReports();

private:
    QString m_zoo;
};

namespace {

void collect(const QPsdExporterTreeItemModel &model, const QModelIndex &parent,
             QList<const QPsdAbstractLayerItem *> *out)
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        if (const auto *item = model.layerItem(index))
            out->append(item);
        collect(model, index, out);
    }
}

// Asset file names are written from the layer name (snake case, or a hash of
// it when the name is not plain ASCII); a numeric suffix may keep them unique.
// Compare on letters and digits only.
QString squeeze(const QString &s)
{
    QString r;
    for (const QChar c : s)
        if (c.isLetterOrNumber() && c.unicode() < 128)
            r += c.toLower();
    return r;
}

bool matchesImageLayer(const QString &stem, const QList<const QPsdAbstractLayerItem *> &layers)
{
    static const QRegularExpression hashed(u"^[0-9a-f]{16}"_s);
    for (const auto *item : layers) {
        if (item->type() != QPsdAbstractLayerItem::Image)
            continue;
        QStringList names = { item->name() };
        if (const auto *image = dynamic_cast<const QPsdImageLayerItem *>(item)) {
            const auto linked = image->linkedFile();
            if (!linked.type.isEmpty())
                names << QFileInfo(linked.name).completeBaseName();
        }
        for (const QString &n : std::as_const(names)) {
            const QString expected = squeeze(n);
            if (!expected.isEmpty() && squeeze(stem).startsWith(expected))
                return true;
            if (expected.size() < n.size() && hashed.match(stem).hasMatch())
                return true;
        }
    }
    return false;
}

} // namespace

void tst_PsdExporterFlutterNoRasterize::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/text/single_text_layer.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
}

void tst_PsdExporterFlutterNoRasterize::keepsElementsAndReports_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QStringList>("reported"); // "layer name|attribute" entries that must be reported

    // Text stays Text widgets; nothing the text carries is baked
    for (const char *name : { "single_text_layer", "rotated", "vertical", "all_caps", "tracking",
                              "emoji", "with_effect", "drop_shadow", "on_shape" })
        QTest::newRow(qPrintable(u"text/"_s + QLatin1StringView(name)))
            << u"text/%1.psd"_s.arg(QLatin1StringView(name)) << QStringList();
    // Fills and strokes Flutter cannot paint: the shape stays, the attribute is omitted
    QTest::newRow("gradient stroke") << u"shape/stroke_gradient.psd"_s
                                     << QStringList{ u"Gradient Stroke|gradient stroke"_s };
    QTest::newRow("pattern stroke") << u"shape/stroke_pattern_angle.psd"_s
                                    << QStringList{ u"Ellipse 1|pattern stroke"_s };
    QTest::newRow("pattern fill shape") << u"shape/pattern_fill_angle.psd"_s
                                        << QStringList{ u"Ellipse 1|pattern fill"_s };
    QTest::newRow("diamond gradient") << u"fill/gradient_diamond.psd"_s
                                      << QStringList{ u"Diamond Gradient|diamond gradient fill"_s };
    QTest::newRow("pattern fill layer") << u"fill/pattern.psd"_s
                                        << QStringList{ u"Pattern Fill|pattern fill"_s };
    QTest::newRow("gradient fill") << u"shape/gradient_fill.psd"_s << QStringList();
    QTest::newRow("no fill") << u"shape/no_fill.psd"_s << QStringList();
    // Layer effects
    // Satin and inner glow are drawn natively over the unbaked layer asset
    // (flutter_inner_effects): nothing to report
    QTest::newRow("satin") << u"effect/satin.psd"_s << QStringList();
    QTest::newRow("inner glow") << u"effect/inner_glow.psd"_s << QStringList();
    QTest::newRow("pattern overlay") << u"effect/pattern_overlay_angle.psd"_s
                                     << QStringList{ u"Rectangle 1|pattern overlay effect"_s };
    QTest::newRow("color overlay") << u"effect/color_overlay.psd"_s << QStringList();
    QTest::newRow("multiple effects") << u"effect/multiple_effects.psd"_s << QStringList();
    QTest::newRow("knockout shadow") << u"effect/drop_shadow_knockout.psd"_s << QStringList();
    QTest::newRow("gradient stroke effect") << u"effect/stroke_gradient.psd"_s << QStringList();
    QTest::newRow("knockout") << u"effect/knockout_deep.psd"_s << QStringList();
    // Blend modes
    for (const char *name : { "multiply", "dissolve", "hue", "linearlight" })
        QTest::newRow(qPrintable(u"blend/"_s + QLatin1StringView(name)))
            << u"blend_mode/%1.psd"_s.arg(QLatin1StringView(name)) << QStringList();
    // Groups and masks
    for (const char *name : { "passthrough", "nested_groups_blend", "blend_mode", "with_vector_mask" })
        QTest::newRow(qPrintable(u"group/"_s + QLatin1StringView(name)))
            << u"group/%1.psd"_s.arg(QLatin1StringView(name)) << QStringList();
    QTest::newRow("mask/mask") << u"mask/mask.psd"_s << QStringList();
    QTest::newRow("mask/density") << u"mask/density.psd"_s << QStringList();
    QTest::newRow("mask/clipping_mask") << u"mask/clipping_mask.psd"_s << QStringList();
}

void tst_PsdExporterFlutterNoRasterize::keepsElementsAndReports()
{
    QFETCH(QString, file);
    QFETCH(QStringList, reported);
    if (!QFileInfo::exists(m_zoo + "/" + file))
        QSKIP("file is not in the psd-zoo checkout");

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/" + file);
    QVERIFY(model.rowCount() > 0);
    QList<const QPsdAbstractLayerItem *> layers;
    collect(model, {}, &layers);
    qsizetype visibleText = 0;
    QSet<QString> layerNames;
    bool hasImageLayer = false;
    for (const auto *l : std::as_const(layers)) {
        layerNames.insert(l->name());
        if (l->type() == QPsdAbstractLayerItem::Text && l->isVisible())
            ++visibleText;
        hasImageLayer = hasImageLayer || l->type() != QPsdAbstractLayerItem::Folder;
    }
    QVERIFY(hasImageLayer);

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto *exporter = QPsdExporterPlugin::plugin("Flutter");
    QVERIFY(exporter->exportTo(&model, out.path(), config));

    QFile dartFile(out.filePath("main_window.dart"));
    QVERIFY(dartFile.open(QIODevice::ReadOnly));
    const QString dart = QString::fromUtf8(dartFile.readAll());
    QVERIFY(!dart.isEmpty());

    // 1. every written image belongs to an allowed kind: an image layer, a
    //    pattern, an adjustment LUT/weight image or layer-mask data. (The
    //    merged image of a PSD without layers is not among these files.)
    const QStringList files = QDir(out.filePath("assets/images")).entryList(QDir::Files);
    for (const QString &f : files) {
        const QString stem = QFileInfo(f).completeBaseName();
        const bool allowed = matchesImageLayer(stem, layers)
            || stem.endsWith(u"_pattern"_s) || stem.endsWith(u"_lut"_s) || stem.endsWith(u"_weight"_s)
            || stem.contains(u"mask"_s);
        QVERIFY2(allowed, qPrintable(u"%1: %2 is not an image layer, pattern, LUT or mask image"_s.arg(file, f)));
    }
    // ... and every reference in the Dart code is one of the written files
    static const QRegularExpression assetRe(uR"re(assets/images/([^"]+)")re"_s);
    for (auto it = assetRe.globalMatch(dart); it.hasNext();) {
        const QString ref = it.next().captured(1);
        QVERIFY2(files.contains(ref), qPrintable(u"%1: reference to a missing asset %2"_s.arg(file, ref)));
    }

    // 2. an image layer's asset is its own pixels: no effect, blend or shape
    //    is baked into it (a raster mask is mask data and may change the alpha)
    for (const auto *l : std::as_const(layers)) {
        if (l->type() != QPsdAbstractLayerItem::Image || !l->layerMask().isNull() || l->fillOpacity() < 1)
            continue;
        const QString expectedStem = squeeze(l->name());
        for (const QString &f : files) {
            if (squeeze(QFileInfo(f).completeBaseName()) != expectedStem)
                continue;
            const QImage asset(out.filePath("assets/images/" + f));
            QCOMPARE(asset.convertToFormat(QImage::Format_ARGB32),
                     l->image().convertToFormat(QImage::Format_ARGB32));
        }
    }

    // 3. text stays text
    static const QRegularExpression textRe(uR"re(\b(?:Text|RichText|Text\.rich)\()re"_s);
    qsizetype textWidgets = 0;
    for (auto it = textRe.globalMatch(dart); it.hasNext(); it.next())
        ++textWidgets;
    QVERIFY2(textWidgets >= visibleText,
             qPrintable(u"%1: %2 text layers but %3 text widgets"_s.arg(file).arg(visibleText).arg(textWidgets)));

    // 4. every omission names an existing layer and its attribute, and is
    //    in the report file as well
    const auto unsupported = exporter->unsupportedAttributes();
    QFile reportFile(out.filePath(QPsdExporterPlugin::unsupportedReportFileName()));
    QString report;
    if (reportFile.open(QIODevice::ReadOnly))
        report = QString::fromUtf8(reportFile.readAll());
    for (const auto &u : unsupported) {
        QVERIFY2(!u.attribute.isEmpty(), qPrintable(file));
        QVERIFY2(layerNames.contains(u.layerName), qPrintable(u"%1: omission of an unknown layer '%2'"_s.arg(file, u.layerName)));
        QVERIFY2(report.contains(u.layerName + u'\t' + u.attribute), qPrintable(u"%1: not in the report file: %2"_s.arg(file, u.attribute)));
    }
    for (const QString &entry : std::as_const(reported)) {
        const QStringList parts = entry.split(u'|');
        QVERIFY2(unsupported.contains(QPsdExporterPlugin::UnsupportedAttribute{ parts.at(0), parts.at(1) }),
                 qPrintable(u"%1: '%2' %3 is not reported"_s.arg(file, parts.at(0), parts.at(1))));
    }
}

QTEST_MAIN(tst_PsdExporterFlutterNoRasterize)
#include "tst_psdexporter_flutter_no_rasterize.moc"
