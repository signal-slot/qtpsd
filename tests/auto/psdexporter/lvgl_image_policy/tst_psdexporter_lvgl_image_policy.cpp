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

#include <QtPsdGui/QPsdImageLayerItem>
#include <QtPsdGui/QPsdPatternFill>
#include <QtPsdGui/QPsdShapeLayerItem>

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QSet>
#include <QtCore/QTemporaryDir>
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

QTEST_MAIN(tst_LvglImagePolicy)
#include "tst_psdexporter_lvgl_image_policy.moc"
