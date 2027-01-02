// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Owner policy (2026-12-23): what LVGL cannot express natively stays
// unsupported. Each row exports a psd-zoo file with the LVGL plugin (no
// rendering, no lvgl_capture build) and checks that
//  - the report holds (layer name, attribute) in the QPsdUnsupportedNames form
//    of docs/export_unsupported_inventory.md, and
//  - no image stands in for the omitted attribute: the only files below
//    images/ are those of image layers (their own pixels), never a baked
//    or merged cut of a text or shape layer.
// Only psd-zoo files are used; nothing is compared with a rendering.

#include "lvglcapture.h"

#include <QtCore/QTemporaryDir>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtTest/QtTest>

#include <functional>

using namespace Qt::Literals::StringLiterals;

namespace {

// Layer names carry NUL / length-prefix artifacts in some environments:
// compare without control characters
QString clean(const QString &name)
{
    QString s;
    for (const QChar c : name) {
        if (c.unicode() >= 0x20)
            s.append(c);
    }
    return s.trimmed();
}

QString squash(const QString &s)
{
    QString r;
    for (const QChar c : s) {
        if (c.isLetterOrNumber())
            r.append(c.toLower());
    }
    return r;
}

} // namespace

class tst_PsdExporterLvglOmissionReport : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void omissionsAreReported_data();
    void omissionsAreReported();
    void hiddenAdjustments_data();
    void hiddenAdjustments();
    void hardEdgesAreDrawn_data();
    void hardEdgesAreDrawn();

private:
    QString m_zoo;
};

void tst_PsdExporterLvglOmissionReport::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + u"/text_warp/arc.psd"_s))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("LVGL"));
}

void tst_PsdExporterLvglOmissionReport::omissionsAreReported_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QString>("attribute");
    QTest::addColumn<int>("layerType"); // QPsdAbstractLayerItem::Type of the layer

    using T = QPsdAbstractLayerItem;
    // text warp: the text stays a label
    QTest::newRow("text_warp/arc") << u"text_warp/arc.psd"_s << u"WarpArc"_s << u"text warp"_s << int(T::Text);
    QTest::newRow("text_warp/flag") << u"text_warp/flag.psd"_s << u"WarpFlag"_s << u"text warp"_s << int(T::Text);
    QTest::newRow("text_warp/wave") << u"text_warp/wave.psd"_s << u"WarpWave"_s << u"text warp"_s << int(T::Text);
    // bevel and emboss outside the layer's box or on its stroke: left out
    // (inner bevel, emboss and pillow emboss: tst_psdexporter_lvgl_bake_caps)
    QTest::newRow("bevel/stroke_emboss") << u"bevel/stroke_emboss.psd"_s << u"StrokeEmboss"_s << u"bevel and emboss effect"_s << int(T::Image);
    QTest::newRow("bevel/outer") << u"bevel/outer.psd"_s << u"OuterBevel"_s << u"bevel and emboss effect"_s << int(T::Image);
    // feathered vector mask on a shape: the shape stays, no mask image
    QTest::newRow("mask/vector_mask_feather") << u"mask/vector_mask_feather.psd"_s << u"Feathered Vector"_s
                                              << u"vector mask feather"_s << int(T::Shape);
    // layer knockout: the layer stays, blended with all that is beneath it
    for (const char *file : { "effect/knockout_shallow", "effect/knockout_deep" })
        QTest::newRow(file) << QString::fromLatin1(file) + u".psd"_s << u"Knockout"_s << u"knockout"_s << int(T::Image);
    // adjustment layers by Photoshop's names, not by their keys; Clarity and
    // Dehaze is partly drawn (outputRadialAdjustment)
    for (const char *file : { "adjustment/clarity_dehaze_max", "adjustment/clarity_negative" })
        QTest::newRow(file) << QString::fromLatin1(file) + u".psd"_s << u"Clarity and dehaze 1"_s
                            << u"adjustment layer Clarity and Dehaze"_s << int(T::Adjustment);
    QTest::newRow("adjustment/grain") << u"adjustment/grain.psd"_s << u"Grain 1"_s << u"adjustment layer Grain"_s
                                      << int(T::Adjustment);
}

