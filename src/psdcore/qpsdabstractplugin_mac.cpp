// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdabstractplugin.h"

#include <QtCore/QLibraryInfo>

#include <dlfcn.h>

QDir QPsdAbstractPlugin::qpsdPluginDir(const QString &type)
{
    // Look for the plugins relative to this library first, so that a build
    // tree or an app bundle uses its own plugins. The library is either a
    // framework (<prefix>/lib/QtPsdCore.framework/Versions/A/QtPsdCore, with
    // the plugins in <prefix>/plugins) or a dylib in an app bundle
    // (Contents/Frameworks, with the plugins in Contents/PlugIns), so walk
    // up from its directory.
    Dl_info info;
    if (dladdr((void*)&qpsdPluginDir, &info)) {
        QDir dir = QFileInfo(QString::fromUtf8(info.dli_fname)).absoluteDir();
        for (int level = 0; level < 5; ++level) {
            for (const auto &name : { "plugins"_L1, "PlugIns"_L1 }) {
                QDir pluginsDir = dir;
                if (pluginsDir.cd(name) && pluginsDir.cd(type))
                    return pluginsDir;
            }
            if (!dir.cdUp())
                break;
        }
    } else {
        qWarning() << "dladdrに失敗しました。";
    }

    // Fallback: the standard Qt plugin path (installed builds)
    QDir pluginsDir(QLibraryInfo::path(QLibraryInfo::PluginsPath));
    if (pluginsDir.cd(type))
        return pluginsDir;

    return QDir();
}
