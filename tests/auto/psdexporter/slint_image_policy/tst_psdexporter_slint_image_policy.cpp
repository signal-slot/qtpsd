// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Owner policy (2026-12-23, docs/export_policy.md): an exporter bakes nothing
// to an image. The Slint exporter may write a file under images/ only for an
// allowed case: an image layer (smart objects included), a linked image, a
// pattern fill tile, an adjustment LUT/weight image, the merged image of a
// PSD without layers, or a layer marked as image by export hint.
//
// The allowed file names are derived from the layer tree. Each written file
// must be one of them (QPsdExporterPlugin::imageFileName, with the image
// store's _N suffix for equal names), and a name may be written no more often
// than there are allowed sources for it. Only names are checked, not pixels.
//
// Every omission must also name a layer and an attribute and be listed in
// unsupported_attributes.txt. Export only; slint-viewer is not needed.

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdImageLayerItem>
#include <QtPsdGui/QPsdPatternFill>
#include <QtPsdGui/QPsdShapeLayerItem>

#include <QtCore/QFileInfo>
#include <QtCore/QHash>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <functional>

using namespace Qt::StringLiterals;

namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;

namespace {

// imageFileName() is protected: reach it through a derived class
struct Namer : QPsdExporterPlugin
{
    static QString name(const QString &n, const QString &f, const QByteArray &id = {})
    {
        return imageFileName(n, f, id);
    }
};

struct Allowed
{
    QHash<QString, int> names;   // file name -> number of allowed sources
    bool hasLayers = false;

    void add(const QString &name) { ++names[name]; }
};

void collect(QPsdExporterTreeItemModel *model, const QModelIndex &parent, Allowed *out)
{
    for (int i = 0; i < model->rowCount(parent); ++i) {
        const QModelIndex index = model->index(i, 0, parent);
        collect(model, index, out);
        const auto *item = model->layerItem(index);
        if (!item)
            continue;
        out->hasLayers = true;

        // An image layer, or a layer a person marked as image by export hint
        const auto hint = model->layerHint(index);
        const bool image = item->type() == QPsdAbstractLayerItem::Image;
        if (image || hint.type == QPsdExporterTreeItemModel::ExportHint::Merged) {
            const QString own = Namer::name(item->name(), u"PNG"_s);
            // The linked file of a smart object, written in its own format;
            // the layer's own name is the fallback when it cannot be written
            QString linkedName;
            if (const auto *layer = dynamic_cast<const QPsdImageLayerItem *>(item)) {
                const auto linked = layer->linkedFile();
                if (!linked.type.isEmpty())
                    linkedName = Namer::name(linked.name, QString::fromLatin1(linked.type.trimmed()),
                                             linked.uniqueId);
            }
            out->add(own);
            if (!linkedName.isEmpty() && linkedName != own)
                out->add(linkedName);
        }

        // The tile of a pattern fill or a pattern overlay, saved once per
        // pattern id
        if (const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(item)) {
            for (const QString &id : { shape->vscgPatternId(),
                                       shape->patternFill() ? shape->patternFill()->patternID() : QString() }) {
                if (id.isEmpty())
                    continue;
                const QString base = u"pattern_%1"_s.arg(id);
                out->names.insert(Namer::name(base, u"PNG"_s), 1);
                out->names.insert(Namer::name(base, u"PNG"_s, id.toUtf8()), 1);
            }
        }

        // Adjustment LUT and weight images
        if (item->type() == QPsdAbstractLayerItem::Adjustment) {
            out->add(Namer::name(item->name() + u"_lut"_s, u"PNG"_s));
            out->add(Namer::name(item->name() + u"_weight"_s, u"PNG"_s));
        }
    }
}

// The files below images/ that no allowed source accounts for. A second file
// of the same name is written as "name_1.png", "name_2.png", ...
QStringList violations(const QStringList &images, QHash<QString, int> names)
{
    static const QRegularExpression suffix(u"_[1-9]\\d*(\\.[^.]+)$"_s);
    QStringList rest, found;
    const auto take = [&names](const QString &name) {
        const auto it = names.find(name);
        if (it == names.end() || it.value() == 0)
            return false;
        --it.value();
        return true;
    };
    // Exact names first: a layer may itself be named like a suffixed file
    for (const QString &image : images) {
        if (!image.startsWith(u"images/"_s))
            found.append(image);
        else if (!take(image.mid(7)))
            rest.append(image);
    }
    for (const QString &image : std::as_const(rest)) {
        const QString base = image.mid(7);
        const QString stripped = QString(base).replace(suffix, u"\\1"_s);
        if (stripped == base || !take(stripped))
            found.append(image);
    }
    return found;
}

QStringList zooFiles(const QString &zoo)
{
    QStringList files;
    QDirIterator it(zoo, { u"*.psd"_s, u"*.psb"_s }, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        files.append(QDir(zoo).relativeFilePath(it.next()));
    files.sort();
    return files;
}

} // namespace

class tst_SlintImagePolicy : public QObject
{
    Q_OBJECT

