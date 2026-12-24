// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef UNSUPPORTEDLINES_H
#define UNSUPPORTEDLINES_H

#include <QtPsdExporter/QPsdExporterPlugin>

#include <QtCore/QCoreApplication>
#include <QtCore/QStringList>

// The "layer: attribute" lines the export dialog lists for what an exporter
// left out (QPsdExporterPlugin::unsupportedAttributes()). Header-only so that
// the headless test can use it without linking the application.
inline QStringList unsupportedAttributeLines(const QList<QPsdExporterPlugin::UnsupportedAttribute> &list)
{
    QStringList lines;
    for (const auto &u : list)
        lines << QCoreApplication::translate("PsdWidget", "%1: %2").arg(u.layerName, u.attribute);
    return lines;
}

#endif // UNSUPPORTEDLINES_H
