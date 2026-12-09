// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdfontfeatures.h"

#include <QtCore/QList>
#include <QtGui/QTextLayout>

QT_BEGIN_NAMESPACE

namespace QtPsdGui {

bool fontFeatureSubstitutesGlyphs(const QFont &font, const QString &text, const char tag[4])
{
    auto glyphs = [&text](const QFont &f) {
        QTextLayout layout(text, f);
        layout.beginLayout();
        layout.createLine();
        layout.endLayout();
        QList<quint32> indexes;
        for (const auto &run : layout.glyphRuns())
            indexes += run.glyphIndexes();
        return indexes;
    };
    const auto featureTag = QFont::Tag::fromString(QLatin1StringView(tag, 4));
    if (!featureTag)
        return false;
    QFont withFeature = font;
    withFeature.setFeature(*featureTag, 1);
    return glyphs(font) != glyphs(withFeature);
}

} // namespace QtPsdGui

QT_END_NAMESPACE
