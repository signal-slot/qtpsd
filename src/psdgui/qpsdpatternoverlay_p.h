// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef QPSDPATTERNOVERLAY_P_H
#define QPSDPATTERNOVERLAY_P_H

//
//  W A R N I N G
//  -------------
//
// This file is not part of the QtPsd API. It exists purely as an
// implementation detail. This header file may change from version to
// version without notice, or even be removed.
//
// We mean it.
//

#include <QtCore/QPoint>
#include <QtGui/QImage>
#include <QtPsdGui/qpsdguiglobal.h>

QT_BEGIN_NAMESPACE

class QPsdPatternFill;

namespace QtPsdGui {

// Photoshop's Pattern Overlay effect (lfx2 patternFill) applied to an
// already rasterized layer image, as QPsdView paints it: `pattern` scaled by
// the fill's scale, tiled at its angle and phase from the document origin
// (`layerOriginInDocument` is where pixel (0, 0) of `layer` lies in the
// document), blended over the layer colors at the fill's opacity. The
// layer alpha is kept unchanged, so the pattern only shows where the layer
// has content. Returns `layer` as ARGB32 (not premultiplied); unchanged when
// `pattern` is null.
Q_PSDGUI_EXPORT QImage applyPatternOverlay(const QImage &layer, const QPsdPatternFill &fill,
                                           const QImage &pattern,
                                           const QPoint &layerOriginInDocument = QPoint());

} // namespace QtPsdGui

QT_END_NAMESPACE

#endif // QPSDPATTERNOVERLAY_P_H
