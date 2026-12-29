// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef REACTNATIVEREPORT_H
#define REACTNATIVEREPORT_H

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QStringList>
#include <QtPsdExporter/QPsdExporterPlugin>

// What the React Native exporter left out, as the guard tests read it.
// The exporter reports every omitted attribute through
// QPsdExporterPlugin::reportUnsupported(): a warning, an entry of
// unsupportedAttributes() and a line "<layer>\t<attribute>" of
// unsupported_attributes.txt in the export directory.
namespace ReactNativeReport {

using namespace Qt::StringLiterals;

// unsupportedAttributes() of the last export, one
// "layer '<name>': <attribute>" per line
inline QString reported(const QPsdExporterPlugin *plugin)
{
    QStringList lines;
    for (const auto &entry : plugin->unsupportedAttributes())
        lines.append(u"layer '%1': %2"_s.arg(entry.layerName, entry.attribute));
    return lines.join(u'\n');
}

// unsupported_attributes.txt of exportDir in the form of reported(); a null
// string when the export wrote no report file
inline QString reportFile(const QString &exportDir)
{
    QFile file(QDir(exportDir).filePath(QPsdExporterPlugin::unsupportedReportFileName()));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    QStringList lines;
    const QStringList fileLines = QString::fromUtf8(file.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n")).split(u'\n', Qt::SkipEmptyParts);
    for (const QString &line : fileLines) {
        const qsizetype tab = line.indexOf(u'\t');
        lines.append(u"layer '%1': %2"_s.arg(line.left(tab), line.mid(tab + 1)));
    }
    return lines.join(u'\n');
}

// Image files of the export that are a raster of the Photoshop-merged
// composite: *_baked.* anywhere under assets/images, and merged.png unless
// the document has no layers
inline QStringList compositeRasters(const QString &exportDir, bool layerless = false)
{
    QStringList ret;
    QDirIterator it(QDir(exportDir).filePath(u"assets/images"_s), QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString name = QFileInfo(it.next()).fileName();
        if (name.contains(u"_baked."_s) || (!layerless && name == u"merged.png"_s))
            ret.append(name);
    }
    return ret;
}

} // namespace ReactNativeReport

#endif // REACTNATIVEREPORT_H
