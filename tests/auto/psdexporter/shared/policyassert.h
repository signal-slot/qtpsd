// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef POLICYASSERT_H
#define POLICYASSERT_H

// Helpers for the exporter tests of the no-rasterization policy (owner,
// 2026-12-23): what a target cannot express natively stays unsupported; the
// element is kept, the attribute is reported in unsupported_attributes.txt and
// no generated image stands in for it.
//
//   PolicyAssert::ExportResult r = PolicyAssert::exportWith(
//       PolicyAssert::QtQuickNoGPU, psdPath, &dir);          // (1)
//   r.images                                                 // (2) files under dir
//   r.unsupported                                            // (3) (layer, attribute)
//   PolicyAssert::codeMentionsLayer(r.code, "Layer name")    // (4)
//
// Header-only; link Qt::PsdExporter, Qt::PsdGui, Qt::Gui and Qt::Test.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QList>
#include <QtCore/QPair>
#include <QtCore/QRegularExpression>
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtCore/QTemporaryDir>

namespace PolicyAssert {

enum Exporter {
    QtQuick,
    QtQuickNoGPU,
    QtForMCU,
    Slint,
    LVGL,
    Flutter,
    ReactNative,
};

inline const QList<Exporter> &allExporters()
{
    static const QList<Exporter> all = { QtQuick, QtQuickNoGPU, QtForMCU, Slint, LVGL, Flutter, ReactNative };
    return all;
}

// Plugin key as QPsdExporterPlugin::plugin() knows it
inline QByteArray pluginKey(Exporter e)
{
    switch (e) {
    case QtQuick:
    case QtQuickNoGPU: return "QtQuick";
    case QtForMCU: return "QtForMCU";
    case Slint: return "Slint";
    case LVGL: return "LVGL";
    case Flutter: return "Flutter";
    case ReactNative: return "ReactNative";
    }
    return {};
}

// Row label for QTest data tables
inline const char *label(Exporter e)
{
    switch (e) {
    case QtQuick: return "QtQuick";
    case QtQuickNoGPU: return "QtQuick NoGPU";
    case QtForMCU: return "Qt for MCUs";
    case Slint: return "Slint";
    case LVGL: return "LVGL";
    case Flutter: return "Flutter";
    case ReactNative: return "React Native";
    }
    return "";
}

using UnsupportedEntry = QPair<QString, QString>; // layer name, attribute

struct ExportResult
{
    bool ok = false;
    QString error;
    QString dir;                        // export directory
    QStringList images;                 // image files written, relative to dir, sorted
    QList<UnsupportedEntry> unsupported; // unsupported_attributes.txt, in file order
    QString code;                       // all generated source files, concatenated
};

// (2) Image files below dir, relative paths, sorted
inline QStringList listImageFiles(const QString &dir)
{
    QStringList found;
    QDirIterator it(dir, { QStringLiteral("*.png"), QStringLiteral("*.jpg"), QStringLiteral("*.jpeg"),
                           QStringLiteral("*.webp"), QStringLiteral("*.bmp"), QStringLiteral("*.svg") },
                    QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        found.append(QDir(dir).relativeFilePath(it.next()));
    found.sort();
    return found;
}

// (3) Parses text in the format QPsdExporterPlugin::reportUnsupported() writes:
// one "layer name<TAB>attribute" line per entry. Lines without a tab are skipped.
inline QList<UnsupportedEntry> parseUnsupportedText(const QByteArray &text)
{
    QList<UnsupportedEntry> entries;
    const QStringList lines = QString::fromUtf8(text).split(u'\n');
    for (const QString &line : lines) {
        const qsizetype tab = line.indexOf(u'\t');
        if (tab < 0)
            continue;
        entries.append({ line.left(tab), line.mid(tab + 1) });
    }
    return entries;
}

// (3) Reads unsupported_attributes.txt of an export directory (empty: no file)
inline QList<UnsupportedEntry> readUnsupportedReport(const QString &dir)
{
    QFile file(QDir(dir).filePath(QPsdExporterPlugin::unsupportedReportFileName()));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return parseUnsupportedText(file.readAll().replace("\r\n", "\n"));
}

// True if the report names the layer; with a non-empty attribute, that attribute too
inline bool isReported(const QList<UnsupportedEntry> &entries, const QString &layer,
                       const QString &attribute = {})
{
    for (const auto &e : entries) {
        if (e.first == layer && (attribute.isEmpty() || e.second == attribute))
            return true;
    }
    return false;
}

// All generated source files below dir, concatenated
inline QString readGeneratedCode(const QString &dir)
{
    static const QStringList sources = {
        QStringLiteral("*.qml"), QStringLiteral("*.slint"), QStringLiteral("*.c"), QStringLiteral("*.h"),
        QStringLiteral("*.dart"), QStringLiteral("*.tsx"), QStringLiteral("*.ts"), QStringLiteral("*.swift"),
    };
    QString code;
    QDirIterator it(dir, sources, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QFile f(it.next());
        if (f.open(QIODevice::ReadOnly))
            code += QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n")) + u'\n';
    }
    return code;
}

// (4) Whether the generated source refers to the layer: its name as written
// (comment, id, text) or in any spelling the exporters use for identifiers
// and file names (snake_case, lowerCamelCase, UpperCamelCase, kebab-case).
inline bool codeMentionsLayer(const QString &code, const QString &layerName)
{
    // The case helpers of QPsdExporterPlugin are protected: split the same way here
    QString spaced = layerName;
    spaced.replace(QRegularExpression(QStringLiteral("([a-z0-9])([A-Z])")), QStringLiteral("\\1 \\2"));
    const QStringList parts = spaced.split(QRegularExpression(QStringLiteral("[^a-zA-Z0-9]")),
                                           Qt::SkipEmptyParts);
    QStringList lower, upper;
    for (const QString &part : parts) {
        const QString l = part.toLower();
        lower.append(l);
        upper.append(l.left(1).toUpper() + l.mid(1));
    }
    QString lowerCamel = upper.join(QString());
    if (!lowerCamel.isEmpty())
        lowerCamel[0] = lowerCamel[0].toLower();
    const QStringList spellings = {
        layerName, lower.join(u'_'), lowerCamel, upper.join(QString()), lower.join(u'-'),
    };
    for (const QString &s : spellings) {
        if (!s.isEmpty() && code.contains(s, Qt::CaseInsensitive))
            return true;
    }
    return false;
}

// (1) Exports the PSD with the exporter into `out` (a valid QTemporaryDir).
// With the environment variable QTPSD_KEEP_EXPORTS set, `out` is kept.
inline ExportResult exportWith(Exporter which, const QString &psdPath, QTemporaryDir *out)
{
    ExportResult r;
    if (!out || !out->isValid()) {
        r.error = QStringLiteral("no valid export directory");
        return r;
    }
    if (qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"))
        out->setAutoRemove(false);
    r.dir = out->path();

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psdPath);

    auto *exporter = QPsdExporterPlugin::plugin(pluginKey(which));
    if (!exporter) {
        r.error = QString::fromLatin1(pluginKey(which)) + QStringLiteral(" exporter is not available");
        return r;
    }
    // Plugins are shared instances: set the effect mode and put it back afterwards
    const bool noGpu = which == QtQuickNoGPU;
    const bool setsMode = which == QtQuick || which == QtQuickNoGPU;
    const QVariant previousMode = setsMode ? exporter->property("effectMode") : QVariant();
    if (setsMode
        && !exporter->setProperty("effectMode", noGpu ? "NoGPU" : "EffectMaker")) {
        r.error = QStringLiteral("cannot set effectMode");
        return r;
    }
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    r.ok = exporter->exportTo(&model, r.dir, config);
    if (setsMode)
        exporter->setProperty("effectMode", previousMode);
    if (!r.ok)
        r.error = QStringLiteral("exportTo() failed");

    r.images = listImageFiles(r.dir);
    r.unsupported = readUnsupportedReport(r.dir);
    r.code = readGeneratedCode(r.dir);
    return r;
}

} // namespace PolicyAssert

#endif // POLICYASSERT_H
