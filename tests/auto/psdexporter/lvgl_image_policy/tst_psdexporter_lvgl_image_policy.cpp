// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Owner policy (2026-12-23): an exporter bakes nothing to an image. The LVGL
// exporter may write an image file only for an allowed exception: an image
// layer, a linked image, a layer marked as image by export hint, the merged
// image of a PSD without layers, the tile of a pattern fill or pattern
// overlay (and adjustment LUT images, which the exporter does not write today). The allowed set is derived from
// the layer tree; each file written must be the file name one of those
// layers produces (QPsdExporterPlugin::imageFileName, with the image store's
// _N suffix for equal names).
//
// Export only, no capture. Violations are real bake bugs and are marked
// QEXPECT_FAIL in images() with the layer name; lvgl.cpp is not changed here.

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtPsdGui/QPsdImageLayerItem>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdPatternFill>
#include <QtPsdGui/QPsdShapeLayerItem>

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QSet>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImageReader>
#include <QtGui/QPainter>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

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
    QSet<QString> names;   // file names an allowed layer produces
    bool hasLayers = false;
    QStringList reasons;
};

void collect(QPsdExporterTreeItemModel *model, const QModelIndex &parent, Allowed *out)
{
    for (int i = 0; i < model->rowCount(parent); ++i) {
        const QModelIndex index = model->index(i, 0, parent);
        const auto *item = model->layerItem(index);
        if (item) {
            out->hasLayers = true;
            const auto hint = model->layerHint(index);
            bool allowed = false;
            if (item->type() == QPsdAbstractLayerItem::Image) {
                allowed = true;
                if (const auto *image = dynamic_cast<const QPsdImageLayerItem *>(item)) {
                    const auto linked = image->linkedFile();
                    if (!linked.type.isEmpty())
                        out->names.insert(Namer::name(
                                linked.name, QString::fromLatin1(linked.type.trimmed()), linked.uniqueId));
                }
            }
            // The tile of a pattern fill, saved once per pattern id
            if (const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(item)) {
                const QString patternId = shape->vscgPatternId();
                if (!patternId.isEmpty())
                    out->names.insert(Namer::name(u"pattern_%1"_s.arg(patternId), u"PNG"_s, patternId.toUtf8()));
            }
            // The tile of a pattern stroke: a shape's own one or the stroke effect
            if (const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(item)) {
                const QPsdBorder *border = item->border();
                const QString effectId = border && border->patternFill() ? border->patternFill()->patternID() : QString();
                for (const QString &patternId : { shape->strokePatternId(), effectId }) {
                    if (!patternId.isEmpty())
                        out->names.insert(Namer::name(u"pattern_%1"_s.arg(patternId), u"PNG"_s, patternId.toUtf8()));
                }
            }
            // The tile of a pattern overlay effect, under the same name
            if (const QPsdPatternFill *overlay = item->patternFill(); overlay && !overlay->patternID().isEmpty()) {
                const QString patternId = overlay->patternID();
                out->names.insert(Namer::name(u"pattern_%1"_s.arg(patternId), u"PNG"_s, patternId.toUtf8()));
            }
            // A layer a person marked as image by export hint
            if (hint.type == QPsdExporterTreeItemModel::ExportHint::Merged
                || !hint.imageSource.isEmpty())
                allowed = true;
            if (allowed) {
                out->names.insert(Namer::name(item->name(), u"PNG"_s));
                out->reasons.append(item->name());
            }
        }
        collect(model, index, out);
    }
}

// "name.png" is written as "name.png", "name_1.png", ...
bool isAllowedFile(const QString &file, const Allowed &allowed)
{
    const QString base = QFileInfo(file).fileName();
    if (allowed.names.contains(base))
        return true;
    static const QRegularExpression suffix(u"_\\d+(\\.[^.]+)$"_s);
    const QString stripped = QString(base).replace(suffix, u"\\1"_s);
    return allowed.names.contains(stripped);
}

// One lv_image of the generated code
struct ImageObject
{
    QString parent;
    QPoint pos;
    QSize size;
    QString file; // below images/
};

