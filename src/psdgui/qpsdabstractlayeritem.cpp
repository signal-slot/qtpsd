// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsddescriptorcolor_p.h"
#include "qpsdabstractlayeritem.h"
#include "qpsdborder.h"
#include "qpsdpatternfill.h"
#include "qpsdguiglobal.h"
#include "qpsdgradientsampler.h"

#include <QtCore/QCborArray>
#include <QtCore/QCborMap>
#include <QtCore/QtMath>
#include <QtCore/QSharedPointer>

#include <algorithm>

#include <QtGui/QLinearGradient>
#include <QtGui/QRadialGradient>
#include <QtGui/QConicalGradient>
#include <QtGui/QPainter>

#include <QtPsdCore/QPsdEffectsLayer>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdOglwEffect>
#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdCore/QPsdUnitFloat>

QT_BEGIN_NAMESPACE

namespace {
// Feathers a Grayscale8 user mask: pads it with the default colour (what
// lies outside the mask rect) and applies a separable Gaussian blur whose
// sigma is the feather radius in pixels. Returns the padded mask and grows
// rect accordingly.
QImage featherUserMask(const QImage &mask, QRect *rect, quint8 defaultColor, double feather)
{
    const double sigma = feather;
    const int pad = qCeil(3.0 * sigma);
    if (pad <= 0 || mask.isNull())
        return mask;
    const int w = mask.width() + 2 * pad;
    const int h = mask.height() + 2 * pad;
    QList<float> plane(qsizetype(w) * h, float(defaultColor));
    for (int y = 0; y < mask.height(); ++y) {
        const uchar *src = mask.constScanLine(y);
        float *dst = plane.data() + qsizetype(y + pad) * w + pad;
        for (int x = 0; x < mask.width(); ++x)
            dst[x] = src[x];
    }

    QList<float> kernel(2 * pad + 1);
    float sum = 0;
    for (int i = -pad; i <= pad; ++i) {
        kernel[i + pad] = float(qExp(-(i * i) / (2.0 * sigma * sigma)));
        sum += kernel[i + pad];
    }
    for (auto &k : kernel)
        k /= sum;

    // Samples beyond the padded plane take the default colour as well
    const float outside = float(defaultColor);
    QList<float> tmp(plane.size());
    for (int y = 0; y < h; ++y) {
        const float *row = plane.constData() + qsizetype(y) * w;
        for (int x = 0; x < w; ++x) {
            float acc = 0;
            for (int k = -pad; k <= pad; ++k) {
                const int sx = x + k;
                acc += kernel[k + pad] * ((sx >= 0 && sx < w) ? row[sx] : outside);
            }
            tmp[qsizetype(y) * w + x] = acc;
        }
    }
    QImage result(w, h, QImage::Format_Grayscale8);
    if (result.isNull())
        return mask;
    for (int y = 0; y < h; ++y) {
        uchar *dst = result.scanLine(y);
        for (int x = 0; x < w; ++x) {
            float acc = 0;
            for (int k = -pad; k <= pad; ++k) {
                const int sy = y + k;
                acc += kernel[k + pad] * ((sy >= 0 && sy < h) ? tmp[qsizetype(sy) * w + x] : outside);
            }
            dst[x] = uchar(qBound(0, qRound(acc), 255));
        }
    }
    *rect = rect->adjusted(-pad, -pad, pad, pad);
    return result;
}
// The 'Clr ' of an effect descriptor when it is a CMYK colour (CMYK spec),
// else an invalid QColor
QColor cmykColorOf(const QHash<QByteArray, QVariant> &data)
{
    const QVariant clr = data.value("Clr ");
    if (!clr.canConvert<QPsdDescriptor>())
        return QColor();
    return QtPsdGui::descriptorCmykColor(clr.value<QPsdDescriptor>());
}

} // namespace

class QPsdAbstractLayerItem::Private
{
public:
    QPsdLayerRecord record;

    quint32 id = 0;
    QString name;
    QColor color = Qt::transparent;
    bool visible = true;
    qreal opacity = 1.0;
    qreal fillOpacity = 1.0;
    QRect rect;
    QSize documentSize;
    QScopedPointer<QGradient> gradient;
    qreal gradientOpacity = 1.0;
    QCborMap dropShadow;
    QCborMap innerShadow;
    QCborMap innerGlow;
    QCborMap satin;
    qreal layerBlur = 0;
    QScopedPointer<QPsdBorder> border;
    QList<QSharedPointer<QPsdBorder>> borders;
    QScopedPointer<QPsdPatternFill> patternFill;
    PathInfo vectorMask;
    QImage image;
    QImage transparencyMask;
    QImage layerMask;
    QRect layerMaskRect;
    quint8 layerMaskDefaultColor = 255;  // Default: outside mask is opaque
    quint8 layerMaskDensity = 255;  // Default: full density (mask fully applied)
    double vectorMaskFeather = 0.0;  // Gaussian sigma in pixels
    quint8 vectorMaskDensity = 255;  // Default: full density (vector mask fully applied)
    QPsdLinkedLayer::LinkedFile linkedFile;
    QVariantList effects;
    AutoLayout autoLayout;
    AutoLayoutChild autoLayoutChild;
    Constraints constraints;
    QString componentName;
    QString referencedComponent;
    QMap<QString, QString> variableBindings;

    // Gradient overlay effect (lfx2 'GrFl'), sampled per pixel by
    // gradientOverlayImage(); gradient above is the QGradient approximation.
    struct GradientOverlay {
        bool enabled = false;
        QtPsdGui::GradientSpec spec;
        QByteArray type = "Lnr ";
        qreal angle = 90;        // degrees, counter-clockwise
        qreal scale = 1.0;
        QPointF offset;          // fraction of the reference box size
        bool alignWithLayer = true;
        QPsdBlend::Mode blendMode = QPsdBlend::Normal;
    } gradientOverlay;

    // Effect colours given in CMYK (kept in CMYK spec), converted through
    // the document profile by setIccProfile(); invalid when not CMYK
    struct CmykEffectColors {
        QColor dropShadow;
        QColor innerGlow;
        QColor satin;
        QColor colorOverlay;
        qsizetype colorOverlayIndex = -1; // the lfx2 SoFi entry in effects
        QColor border;                    // the top-most stroke (border)
        QList<QColor> borders;            // parallel to borders
    } cmyk;
};

QPsdAbstractLayerItem::QPsdAbstractLayerItem(int width, int height)
    : QPsdAbstractLayerItem()
{
    d->rect = QRect(0, 0, width, height);
}

