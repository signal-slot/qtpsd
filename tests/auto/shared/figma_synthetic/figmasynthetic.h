// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Shared helpers for the tests that feed the synthetic Figma REST document
// (document.json) through the offline importer and the exporters.

#ifndef FIGMASYNTHETIC_H
#define FIGMASYNTHETIC_H

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdImporter/QPsdImporterPlugin>

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QTemporaryDir>
#include <QtCore/QVariantMap>
#include <QtGui/QColor>
#include <QtGui/QImage>
#include <QtGui/QPainter>

namespace FigmaSynthetic {

using namespace Qt::StringLiterals;

// Writes the PNGs the document refers to (img1) into dir; the repository
// commits no images.
inline bool writeImages(const QString &dir)
{
    QImage img(64, 64, QImage::Format_ARGB32);
    img.fill(Qt::white);
    QPainter p(&img);
    p.fillRect(0, 0, 32, 32, QColor(200, 60, 60));
    p.fillRect(32, 32, 32, 32, QColor(60, 60, 200));
    p.end();
    return QDir().mkpath(dir) && img.save(QDir(dir).filePath(u"img1.png"_s));
}

// Imports the document through the "figma" importer plugin (local .json
// source, no network). imagesDir is the directory writeImages() filled.
inline bool importDocument(QPsdExporterTreeItemModel *model, const QString &jsonPath,
                           const QString &imagesDir, int pageIndex = 0)
{
    auto *importer = QPsdImporterPlugin::plugin("figma");
    if (!importer)
        return false;
    QVariantMap options;
    options[u"source"_s] = jsonPath;
    options[u"imagesDir"_s] = imagesDir;
    options[u"pageIndex"_s] = pageIndex;
    return importer->importFrom(model, options);
}

inline int &s_idCounter() { static int n = 0; return n; }

// Gives every folder an export id (what a person would do with hints).
inline void addFolderIds(QPsdExporterTreeItemModel *model, const QModelIndex &parent = {})
{
    for (int i = 0; i < model->rowCount(parent); ++i) {
        const QModelIndex index = model->index(i, 0, parent);
        const auto *item = model->layerItem(index);
        if (item && item->type() == QPsdAbstractLayerItem::Folder) {
            auto hint = model->layerHint(index);
            if (hint.id.isEmpty()) {
                hint.id = u"folder%1"_s.arg(++s_idCounter());
                model->setLayerHint(index, hint);
            }
            addFolderIds(model, index);
        }
    }
}

// Finds a layer by name (depth first).
inline QModelIndex findLayer(const QPsdExporterTreeItemModel *model, const QString &name,
                             const QModelIndex &parent = {})
{
    for (int i = 0; i < model->rowCount(parent); ++i) {
        const QModelIndex index = model->index(i, 0, parent);
        const auto *item = model->layerItem(index);
        if (item && item->name() == name)
            return index;
        const QModelIndex found = findLayer(model, name, index);
        if (found.isValid())
            return found;
    }
    return {};
}

// Exports with the plugin registered under key ("Slint", "QtQuick") into
// outDir (created). Returns the plugin's result.
inline bool exportWith(const QByteArray &key, const QPsdExporterTreeItemModel *model,
                       const QString &outDir)
{
    auto *exporter = QPsdExporterPlugin::plugin(key);
    if (!exporter)
        return false;
    QDir().mkpath(outDir);
    return exporter->exportTo(model, outDir, {});
}

} // namespace FigmaSynthetic

#endif // FIGMASYNTHETIC_H
