// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdborder.h"

QT_BEGIN_NAMESPACE

using namespace Qt::Literals::StringLiterals;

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
        // Photoshop's stroke size is 1..250 px; the value comes from the file
        // and sizes image allocations, so reject or clamp anything else
        // (checked as a double: converting a huge one to int is undefined)
        constexpr int MaximumSize = 250;
        const qreal sizeValue = sz__.value();
        if (!qIsFinite(sizeValue) || sizeValue < 0) {
            qWarning() << "QPsdBorder: invalid stroke size" << sizeValue << ", using 0";
            size = 0;
        } else if (sizeValue > MaximumSize) {
            qWarning() << "QPsdBorder: stroke size" << sizeValue << "exceeds" << MaximumSize << ", clamping";
            size = MaximumSize;
        } else {
            size = int(sizeValue);
        }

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
            // Photoshop stores the "Stripes" method as GIMs
            if (gradientMethod == "GIMs"_L1)
                gradientMethod = u"Strp"_s;
            gradient = QVariant::fromValue(descriptor.value("Grad").value<QPsdDescriptor>());
        } else if (pntT.value() == "Ptrn") {
            fillType = Pattern;
        } else {
            qWarning() << "QPsdBorder: unknown fill type" << pntT.value() << ", using solid color";
            fillType = Solid;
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