QPsdAbstractLayerItem::QPsdAbstractLayerItem(const QPsdLayerRecord &record)
    : QPsdAbstractLayerItem()
{
    d->record = record;
    const auto additionalLayerInformation = record.additionalLayerInformation();

    // Layer ID
    const auto lyid = additionalLayerInformation.value("lyid").value<quint32>();
    d->id = lyid;

    // Layer name
    d->name = QString::fromUtf8(record.name());
    if (additionalLayerInformation.contains("luni")) {
        d->name = additionalLayerInformation.value("luni").toString();
    }

    // Sheet Color setting
    if (additionalLayerInformation.contains("lclr")) {
        d->color = QColor(additionalLayerInformation.value("lclr").toString());
    }

    // Layer visibility
    d->visible = !record.isVisible();

    // Layer opacity
    d->opacity = record.opacity() / 255.0;

    // Fill opacity (iOpa)
    if (additionalLayerInformation.contains("iOpa")) {
        d->fillOpacity = additionalLayerInformation.value("iOpa").value<quint8>() / 255.0;
    }

    // Layer rectangle
    d->rect = record.rect();

    // "Layer Effects" visibility switch: when it is off, none of the
    // layer's effects (legacy lrFX or lfx2) are drawn
    const bool effectsVisible = !additionalLayerInformation.contains("lfx2")
        || additionalLayerInformation.value("lfx2").value<QPsdDescriptor>().data()
               .value("masterFXSwitch", true).toBool();

    if (effectsVisible && additionalLayerInformation.contains("lrFX")) {
        const auto effectsLayer = additionalLayerInformation.value("lrFX").value<QPsdEffectsLayer>();
        d->effects = effectsLayer.effects();
    }

    // Effects
    if (effectsVisible && additionalLayerInformation.contains("lfx2")) {
        const auto lfx2 = additionalLayerInformation.value("lfx2").value<QPsdDescriptor>();
        std::function<bool(const QPsdDescriptor &, int indent)> debugDescriptor = [&](const QPsdDescriptor &descriptor, int indent) {
            const auto data = descriptor.data();
            if (data.contains("enab") && !data.value("enab").toBool()) {
                return false;
            }
            qDebug() << QByteArray(indent* 2, ' ').constData() << descriptor.classID() << ": {{";
            indent++;
            const auto keys = data.keys();
            for (const auto &key : keys) {
                const auto value = data.value(key);
                if (value.canConvert<QPsdDescriptor>()) {
                    qDebug() << QByteArray(indent* 2, ' ').constData() << key << ":";
                    debugDescriptor(value.value<QPsdDescriptor>(), indent + 1);
                } else if (value.canConvert<QPsdEnum>()) {
                    const auto psdEnum = value.value<QPsdEnum>();
                    qDebug() << QByteArray(indent* 2, ' ').constData() << key << ":" << psdEnum.value() << "(" << psdEnum.type() << ")";
                } else if (value.canConvert<QPsdUnitFloat>()) {
                    const auto psdUnitFloat = value.value<QPsdUnitFloat>();
                    qDebug() << QByteArray(indent* 2, ' ').constData() << key << ":" << psdUnitFloat.value() << "(" << psdUnitFloat.unit() << ")";
                } else if (value.canConvert<QVariantList>()) {
                    qDebug() << QByteArray(indent* 2, ' ').constData() << key << ": [";
                    indent++;
                    for (const auto &v : value.toList()) {
                        if (v.canConvert<QPsdDescriptor>()) {
                            debugDescriptor(v.value<QPsdDescriptor>(), indent);
                        } else if (v.canConvert<QPsdEnum>()) {
                            const auto psdEnum = v.value<QPsdEnum>();
                            qDebug() << QByteArray(indent* 2, ' ').constData() << key << ":" << psdEnum.value() << "(" << psdEnum.type() << ")";
                        } else if (value.canConvert<QPsdUnitFloat>()) {
                            const auto psdUnitFloat = value.value<QPsdUnitFloat>();
                            qDebug() << QByteArray(indent* 2, ' ').constData() << key << ":" << psdUnitFloat.value() << "(" << psdUnitFloat.unit() << ")";
                        } else {
                            qDebug() << QByteArray(indent* 2, ' ').constData() << v;
                        }
                    }
                    indent--;
                    qDebug() << QByteArray(indent* 2, ' ').constData() << "]";
                } else {
                    qDebug() << QByteArray(indent* 2, ' ').constData() << key << ":" << value;
                }
            }
            indent--;
            qDebug() << QByteArray(indent* 2, ' ').constData() << "}}";
            return true;
        };

        // debugDescriptor(lfx2, 0);

        auto fx = lfx2.data();

        // Gradient overlay geometry and interpolation, for per-pixel sampling
        if (fx.contains("GrFl")) {
            const auto grfl = fx.value("GrFl").value<QPsdDescriptor>().data();
            if (grfl.value("enab", false).toBool()) {
                auto &overlay = d->gradientOverlay;
                overlay.spec = QtPsdGui::gradientSpecFromDescriptor(
                    grfl.value("Grad"),
                    QString::fromLatin1(grfl.value("gs99").value<QPsdEnum>().value()),
                    grfl.value("Rvrs").toBool());
                overlay.enabled = !overlay.spec.colorStops.isEmpty();
                // Smoothness (Intr, 0..4096, 100% when absent): Classic
                // gradients and those without a method are eased between
                // their stops by a Hermite spline (the sampler ignores the
                // weight for the other methods)
                {
                    const auto grad = grfl.value("Grad").value<QPsdDescriptor>().data();
                    const double intr = grad.contains("Intr") ? grad.value("Intr").toDouble() : 4096.0;
                    overlay.spec.easeWeight = QtPsdGui::gradientEaseWeight(overlay.spec.method, intr);
                }
                const auto type = grfl.value("Type").value<QPsdEnum>().value();
                if (!type.isEmpty())
                    overlay.type = type;
                if (grfl.contains("Angl"))
                    overlay.angle = grfl.value("Angl").value<QPsdUnitFloat>().value();
                const auto scale = grfl.value("Scl ").value<QPsdUnitFloat>().value();
                if (scale > 0)
                    overlay.scale = scale / 100.0;
                const auto ofst = grfl.value("Ofst").value<QPsdDescriptor>().data();
                overlay.offset = QPointF(ofst.value("Hrzn").value<QPsdUnitFloat>().value() / 100.0,
                                         ofst.value("Vrtc").value<QPsdUnitFloat>().value() / 100.0);
                overlay.alignWithLayer = grfl.value("Algn", true).toBool();
                const auto mode = grfl.value("Md  ").value<QPsdEnum>().value();
                if (!mode.isEmpty()) {
                    const auto blend = QPsdBlend::from(mode);
                    if (blend != QPsdBlend::Invalid && blend != QPsdBlend::PassThrough)
                        overlay.blendMode = blend;
                }
            }
        }

        // Gradient Fill
        if (fx.contains("GrFl")) {
            const auto grfl = fx.take("GrFl").value<QPsdDescriptor>().data();
            if (grfl.value("enab", false).toBool()) {
                const auto md__ = grfl.value("Md  ").value<QPsdEnum>();
                Q_ASSERT(md__.type() == "BlnM");
                const auto dthr = grfl.value("Dthr").toBool();
                Q_UNUSED(dthr);
                const auto ofst = grfl.value("Ofst").value<QPsdDescriptor>().data();
                const auto hrzn = ofst.value("Hrzn").value<QPsdUnitFloat>();
                Q_ASSERT(hrzn.unit() == QPsdUnitFloat::Percent);
                const auto vrtc = ofst.value("Vrtc").value<QPsdUnitFloat>();
                Q_ASSERT(vrtc.unit() == QPsdUnitFloat::Percent);
                const auto opct = grfl.value("Opct").value<QPsdUnitFloat>();
                Q_ASSERT(opct.unit() == QPsdUnitFloat::Percent);
                d->gradientOpacity = opct.value() / 100.0;

                const auto type = grfl.value("Type").value<QPsdEnum>();
                Q_ASSERT(type.type() == "GrdT");
                const auto grad = grfl.value("Grad").value<QPsdDescriptor>().data();
                const auto intr = grad.value("Intr").toDouble();
                const auto trns = grad.value("Trns").toList();
                const auto clrs = grad.value("Clrs").toList();
                const auto nm = grad.value("Nm  ").toString();
                Q_UNUSED(nm); // TODO
                const auto grdf = grad.value("GrdF").value<QPsdEnum>();
                Q_ASSERT(grdf.type() == "GrdF");
                QList<QPair<double, double>> transparencies;
                for (const auto &tln : trns) {
                    const auto trnS = tln.value<QPsdDescriptor>().data();
                    const auto lctn = trnS.value("Lctn").toInt();
                    const auto opct = trnS.value("Opct").value<QPsdUnitFloat>();
                    Q_ASSERT(opct.unit() == QPsdUnitFloat::Percent);
                    const auto mdpn = trnS.value("Mdpn").toInt();
                    Q_UNUSED(mdpn);
                    transparencies.append({ lctn, opct.value() });
                }
                QList<QPair<double, QColor>> colors;
                for (const auto &clr : clrs) {
                    const auto clrt = clr.value<QPsdDescriptor>().data();
                    const auto type = clrt.value("Type").value<QPsdEnum>();
                    Q_ASSERT(type.type() == "Clry");
                    const auto lctn = clrt.value("Lctn").toInt();
                    const auto clrDescriptor = clrt.value("Clr ").value<QPsdDescriptor>();
                    QColor color = QtPsdGui::descriptorColor(clrDescriptor);
                    if (!color.isValid())
                        color = Qt::black;
                    const auto mdpn = clrt.value("Mdpn").toInt();
                    Q_UNUSED(mdpn);
                    colors.append({ lctn, color });
                }

                const auto rvrs = grfl.value("Rvrs").toBool();

                const auto angl = grfl.value("Angl").value<QPsdUnitFloat>();
                Q_ASSERT(angl.unit() == QPsdUnitFloat::Angle);

                const auto scl_ = grfl.value("Scl ").value<QPsdUnitFloat>();
                Q_ASSERT(scl_.unit() == QPsdUnitFloat::Percent);

                const auto algn = grfl.value("Algn").toBool();
                Q_UNUSED(algn);

                QGradientStops stops;
                for (const auto &color : colors) {
                    QColor c = color.second;
                    if (!transparencies.isEmpty()) {
                        // Interpolate the opacity stops at this colour position.
                        double alpha = transparencies.last().second;
                        for (int i = 0; i < transparencies.size() - 1; ++i) {
                            const auto &t0 = transparencies.at(i);
                            const auto &t1 = transparencies.at(i + 1);
                            if (color.first >= t0.first && color.first <= t1.first) {
                                const double range = t1.first - t0.first;
                                alpha = range <= 0 ? t0.second : t0.second + (color.first - t0.first) / range * (t1.second - t0.second);
                                break;
                            }
                        }
                        c.setAlphaF(qBound(0.0, alpha / 100.0, 1.0));
                    }
                    stops.append({ color.first / intr, c });
                }
                if (rvrs) {
                    QGradientStops reversed;
                    for (int i = stops.size() - 1; i >= 0; --i)
                        reversed.append({ 1.0 - stops.at(i).first, stops.at(i).second });
                    stops = reversed;
                }

                const QSizeF size = d->rect.size();
                const double scale = scl_.value() > 0 ? scl_.value() / 100.0 : 1.0;
                // Offset is a percentage of the layer size; the vertical axis points down.
                const QPointF center(size.width() / 2 + hrzn.value() * size.width() / 100.0,
                                     size.height() / 2 + vrtc.value() * size.height() / 100.0);
                const auto angle = angl.value() * M_PI / 180.0;
                const QPointF dir(std::cos(angle), -std::sin(angle));
                // Along the gradient direction the layer bounds span |w cos| + |h sin|.
                const double length = (qAbs(size.width() * std::cos(angle)) + qAbs(size.height() * std::sin(angle))) * scale;
                const double radius = qMax(size.width(), size.height()) / 2 * scale;

                if (type.value() == "Lnr ") {
                    auto gradient = new QLinearGradient(center - dir * length / 2, center + dir * length / 2);
                    gradient->setStops(stops);
                    d->gradient.reset(gradient);
                } else if (type.value() == "Rdl " || type.value() == "Dmnd") {
                    // Diamond has no Qt equivalent; approximate it with a radial gradient.
                    auto gradient = new QRadialGradient(center, radius, center);
                    gradient->setStops(stops);
                    d->gradient.reset(gradient);
                } else if (type.value() == "Angl") {
                    auto gradient = new QConicalGradient(center, angl.value());
                    // PSD sweeps clockwise, Qt counter-clockwise.
                    QGradientStops flipped;
                    for (const auto &stop : stops)
                        flipped.prepend({ 1.0 - stop.first, stop.second });
                    gradient->setStops(flipped);
                    d->gradient.reset(gradient);
                } else if (type.value() == "Rflc") {
                    // Mirror the centre->edge stops around the middle of the span.
                    QGradientStops mirrored;
                    for (int i = stops.size() - 1; i >= 0; --i)
                        mirrored.append({ (1.0 - stops.at(i).first) * 0.5, stops.at(i).second });
                    for (int i = 1; i < stops.size(); ++i)
                        mirrored.append({ 0.5 + stops.at(i).first * 0.5, stops.at(i).second });
                    auto gradient = new QLinearGradient(center - dir * length / 2, center + dir * length / 2);
                    gradient->setStops(mirrored);
                    d->gradient.reset(gradient);
                } else {
                    qWarning() << name() << type.value() << "not supported";
                }
            }
        }

        // Drop Shadow
        if (fx.contains("DrSh")
            && fx.value("DrSh").value<QPsdDescriptor>().data().value("enab", true).toBool()) {
            QCborMap dropShadow;
            const auto drsh = fx.take("DrSh").value<QPsdDescriptor>().data();

            const auto md__ = drsh.value("Md  ").value<QPsdEnum>();
            Q_ASSERT(md__.type() == "BlnM");
            dropShadow.insert("mode"_L1, QString::fromUtf8(md__.value()));

            const auto opct = drsh.value("Opct").value<QPsdUnitFloat>();
            Q_ASSERT(opct.unit() == QPsdUnitFloat::Percent);
            dropShadow.insert("opacity"_L1, opct.value() / 100.0);

            const auto lagl = drsh.value("lagl").value<QPsdUnitFloat>();
            Q_ASSERT(lagl.unit() == QPsdUnitFloat::Angle);
            dropShadow.insert("angle"_L1, lagl.value());
            const auto uglg = drsh.value("uglg").toBool();
            dropShadow.insert("useGlobalLight"_L1, uglg);

            const auto dstn = drsh.value("Dstn").value<QPsdUnitFloat>();
            Q_ASSERT(dstn.unit() == QPsdUnitFloat::Pixels);
            dropShadow.insert("distance"_L1, dstn.value());

            const auto cmkt = drsh.value("Ckmt").value<QPsdUnitFloat>();
            Q_ASSERT(cmkt.unit() == QPsdUnitFloat::Pixels);
            dropShadow.insert("spread"_L1, cmkt.value() / 100.0);

            const auto blur = drsh.value("blur").value<QPsdUnitFloat>();
            Q_ASSERT(blur.unit() == QPsdUnitFloat::Pixels);
            dropShadow.insert("size"_L1, blur.value());

            const auto trns = drsh.value("Trns").value<QPsdDescriptor>().data();
            const auto nm__ = trns.value("Nm  ").toString();
            QCborMap transferMap;
            transferMap.insert("name"_L1, nm__);
            QCborArray transfer;
            const auto crv_ = trns.value("Crv ").toList();
            for (const auto &crv : crv_) {
                const auto crpt = crv.value<QPsdDescriptor>().data();
                const auto hrzn = crpt.value("Hrzn").toDouble();
                const auto vrtc = crpt.value("Vrtc").toDouble();
                QCborMap point;
                point.insert("horizontal"_L1, hrzn);
                point.insert("vertical"_L1, vrtc);
                transfer.append(point);
            }
            transferMap.insert("points"_L1, transfer);
            dropShadow.insert("transfer"_L1, transferMap);

            QColor shadowColor = QtPsdGui::descriptorColor(drsh.value("Clr "));
            if (!shadowColor.isValid())
                shadowColor = Qt::black;
            dropShadow.insert("color"_L1, shadowColor.name());
            d->cmyk.dropShadow = cmykColorOf(drsh);

            const auto anta = drsh.value("AntA").toBool();
            dropShadow.insert("antialias"_L1, anta);

            const auto nose = drsh.value("Nose").value<QPsdUnitFloat>();
            Q_ASSERT(nose.unit() == QPsdUnitFloat::Percent);
            dropShadow.insert("noise"_L1, nose.value() / 100.0);

            const auto layerConceals = drsh.value("layerConceals").toBool();
            dropShadow.insert("layerConceals"_L1, layerConceals);
            const auto present = drsh.value("present").toBool();
            dropShadow.insert("present"_L1, present);
            d->dropShadow = dropShadow;
        }

        if (fx.contains("patternFill")) {
            const auto patternFill = fx.take("patternFill").value<QPsdDescriptor>();
            if (patternFill.data().value("enab", false).toBool()) {
                d->patternFill.reset(new QPsdPatternFill(patternFill));
            }
        }

        // Border
        if (fx.contains("FrFX")) {
            const auto frFX = fx.take("FrFX").value<QPsdDescriptor>();
            if (frFX.data().value("enab", false).toBool()) {
                d->border.reset(new QPsdBorder(frFX));
            }
        }

        auto descriptorColor = [](const QHash<QByteArray, QVariant> &data) -> QColor {
            const QColor c = QtPsdGui::descriptorColor(data.value("Clr "));
            return c.isValid() ? c : QColor(Qt::black);
        };

        // Color overlay
        if (fx.contains("SoFi")) {
            const auto sofi = fx.take("SoFi").value<QPsdDescriptor>().data();
            if (sofi.value("enab", false).toBool()) {
                // lrFX carries a legacy copy of the same effect; the lfx2
                // descriptor is authoritative, so drop the legacy one
                for (int i = d->effects.size() - 1; i >= 0; --i) {
                    const auto &existing = d->effects.at(i);
                    if (existing.canConvert<QPsdSofiEffect>() && !existing.canConvert<QPsdOglwEffect>())
                        d->effects.removeAt(i);
                }
                QPsdSofiEffect effect;
                effect.setBlendMode(sofi.value("Md  ").value<QPsdEnum>().value());
                const auto opct = sofi.value("Opct").value<QPsdUnitFloat>();
                effect.setOpacity(qRound(opct.value() / 100.0 * 255.0));
                effect.setNativeColor(descriptorColor(sofi).name());
                d->effects.append(QVariant::fromValue(effect));
                d->cmyk.colorOverlay = cmykColorOf(sofi);
                d->cmyk.colorOverlayIndex = d->effects.size() - 1;
            }
        }

        // Inner glow
        if (fx.contains("IrGl")) {
            const auto irgl = fx.take("IrGl").value<QPsdDescriptor>().data();
            if (irgl.value("enab", false).toBool()) {
                QCborMap glow;
                glow.insert("color"_L1, descriptorColor(irgl).name());
                glow.insert("mode"_L1, QString::fromUtf8(irgl.value("Md  ").value<QPsdEnum>().value()));
                glow.insert("opacity"_L1, irgl.value("Opct").value<QPsdUnitFloat>().value() / 100.0);
                glow.insert("size"_L1, irgl.value("blur").value<QPsdUnitFloat>().value());
                glow.insert("choke"_L1, irgl.value("Ckmt").value<QPsdUnitFloat>().value());
                // Glow source: edge (SrcE, default) or center (SrcC)
                glow.insert("center"_L1, irgl.value("glwS").value<QPsdEnum>().value() == "SrcC");
                d->innerGlow = glow;
                d->cmyk.innerGlow = cmykColorOf(irgl);
            }
        }

        // Satin
        if (fx.contains("ChFX")) {
            const auto chfx = fx.take("ChFX").value<QPsdDescriptor>().data();
            if (chfx.value("enab", false).toBool()) {
                QCborMap satin;
                satin.insert("color"_L1, descriptorColor(chfx).name());
                satin.insert("mode"_L1, QString::fromUtf8(chfx.value("Md  ").value<QPsdEnum>().value()));
                satin.insert("opacity"_L1, chfx.value("Opct").value<QPsdUnitFloat>().value() / 100.0);
                satin.insert("angle"_L1, chfx.value("lagl").value<QPsdUnitFloat>().value());
                satin.insert("distance"_L1, chfx.value("Dstn").value<QPsdUnitFloat>().value());
                satin.insert("size"_L1, chfx.value("blur").value<QPsdUnitFloat>().value());
                satin.insert("invert"_L1, chfx.value("Invr").toBool());
                d->satin = satin;
                d->cmyk.satin = cmykColorOf(chfx);
            }
        }

        const auto keys = fx.keys();
        for (const auto &key : keys) {
            const auto value = fx.value(key);
            if (!value.canConvert<QPsdDescriptor>())
                continue;
            const auto descriptor = value.value<QPsdDescriptor>().data();
            if (!descriptor.contains("enab") || !descriptor.value("enab").toBool())
                continue;
            qDebug() << key << descriptor;
        }
    }

    // Stroke effects. lmfx carries every instance of the multi-instance
    // effects (frameFXMulti lists the strokes top-most first); lfx2 holds at
    // most one FrFX. Photoshop writes lmfx instead of lfx2 as soon as a layer
    // has more than one stroke, so prefer it when present.
    {
        QList<QPsdDescriptor> frames;
        bool masterSwitch = true;
        if (additionalLayerInformation.contains("lmfx")) {
            const auto lmfx = additionalLayerInformation.value("lmfx").value<QPsdDescriptor>().data();
            masterSwitch = lmfx.value("masterFXSwitch", true).toBool();
            const auto multi = lmfx.value("frameFXMulti").toList();
            for (const auto &frame : multi)
                frames.append(frame.value<QPsdDescriptor>());
            if (frames.isEmpty() && lmfx.contains("FrFX"))
                frames.append(lmfx.value("FrFX").value<QPsdDescriptor>());
        }
        if (frames.isEmpty() && additionalLayerInformation.contains("lfx2")) {
            const auto lfx2 = additionalLayerInformation.value("lfx2").value<QPsdDescriptor>().data();
            masterSwitch = lfx2.value("masterFXSwitch", true).toBool();
            if (lfx2.contains("FrFX"))
                frames.append(lfx2.value("FrFX").value<QPsdDescriptor>());
        }
        d->border.reset();
        if (masterSwitch) {
            for (const auto &frame : std::as_const(frames)) {
                if (!frame.data().value("enab", false).toBool())
                    continue;
                d->borders.append(QSharedPointer<QPsdBorder>::create(frame));
                d->cmyk.borders.append(cmykColorOf(frame.data()));
                // border() keeps returning the top-most stroke
                if (!d->border) {
                    d->border.reset(new QPsdBorder(frame));
                    d->cmyk.border = d->cmyk.borders.last();
                }
            }
        }
    }

    // Layer image
    auto imageData = record.imageData();
    const auto header = imageData.header();
    // The channel image data bakes the layer opacity into its alpha, but
    // opacity() and fillOpacity() are applied when the layer is painted;
    // keep the pixels of raster layers at full alpha so the opacity is not
    // applied twice. Text and shape layers are painted from their own data
    // and exporters consume their baked image, so they stay as they were.
    const bool paintedFromPixels = !additionalLayerInformation.contains("TySh")
        && !additionalLayerInformation.contains("vscg")
        && !additionalLayerInformation.contains("SoCo")
        && !additionalLayerInformation.contains("PtFl")
        && !additionalLayerInformation.contains("GdFl");
    if (paintedFromPixels)
        imageData.setOpacity(255);

    // Use imageDataToImage function to create a QImage that owns its data
    d->image = QtPsdGui::imageDataToImage(imageData, header);

    // Transparency mask
    const auto transparencyMaskData = imageData.transparencyMaskData();
    if (!transparencyMaskData.isEmpty()) {
        const auto w = imageData.width();
        const auto h = imageData.height();
        // Create QImage that owns its data
        QImage image(w, h, QImage::Format_Grayscale8);
        if (!image.isNull() && static_cast<size_t>(transparencyMaskData.size()) >= static_cast<size_t>(w) * h) {
            // Row-by-row copy to handle QImage row alignment (bytesPerLine may differ from width)
            for (quint32 y = 0; y < h; ++y) {
                memcpy(image.scanLine(y), transparencyMaskData.constData() + y * w, w);
            }
            d->transparencyMask = image;
        }
    }

    // User-supplied layer mask (raster mask)
    //
    // When a layer has both a vector mask and a raster (user) mask, the
    // primary mask fields and channel -2 describe the rasterized vector mask
    // (flag "from rendering other data"); the real user mask then lives in
    // channel -3 with its own rect, flags and default colour. Otherwise the
    // primary fields and channel -2 are the user mask itself.
    //
    // Skip if:
    // - Mask info is empty
    // - Mask is disabled
    // - Mask came from rendering other data (the vector mask, handled
    //   separately via vectorMask()) and there is no real user mask
    // The "position relative to layer" flag only says the mask moves with
    // the layer; its rect is stored in document coordinates either way.
    const auto maskInfo = record.layerMaskAdjustmentLayerData();
    const bool useRealMask = !maskInfo.isNull() && maskInfo.hasRealUserMask()
        && !imageData.channelData(QPsdChannelInfo::RealUserSuppliedLayerMask).isEmpty();
    const QByteArray layerMaskData = useRealMask
        ? imageData.channelData(QPsdChannelInfo::RealUserSuppliedLayerMask)
        : imageData.userSuppliedLayerMask();
    const quint8 maskFlags = useRealMask ? maskInfo.realFlags() : maskInfo.flags();
    const bool maskDisabled = maskFlags & 0x02;
    const bool maskFromOtherData = maskFlags & 0x08;
    if (!maskInfo.isNull() && !maskDisabled && !maskFromOtherData) {
        const auto maskRect = useRealMask ? maskInfo.realUserMaskRect() : maskInfo.rect();
        const quint8 defaultColor = useRealMask ? maskInfo.realDefaultColor() : maskInfo.defaultColor();
        const auto w = maskRect.width();
        const auto h = maskRect.height();
        if (!layerMaskData.isEmpty() && w > 0 && h > 0) {
            QImage maskImage(w, h, QImage::Format_Grayscale8);
            if (!maskImage.isNull() && static_cast<size_t>(layerMaskData.size()) >= static_cast<size_t>(w) * h) {
                // Row-by-row copy to handle QImage row alignment (bytesPerLine may differ from width)
                for (int y = 0; y < h; ++y) {
                    memcpy(maskImage.scanLine(y), layerMaskData.constData() + y * w, w);
                }
                QRect featheredRect = maskRect;
                // Feather is in pixels; guard against absurd values from
                // malformed files so the padding stays bounded.
                if ((maskInfo.maskParameters() & 0x02) && maskInfo.userMaskFeather() > 0
                    && maskInfo.userMaskFeather() <= 250)
                    maskImage = featherUserMask(maskImage, &featheredRect, defaultColor, maskInfo.userMaskFeather());
                d->layerMask = maskImage;
                d->layerMaskRect = featheredRect;
                d->layerMaskDefaultColor = defaultColor;
                if (maskInfo.maskParameters() & 0x01)
                    d->layerMaskDensity = maskInfo.userMaskDensity();
            }
        } else if (defaultColor != 255) {
            // Photoshop stores an everywhere-hidden mask (e.g. a fully
            // inverted mask) as an empty rect with default color 0: the
            // whole layer takes the default color. Represent it as a 1x1
            // mask so the outside-the-mask handling in every consumer
            // applies the default.
            QImage maskImage(1, 1, QImage::Format_Grayscale8);
            maskImage.fill(defaultColor);
            d->layerMask = maskImage;
            d->layerMaskRect = QRect(maskRect.topLeft(), QSize(1, 1));
            d->layerMaskDefaultColor = defaultColor;
            if (maskInfo.maskParameters() & 0x01)
                d->layerMaskDensity = maskInfo.userMaskDensity();
        }
    }

    // Document size
    d->documentSize = QSize(header.width(), header.height());

    // Vector mask
    if (additionalLayerInformation.contains("vmsk")) {
        const auto vms = additionalLayerInformation.value("vmsk").value<QPsdVectorMaskSetting>();
        if (!vms.disable()) {
            d->vectorMask = parseShape(vms);
            // Vector mask density from the mask parameters (Properties panel);
            // below 255 the layer stays partly visible outside the mask
            if (!maskInfo.isNull() && (maskInfo.flags() & 0x10) && (maskInfo.maskParameters() & 0x04))
                d->vectorMaskDensity = maskInfo.vectorMaskDensity();
            // Bounded like the user-mask feather: ignore absurd values from malformed files
            if (!maskInfo.isNull() && (maskInfo.flags() & 0x10) && (maskInfo.maskParameters() & 0x08)) {
                const double feather = maskInfo.vectorMaskFeather();
                if (qIsFinite(feather) && feather > 0 && feather <= 250)
                    d->vectorMaskFeather = feather;
            }
            // Vector-only shape layers (e.g. written by ag-psd) carry an empty
            // record rect: derive the item rect from the path bounds and make
            // the path relative to it.
            if (d->rect.isEmpty() && !d->vectorMask.path.isEmpty()) {
                const QRectF pb = d->vectorMask.path.boundingRect();
                const QRect bounds(pb.topLeft().toPoint(), pb.size().toSize());
                if (!bounds.isEmpty()) {
                    d->rect = bounds;
                    d->vectorMask = parseShape(vms);
                }
            }
        }
    }
}

