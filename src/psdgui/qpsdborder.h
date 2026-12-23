// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef QPSDBORDER_H
#define QPSDBORDER_H

#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/qpsdblend.h>
#include <QtPsdGui/QPsdPatternFill>
#include <QtCore/QVariant>
#include <QtCore/QByteArray>
#include <QtGui/QColor>

QT_BEGIN_NAMESPACE

class Q_PSDGUI_EXPORT QPsdBorder
{
public:
    QPsdBorder(const QPsdDescriptor &descriptor);
    ~QPsdBorder();

    // Largest stroke size Photoshop allows, in pixels; size() is clamped
    // to 0..MaximumSize
    static constexpr int MaximumSize = 250;

    bool isEnable() const;
    int size() const;
    enum Position {
        Outer,
        Inner,
        Center,
    };
    Position position() const;
    QPsdBlend::Mode blendMode() const;
    qreal opacity() const;
    bool isOverPrint() const;
    enum FillType {
        Solid,
        Gradient,
        Pattern,
    };
    FillType fillType() const;
    QColor color() const;
    // Replaces the solid colour, e.g. with a CMYK colour taken through the
    // document profile
    void setColor(const QColor &color);
    // Set when fillType() == Pattern
    const QPsdPatternFill *patternFill() const;

    // Gradient fill (valid when fillType() == Gradient)
    QVariant gradient() const;          // the 'Grad' descriptor
    QByteArray gradientType() const;    // "Lnr ", "Rdl ", "Angl", "Rflc", "Dmnd"
    QString gradientMethod() const;     // "Gcls", "Lnr ", "Perc", "Smoo", "Strp" (stored as GIMs) or empty
    qreal gradientAngle() const;        // degrees
    qreal gradientScale() const;        // 1.0 = 100%
    bool isGradientReversed() const;

private:
    class Private;
    QScopedPointer<Private> d;
};

QT_END_NAMESPACE

#endif // QPSDBORDER_H
