// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef QPSDLAYERBLENDINGRANGESDATA_H
#define QPSDLAYERBLENDINGRANGESDATA_H

#include <QtPsdCore/qpsdsection.h>

QT_BEGIN_NAMESPACE

class Q_PSDCORE_EXPORT QPsdLayerBlendingRangesData : public QPsdSection
{
public:
    // One "Blend If" slider pair: values below blackLow or above whiteHigh
    // hide the pixel, values between blackHigh and whiteLow keep it, and the
    // split halves (blackLow..blackHigh, whiteLow..whiteHigh) fade linearly.
    struct Range {
        quint8 blackLow = 0;
        quint8 blackHigh = 0;
        quint8 whiteLow = 255;
        quint8 whiteHigh = 255;

        // True when the range lets every value through
        bool isDefault() const {
            return blackLow == 0 && blackHigh == 0 && whiteLow == 255 && whiteHigh == 255;
        }
        bool operator==(const Range &other) const {
            return blackLow == other.blackLow && blackHigh == other.blackHigh
                && whiteLow == other.whiteLow && whiteHigh == other.whiteHigh;
        }
        bool operator!=(const Range &other) const { return !(*this == other); }
    };
    QPsdLayerBlendingRangesData();
    QPsdLayerBlendingRangesData(QIODevice *source);
    QPsdLayerBlendingRangesData(const QPsdLayerBlendingRangesData &other);
    QPsdLayerBlendingRangesData &operator=(const QPsdLayerBlendingRangesData &other);
    ~QPsdLayerBlendingRangesData() override;

    Range grayBlendSourceRange() const;
    Range grayBlendDestinationRange() const;
    QList<Range> channelSourceRanges() const;
    QList<Range> channelDestinationRanges() const;
    QByteArray rawData() const;

    // True when any gray or channel range restricts the layer
    bool hasBlendIf() const;

private:
    class Private;
    QSharedDataPointer<Private> d;
};

QT_END_NAMESPACE

#endif // QPSDLAYERBLENDINGRANGESDATA_H
