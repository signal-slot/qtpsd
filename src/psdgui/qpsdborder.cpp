// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdborder.h"

#include <algorithm>

QT_BEGIN_NAMESPACE

class QPsdBorder::Private
{
public:
    Private(const QHash<QByteArray, QVariant> &descriptor)
    {
        // Enabled
        enabled = descriptor.value("enab").toBool();

        // Size
        const auto sz__ = descriptor.value("Sz  ").value<QPsdUnitFloat>();
        Q_ASSERT(sz__.unit() == QPsdUnitFloat::Pixels);
        // The size comes straight from the file: keep it within the range
        // Photoshop allows (and out of int overflow for renderers sizing
        // buffers by it). NaN fails the comparison and ends up as 0.
        const double sizeValue = sz__.value();
        size = sizeValue > 0 ? int(std::min(sizeValue, double(MaximumSize))) : 0;

        // Position
        const auto styl = descriptor.value("Styl").value<QPsdEnum>();
        Q_ASSERT(styl.type() == "FStl");
        if (styl.value() == "OutF")
            position = Outer;
        else if (styl.value() == "InsF")
            position = Inner;
        else if (styl.value() == "CtrF")
            position = Center;
        else
            Q_ASSERT(false);

        // Blend Mode
        const auto md__ = descriptor.value("Md  ").value<QPsdEnum>();
        Q_ASSERT(md__.type() == "BlnM");
        blendMode = QPsdBlend::from(md__.value());

        // Opacity
        const auto opct = descriptor.value("Opct").value<QPsdUnitFloat>();
        Q_ASSERT(opct.unit() == QPsdUnitFloat::Percent);
        opacity = opct.value() / 100.0;

        // Over Print
        overPrint = descriptor.value("overprint").toBool();

        // Fill Type
        const auto pntT = descriptor.value("PntT").value<QPsdEnum>();
        Q_ASSERT(pntT.type() == "FrFl");
        if (pntT.value() == "SClr") {
            fillType = Solid;
        } else if (pntT.value() == "GrFl") {
            fillType = Gradient;
            const auto angl = descriptor.value("Angl").value<QPsdUnitFloat>();
            gradientAngle = angl.value();
            gradientType = descriptor.value("Type").value<QPsdEnum>().value();
            gradientReverse = descriptor.value("Rvrs").toBool();
            const auto scl_ = descriptor.value("Scl ").value<QPsdUnitFloat>();
            if (scl_.value() > 0)
                gradientScale = scl_.value() / 100.0;
            gradientMethod = QString::fromLatin1(descriptor.value("gradientsInterpolationMethod").value<QPsdEnum>().value());
            gradient = QVariant::fromValue(descriptor.value("Grad").value<QPsdDescriptor>());
        } else if (pntT.value() == "Ptrn") {
            fillType = Pattern;
        } else {
            // unsupported paint type
        }
        // Color
        const auto clr_ = descriptor.value("Clr ").value<QPsdDescriptor>().data();
        const auto rd__ = clr_.value("Rd  ").toDouble();
        const auto grn_ = clr_.value("Grn ").toDouble();
        const auto bl__ = clr_.value("Bl  ").toDouble();
        color = QColor::fromRgbF(rd__ / 255.0, grn_ / 255.0, bl__ / 255.0);

    }

    bool enabled;
    int size = 0;
    Position position = Outer;
    QPsdBlend::Mode blendMode;
    qreal opacity;
    bool overPrint;
    FillType fillType;
    QColor color;
    QSharedPointer<QPsdPatternFill> patternFill;
    QVariant gradient;
    QByteArray gradientType;
    QString gradientMethod;
    qreal gradientAngle = 0;
    qreal gradientScale = 1.0;
    bool gradientReverse = false;
};

QPsdBorder::QPsdBorder(const QPsdDescriptor &descriptor)
    : d(new Private(descriptor.data()))
{
    if (d->fillType == Pattern)
        d->patternFill.reset(new QPsdPatternFill(descriptor));
}

QPsdBorder::~QPsdBorder() = default;

bool QPsdBorder::isEnable() const
{
    return d->enabled;
}

int QPsdBorder::size() const
{
    return d->size;
}

QPsdBorder::Position QPsdBorder::position() const
{
    return d->position;
}

QPsdBlend::Mode QPsdBorder::blendMode() const
{
    return d->blendMode;
}

qreal QPsdBorder::opacity() const
{
    return d->opacity;
}

bool QPsdBorder::isOverPrint() const
{
    return d->overPrint;
}

QPsdBorder::FillType QPsdBorder::fillType() const
{
    return d->fillType;
}

QColor QPsdBorder::color() const
{
    return d->color;
}

const QPsdPatternFill *QPsdBorder::patternFill() const
{
    return d->patternFill.data();
}
QVariant QPsdBorder::gradient() const { return d->gradient; }
QByteArray QPsdBorder::gradientType() const { return d->gradientType; }
QString QPsdBorder::gradientMethod() const { return d->gradientMethod; }
qreal QPsdBorder::gradientAngle() const { return d->gradientAngle; }
qreal QPsdBorder::gradientScale() const { return d->gradientScale; }
bool QPsdBorder::isGradientReversed() const { return d->gradientReverse; }

QT_END_NAMESPACE