    QString m_zoo;

private slots:
    void initTestCase();
    void coverage();
    void extraImageIsRejected();
    void exports_data();
    void exports();
    void noMergedImageWhenNoLayerDraws_data();
    void noMergedImageWhenNoLayerDraws();
    void mergedImageWithoutLayers();
    void patternStrokeReported();
};

void tst_SlintImagePolicy::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/layer/hidden.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
}

void tst_SlintImagePolicy::coverage()
{
    QVERIFY(zooFiles(m_zoo).size() > 100);
}

// The check itself: what it must not let through
void tst_SlintImagePolicy::extraImageIsRejected()
{
    const QHash<QString, int> names { { u"a.png"_s, 1 }, { u"b.png"_s, 2 } };
    QCOMPARE(violations({ u"images/a.png"_s, u"images/b.png"_s, u"images/b_1.png"_s }, names),
             QStringList());
    // A name no allowed source has
    QCOMPARE(violations({ u"images/a.png"_s, u"images/shape.png"_s }, names),
             QStringList { u"images/shape.png"_s });
    // One file more of an allowed name than it has sources
    QCOMPARE(violations({ u"images/a.png"_s, u"images/a_1.png"_s }, names),
             QStringList { u"images/a_1.png"_s });
    // An image outside images/
    QCOMPARE(violations({ u"a.png"_s }, names), QStringList { u"a.png"_s });
}

void tst_SlintImagePolicy::exports_data()
{
    QTest::addColumn<QString>("file");
    // One row per psd-zoo file, found on disk so none is missed
    for (const QString &file : zooFiles(QStringLiteral(PSD_ZOO_DIR)))
        QTest::newRow(qPrintable(file)) << file;
}

void tst_SlintImagePolicy::exports()
{
    QFETCH(QString, file);
    const QString psd = m_zoo + u'/' + file;

    QTemporaryDir out;
    const PolicyAssert::ExportResult r = PolicyAssert::exportWith(PolicyAssert::Slint, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));

    // The report of the export just made, as the exporter holds it
    const auto unsupported = QPsdExporterPlugin::plugin("Slint")->unsupportedAttributes();
    for (const auto &entry : unsupported) {
        QVERIFY2(!entry.layerName.isEmpty(), qPrintable(u"no layer name for "_s + entry.attribute));
        QVERIFY2(!entry.attribute.isEmpty(), qPrintable(u"no attribute for "_s + entry.layerName));
        QVERIFY2(PolicyAssert::isReported(r.unsupported, entry.layerName, entry.attribute),
                 qPrintable(u"not in unsupported_attributes.txt: "_s + entry.layerName
                            + u": "_s + entry.attribute));
    }

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    Allowed allowed;
    collect(&model, QModelIndex(), &allowed);
    // The merged image of a PSD without layers
    if (!allowed.hasLayers)
        allowed.add(u"merged.png"_s);

    // Every vector pattern stroke and pattern stroke effect is reported
    // (Slint names the latter "stroke effect" where it draws no border)
    std::function<void(const QModelIndex &)> strokes = [&](const QModelIndex &parent) {
        for (int i = 0; i < model.rowCount(parent); ++i) {
            const QModelIndex index = model.index(i, 0, parent);
            strokes(index);
            const auto *item = model.layerItem(index);
            const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(item);
            if (shape && shape->pen().style() != Qt::NoPen && !shape->strokePatternId().isEmpty()) {
                QVERIFY2(PA::isReported(r.unsupported, item->name(), u"pattern stroke"_s),
                         qPrintable(u"pattern stroke not reported: "_s + item->name()));
            }
            for (const auto *border : item->borders()) {
                if (!border->isEnable() || border->fillType() != QPsdBorder::Pattern)
                    continue;
                QVERIFY2(PA::isReported(r.unsupported, item->name(), u"pattern stroke effect"_s)
                             || PA::isReported(r.unsupported, item->name(), u"stroke effect"_s),
                         qPrintable(u"pattern stroke effect not reported: "_s + item->name()));
            }
        }
    };
    strokes({});

    const QStringList found = violations(r.images, allowed.names);
    // A row that fails here is a bake bug in the Slint exporter: mark it with
    // QEXPECT_FAIL and the layer name rather than loosening the check.
    QVERIFY2(found.isEmpty(),
             qPrintable(u"images written for no allowed case: "_s + found.join(u", "_s)));
}