QPsdAbstractLayerItem::QPsdAbstractLayerItem()
    : d(new Private)
{}

QPsdAbstractLayerItem::~QPsdAbstractLayerItem() = default;

QPsdLayerRecord QPsdAbstractLayerItem::record() const
{
    return d->record;
}

void QPsdAbstractLayerItem::setRecord(const QPsdLayerRecord &record)
{
    d->record = record;
}

quint32 QPsdAbstractLayerItem::id() const
{
    return d->id;
}

QString QPsdAbstractLayerItem::name() const
{
    return d->name;
}

QColor QPsdAbstractLayerItem::color() const
{
    return d->color;
}

bool QPsdAbstractLayerItem::isVisible() const
{
    return d->visible;
}

qreal QPsdAbstractLayerItem::opacity() const
{
    return d->opacity;
}

qreal QPsdAbstractLayerItem::fillOpacity() const
{
    return d->fillOpacity;
}

QRect QPsdAbstractLayerItem::rect() const
{
    return d->rect;
}

QGradient *QPsdAbstractLayerItem::gradient() const
{
    return d->gradient.data();
}

qreal QPsdAbstractLayerItem::gradientOpacity() const
{
    return d->gradientOpacity;
}

QCborMap QPsdAbstractLayerItem::dropShadow() const
{
    return d->dropShadow;
}

