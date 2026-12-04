// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdborder.h"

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
        if (sz__.unit() != QPsdUnitFloat::Pixels)
            qWarning() << "QPsdBorder: stroke size is not in pixels, using its value as is";
        size = sz__.value();

        // Position
        const auto styl = descriptor.value("Styl").value<QPsdEnum>();
        if (styl.type() != "FStl")
            qWarning() << "QPsdBorder: unexpected stroke style type" << styl.type();
        if (styl.value() == "OutF") {
            position = Outer;
        } else if (styl.value() == "InsF") {
            position = Inner;
        } else if (styl.value() == "CtrF") {
            position = Center;
        } else {
            qWarning() << "QPsdBorder: unknown stroke position" << styl.value() << ", using center";
            position = Center;
        }

        // Blend Mode
        const auto md__ = descriptor.value("Md  ").value<QPsdEnum>();
        if (md__.type() != "BlnM")
            qWarning() << "QPsdBorder: unexpected blend mode type" << md__.type();
        blendMode = QPsdBlend::from(md__.value());

        // Opacity
        const auto opctVar = descriptor.value("Opct");
        const auto opct = opctVar.value<QPsdUnitFloat>();
        if (opctVar.isValid() && opct.unit() != QPsdUnitFloat::Percent)
            qWarning() << "QPsdBorder: stroke opacity is not a percentage, using its value as is";
        opacity = opctVar.isValid() ? opct.value() / 100.0 : 1.0;

        // Over Print
        overPrint = descriptor.value("overprint").toBool();

        // Fill Type
        const auto pntT = descriptor.value("PntT").value<QPsdEnum>();
        if (pntT.type() != "FrFl")
            qWarning() << "QPsdBorder: unexpected fill type type" << pntT.type();
        if (pntT.value() == "GrFl") {
            fillType = Gradient;
            const auto angl = descriptor.value("Angl").value<QPsdUnitFloat>();
            if (angl.unit() != QPsdUnitFloat::Angle)
                qWarning() << "QPsdBorder: gradient angle is not an angle";
            const auto type = descriptor.value("Type").value<QPsdEnum>();
            if (type.type() != "GrdT")
                qWarning() << "QPsdBorder: unexpected gradient type type" << type.type();
        } else if (pntT.value() == "SClr") {
            fillType = Solid;
        } else {
            if (pntT.value() != "Ptrn")
                qWarning() << "QPsdBorder: unknown fill type" << pntT.value() << ", using solid color";
            fillType = pntT.value() == "Ptrn" ? Pattern : Solid;
        }
        // Color
        const auto clr_ = descriptor.value("Clr ").value<QPsdDescriptor>().data();
        const auto rd__ = clr_.value("Rd  ").toDouble();
        const auto grn_ = clr_.value("Grn ").toDouble();
        const auto bl__ = clr_.value("Bl  ").toDouble();
        color = QColor::fromRgbF(rd__ / 255.0, grn_ / 255.0, bl__ / 255.0);

    }

    bool enabled = false;
    int size = 0;
    Position position = Center;
    QPsdBlend::Mode blendMode = QPsdBlend::Normal;
    qreal opacity = 1.0;
    bool overPrint = false;
    FillType fillType = Solid;
    QColor color;
};

QPsdBorder::QPsdBorder(const QPsdDescriptor &descriptor)
    : d(new Private(descriptor.data()))
{}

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

QT_END_NAMESPACE