QList<ImageObject> imageObjects(const QString &code)
{
    static const QRegularExpression create(u"lv_obj_t \\* (obj_\\d+) = lv_image_create\\((\\w+)\\);"_s);
    QList<ImageObject> objects;
    for (auto it = create.globalMatch(code); it.hasNext();) {
        const auto match = it.next();
        const auto call = [&](const QString &function, const QString &arguments) {
            return QRegularExpression(u"%1\\(%2, %3\\);"_s.arg(function, match.captured(1), arguments))
                    .match(code);
        };
        const auto pos = call(u"lv_obj_set_pos"_s, u"(-?\\d+), (-?\\d+)"_s);
        const auto size = call(u"lv_obj_set_size"_s, u"(\\d+), (\\d+)"_s);
        const auto src = call(u"lv_image_set_src"_s, u"\"A:images/([^\"]+)\""_s);
        objects.append({ match.captured(2),
                         QPoint(pos.captured(1).toInt(), pos.captured(2).toInt()),
                         QSize(size.captured(1).toInt(), size.captured(2).toInt()),
                         src.captured(1) });
    }
    return objects;
}

// Every PNG of the export is at most 16383 px wide, and the lv_images of each
// parent, in order, cover one of the layer images without gap or overlap
void checkTiles(const PolicyAssert::ExportResult &r, QList<QImage> layers)
{
    constexpr int MaxWidth = 16383;
    for (const QString &file : r.images) {
        const QImage png(r.dir + u'/' + file);
        QVERIFY2(!png.isNull(), qPrintable(file));
        QVERIFY2(png.width() <= MaxWidth, qPrintable(file));
    }

    QStringList parents;
    QHash<QString, QList<ImageObject>> tiles;
    for (const ImageObject &object : imageObjects(r.code)) {
        if (!tiles.contains(object.parent))
            parents.append(object.parent);
        tiles[object.parent].append(object);
    }
    QCOMPARE(parents.size(), layers.size());
    for (const QString &parent : std::as_const(parents)) {
        QImage joined;
        int x = 0;
        for (const ImageObject &tile : std::as_const(tiles[parent])) {
            const QImage png(r.dir + u"/images/"_s + tile.file);
            QVERIFY2(!png.isNull(), qPrintable(tile.file));
            QCOMPARE(tile.pos, QPoint(x, 0));
            QCOMPARE(tile.size, png.size());
            if (joined.isNull())
                joined = png.convertToFormat(QImage::Format_ARGB32);
            else {
                QCOMPARE(png.height(), joined.height());
                QImage wider(x + png.width(), png.height(), QImage::Format_ARGB32);
                wider.fill(Qt::transparent);
                QPainter painter(&wider);
                painter.setCompositionMode(QPainter::CompositionMode_Source);
                painter.drawImage(0, 0, joined);
                painter.drawImage(x, 0, png);
                painter.end();
                joined = wider;
            }
            x += png.width();
        }
        const qsizetype found = layers.indexOf(joined);
        QVERIFY2(found >= 0, "the tiles do not give back a layer image");
        layers.removeAt(found);
    }
}

// A pixel layer whose colors change along x, so that its tiles differ
PolicyFixtures::detail::Layer wideLayer(const QByteArray &name, int width, int seed,
                                        QHash<QByteArray, QVariant> ali = {})
{
    using namespace PolicyFixtures::detail;
    constexpr int Height = 3;
    ali.insert("lyid", layerId(seed));
    Layer layer = makeLayer(name, QRect(0, 0, width, Height), QColor(Qt::red), ali);
    QByteArray green(qsizetype(width) * Height, 0);
    for (qsizetype i = 0; i < green.size(); ++i)
        green[i] = char((i % width) / 251 + seed * 7);
    layer.channels.setChannelData(QPsdChannelInfo::Green, green);
    return layer;
}

QList<QImage> layerImages(const QString &psd)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QList<QImage> images;
    for (int row = 0; row < model.rowCount(); ++row) {
        if (const auto *item = model.layerItem(model.index(row, 0)))
            images.append(item->image().convertToFormat(QImage::Format_ARGB32));
    }
    return images;
}