QCborMap QPsdAbstractLayerItem::innerShadow() const
{
    return d->innerShadow;
}

QCborMap QPsdAbstractLayerItem::innerGlow() const
{
    return d->innerGlow;
}

QCborMap QPsdAbstractLayerItem::satin() const
{
    return d->satin;
}

QPsdBorder *QPsdAbstractLayerItem::border() const
{
    return d->border.data();
}

QList<QPsdBorder *> QPsdAbstractLayerItem::borders() const
{
    QList<QPsdBorder *> result;
    result.reserve(d->borders.size());
    for (const auto &border : d->borders)
        result.append(border.data());
    return result;
}

QPsdPatternFill *QPsdAbstractLayerItem::patternFill() const
{
    return d->patternFill.data();
}

QPsdAbstractLayerItem::PathInfo QPsdAbstractLayerItem::vectorMask() const
{
    return d->vectorMask;
}

QImage QPsdAbstractLayerItem::image() const
{
    return d->image;
}

QImage QPsdAbstractLayerItem::transparencyMask() const
{
    return d->transparencyMask;
}

QImage QPsdAbstractLayerItem::layerMask() const
{
    return d->layerMask;
}

QRect QPsdAbstractLayerItem::layerMaskRect() const
{
    return d->layerMaskRect;
}

