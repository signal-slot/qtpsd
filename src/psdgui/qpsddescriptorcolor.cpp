// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsddescriptorcolor_p.h"

#include <QtPsdCore/QPsdUnitFloat>
#include <QtCore/QtMath>
#include <QtGui/QImage>

QT_BEGIN_NAMESPACE

namespace QtPsdGui {

namespace {

using Data = QHash<QByteArray, QVariant>;

bool number(const Data &d, const char *key, double *out)
{
    const auto it = d.constFind(key);
    if (it == d.cend())
        return false;
    const QVariant &v = *it;
    if (v.metaType() == QMetaType::fromType<QPsdUnitFloat>()) {
        *out = v.value<QPsdUnitFloat>().value();
        return true;
    }
    if (!v.canConvert<double>())
        return false;
    bool ok = false;
    const double x = v.toDouble(&ok);
    if (!ok)
        return false;
    *out = x;
    return true;
}

double num(const Data &d, const char *key, double fallback = 0)
{
    double x = fallback;
    number(d, key, &x);
    return x;
}

double pct(const Data &d, const char *key)
{
    return qBound(0.0, num(d, key) / 100.0, 1.0);
}

double srgbEncode(double c)
{
    c = qBound(0.0, c, 1.0);
    return c <= 0.0031308 ? 12.92 * c : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
}

QColor fromLab(double L, double a, double b)
{
    // CIE Lab (D50) -> XYZ (D50)
    const double fy = (L + 16.0) / 116.0;
    const double fx = fy + a / 500.0;
    const double fz = fy - b / 200.0;
    constexpr double eps = 216.0 / 24389.0;
    constexpr double kappa = 24389.0 / 27.0;
    const double fx3 = fx * fx * fx;
    const double fz3 = fz * fz * fz;
    const double xr = fx3 > eps ? fx3 : (116.0 * fx - 16.0) / kappa;
    const double yr = L > kappa * eps ? fy * fy * fy : L / kappa;
    const double zr = fz3 > eps ? fz3 : (116.0 * fz - 16.0) / kappa;
    const double X = xr * 0.96422;
    const double Y = yr;
    const double Z = zr * 0.82521;
    // XYZ (D50) -> linear sRGB (Bradford adapted)
    const double r = 3.1338561 * X - 1.6168667 * Y - 0.4906146 * Z;
    const double g = -0.9787684 * X + 1.9161415 * Y + 0.0334540 * Z;
    const double bl = 0.0719453 * X - 0.2289914 * Y + 1.4052427 * Z;
    return QColor::fromRgbF(srgbEncode(r), srgbEncode(g), srgbEncode(bl));
}

} // namespace

QColor descriptorColor(const QByteArray &classId, const QHash<QByteArray, QVariant> &d)
{
    const bool isRgb = classId == "RGBC" || classId == "RGBc";
    if (classId == "Grsc" || (classId.isEmpty() && d.contains("Gry "))) {
        if (!d.contains("Gry "))
            return QColor();
        const double g = 1.0 - pct(d, "Gry ");
        return QColor::fromRgbF(g, g, g);
    }
    if (classId == "LbCl" || (classId.isEmpty() && d.contains("Lmnc"))) {
        if (!d.contains("Lmnc"))
            return QColor();
        return fromLab(qBound(0.0, num(d, "Lmnc"), 100.0),
                       qBound(-128.0, num(d, "A   "), 127.0),
                       qBound(-128.0, num(d, "B   "), 127.0));
    }
    if (classId == "HSBC" || (classId.isEmpty() && d.contains("Brgh"))) {
        if (!d.contains("Brgh"))
            return QColor();
        double h = std::fmod(num(d, "H   "), 360.0);
        if (h < 0)
            h += 360.0;
        return QColor::fromHsvF(h / 360.0 >= 1.0 ? 0.0 : h / 360.0, pct(d, "Strt"), pct(d, "Brgh")).toRgb();
    }
    if (classId == "CMYC" || (classId.isEmpty() && d.contains("Cyn "))) {
        if (!d.contains("Cyn "))
            return QColor();
        return QColor::fromCmykF(pct(d, "Cyn "), pct(d, "Mgnt"), pct(d, "Ylw "), pct(d, "Blck")).toRgb();
    }
    if (isRgb || classId.isEmpty() || d.contains("Rd  ") || d.contains("redFloat")) {
        if (d.contains("Rd  ") || d.contains("Grn ") || d.contains("Bl  "))
            return QColor::fromRgbF(qBound(0.0, num(d, "Rd  ") / 255.0, 1.0),
                                    qBound(0.0, num(d, "Grn ") / 255.0, 1.0),
                                    qBound(0.0, num(d, "Bl  ") / 255.0, 1.0));
        if (d.contains("redFloat") || d.contains("greenFloat") || d.contains("blueFloat"))
            return QColor::fromRgbF(qBound(0.0, num(d, "redFloat"), 1.0),
                                    qBound(0.0, num(d, "greenFloat"), 1.0),
                                    qBound(0.0, num(d, "blueFloat"), 1.0));
    }
    return QColor();
}

QColor descriptorCmykColor(const QPsdDescriptor &descriptor)
{
    const auto &d = descriptor.data();
    if (!(descriptor.classID() == "CMYC" || (descriptor.classID().isEmpty() && d.contains("Cyn "))))
        return QColor();
    if (!d.contains("Cyn "))
        return QColor();
    return QColor::fromCmykF(pct(d, "Cyn "), pct(d, "Mgnt"), pct(d, "Ylw "), pct(d, "Blck"));
}

QColor cmykColorThroughProfile(const QColor &cmyk, const QColorSpace &profile)
{
    if (!cmyk.isValid() || cmyk.spec() != QColor::Cmyk || !profile.isValid()
        || profile.colorModel() != QColorSpace::ColorModel::Cmyk)
        return QColor();
    QImage pixel(1, 1, QImage::Format_CMYK8888);
    pixel.setColorSpace(profile);
    // Written byte-wise: QImage::setPixelColor() does not store the channels
    // of a CMYK colour in C, M, Y, K order
    uchar *bits = pixel.bits();
    bits[0] = uchar(qRound(cmyk.cyanF() * 255));
    bits[1] = uchar(qRound(cmyk.magentaF() * 255));
    bits[2] = uchar(qRound(cmyk.yellowF() * 255));
    bits[3] = uchar(qRound(cmyk.blackF() * 255));
    QColor converted = pixel.convertedToColorSpace(QColorSpace(QColorSpace::SRgb)).pixelColor(0, 0);
    if (!converted.isValid())
        return QColor();
    converted.setAlphaF(cmyk.alphaF());
    return converted;
}

QColor descriptorColor(const QPsdDescriptor &descriptor)
{
    return descriptorColor(descriptor.classID(), descriptor.data());
}

QColor descriptorColor(const QVariant &value)
{
    if (value.metaType() == QMetaType::fromType<QColor>())
        return value.value<QColor>();
    if (value.metaType() == QMetaType::fromType<QPsdDescriptor>())
        return descriptorColor(value.value<QPsdDescriptor>());
    Data d;
    if (value.metaType() == QMetaType::fromType<QVariantHash>()) {
        const auto h = value.toHash();
        for (auto it = h.cbegin(); it != h.cend(); ++it)
            d.insert(it.key().toLatin1(), it.value());
    } else if (value.metaType() == QMetaType::fromType<QVariantMap>()) {
        const auto m = value.toMap();
        for (auto it = m.cbegin(); it != m.cend(); ++it)
            d.insert(it.key().toLatin1(), it.value());
    } else {
        return QColor();
    }
    return descriptorColor(QByteArray(), d);
}

} // namespace QtPsdGui

QT_END_NAMESPACE
