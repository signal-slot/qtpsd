// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdenum.h"

#include <QtCore/QDebug>

QT_BEGIN_NAMESPACE

class QPsdEnum::Private : public QSharedData
{
public:
    QByteArray type;
    QByteArray value;
};

QPsdEnum::QPsdEnum()
    : d(new Private)
{}

QPsdEnum::QPsdEnum(QIODevice *source , quint32 *length)
    : d(new Private)
{
    // Reads one S32-length-prefixed key (0 means a 4-byte key) with validation
    auto readKey = [&](QByteArray *out) {
        if ((length && *length < 4) || source->bytesAvailable() < 4) {
            qWarning("QPsdEnum: truncated data");
            return false;
        }
        const qint32 size = readS32(source, length);
        constexpr qint32 kMaxKeySize = 1024 * 1024;
        if (size < 0 || size > kMaxKeySize) {
            qWarning("QPsdEnum: invalid key size %d", size);
            return false;
        }
        const quint32 n = size == 0 ? 4 : quint32(size);
        if ((length && *length < n) || source->bytesAvailable() < n) {
            qWarning("QPsdEnum: key size %u exceeds remaining data", n);
            return false;
        }
        *out = readByteArray(source, n, length);
        return true;
    };
    if (readKey(&d->type))
        readKey(&d->value);
}

QPsdEnum::QPsdEnum(const QPsdEnum &other)
    : d(other.d)
{}

QPsdEnum &QPsdEnum::operator=(const QPsdEnum &other)
{
    if (this != &other)
        d.operator=(other.d);
    return *this;
}

QPsdEnum::~QPsdEnum() = default;

QByteArray QPsdEnum::type() const
{
    return d->type;
}

void QPsdEnum::setType(const QByteArray &type)
{
    d->type = type;
}

QByteArray QPsdEnum::value() const
{
    return d->value;
}

void QPsdEnum::setValue(const QByteArray &value)
{
    d->value = value;
}

void QPsdEnum::write(QIODevice *dest) const
{
    // Write type: S32 length (0 means 4-byte key) + bytes
    writeS32(dest, d->type.size() == 4 ? 0 : d->type.size());
    writeByteArray(dest, d->type);
    // Write value: S32 length (0 means 4-byte key) + bytes
    writeS32(dest, d->value.size() == 4 ? 0 : d->value.size());
    writeByteArray(dest, d->value);
}

QDebug operator<<(QDebug s, const QPsdEnum &value)
{
    QDebugStateSaver saver(s);
    s.nospace() << "QPsdEnum(" << value.type() << ", " << value.value() << ")";
    return s;
}

QT_END_NAMESPACE
