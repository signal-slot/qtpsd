// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef QPSDDESCRIPTORCOLOR_P_H
#define QPSDDESCRIPTORCOLOR_P_H

//
//  W A R N I N G
//  -------------
//
// This file is not part of the Qt API. It exists for the convenience
// of other Qt classes. This header file may change from version to
// version without notice, or even be removed.
//
// We mean it.
//

#include <QtCore/QByteArray>
#include <QtCore/QHash>
#include <QtCore/QVariant>
#include <QtGui/QColor>
#include <QtGui/QColorSpace>
#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdGui/qpsdguiglobal.h>

QT_BEGIN_NAMESPACE

namespace QtPsdGui {

// Converts the data of a 'Clr ' colour descriptor of any colour class to a
// QColor. Supported classes (by classID, falling back to the keys present):
//   'RGBC'  'Rd  ' 'Grn ' 'Bl  ' 0-255, or 'redFloat' 'greenFloat'
//           'blueFloat' 0-1
//   'Grsc'  'Gry ' 0-100 percent of black (0 = white)
//   'LbCl'  'Lmnc' 0-100, 'A   ' 'B   ' -128..127, D50 white point
//   'HSBC'  'H   ' angle in degrees, 'Strt' 'Brgh' 0-100
//   'CMYC'  'Cyn ' 'Mgnt' 'Ylw ' 'Blck' 0-100
// Numeric values may be plain numbers or QPsdUnitFloat. An invalid QColor is
// returned (always in RGB spec) when the class is unknown or the data has no matching keys.
Q_PSDGUI_EXPORT QColor descriptorColor(const QByteArray &classId,
                                       const QHash<QByteArray, QVariant> &data);

// The 'CMYC' colour of a descriptor, kept in CMYK spec (not converted), or an
// invalid QColor for any other colour class. For documents whose CMYK values
// must be taken through the document ICC profile.
Q_PSDGUI_EXPORT QColor descriptorCmykColor(const QPsdDescriptor &descriptor);
// The sRGB colour of a CMYK-spec colour taken through a CMYK ICC profile (the
// path the layer rasters of a CMYK document take), keeping its alpha. An
// invalid QColor when the colour is not CMYK or the profile is not usable.
Q_PSDGUI_EXPORT QColor cmykColorThroughProfile(const QColor &cmyk, const QColorSpace &profile);
Q_PSDGUI_EXPORT QColor descriptorColor(const QPsdDescriptor &descriptor);
// Accepts a QColor, a QPsdDescriptor, or a QVariantMap/QVariantHash.
Q_PSDGUI_EXPORT QColor descriptorColor(const QVariant &value);

} // namespace QtPsdGui

QT_END_NAMESPACE

#endif // QPSDDESCRIPTORCOLOR_P_H
