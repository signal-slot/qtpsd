// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef QPSDFONTFEATURES_H
#define QPSDFONTFEATURES_H

#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QString>
#include <QtGui/QFont>

QT_BEGIN_NAMESPACE

namespace QtPsdGui {

// Whether the OpenType feature `tag` (four characters, e.g. "smcp", "cpsp")
// of `font` substitutes any glyph of `text`: true when shaping `text` with
// the feature enabled yields different glyphs than without it, i.e. the font
// really has that feature for these characters.
Q_PSDGUI_EXPORT bool fontFeatureSubstitutesGlyphs(const QFont &font, const QString &text,
                                                  const char tag[4]);

} // namespace QtPsdGui

QT_END_NAMESPACE

#endif // QPSDFONTFEATURES_H
