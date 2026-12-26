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
    // satin and bevel and emboss: left out of the layer's own pixels
    QTest::newRow("effect/satin") << u"effect/satin.psd"_s << u"Satin"_s << u"satin effect"_s << int(T::Image);
    QTest::newRow("bevel/emboss") << u"bevel/emboss.psd"_s << u"Bevel Layer"_s << u"bevel and emboss effect"_s << int(T::Image);
    QTest::newRow("bevel/pillow") << u"bevel/pillow.psd"_s << u"Pillow"_s << u"bevel and emboss effect"_s << int(T::Image);
    QTest::newRow("bevel/chisel_hard") << u"bevel/chisel_hard.psd"_s << u"ChiselHard"_s << u"bevel and emboss effect"_s << int(T::Image);
    QTest::newRow("bevel/outer") << u"bevel/outer.psd"_s << u"OuterBevel"_s << u"bevel and emboss effect"_s << int(T::Image);
    // feathered vector mask on a shape: the shape stays, no mask image
    QTest::newRow("mask/vector_mask_feather") << u"mask/vector_mask_feather.psd"_s << u"Feathered Vector"_s
                                              << u"vector mask feather"_s << int(T::Shape);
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

QTEST_MAIN(tst_PsdExporterLvglOmissionReport)
#include "tst_psdexporter_lvgl_omission_report.moc"