// A PSD without layers, of a size of its own: a merged image whose colors
// change along x
QString writeWideNoLayers(const QString &dir, const QImage &merged)
{
    const int w = merged.width();
    const int h = merged.height();
    QByteArray planes(qsizetype(w) * h * 3, 0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const QRgb p = merged.pixel(x, y);
            const qsizetype i = qsizetype(y) * w + x;
            planes[i] = char(qRed(p));
            planes[i + qsizetype(w) * h] = char(qGreen(p));
            planes[i + 2 * qsizetype(w) * h] = char(qBlue(p));
        }
    }
    QPsdImageData data;
    data.setWidth(w);
    data.setHeight(h);
    data.setOpacity(255);
    data.setImageData(planes);

    QPsdFileHeader header = PolicyFixtures::detail::header();
    header.setWidth(w);
    header.setHeight(h);
    QPsdWriter writer;
    writer.setFileHeader(header);
    writer.setColorModeData(QPsdColorModeData());
    writer.setImageResources(QPsdImageResources());
    writer.setLayerAndMaskInformation(QPsdLayerAndMaskInformation());
    writer.setImageData(data);
    writer.setUseRawBytes(false);
    const QString path = dir + u"/nolayers.psd"_s;
    return writer.write(path) ? path : QString();
}

// A vmsk of one closed triangle in the 200x200 document of the fixtures
QByteArray triangleVectorMask(int width)
{
    using namespace PolicyFixtures::detail;
    const auto record = [](quint16 type, const QByteArray &body) {
        QByteArray b = u16(type) + body;
        b.append(QByteArray(26 - b.size(), '\0'));
        return b;
    };
    QByteArray out = u32(3) + u32(0);
    out += record(6, {});
    out += record(8, u16(0));
    out += record(0, u16(3) + u16(0xffff) + u16(0));
    for (const QPoint &p : { QPoint(0, 0), QPoint(width, 0), QPoint(0, 3) }) {
        const QByteArray point = pathNumber(double(p.y()) / PolicyFixtures::CanvasHeight)
                + pathNumber(double(p.x()) / PolicyFixtures::CanvasWidth);
        out += record(1, point + point + point);
    }
    return out;
}

// exportWith() with layer hints, which `hint` sets on the loaded model
PolicyAssert::ExportResult exportHinted(const QString &psd, QTemporaryDir *out,
                                        const std::function<void(QPsdExporterTreeItemModel *)> &hint)
{
    PolicyAssert::ExportResult r;
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    hint(&model);
    auto *exporter = QPsdExporterPlugin::plugin("LVGL");
    if (!exporter)
        return r;
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    r.ok = exporter->exportTo(&model, out->path(), config);
    r.dir = out->path();
    r.images = PolicyAssert::listImageFiles(r.dir);
    r.unsupported = PolicyAssert::readUnsupportedReport(r.dir);
    r.code = PolicyAssert::readGeneratedCode(r.dir);
    return r;
}

} // namespace

class tst_LvglImagePolicy : public QObject
{
    Q_OBJECT

    QString m_zoo;

private slots:
    void initTestCase();
    void coverage();
    void images_data();
    void images();
    void layersWithoutElementsWriteNoMergedImage_data();
    void layersWithoutElementsWriteNoMergedImage();
    void noLayersWritesMergedImage();
    void wideImageIsSplit();
    void sameNamedWideImagesAreSplit_data();
    void sameNamedWideImagesAreSplit();
    void wideImageNeedingOneObjectIsReported_data();
    void wideImageNeedingOneObjectIsReported();
    void buttonTextSourceIsReported();
    void wideMergedImageIsSplit_data();
    void wideMergedImageIsSplit();
    void wideButtonImageIsReported_data();
    void wideButtonImageIsReported();
    void wideVectorPathMask_data();
    void wideVectorPathMask();
};

void tst_LvglImagePolicy::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/layer/hidden.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("LVGL"));
}