quint8 QPsdAbstractLayerItem::layerMaskDefaultColor() const
{
    return d->layerMaskDefaultColor;
}

quint8 QPsdAbstractLayerItem::layerMaskDensity() const
{
    return d->layerMaskDensity;
}

double QPsdAbstractLayerItem::vectorMaskFeather() const
{
    return d->vectorMaskFeather;
}

quint8 QPsdAbstractLayerItem::vectorMaskDensity() const
{
    return d->vectorMaskDensity;
}

bool QPsdAbstractLayerItem::transparencyShapesLayer() const
{
    const auto ali = d->record.additionalLayerInformation();
    const auto it = ali.constFind("tsly");
    if (it == ali.constEnd() || !it->canConvert<quint8>())
        return true;
    return it->value<quint8>() != 0;
}

QPsdLinkedLayer::LinkedFile QPsdAbstractLayerItem::linkedFile() const
{
    return d->linkedFile;
}

void QPsdAbstractLayerItem::setLinkedFile(const QPsdLinkedLayer::LinkedFile &linkedFile)
{
    d->linkedFile = linkedFile;
}

void QPsdAbstractLayerItem::setIccProfile(const QByteArray &iccProfile)
{
    if (d->image.format() == QImage::Format_CMYK8888 && !iccProfile.isEmpty()) {
        QColorSpace cmykColorSpace = QColorSpace::fromIccProfile(iccProfile);
        if (cmykColorSpace.isValid()) {
            d->image.setColorSpace(cmykColorSpace);
            d->image = d->image.convertedToColorSpace(QColorSpace(QColorSpace::SRgb));
        }
    }

    // CMYK effect colours: through the document profile like the layer
    // raster, instead of the plain CMYK->RGB formula they were decoded with
    auto &cmyk = d->cmyk;
    const bool anyCmyk = cmyk.dropShadow.isValid() || cmyk.innerGlow.isValid()
        || cmyk.satin.isValid() || cmyk.colorOverlay.isValid() || cmyk.border.isValid()
        || std::any_of(cmyk.borders.cbegin(), cmyk.borders.cend(),
                       [](const QColor &c) { return c.isValid(); });
    if (!anyCmyk || iccProfile.isEmpty())
        return;
    const QColorSpace profile = QColorSpace::fromIccProfile(iccProfile);
    if (!profile.isValid())
        return;
    auto converted = [&](QColor &source) {
        const QColor c = QtPsdGui::cmykColorThroughProfile(source, profile);
        source = QColor();
        return c;
    };
    auto updateMap = [&](QCborMap &map, QColor &source) {
        const QColor c = converted(source);
        if (c.isValid() && !map.isEmpty())
            map.insert("color"_L1, c.name());
    };
    updateMap(d->dropShadow, cmyk.dropShadow);
    updateMap(d->innerGlow, cmyk.innerGlow);
    updateMap(d->satin, cmyk.satin);
    if (const QColor c = converted(cmyk.colorOverlay); c.isValid()
        && cmyk.colorOverlayIndex >= 0 && cmyk.colorOverlayIndex < d->effects.size()
        && d->effects.at(cmyk.colorOverlayIndex).metaType() == QMetaType::fromType<QPsdSofiEffect>()) {
        auto effect = d->effects.at(cmyk.colorOverlayIndex).value<QPsdSofiEffect>();
        effect.setNativeColor(c.name());
        d->effects[cmyk.colorOverlayIndex] = QVariant::fromValue(effect);
    }
    cmyk.colorOverlayIndex = -1;
    if (const QColor c = converted(cmyk.border); c.isValid() && d->border)
        d->border->setColor(c);
    for (qsizetype i = 0; i < cmyk.borders.size() && i < d->borders.size(); ++i) {
        if (const QColor c = converted(cmyk.borders[i]); c.isValid() && d->borders.at(i))
            d->borders.at(i)->setColor(c);
    }
    cmyk.borders.clear();
}

