// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef QPSDCOLORLOOKUP_H
#define QPSDCOLORLOOKUP_H

#include <QtCore/QByteArray>
#include <QtCore/QList>
#include <QtCore/QString>
#include <QtCore/QVariant>
#include <QtGui/QRgb>
#include <QtPsdGui/qpsdguiglobal.h>

QT_BEGIN_NAMESPACE

namespace QtPsdGui {

// A 3D color lookup table decoded from a Photoshop Color Lookup adjustment
// layer ('clrL' additional layer information) or from LUT file text.
//
// The table holds size()^3 RGB triples as floats (nominally 0..1), red
// changing fastest: entry (r, g, b) starts at ((b * size + g) * size + r) * 3,
// which is the .cube data order.
class Q_PSDGUI_EXPORT ColorLookup
{
public:
    enum class Status {
        NoTable,      // no lookup selected (e.g. a fresh layer): apply() is the identity
        Ok,           // table decoded
        Unsupported,  // data present, but in a format this decoder cannot read
        Invalid,      // data present but malformed
    };

    enum class LookupType {
        Unknown,
        Lut3D,             // "3DLUT": a 3D LUT file (.cube / .3dl / .look / .csp)
        AbstractProfile,   // "abstractProfile": ICC abstract profile
        DeviceLinkProfile, // "deviceLinkProfile": ICC device link profile
    };

    enum class LutFormat {
        Unknown,
        Cube, // "LUTFormatCUBE"
        ThreeDL, // "LUTFormat3DL"
        Look, // "LUTFormatLOOK"
        Csp,  // "LUTFormatCSP"
    };

    ColorLookup() = default;

    // Decodes the value of the 'clrL' additional layer information. `clrl`
    // may be a QPsdDescriptor (what the clrL plugin returns), a QVariantMap
    // with the same keys, or the raw block bytes (QByteArray: version 1,
    // descriptor version 16, descriptor).
    static ColorLookup fromLayerInformation(const QVariant &clrl);

    // Decodes LUT file contents. fromLutFile() picks the parser from
    // `format`, or guesses it from the contents when `format` is Unknown.
    static ColorLookup fromCube(const QByteArray &text);
    static ColorLookup from3dl(const QByteArray &text);
    static ColorLookup fromLutFile(const QByteArray &data, LutFormat format = LutFormat::Unknown);

    // Builds a table from size^3 RGB triples in the layout described above.
    static ColorLookup fromTable(int size, const QList<float> &rgb);

    Status status() const { return m_status; }
    bool isValid() const { return m_status == Status::Ok; }
    QString errorString() const { return m_error; }

    // Settings stored in the clrL descriptor (empty / Unknown when absent).
    QString name() const { return m_name; }
    QString fileName() const { return m_fileName; }
    LookupType lookupType() const { return m_lookupType; }
    LutFormat lutFormat() const { return m_lutFormat; }
    bool dither() const { return m_dither; }
    QByteArray dataOrder() const { return m_dataOrder; }
    QByteArray tableOrder() const { return m_tableOrder; }
    QByteArray lutData() const { return m_lutData; } // "LUT3DFileData"
    QByteArray profile() const { return m_profile; } // "profile" (ICC bytes)

    int size() const { return m_size; }
    QList<float> table() const { return m_table; }

    // Maps a color through the table with trilinear interpolation; alpha is
    // kept. Returns `color` unchanged when there is no valid table.
    QRgb apply(QRgb color) const;
    // Same for normalized (0..1) RGB; values are clamped to the table domain.
    void apply(float rgb[3]) const;

private:
    friend struct ColorLookupBuilder;
    Status m_status = Status::NoTable;
    QString m_error;
    QString m_name;
    QString m_fileName;
    LookupType m_lookupType = LookupType::Unknown;
    LutFormat m_lutFormat = LutFormat::Unknown;
    bool m_dither = false;
    QByteArray m_dataOrder;
    QByteArray m_tableOrder;
    QByteArray m_lutData;
    QByteArray m_profile;
    int m_size = 0;
    QList<float> m_table;
    float m_domainMin[3] = { 0.f, 0.f, 0.f };
    float m_domainMax[3] = { 1.f, 1.f, 1.f };
};

} // namespace QtPsdGui

QT_END_NAMESPACE

#endif // QPSDCOLORLOOKUP_H
