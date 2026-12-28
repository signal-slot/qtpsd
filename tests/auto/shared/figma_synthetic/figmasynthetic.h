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
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QFileInfo>
#include <QtCore/QTemporaryDir>
#include <QtCore/QVariantMap>
#include <QtGui/QColor>
#include <QtGui/QImage>
#include <QtGui/QPainter>

#include <cmath>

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

// ---- Frame size variants -------------------------------------------------
//
// The fixture draws its circular frames at 480x480. The real document uses
// other sizes, so the tests run the same fixture at several frame sizes. A
// variant is the fixture with every length (boxes, offsets, radii, stroke
// widths, font sizes, path data) multiplied by size / 480; rotation matrices,
// angles, colours and ratios stay as they are. Tests read every expectation
// from the variant's own node table, never from numbers of the 480 fixture.

inline QList<int> frameSizes() { return { 480, 800 }; }

inline QJsonValue scaleNumber(const QJsonValue &v, qreal f)
{
    return std::round(v.toDouble() * f * 10000.0) / 10000.0;
}

// Scales all numbers of an SVG path 'd' except the rotation and flags of arcs
inline QString scalePath(const QString &d, qreal f)
{
    static const QRegularExpression token(u"([MLHVCSQTAZmlhvcsqtaz])|(-?\\d*\\.?\\d+(?:[eE][-+]?\\d+)?)"_s);
    QString out;
    QChar cmd;
    int argIndex = 0;
    auto it = token.globalMatch(d);
    while (it.hasNext()) {
        const auto m = it.next();
        if (!m.captured(1).isEmpty()) {
            cmd = m.captured(1).at(0);
            argIndex = 0;
            out += cmd;
            continue;
        }
        const qreal v = m.captured(2).toDouble();
        bool keep = false;
        if (cmd.toUpper() == u'A') {
            const int i = argIndex % 7;
            keep = (i >= 2 && i <= 4);
        }
        ++argIndex;
        if (!out.endsWith(cmd) || argIndex > 1)
            out += u' ';
        out += QString::number(keep ? v : std::round(v * f * 10000.0) / 10000.0, 'g', 12);
    }
    return out;
}

inline QJsonValue scaleNode(const QString &key, const QJsonValue &v, qreal f)
{
    static const QStringList lengthKeys = {
        u"x"_s, u"y"_s, u"width"_s, u"height"_s, u"cornerRadius"_s, u"strokeWeight"_s,
        u"itemSpacing"_s, u"paddingLeft"_s, u"paddingRight"_s, u"paddingTop"_s,
        u"paddingBottom"_s, u"fontSize"_s, u"lineHeightPx"_s, u"letterSpacing"_s,
        u"radius"_s, u"spread"_s,
    };
    if (v.isObject()) {
        // colours and arcData hold ratios and angles, not lengths
        if (key == u"color"_s || key == u"arcData"_s)
            return v;
        QJsonObject o = v.toObject();
        for (auto it = o.begin(); it != o.end(); ++it)
            it.value() = scaleNode(it.key(), it.value(), f);
        return o;
    }
    if (v.isArray()) {
        QJsonArray a = v.toArray();
        if (key == u"relativeTransform"_s) {
            for (int r = 0; r < a.size(); ++r) {
                QJsonArray row = a.at(r).toArray();
                row[2] = scaleNumber(row.at(2), f);
                a[r] = row;
            }
            return a;
        }
        const bool lengths = key == u"rectangleCornerRadii"_s || key == u"individualStrokeWeights"_s;
        for (int i = 0; i < a.size(); ++i)
            a[i] = (lengths && a.at(i).isDouble()) ? scaleNumber(a.at(i), f)
                                                   : scaleNode(key, a.at(i), f);
        return a;
    }
    if (v.isDouble() && lengthKeys.contains(key))
        return scaleNumber(v, f);
    if (v.isString() && key == u"path"_s)
        return scalePath(v.toString(), f);
    return v;
}

// Writes the fixture at frameSize into outPath (a copy for the native 480).
// Returns the factor (frameSize / 480), or 0 on failure.
inline qreal writeScaledDocument(const QString &jsonPath, int frameSize, const QString &outPath)
{
    QFile in(jsonPath);
    if (!in.open(QIODevice::ReadOnly))
        return 0;
    const QJsonObject root = QJsonDocument::fromJson(in.readAll()).object();
    const qreal f = frameSize / 480.0;
    QJsonObject out = root;
    if (!qFuzzyCompare(f, 1.0))
        out[u"document"_s] = scaleNode(u"document"_s, root.value(u"document"_s), f);
    QFile o(outPath);
    if (!o.open(QIODevice::WriteOnly))
        return 0;
    o.write(QJsonDocument(out).toJson());
    return f;
}

// A node of the document by name (depth first).
inline QJsonObject findNode(const QJsonObject &node, const QString &name)
{
    if (node.value(u"name"_s).toString() == name)
        return node;
    for (const auto &c : node.value(u"children"_s).toArray()) {
        const QJsonObject r = findNode(c.toObject(), name);
        if (!r.isEmpty())
            return r;
    }
    return {};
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

// Every image file an export wrote (relative paths, sorted), found by suffix
// anywhere under the output directory.
inline QStringList writtenImages(const QString &dir)
{
    QStringList files;
    const QStringList filters { u"*.png"_s, u"*.jpg"_s, u"*.jpeg"_s, u"*.webp"_s, u"*.bmp"_s, u"*.gif"_s, u"*.svg"_s };
    QDirIterator it(dir, filters, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        files.append(QDir(dir).relativeFilePath(it.next()));
    files.sort();
    return files;
}

} // namespace FigmaSynthetic

#endif // FIGMASYNTHETIC_H
