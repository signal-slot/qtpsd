// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdcolorlookup.h"

#include <QtPsdCore/qpsddescriptor.h>
#include <QtPsdCore/qpsdenum.h>

#include <QtCore/QVariantMap>

#include <algorithm>
#include <cmath>

QT_BEGIN_NAMESPACE

namespace QtPsdGui {

namespace {

constexpr int MaxLutSize = 256;      // 256^3 * 3 floats = 192 MiB; real LUTs are <= 65
constexpr int OneDToThreeDSize = 33; // grid used to represent a 1D .cube LUT

// Value of `key` in a QPsdDescriptor or a QVariantMap.
QVariant lookupValue(const QVariant &container, const char *key)
{
    if (container.typeId() == qMetaTypeId<QPsdDescriptor>())
        return container.value<QPsdDescriptor>().data().value(QByteArray(key));
    if (container.typeId() == QMetaType::QVariantMap)
        return container.toMap().value(QString::fromLatin1(key));
    if (container.typeId() == QMetaType::QVariantHash)
        return container.toHash().value(QString::fromLatin1(key));
    return {};
}

// Enumerations may be a QPsdEnum or, in maps built by hand, a string.
QByteArray enumValue(const QVariant &v)
{
    if (!v.isValid())
        return {};
    if (v.typeId() == qMetaTypeId<QPsdEnum>())
        return v.value<QPsdEnum>().value();
    if (v.typeId() == QMetaType::QString)
        return v.toString().toLatin1();
    if (v.typeId() == QMetaType::QByteArray)
        return v.toByteArray();
    return {};
}

QString textValue(const QVariant &v)
{
    if (v.typeId() == QMetaType::QString)
        return v.toString();
    if (v.typeId() == QMetaType::QByteArray)
        return QString::fromUtf8(v.toByteArray());
    return {};
}

// Splits text into lines, accepting LF, CRLF and CR line endings.
QList<QByteArray> splitLines(const QByteArray &text)
{
    QByteArray t = text;
    t.replace("\r\n", "\n");
    t.replace('\r', '\n');
    return t.split('\n');
}

QList<QByteArray> tokens(const QByteArray &line)
{
    const QByteArray s = line.simplified();
    if (s.isEmpty())
        return {};
    return s.split(' ');
}

bool parseFloats(const QList<QByteArray> &toks, int count, float *out)
{
    if (toks.size() != count)
        return false;
    for (int i = 0; i < count; ++i) {
        bool ok = false;
        out[i] = toks.at(i).toFloat(&ok);
        if (!ok || !std::isfinite(out[i]) || std::fabs(out[i]) > 1e6f)
            return false;
    }
    return true;
}

ColorLookup::LutFormat lutFormatFromEnum(const QByteArray &v)
{
    if (v == "LUTFormatCUBE")
        return ColorLookup::LutFormat::Cube;
    if (v == "LUTFormat3DL")
        return ColorLookup::LutFormat::ThreeDL;
    if (v == "LUTFormatLOOK")
        return ColorLookup::LutFormat::Look;
    if (v == "LUTFormatCSP")
        return ColorLookup::LutFormat::Csp;
    return ColorLookup::LutFormat::Unknown;
}

ColorLookup::LookupType lookupTypeFromEnum(const QByteArray &v)
{
    if (v == "3DLUT")
        return ColorLookup::LookupType::Lut3D;
    if (v == "abstractProfile")
        return ColorLookup::LookupType::AbstractProfile;
    if (v == "deviceLinkProfile")
        return ColorLookup::LookupType::DeviceLinkProfile;
    return ColorLookup::LookupType::Unknown;
}

} // namespace

// Small helper with access to the private members.
struct ColorLookupBuilder
{
    static ColorLookup error(ColorLookup::Status status, const QString &message)
    {
        ColorLookup l;
        l.m_status = status;
        l.m_error = message;
        return l;
    }
};

ColorLookup ColorLookup::fromTable(int size, const QList<float> &rgb)
{
    if (size < 2 || size > MaxLutSize)
        return ColorLookupBuilder::error(Status::Invalid, QStringLiteral("LUT size %1 out of range").arg(size));
    if (rgb.size() != qsizetype(size) * size * size * 3)
        return ColorLookupBuilder::error(Status::Invalid,
                                         QStringLiteral("LUT has %1 values, expected %2")
                                             .arg(rgb.size()).arg(qsizetype(size) * size * size * 3));
    ColorLookup l;
    l.m_status = Status::Ok;
    l.m_size = size;
    l.m_table = rgb;
    return l;
}

ColorLookup ColorLookup::fromCube(const QByteArray &text)
{
    int size3d = 0;
    int size1d = 0;
    float domainMin[3] = { 0.f, 0.f, 0.f };
    float domainMax[3] = { 1.f, 1.f, 1.f };
    QList<float> values;
    const auto lines = splitLines(text);
    int lineNo = 0;
    for (const QByteArray &rawLine : lines) {
        ++lineNo;
        QByteArray line = rawLine;
        const qsizetype hash = line.indexOf('#');
        if (hash >= 0)
            line.truncate(hash);
        const auto toks = tokens(line);
        if (toks.isEmpty())
            continue;
        const QByteArray &kw = toks.first();
        const QChar first = QChar::fromLatin1(kw.at(0));
        if (first.isLetter()) {
            if (kw == "TITLE") {
                // free text
            } else if (kw == "LUT_3D_SIZE" || kw == "LUT_1D_SIZE") {
                bool ok = false;
                const int n = toks.size() == 2 ? toks.at(1).toInt(&ok) : 0;
                if (!ok || n < 2 || n > (kw == "LUT_3D_SIZE" ? MaxLutSize : 65536))
                    return ColorLookupBuilder::error(Status::Invalid, QStringLiteral(".cube line %1: bad %2").arg(lineNo).arg(QString::fromLatin1(kw)));
                (kw == "LUT_3D_SIZE" ? size3d : size1d) = n;
            } else if (kw == "DOMAIN_MIN" || kw == "DOMAIN_MAX") {
                if (!parseFloats(toks.mid(1), 3, kw == "DOMAIN_MIN" ? domainMin : domainMax))
                    return ColorLookupBuilder::error(Status::Invalid, QStringLiteral(".cube line %1: bad %2").arg(lineNo).arg(QString::fromLatin1(kw)));
            } else if (kw == "LUT_3D_INPUT_RANGE" || kw == "LUT_1D_INPUT_RANGE") {
                float r[2];
                if (!parseFloats(toks.mid(1), 2, r))
                    return ColorLookupBuilder::error(Status::Invalid, QStringLiteral(".cube line %1: bad %2").arg(lineNo).arg(QString::fromLatin1(kw)));
                std::fill(domainMin, domainMin + 3, r[0]);
                std::fill(domainMax, domainMax + 3, r[1]);
            }
            // other keywords (e.g. vendor extensions) are ignored
            continue;
        }
        float rgb[3];
        if (!parseFloats(toks, 3, rgb))
            return ColorLookupBuilder::error(Status::Invalid, QStringLiteral(".cube line %1: expected three numbers").arg(lineNo));
        values.append(rgb[0]);
        values.append(rgb[1]);
        values.append(rgb[2]);
    }

    for (int c = 0; c < 3; ++c) {
        if (!(domainMax[c] > domainMin[c]))
            return ColorLookupBuilder::error(Status::Invalid, QStringLiteral(".cube: empty domain"));
    }

    ColorLookup l;
    if (size3d > 0 && size1d > 0) {
        return ColorLookupBuilder::error(Status::Unsupported,
                                         QStringLiteral(".cube with both a 1D shaper and a 3D table is not supported"));
    } else if (size3d > 0) {
        l = fromTable(size3d, values);
    } else if (size1d > 0) {
        if (values.size() != qsizetype(size1d) * 3)
            return ColorLookupBuilder::error(Status::Invalid,
                                             QStringLiteral(".cube: %1 values for LUT_1D_SIZE %2").arg(values.size() / 3).arg(size1d));
        // Represent the per-channel curves as a 3D grid.
        const int n = OneDToThreeDSize;
        auto curve = [&](int channel, float x) {
            const float pos = std::clamp(x, 0.f, 1.f) * (size1d - 1);
            const int i0 = std::min(int(pos), size1d - 2);
            const float f = pos - i0;
            return values.at(i0 * 3 + channel) * (1 - f) + values.at((i0 + 1) * 3 + channel) * f;
        };
        QList<float> grid;
        grid.reserve(n * n * n * 3);
        for (int b = 0; b < n; ++b)
            for (int g = 0; g < n; ++g)
                for (int r = 0; r < n; ++r) {
                    grid.append(curve(0, float(r) / (n - 1)));
                    grid.append(curve(1, float(g) / (n - 1)));
                    grid.append(curve(2, float(b) / (n - 1)));
                }
        l = fromTable(n, grid);
    } else {
        return ColorLookupBuilder::error(Status::Invalid, QStringLiteral(".cube: no LUT_3D_SIZE or LUT_1D_SIZE"));
    }
    if (l.m_status == Status::Ok) {
        std::copy(domainMin, domainMin + 3, l.m_domainMin);
        std::copy(domainMax, domainMax + 3, l.m_domainMax);
        l.m_lutFormat = LutFormat::Cube;
    }
    return l;
}

ColorLookup ColorLookup::from3dl(const QByteArray &text)
{
    // Autodesk / Lustre .3dl: an optional "Mesh <inBits> <outBits>" header,
    // a line of N input mesh points (e.g. 0 64 ... 1023), then N^3 lines of
    // three integers with blue changing fastest.
    QList<int> mesh;
    QList<int> values;
    int outBits = 0;
    const auto lines = splitLines(text);
    int lineNo = 0;
    for (const QByteArray &rawLine : lines) {
        ++lineNo;
        QByteArray line = rawLine;
        const qsizetype hash = line.indexOf('#');
        if (hash >= 0)
            line.truncate(hash);
        const auto toks = tokens(line);
        if (toks.isEmpty())
            continue;
        if (QChar::fromLatin1(toks.first().at(0)).isLetter()) {
            if (toks.first().compare("Mesh", Qt::CaseInsensitive) == 0 && toks.size() == 3)
                outBits = toks.at(2).toInt();
            continue; // "3DMESH", "LUT8", "gamma 1.0", ...
        }
        QList<int> ints;
        for (const QByteArray &t : toks) {
            bool ok = false;
            const int v = t.toInt(&ok);
            if (!ok || v < 0)
                return ColorLookupBuilder::error(Status::Invalid, QStringLiteral(".3dl line %1: expected integers").arg(lineNo));
            ints.append(v);
        }
        if (mesh.isEmpty()) {
            if (ints.size() < 2)
                return ColorLookupBuilder::error(Status::Invalid, QStringLiteral(".3dl line %1: bad input mesh").arg(lineNo));
            mesh = ints;
            continue;
        }
        if (ints.size() != 3)
            return ColorLookupBuilder::error(Status::Invalid, QStringLiteral(".3dl line %1: expected three integers").arg(lineNo));
        values.append(ints);
    }
    const int n = mesh.size();
    if (n < 2 || n > MaxLutSize)
        return ColorLookupBuilder::error(Status::Invalid, QStringLiteral(".3dl: missing input mesh"));
    if (values.size() != qsizetype(n) * n * n * 3)
        return ColorLookupBuilder::error(Status::Invalid,
                                         QStringLiteral(".3dl: %1 entries, expected %2").arg(values.size() / 3).arg(qsizetype(n) * n * n));
    int maxValue = 0;
    if (outBits > 0 && outBits <= 16) {
        maxValue = (1 << outBits) - 1;
    } else {
        // Without a header, pick the smallest common bit depth that holds the data.
        const int observed = *std::max_element(values.cbegin(), values.cend());
        for (int bits : { 10, 12, 14, 16 }) {
            maxValue = (1 << bits) - 1;
            if (observed <= maxValue)
                break;
        }
    }
    QList<float> table(values.size());
    for (int r = 0; r < n; ++r)
        for (int g = 0; g < n; ++g)
            for (int b = 0; b < n; ++b) {
                const qsizetype src = ((qsizetype(r) * n + g) * n + b) * 3;
                const qsizetype dst = ((qsizetype(b) * n + g) * n + r) * 3;
                for (int c = 0; c < 3; ++c)
                    table[dst + c] = float(values.at(src + c)) / maxValue;
            }
    ColorLookup l = fromTable(n, table);
    if (l.m_status == Status::Ok)
        l.m_lutFormat = LutFormat::ThreeDL;
    return l;
}

ColorLookup ColorLookup::fromLutFile(const QByteArray &data, LutFormat format)
{
    if (format == LutFormat::Unknown) {
        if (data.contains("LUT_3D_SIZE") || data.contains("LUT_1D_SIZE"))
            format = LutFormat::Cube;
        else if (data.trimmed().startsWith('<'))
            format = LutFormat::Look;
        else if (data.startsWith("CSPLUTV100"))
            format = LutFormat::Csp;
        else
            format = LutFormat::ThreeDL;
    }
    switch (format) {
    case LutFormat::Cube:
        return fromCube(data);
    case LutFormat::ThreeDL:
        return from3dl(data);
    case LutFormat::Look:
        return ColorLookupBuilder::error(Status::Unsupported, QStringLiteral(".look LUT data is not supported"));
    case LutFormat::Csp:
        return ColorLookupBuilder::error(Status::Unsupported, QStringLiteral(".csp LUT data is not supported"));
    case LutFormat::Unknown:
        break;
    }
    return ColorLookupBuilder::error(Status::Unsupported, QStringLiteral("unknown LUT format"));
}

ColorLookup ColorLookup::fromLayerInformation(const QVariant &clrl)
{
    QVariant desc = clrl;
    if (clrl.typeId() == QMetaType::QByteArray) {
        // Raw block: version (2 bytes, = 1), descriptor version (4 bytes, = 16), descriptor
        const QByteArray raw = clrl.toByteArray();
        if (raw.size() < 6 || raw.at(0) != 0 || raw.at(1) != 1)
            return ColorLookupBuilder::error(Status::Invalid, QStringLiteral("clrL: unsupported block version"));
        QPsdDescriptor d(raw.mid(2), 16);
        if (d.classID().isEmpty())
            return ColorLookupBuilder::error(Status::Invalid, QStringLiteral("clrL: unreadable descriptor"));
        desc = QVariant::fromValue(d);
    } else if (clrl.typeId() != qMetaTypeId<QPsdDescriptor>()
               && clrl.typeId() != QMetaType::QVariantMap
               && clrl.typeId() != QMetaType::QVariantHash) {
        return ColorLookupBuilder::error(Status::Invalid, QStringLiteral("clrL: unexpected value type"));
    }

    const QByteArray type = enumValue(lookupValue(desc, "lookupType"));
    const QByteArray lutFormat = enumValue(lookupValue(desc, "LUTFormat"));
    const QVariant lutData = lookupValue(desc, "LUT3DFileData");
    const QVariant profile = lookupValue(desc, "profile");

    ColorLookup l;
    const QVariant fileData = lutData;
    if (fileData.isValid() && !fileData.toByteArray().isEmpty()) {
        l = fromLutFile(fileData.toByteArray(), lutFormatFromEnum(lutFormat));
    } else if (profile.isValid() && !profile.toByteArray().isEmpty()) {
        l = ColorLookupBuilder::error(Status::Unsupported,
                                      QStringLiteral("clrL: ICC profile lookups are not supported"));
    }
    // else: no table stored, the layer has no effect (Status::NoTable)

    l.m_name = textValue(lookupValue(desc, "Nm  "));
    l.m_fileName = textValue(lookupValue(desc, "LUT3DFileName"));
    l.m_lookupType = lookupTypeFromEnum(type);
    if (l.m_lutFormat == LutFormat::Unknown)
        l.m_lutFormat = lutFormatFromEnum(lutFormat);
    l.m_dither = lookupValue(desc, "dither").toBool();
    l.m_dataOrder = enumValue(lookupValue(desc, "dataOrder"));
    l.m_tableOrder = enumValue(lookupValue(desc, "tableOrder"));
    l.m_lutData = lutData.toByteArray();
    l.m_profile = profile.toByteArray();
    return l;
}

void ColorLookup::apply(float rgb[3]) const
{
    if (m_status != Status::Ok)
        return;
    const int n = m_size;
    int i0[3];
    float f[3];
    for (int c = 0; c < 3; ++c) {
        float x = (rgb[c] - m_domainMin[c]) / (m_domainMax[c] - m_domainMin[c]);
        if (!(x > 0.f)) // also catches NaN
            x = 0.f;
        x = std::min(x, 1.f) * (n - 1);
        i0[c] = std::min(int(x), n - 2);
        f[c] = x - i0[c];
    }
    const float *t = m_table.constData();
    auto at = [&](int r, int g, int b) {
        return t + ((qsizetype(b) * n + g) * n + r) * 3;
    };
    float out[3] = { 0.f, 0.f, 0.f };
    for (int corner = 0; corner < 8; ++corner) {
        const int dr = corner & 1, dg = (corner >> 1) & 1, db = (corner >> 2) & 1;
        const float w = (dr ? f[0] : 1.f - f[0]) * (dg ? f[1] : 1.f - f[1]) * (db ? f[2] : 1.f - f[2]);
        if (w == 0.f)
            continue;
        const float *p = at(i0[0] + dr, i0[1] + dg, i0[2] + db);
        out[0] += w * p[0];
        out[1] += w * p[1];
        out[2] += w * p[2];
    }
    std::copy(out, out + 3, rgb);
}

QRgb ColorLookup::apply(QRgb color) const
{
    if (m_status != Status::Ok)
        return color;
    float rgb[3] = { qRed(color) / 255.f, qGreen(color) / 255.f, qBlue(color) / 255.f };
    apply(rgb);
    auto to8 = [](float v) { if (std::isnan(v)) return 0; return int(std::lround(std::clamp(v, 0.f, 1.f) * 255.f)); };
    return qRgba(to8(rgb[0]), to8(rgb[1]), to8(rgb[2]), qAlpha(color));
}

} // namespace QtPsdGui

QT_END_NAMESPACE