void QPsdAbstractLayerItem::setId(quint32 id)
{
    d->id = id;
}

void QPsdAbstractLayerItem::setName(const QString &name)
{
    d->name = name;
}

void QPsdAbstractLayerItem::setVisible(bool visible)
{
    d->visible = visible;
}

void QPsdAbstractLayerItem::setOpacity(qreal opacity)
{
    d->opacity = opacity;
}

void QPsdAbstractLayerItem::setFillOpacity(qreal opacity)
{
    d->fillOpacity = opacity;
}

void QPsdAbstractLayerItem::setRect(const QRect &rect)
{
    d->rect = rect;
}

void QPsdAbstractLayerItem::setGradient(QGradient *gradient)
{
    d->gradient.reset(gradient);
}

void QPsdAbstractLayerItem::setGradientOpacity(qreal opacity)
{
    d->gradientOpacity = opacity;
}

void QPsdAbstractLayerItem::setDropShadow(const QCborMap &shadow)
{
    d->dropShadow = shadow;
}

void QPsdAbstractLayerItem::setInnerShadow(const QCborMap &shadow)
{
    d->innerShadow = shadow;
}

qreal QPsdAbstractLayerItem::layerBlur() const
{
    return d->layerBlur;
}

void QPsdAbstractLayerItem::setLayerBlur(qreal radius)
{
    d->layerBlur = radius;
}