void tst_SlintImagePolicy::noMergedImageWhenNoLayerDraws_data()
{
    QTest::addColumn<QString>("kind");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QString>("attribute"); // empty: nothing to report
    QTest::newRow("adjustment only") << u"adjustment"_s << u"Policy Levels"_s
                                     << u"adjustment layer Levels"_s;
    QTest::newRow("empty pixel layer") << u"empty"_s << u"Policy Empty"_s << u"layer image"_s;
    QTest::newRow("skipped layer") << u"skip"_s << u"Policy Pixel"_s << QString();
}

void tst_SlintImagePolicy::noMergedImageWhenNoLayerDraws()
{
    using namespace PF::detail;
    QFETCH(QString, kind);
    QFETCH(QString, layer);
    QFETCH(QString, attribute);

    Layer only = pixelLayer();
    if (kind == u"adjustment"_s) {
        only = makeLayer(PF::LevelsLayerName, QRect(), QColor(),
                         { { "lyid", layerId(PF::FeatureLayerId) }, { "levl", QVariantMap() } });
    } else if (kind == u"empty"_s) {
        only = makeLayer("Policy Empty", QRect(), QColor(), { { "lyid", layerId(PF::FeatureLayerId) } });
    }
    QTemporaryDir dir;
    QString error;
    const QString psd = write(dir.path(), u"nothing.psd"_s, { only },
                              mergedImage(PF::FeatureRect, PF::NoLayersSquareColor), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QCOMPARE(model.rowCount(), 1);
    QVERIFY(!guiModel.mergedImage().isNull());
    if (kind == u"skip"_s) {
        const QModelIndex index = model.index(0, 0);
        auto hint = model.layerHint(index);
        hint.type = QPsdExporterTreeItemModel::ExportHint::Skip;
        model.setLayerHint(index, hint);
    }

    auto *plugin = QPsdExporterPlugin::plugin("Slint");
    QTemporaryDir out;
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(plugin->exportTo(&model, out.path(), config));

    QVERIFY(!QFileInfo::exists(out.filePath(u"images/merged.png"_s)));
    QFile file(out.filePath(u"MainWindow.slint"_s));
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray code = file.readAll();
    QVERIFY2(!code.contains("Image {"), code.constData());

    QList<QPsdExporterPlugin::UnsupportedAttribute> expected;
    if (!attribute.isEmpty())
        expected.append({ layer, attribute });
    QCOMPARE(plugin->unsupportedAttributes(), expected);
}

void tst_SlintImagePolicy::mergedImageWithoutLayers()
{
    QTemporaryDir dir;
    QString error;
    const QString psd = PF::writeNoLayers(dir.path(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::Slint, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(r.images, QStringList { u"images/merged.png"_s });
    QVERIFY2(r.code.contains(u"images/merged.png"_s), qPrintable(r.code));
}

// The vector stroke of "Ellipse 1" is a pattern: the ellipse (a rounded Rectangle) keeps its fill,
// no stroke is drawn in its place and the pattern stroke is reported
void tst_SlintImagePolicy::patternStrokeReported()
{
    QTemporaryDir out;
    const PA::ExportResult r
        = PA::exportWith(PA::Slint, m_zoo + u"/shape/stroke_pattern_angle.psd"_s, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(PA::isReported(r.unsupported, u"Ellipse 1"_s, u"pattern stroke"_s),
             "pattern stroke not reported");
    QVERIFY2(r.code.contains(u"background: #ffffff;"_s), qPrintable(r.code));
    QVERIFY2(r.code.contains(u"border-radius: 70px;"_s), qPrintable(r.code));
    QVERIFY2(!r.code.contains(u"border-width"_s), qPrintable(r.code));
}

QTEST_MAIN(tst_SlintImagePolicy)
#include "tst_psdexporter_slint_image_policy.moc"