static QStringList zooFiles(const QString &zoo)
{
    QStringList files;
    QDirIterator it(zoo, { u"*.psd"_s, u"*.psb"_s }, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        files.append(QDir(zoo).relativeFilePath(it.next()));
    files.sort();
    return files;
}

void tst_LvglImagePolicy::coverage()
{
    QVERIFY(zooFiles(m_zoo).size() > 100);
}

void tst_LvglImagePolicy::images_data()
{
    QTest::addColumn<QString>("file");
    // One row per psd-zoo file, found on disk so none is missed
    for (const QString &file : zooFiles(QStringLiteral(PSD_ZOO_DIR)))
        QTest::newRow(qPrintable(file)) << file;
}

void tst_LvglImagePolicy::images()
{
    QFETCH(QString, file);
    const QString psd = m_zoo + u'/' + file;

    QTemporaryDir out;
    const PolicyAssert::ExportResult r = PolicyAssert::exportWith(PolicyAssert::LVGL, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    Allowed allowed;
    collect(&model, QModelIndex(), &allowed);
    // The merged image of a PSD without layers
    if (!allowed.hasLayers)
        allowed.names.insert(u"merged.png"_s);

    QStringList violations;
    for (const QString &image : r.images) {
        if (!isAllowedFile(image, allowed))
            violations.append(image);
    }

    // No violation exists today. A row that gets one is a bake bug in
    // lvgl.cpp: mark it with QEXPECT_FAIL(file, "<layer name>: ...", Continue)
    // here rather than loosening the check.
    QVERIFY2(violations.isEmpty(),
             qPrintable(u"images written for no allowed layer: "_s + violations.join(u", "_s)));
}

// Layers that produce no element leave the screen empty: the merged image
// stands for the screen only when the PSD has no layers. A visible layer is
// reported; hidden and Skip-hinted ones are not.
void tst_LvglImagePolicy::layersWithoutElementsWriteNoMergedImage_data()
{
    QTest::addColumn<QString>("kind");
    QTest::addColumn<QString>("attribute");   // empty: nothing may be reported

    QTest::newRow("adjustment with nothing below") << u"adjustment"_s << u"adjustment layer Levels"_s;
    QTest::newRow("unused merged export hint") << u"merged"_s << u"merged export hint"_s;
    QTest::newRow("hidden layer with unused merged export hint") << u"hidden"_s << QString();
    QTest::newRow("Skip-hinted layer") << u"skip"_s << QString();
}

void tst_LvglImagePolicy::layersWithoutElementsWriteNoMergedImage()
{
    QFETCH(QString, kind);
    QFETCH(QString, attribute);
    namespace PF = PolicyFixtures;
    using namespace PF::detail;

    const QByteArray name = "Policy Nothing";
    Layer layer = pixelLayer();
    layer.record.setName(name);
    if (kind == u"adjustment"_s) {
        const auto levels = [](int shadow, int highlight) {
            return QVariant(QVariantMap {
                { u"shadowInput"_s, shadow }, { u"highlightInput"_s, highlight },
                { u"shadowOutput"_s, 0 }, { u"highlightOutput"_s, 255 },
                { u"midtoneInput"_s, 100 },
            });
        };
        layer = makeLayer(name, QRect(), QColor(), {
            { "lyid", layerId(PF::FeatureLayerId) },
            { "levl", QVariantMap {
                { u"rgb"_s, levels(20, 235) }, { u"red"_s, levels(0, 255) },
                { u"green"_s, levels(0, 255) }, { u"blue"_s, levels(0, 255) },
            } },
        });
        layer.record.setFlags(0x18);
    } else if (kind == u"hidden"_s) {
        layer.record.setFlags(0x0a);
    }

    QTemporaryDir psdDir;
    QString error;
    const QString psd = write(psdDir.path(), u"nothing.psd"_s, { layer },
                              mergedImage(PF::FeatureRect, PF::NoLayersSquareColor), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QCOMPARE(model.rowCount(), 1);
    if (kind != u"adjustment"_s) {
        const QModelIndex index = model.index(0, 0);
        auto hint = model.layerHint(index);
        hint.type = kind == u"skip"_s ? QPsdExporterTreeItemModel::ExportHint::Skip
                                      : QPsdExporterTreeItemModel::ExportHint::Merged;
        model.setLayerHint(index, hint);
    }
    auto *exporter = QPsdExporterPlugin::plugin("LVGL");
    QVERIFY(exporter);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QTemporaryDir out;
    QVERIFY(exporter->exportTo(&model, out.path(), config));

    // An export without any asset is still a whole screen, an empty one
    QCOMPARE(PolicyAssert::listImageFiles(out.path()), QStringList());
    const QString code = PolicyAssert::readGeneratedCode(out.path());
    QVERIFY2(code.contains(u"lv_obj_create"_s), qPrintable(code));
    QVERIFY2(!code.contains(u"lv_image_create"_s), qPrintable(code));

    const auto unsupported = PolicyAssert::readUnsupportedReport(out.path());
    if (attribute.isEmpty())
        QVERIFY2(unsupported.isEmpty(), "unexpected report line");
    else
        QVERIFY2(PolicyAssert::isReported(unsupported, QString::fromLatin1(name), attribute),
                 "attribute not reported");
}

void tst_LvglImagePolicy::noLayersWritesMergedImage()
{
    QTemporaryDir psdDir;
    QString error;
    const QString psd = PolicyFixtures::writeNoLayers(psdDir.path(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    QTemporaryDir out;
    const PolicyAssert::ExportResult r = PolicyAssert::exportWith(PolicyAssert::LVGL, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(r.images, QStringList { u"images/merged.png"_s });
    QVERIFY2(r.code.contains(u"lv_image_create"_s), qPrintable(r.code));
    QVERIFY(r.unsupported.isEmpty());
}

// LVGL 9.4 cannot draw an image wider than 16383 px: psd-zoo's 40000 px wide
// layer is written as tiles
void tst_LvglImagePolicy::wideImageIsSplit()
{
    const QString psd = m_zoo + u"/psb/wide_40000.psb"_s;
    QTemporaryDir out;
    const PolicyAssert::ExportResult r = PolicyAssert::exportWith(PolicyAssert::LVGL, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));

    QList<QImage> wide;
    for (const QImage &image : layerImages(psd)) {
        if (image.width() > 16383)
            wide.append(image);
    }
    QCOMPARE(wide.size(), 1);
    QCOMPARE(wide.first().width(), 40000);
    checkTiles(r, wide);
    QCOMPARE(imageObjects(r.code).size(), 3);
    QVERIFY(r.unsupported.isEmpty());
}

void tst_LvglImagePolicy::sameNamedWideImagesAreSplit_data()
{
    QTest::addColumn<int>("width");
    QTest::addColumn<int>("tiles");   // per layer

    QTest::newRow("widest unsplit") << 16383 << 1;
    QTest::newRow("one px over") << 16384 << 2;
    QTest::newRow("widest PSD") << 30000 << 2;   // three tiles: wideImageIsSplit
}

// Two layers of one name: the image store's _N suffix keeps the files apart
void tst_LvglImagePolicy::sameNamedWideImagesAreSplit()
{
    QFETCH(int, width);
    QFETCH(int, tiles);
    namespace PF = PolicyFixtures;

    QTemporaryDir psdDir;
    QString error;
    const QString psd = PF::detail::write(psdDir.path(), u"wide.psd"_s,
                                          { wideLayer("wide", width, 1), wideLayer("wide", width, 2) },
                                          PF::detail::mergedImage(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    QTemporaryDir out;
    const PolicyAssert::ExportResult r = PolicyAssert::exportWith(PolicyAssert::LVGL, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(r.images.size(), 2 * tiles);
    // Split layers have a container around their lv_images; a single
    // lv_image per layer has the screen as parent
    if (tiles > 1) {
        checkTiles(r, layerImages(psd));
    } else {
        QCOMPARE(imageObjects(r.code).size(), 2);
        QVERIFY(!r.code.contains(u"LV_OBJ_FLAG_CLICKABLE"_s));
    }

    Allowed allowed;
    allowed.names.insert(Namer::name(u"wide"_s, u"PNG"_s));
    for (const QString &image : r.images)
        QVERIFY2(isAllowedFile(image, allowed), qPrintable(image));
    QVERIFY(r.unsupported.isEmpty());
}

void tst_LvglImagePolicy::wideImageNeedingOneObjectIsReported_data()
{
    QTest::addColumn<QString>("kind");

    QTest::newRow("outer glow") << u"effect"_s;
    QTest::newRow("vector mask") << u"vector mask"_s;
}

// Kept as one image, as before, and reported
void tst_LvglImagePolicy::wideImageNeedingOneObjectIsReported()
{
    QFETCH(QString, kind);
    namespace PF = PolicyFixtures;
    using namespace PF::detail;

    QHash<QByteArray, QVariant> ali;
    if (kind == u"effect"_s)
        ali.insert("lfx2", effects({ { "OrGl", outerGlow() } }));
    else
        ali.insert("vmsk", rectangleVectorMask(PF::FeatureRect));
    QTemporaryDir psdDir;
    QString error;
    const QString psd = write(psdDir.path(), u"wide.psd"_s, { wideLayer("wide", 16384, 1, ali) },
                              mergedImage(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    QTemporaryDir out;
    const PolicyAssert::ExportResult r = PolicyAssert::exportWith(PolicyAssert::LVGL, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(r.images, QStringList { u"images/wide.png"_s });
    QCOMPARE(QImage(r.dir + u"/images/wide.png"_s).width(), 16384);
    QCOMPARE(imageObjects(r.code).size(), 1);
    QVERIFY2(PolicyAssert::isReported(r.unsupported, u"wide"_s, u"image width over 16383 px"_s),
             "wide image not reported");
}

// A Native Button shows only an image of its sources: the text source is
// consumed without an element, which is reported
void tst_LvglImagePolicy::buttonTextSourceIsReported()
{
    QTemporaryDir psdDir;
    QString error;
    const QString psd = PolicyFixtures::writeCustomText(psdDir.path(), u"button.psd"_s,
                                                        {}, &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QCOMPARE(model.rowCount(), 2);
    const QModelIndex text = model.index(0, 0);
    const QModelIndex button = model.index(1, 0);
    auto hint = model.layerHint(button);
    hint.type = QPsdExporterTreeItemModel::ExportHint::Native;
    hint.baseElement = QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button;
    hint.textSource = model.layerName(text);
    model.setLayerHint(button, hint);

    auto *exporter = QPsdExporterPlugin::plugin("LVGL");
    QVERIFY(exporter);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QTemporaryDir out;
    QVERIFY(exporter->exportTo(&model, out.path(), config));
    QVERIFY2(PolicyAssert::isReported(PolicyAssert::readUnsupportedReport(out.path()),
                                      model.layerName(text), u"button text source"_s),
             "text source not reported");
}

void tst_LvglImagePolicy::wideMergedImageIsSplit_data()
{
    QTest::addColumn<int>("width");
    QTest::addColumn<int>("tiles");

    QTest::newRow("widest unsplit") << 16383 << 1;
    QTest::newRow("one px over") << 16384 << 2;
    QTest::newRow("widest PSD") << 30000 << 2;
}

// The merged image of a PSD without layers is cut like a layer image
void tst_LvglImagePolicy::wideMergedImageIsSplit()
{
    QFETCH(int, width);
    QFETCH(int, tiles);

    QImage merged(width, 3, QImage::Format_ARGB32);
    for (int y = 0; y < merged.height(); ++y) {
        for (int x = 0; x < width; ++x)
            merged.setPixel(x, y, qRgb(x % 256, x / 251 % 256, y * 80));
    }
    QTemporaryDir psdDir;
    const QString psd = writeWideNoLayers(psdDir.path(), merged);
    QVERIFY(!psd.isEmpty());

    QTemporaryDir out;
    const PolicyAssert::ExportResult r = PolicyAssert::exportWith(PolicyAssert::LVGL, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(r.images.size(), tiles);
    for (const QString &image : r.images) {
        Allowed allowed;
        allowed.names.insert(u"merged.png"_s);
        QVERIFY2(isAllowedFile(image, allowed), qPrintable(image));
    }
    if (tiles > 1)
        checkTiles(r, { merged });
    else
        QCOMPARE(imageObjects(r.code).size(), 1);
    QCOMPARE(imageObjects(r.code).size(), tiles);
    QVERIFY(r.unsupported.isEmpty());
}

void tst_LvglImagePolicy::wideButtonImageIsReported_data()
{
    QTest::addColumn<int>("width");

    QTest::newRow("widest unreported") << 16383;
    QTest::newRow("one px over") << 16384;
}

// A Native Button shows one image: a wide one stays whole and is reported
void tst_LvglImagePolicy::wideButtonImageIsReported()
{
    QFETCH(int, width);
    namespace PF = PolicyFixtures;

    QTemporaryDir psdDir;
    QString error;
    const QString psd = PF::detail::write(psdDir.path(), u"button.psd"_s,
                                          { wideLayer("face", width, 1), wideLayer("button", 10, 2) },
                                          PF::detail::mergedImage(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    QTemporaryDir out;
    const PolicyAssert::ExportResult r = exportHinted(psd, &out, [](QPsdExporterTreeItemModel *model) {
        QModelIndex face, button;
        for (int row = 0; row < model->rowCount(); ++row) {
            const QModelIndex index = model->index(row, 0);
            (model->layerName(index) == u"face"_s ? face : button) = index;
        }
        auto hint = model->layerHint(button);
        hint.type = QPsdExporterTreeItemModel::ExportHint::Native;
        hint.baseElement = QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button;
        hint.imageSource = model->layerName(face);
        model->setLayerHint(button, hint);
    });
    QVERIFY(r.ok);
    QCOMPARE(r.images, QStringList { u"images/face.png"_s });
    QCOMPARE(QImageReader(r.dir + u"/images/face.png"_s).size().width(), width);
    QVERIFY2(r.code.contains(u"lv_button_create"_s), qPrintable(r.code));
    QCOMPARE(imageObjects(r.code).size(), 1);
    QCOMPARE(PolicyAssert::isReported(r.unsupported, u"face"_s, u"image width over 16383 px"_s),
             width > 16383);
}

void tst_LvglImagePolicy::wideVectorPathMask_data()
{
    QTest::addColumn<int>("layerWidth");
    QTest::addColumn<int>("pathWidth");

    // Widths that are exact in the 8.24 path numbers of a 200 px document
    QTest::newRow("path drawn") << 200 << 16375;
    QTest::newRow("path over") << 200 << 16400;
    QTest::newRow("wide layer") << 16384 << 16384;
}

// A vector path mask is drawn into an ARGB8888 buffer of the path's width:
// a wider one is left out and reported, the layer image stays
void tst_LvglImagePolicy::wideVectorPathMask()
{
    QFETCH(int, layerWidth);
    QFETCH(int, pathWidth);
    namespace PF = PolicyFixtures;

    QTemporaryDir psdDir;
    QString error;
    const QString psd = PF::detail::write(
            psdDir.path(), u"mask.psd"_s,
            { wideLayer("masked", layerWidth, 1, { { "vmsk", triangleVectorMask(pathWidth) } }) },
            PF::detail::mergedImage(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    QTemporaryDir out;
    const PolicyAssert::ExportResult r = PolicyAssert::exportWith(PolicyAssert::LVGL, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(r.images, QStringList { u"images/masked.png"_s });
    QCOMPARE(imageObjects(r.code).size(), 1);
    const bool over = pathWidth > 16383;
    QCOMPARE(r.code.contains(u"lv_draw_buf_create(%1, 3, LV_COLOR_FORMAT_ARGB8888"_s.arg(pathWidth)),
             !over);
    QCOMPARE(PolicyAssert::isReported(r.unsupported, u"masked"_s, u"image width over 16383 px"_s), over);
    QCOMPARE(PolicyAssert::isReported(r.unsupported, u"masked"_s, u"vector mask"_s), over);
}

QTEST_MAIN(tst_LvglImagePolicy)
#include "tst_psdexporter_lvgl_image_policy.moc"