void QPsdAbstractLayerItem::setImage(const QImage &image)
{
    d->image = image;
}

void QPsdAbstractLayerItem::setVectorMask(const PathInfo &info)
{
    d->vectorMask = info;
}

QPsdAbstractLayerItem::PathInfo QPsdAbstractLayerItem::parseShape(const QPsdVectorMaskSetting &vms) const
{
    PathInfo ret;
    if (vms.type() == QPsdVectorMaskSetting::Unknown)
        return ret;

    const QPointF topLeft = d->rect.topLeft();
    const QSizeF size = d->documentSize;
    auto transform = [&](const QPointF &point) {
        return QPointF(point.x() * size.width() - topLeft.x(), point.y() * size.height() - topLeft.y());
    };

    // check if the path is rectangle
    const auto subPathList = vms.subPathList();
    for (const auto &pathInfo : subPathList) {
        ret.type = PathInfo::Path;
        // Use per-path fill rule from the subpath length record
        switch (pathInfo.fillRule) {
        case QPsdVectorMaskSetting::EvenOdd:
            ret.path.setFillRule(Qt::OddEvenFill);
            break;
        case QPsdVectorMaskSetting::NonZero:
            ret.path.setFillRule(Qt::WindingFill);
            break;
        default:
            ret.path.setFillRule(Qt::OddEvenFill);
            break;
        }

        QPainterPath currentPath;
        currentPath.setFillRule(ret.path.fillRule());
        QPsdVectorMaskSetting::BezierPath initialPath;
        QPsdVectorMaskSetting::BezierPath lastPath;
        for (const auto &path : pathInfo.subPath) {
            // qDebug() << path.type << path.anchor << path.preceding << path.leaving << (path.anchor == path.preceding) << (path.anchor == path.leaving);
            if (initialPath.type == QPsdVectorMaskSetting::BezierPath::Empty) {
                QPointF anchor = transform(path.anchor);
                currentPath.moveTo(anchor);
                initialPath = path;
            } else {
                QPointF c1 = transform(lastPath.leaving);
                QPointF c2 = transform(path.preceding);
                QPointF anchor = transform(path.anchor);
                currentPath.cubicTo(c1, c2, anchor);
            }
            lastPath = path;
        }
        if (vms.type() == QPsdVectorMaskSetting::Closed) {
            QPointF c1 = transform(lastPath.leaving);
            QPointF c2 = transform(initialPath.preceding);
            QPointF anchor = transform(initialPath.anchor);
            currentPath.cubicTo(c1, c2, anchor);
        }

        if (ret.path.isEmpty()) {
            ret.path = currentPath;
        } else {
            switch (pathInfo.operation) {
            case QPsdVectorMaskSetting::PathInfo::Xor:
                // ret ^= currentPath;
                qWarning() << "Xor operation is not supported";
                break;
            case QPsdVectorMaskSetting::PathInfo::Or:
                ret.path |= currentPath;
                break;
            case QPsdVectorMaskSetting::PathInfo::NotOr:
                ret.path -= currentPath;
                break;
            case QPsdVectorMaskSetting::PathInfo::And:
                ret.path &= currentPath;
                break;
            }
        }
    }

    if (subPathList.count() == 1) {
        const auto pathInfo = subPathList.first();
        switch (pathInfo.type) {
        case QPsdVectorMaskSetting::PathInfo::Rectangle:
            ret.type = PathInfo::Rectangle;
            ret.rect = QRectF(transform(pathInfo.rect.topLeft()), transform(pathInfo.rect.bottomRight())).normalized();
            break;
        case QPsdVectorMaskSetting::PathInfo::Circle:
            ret.rect = QRectF(transform(pathInfo.rect.topLeft()), transform(pathInfo.rect.bottomRight())).normalized();
            if (qAbs(ret.rect.width() - ret.rect.height()) < 0.5) {
                ret.type = PathInfo::RoundedRectangle;
                ret.radius = ret.rect.width() / 2;
            } else {
                // A non-square ellipse is not a rounded rectangle with one
                // circular radius; keep the elliptical outline
                ret.type = PathInfo::Path;
                QPainterPath ellipse;
                ellipse.addEllipse(ret.rect);
                ret.path = ellipse;
            }
            break;
        case QPsdVectorMaskSetting::PathInfo::RoundedRectangle:
            ret.type = PathInfo::RoundedRectangle;
            ret.rect = QRectF(transform(pathInfo.rect.topLeft()), transform(pathInfo.rect.bottomRight())).normalized();
            ret.radius = pathInfo.radius * size.width();
            break;
        default:
            break;
        }
    }

    return ret;
}

