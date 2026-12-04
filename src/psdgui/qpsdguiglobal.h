// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef QPSDGUIGLOBAL_H
#define QPSDGUIGLOBAL_H

#include <QtCore/qstring.h>
#include <QtCore/qglobal.h>
#include <QtCore/qdebug.h>
#include <QtGui/QPainter>
#include <QtGui/QColorSpace>
#include <QtPsdGui/qtpsdguiexports.h>
#include <QtPsdCore/QPsdAbstractImage>
#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdColorModeData>
#include <QtPsdCore/qpsdblend.h>

using namespace Qt::Literals::StringLiterals;

QT_BEGIN_NAMESPACE

class QPsdParser;

namespace QtPsdGui {
Q_PSDGUI_EXPORT QImage imageDataToImage(const QPsdAbstractImage &imageData, const QPsdFileHeader &fileHeader, const QPsdColorModeData &colorModeData = QPsdColorModeData(), const QByteArray &iccProfile = QByteArray());
// Flattens the visible layers (source-over, no masks/effects/blend modes) onto a transparent canvas.
// Used when the merged Image Data of a file carries no usable preview (e.g. 32-bit files).
Q_PSDGUI_EXPORT QImage layersToImage(const QPsdParser &parser);
// True if every pixel is fully transparent or opaque white.
Q_PSDGUI_EXPORT bool isBlankImage(const QImage &image);
Q_PSDGUI_EXPORT QPainter::CompositionMode compositionMode(QPsdBlend::Mode psdBlendMode);
Q_PSDGUI_EXPORT bool isCustomBlendMode(QPsdBlend::Mode mode);
Q_PSDGUI_EXPORT void customBlend(QImage &dest, const QImage &src,
                                  QPsdBlend::Mode mode, qreal opacity);
}

QT_END_NAMESPACE

#endif // QPSDGUIGLOBAL_H