void tst_PsdExporterLvglOmissionReport::omissionsAreReported()
{
    QFETCH(QString, file);
    QFETCH(QString, layer);
    QFETCH(QString, attribute);
    QFETCH(int, layerType);

    const QString psd = m_zoo + u'/' + file;
    QVERIFY2(QFileInfo::exists(psd), qPrintable(psd));

    // The layers as Photoshop stored them
    int imageLayers = 0;
    bool found = false;
    {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&guiModel);
        model.load(psd);
        QVERIFY(!model.size().isEmpty());
        std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
            for (int row = 0; row < model.rowCount(parent); ++row) {
                const QModelIndex index = model.index(row, 0, parent);
                const auto *item = model.layerItem(index);
                if (!item)
                    continue;
                if (item->type() == QPsdAbstractLayerItem::Image)
                    ++imageLayers;
                if (clean(item->name()) == layer && int(item->type()) == layerType)
                    found = true;
                walk(index);
            }
        };
        walk({});
    }
    QVERIFY2(found, qPrintable(u"layer \"%1\" of the expected type is not in %2"_s.arg(layer, file)));

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const auto r = LvglCapture::exportLvgl(psd, out.path() + u"/export"_s);
    QVERIFY2(r.ok, qPrintable(r.error));

    // (layer name, attribute) is in the report
    QStringList seen;
    bool reported = false;
    for (const auto &e : r.report) {
        seen << u"%1: %2"_s.arg(clean(e.layerName), e.attribute);
        if (clean(e.layerName) == layer && e.attribute == attribute)
            reported = true;
    }
    QVERIFY2(reported, qPrintable(u"\"%1\" / \"%2\" is not reported; report: %3"_s
                                      .arg(layer, attribute, seen.join(u"; "_s))));

    // No image stands in for the attribute
    QVERIFY2(r.images.size() <= imageLayers,
             qPrintable(u"%1 image files for %2 image layers: %3"_s
                            .arg(r.images.size()).arg(imageLayers).arg(r.images.join(u", "_s))));
    for (const QString &img : r.images) {
        const QString base = squash(QFileInfo(img).completeBaseName());
        QVERIFY2(!base.contains(u"baked"_s) && !base.contains(u"merged"_s), qPrintable(img));
        // a text or shape layer never gets an image under its name
        if (layerType != int(QPsdAbstractLayerItem::Image))
            QVERIFY2(base != squash(layer), qPrintable(img));
    }
}

// A hidden adjustment layer changes nothing, so leaving it out is no omission
void tst_PsdExporterLvglOmissionReport::hiddenAdjustments_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("disabled") << u"adjustment/disabled.psd"_s;
    QTest::newRow("grain_hidden") << u"adjustment/grain_hidden.psd"_s;
}

void tst_PsdExporterLvglOmissionReport::hiddenAdjustments()
{
    QFETCH(QString, file);
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const auto r = LvglCapture::exportLvgl(m_zoo + u'/' + file, out.path() + u"/export"_s);
    QVERIFY2(r.ok, qPrintable(r.error));
    for (const auto &e : r.report)
        QVERIFY2(!e.attribute.startsWith(u"adjustment layer"_s), qPrintable(e.layerName + u": "_s + e.attribute));
}

// Anti-aliasing None is drawn by a threshold on the glyphs of the text's font
// file; the built-in Montserrat keeps its smooth edges
void tst_PsdExporterLvglOmissionReport::hardEdgesAreDrawn_data()
{
    QTest::addColumn<bool>("fontFiles");
    QTest::newRow("font file") << true;
    QTest::newRow("Montserrat") << false;
}

void tst_PsdExporterLvglOmissionReport::hardEdgesAreDrawn()
{
    QFETCH(bool, fontFiles);
    const QByteArray before = qgetenv("QTPSD_LVGL_TTF_FONTS");
    if (fontFiles)
        qunsetenv("QTPSD_LVGL_TTF_FONTS");
    else
        qputenv("QTPSD_LVGL_TTF_FONTS", "0");
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const auto r = LvglCapture::exportLvgl(m_zoo + u"/text/anti_alias_none.psd"_s, out.path() + u"/export"_s);
    if (before.isNull())
        qunsetenv("QTPSD_LVGL_TTF_FONTS");
    else
        qputenv("QTPSD_LVGL_TTF_FONTS", before);
    QVERIFY2(r.ok, qPrintable(r.error));
    if (fontFiles && r.fonts.isEmpty())
        QSKIP("the font of the text (Roboto) is not installed");
    QCOMPARE(r.fonts.isEmpty(), !fontFiles);
    bool reported = false;
    for (const auto &e : r.report)
        reported = reported || (clean(e.layerName) == "NoAA"_L1 && e.attribute == "anti-aliasing None"_L1);
    QCOMPARE(reported, !fontFiles);
}

QTEST_MAIN(tst_PsdExporterLvglOmissionReport)
#include "tst_psdexporter_lvgl_omission_report.moc"