bool QPsdAbstractLayerItem::hasGradientOverlay() const
{
    return d->gradientOverlay.enabled;
}

QPsdBlend::Mode QPsdAbstractLayerItem::gradientOverlayBlendMode() const
{
    return d->gradientOverlay.enabled ? d->gradientOverlay.blendMode : QPsdBlend::Normal;
}

QImage QPsdAbstractLayerItem::gradientOverlayImage(const QSize &size) const
{
    const auto &overlay = d->gradientOverlay;
    if (!overlay.enabled || size.isEmpty())
        return QImage();

    // The layer rect is mapped onto `size`; exporters may pass a scaled image.
    const qreal sx = d->rect.width() > 0 ? size.width() / qreal(d->rect.width()) : 1.0;
    const qreal sy = d->rect.height() > 0 ? size.height() / qreal(d->rect.height()) : 1.0;
    QRectF box(QPointF(0, 0), QSizeF(size));
    if (!overlay.alignWithLayer && !d->documentSize.isEmpty()) {
        // Not aligned: the gradient spans the document canvas
        box = QRectF(-d->rect.x() * sx, -d->rect.y() * sy,
                     d->documentSize.width() * sx, d->documentSize.height() * sy);
    }

    const QPointF center = box.center() + QPointF(overlay.offset.x() * box.width(),
                                                  overlay.offset.y() * box.height());
    const qreal angle = qDegreesToRadians(overlay.angle);
    // Unit vector of the gradient direction in y-down coordinates
    const qreal dx = std::cos(angle);
    const qreal dy = -std::sin(angle);
    // Extent of the reference box along the gradient direction
    const qreal length = qMax<qreal>(1e-6, (qAbs(box.width() * dx) + qAbs(box.height() * dy)) * overlay.scale);
    const qreal radius = length / 2;

    constexpr int LutSize = 1024;
    const QList<QRgb> lut = QtPsdGui::sampleGradientLut(overlay.spec, LutSize, true);
    const auto &type = overlay.type;
    enum { Linear, Radial, Angle, Reflected, Diamond } kind = Linear;
    if (type == "Rdl ")
        kind = Radial;
    else if (type == "Angl")
        kind = Angle;
    else if (type == "Rflc")
        kind = Reflected;
    else if (type == "Dmnd")
        kind = Diamond;

    QImage result(size, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < size.height(); ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(result.scanLine(y));
        const qreal py = y + 0.5 - center.y();
        for (int x = 0; x < size.width(); ++x) {
            const qreal px = x + 0.5 - center.x();
            // Coordinates along (u) and across (v) the gradient direction
            const qreal u = px * dx + py * dy;
            const qreal v = -px * dy + py * dx;
            qreal t = 0;
            switch (kind) {
            case Linear:
                t = u / length + 0.5;
                break;
            case Reflected:
                t = qAbs(u) / radius;
                break;
            case Radial:
                t = std::sqrt(px * px + py * py) / radius;
                break;
            case Diamond:
                t = (qAbs(u) + qAbs(v)) / radius;
                break;
            case Angle: {
                // Sweeps clockwise from the gradient angle
                qreal turn = std::atan2(v, u) / (2 * M_PI);
                if (turn < 0)
                    turn += 1;
                t = turn;
                break;
            }
            }
            const int index = qBound(0, qRound(qBound<qreal>(0, t, 1) * (LutSize - 1)), LutSize - 1);
            line[x] = lut.at(index);
        }
    }
    return result;
}

QImage QPsdAbstractLayerItem::applyGradient(const QImage &image) const
{
    const auto *g = gradient();
    if ((!g && !hasGradientOverlay()) || image.isNull())
        return image;
    QImage result = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    QImage gradientImage;
    if (hasGradientOverlay()) {
        gradientImage = gradientOverlayImage(result.size());
    } else {
        gradientImage = QImage(result.size(), QImage::Format_ARGB32_Premultiplied);
        gradientImage.fill(Qt::transparent);
        QPainter fill(&gradientImage);
        fill.setPen(Qt::NoPen);
        fill.setBrush(QBrush(*g));
        fill.drawRect(gradientImage.rect());
    }
    QPainter gp(&gradientImage);
    if (result.hasAlphaChannel()) {
        gp.setCompositionMode(QPainter::CompositionMode_DestinationIn);
        gp.drawImage(0, 0, result);
    }
    gp.end();
    const auto mode = gradientOverlayBlendMode();
    if (QtPsdGui::isCustomBlendMode(mode)) {
        QtPsdGui::customBlend(result, gradientImage, mode, d->gradientOpacity);
        return result;
    }
    QPainter p(&result);
    p.setOpacity(d->gradientOpacity);
    p.setCompositionMode(QtPsdGui::compositionMode(mode));
    p.drawImage(0, 0, gradientImage);
    p.end();
    return result;
}

QVariantList QPsdAbstractLayerItem::effects() const
{
    return d->effects;
}

QPsdAbstractLayerItem::AutoLayout QPsdAbstractLayerItem::autoLayout() const
{
    return d->autoLayout;
}

void QPsdAbstractLayerItem::setAutoLayout(const AutoLayout &autoLayout)
{
    d->autoLayout = autoLayout;
}

QPsdAbstractLayerItem::AutoLayoutChild QPsdAbstractLayerItem::autoLayoutChild() const
{
    return d->autoLayoutChild;
}

void QPsdAbstractLayerItem::setAutoLayoutChild(const AutoLayoutChild &autoLayoutChild)
{
    d->autoLayoutChild = autoLayoutChild;
}

QPsdAbstractLayerItem::Constraints QPsdAbstractLayerItem::constraints() const
{
    return d->constraints;
}

void QPsdAbstractLayerItem::setConstraints(const Constraints &constraints)
{
    d->constraints = constraints;
}

QString QPsdAbstractLayerItem::componentName() const
{
    return d->componentName;
}

void QPsdAbstractLayerItem::setComponentName(const QString &componentName)
{
    d->componentName = componentName;
}

QString QPsdAbstractLayerItem::referencedComponent() const
{
    return d->referencedComponent;
}

void QPsdAbstractLayerItem::setReferencedComponent(const QString &referencedComponent)
{
    d->referencedComponent = referencedComponent;
}

QMap<QString, QString> QPsdAbstractLayerItem::variableBindings() const
{
    return d->variableBindings;
}

void QPsdAbstractLayerItem::setVariableBinding(const QString &property, const QString &token)
{
    if (token.isEmpty())
        d->variableBindings.remove(property);
    else
        d->variableBindings.insert(property, token);
}

void QPsdAbstractLayerItem::clearVariableBindings()
{
    d->variableBindings.clear();
}

QT_END_NAMESPACE
