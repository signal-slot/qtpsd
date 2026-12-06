// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdtextlistinfo.h"

#include "qpsdenginedataparser.h"
#include "qpsdparser.h"
#include "qpsdtypetoolobjectsetting.h"

#include <QtCore/QCborArray>
#include <QtCore/QCborMap>
#include <QtCore/QLoggingCategory>

#include <limits>

QT_BEGIN_NAMESPACE

Q_LOGGING_CATEGORY(lcQPsdTextListInfo, "qt.psdcore.textlistinfo")

using namespace Qt::StringLiterals;

class QPsdTextListInfo::Private : public QSharedData
{
public:
    int textObjectIndex = -1;
    QString text;
    QList<Paragraph> paragraphs;
    QList<ListStyle> listStyles;
};

QPsdTextListInfo::QPsdTextListInfo()
    : d(new Private)
{}

QPsdTextListInfo::QPsdTextListInfo(const QPsdTextListInfo &other) = default;
QPsdTextListInfo &QPsdTextListInfo::operator=(const QPsdTextListInfo &other) = default;
QPsdTextListInfo::~QPsdTextListInfo() = default;

bool QPsdTextListInfo::isValid() const
{
    return d->textObjectIndex >= 0;
}

int QPsdTextListInfo::textObjectIndex() const
{
    return d->textObjectIndex;
}

QString QPsdTextListInfo::text() const
{
    return d->text;
}

QList<QPsdTextListInfo::Paragraph> QPsdTextListInfo::paragraphs() const
{
    return d->paragraphs;
}

QList<QPsdTextListInfo::ListStyle> QPsdTextListInfo::listStyles() const
{
    return d->listStyles;
}

QPsdTextListInfo::ListStyle QPsdTextListInfo::listStyle(const Paragraph &paragraph) const
{
    if (paragraph.listStyleIndex < 0 || paragraph.listStyleIndex >= d->listStyles.size())
        return {};
    return d->listStyles.at(paragraph.listStyleIndex);
}

bool QPsdTextListInfo::hasListItems() const
{
    for (const auto &p : d->paragraphs) {
        if (p.isListItem)
            return true;
    }
    return false;
}

namespace {

// Highest list level kept. Photoshop offers far fewer nesting levels; deeper
// values in Txt2 are clamped to this.
constexpr qint64 MaximumListLevel = 9;

QCborValue path(const QCborValue &value, std::initializer_list<QLatin1StringView> keys)
{
    QCborValue v = value;
    for (const auto &key : keys)
        v = v.toMap().value(key);
    return v;
}

QPsdTextListInfo::ListStyle makeListStyle(const QCborMap &entry)
{
    QPsdTextListInfo::ListStyle style;
    style.name = entry.value("0"_L1).toString();
    style.kindId = int(qBound(qint64(std::numeric_limits<int>::min()), entry.value("6"_L1).toInteger(), qint64(std::numeric_limits<int>::max())));
    switch (style.kindId) {
    case 1: style.kind = QPsdTextListInfo::Kind::Decimal; break;
    case 2: style.kind = QPsdTextListInfo::Kind::UpperAlpha; break;
    case 3: style.kind = QPsdTextListInfo::Kind::LowerAlpha; break;
    case 4: style.kind = QPsdTextListInfo::Kind::UpperRoman; break;
    case 5: style.kind = QPsdTextListInfo::Kind::LowerRoman; break;
    case 6: style.kind = QPsdTextListInfo::Kind::Bullet; break;
    case 7:
        style.kind = QPsdTextListInfo::Kind::Decimal;
        style.minimumDigits = 2;
        break;
    case 8:
        style.kind = QPsdTextListInfo::Kind::Decimal;
        style.minimumDigits = 3;
        break;
    default:
        qCDebug(lcQPsdTextListInfo) << "unknown list kind" << style.kindId << style.name;
        break;
    }
    if (style.kind == QPsdTextListInfo::Kind::Bullet) {
        // The bullet glyph is not stored; it is implied by the predefined
        // style name.
        if (style.name.contains("Dash"_L1))
            style.bullet = QString(QChar(0x2013)); // –
        else if (style.name.contains("EmptyCircle"_L1))
            style.bullet = QString(QChar(0x25E6)); // ◦
        else if (style.name.contains("FilledSquare"_L1))
            style.bullet = QString(QChar(0x25AA)); // ▪
        else
            style.bullet = QString(QChar(0x2022)); // •
    } else if (style.kind != QPsdTextListInfo::Kind::None) {
        style.suffix = "."_L1;
    }
    return style;
}

// Returns the value of \a key of a paragraph sheet, falling back to its
// parent style sheet. Returns an undefined value when neither has the key.
QCborValue paragraphProperty(const QCborMap &sheet, const QCborArray &styleSheets, QLatin1StringView key)
{
    const auto props = sheet.value("5"_L1).toMap();
    if (props.contains(key))
        return props.value(key);
    const auto parent = sheet.value("6"_L1);
    if (parent.isInteger()) {
        const auto parentIndex = parent.toInteger();
        if (parentIndex >= 0 && parentIndex < styleSheets.size()) {
            const auto parentProps = path(styleSheets.at(parentIndex), { "0"_L1, "5"_L1 }).toMap();
            if (parentProps.contains(key))
                return parentProps.value(key);
        }
    }
    return QCborValue(QCborValue::Undefined);
}

QString normalizedText(QString text)
{
    // TySh may use \n where Txt2 uses \r; a trailing paragraph mark is not
    // part of the visible text.
    text.replace(u'\n', u'\r');
    while (text.endsWith(u'\r'))
        text.chop(1);
    return text;
}

} // namespace

QList<QPsdTextListInfo> QPsdTextListInfo::fromTxt2(const QByteArray &txt2)
{
    QList<QPsdTextListInfo> ret;
    if (txt2.isEmpty())
        return ret;

    QPsdEngineDataParser::ParseError error;
    const auto root = QPsdEngineDataParser::parseEngineData("<<"_ba + txt2 + "\n>>"_ba, &error);
    if (error) {
        qCWarning(lcQPsdTextListInfo) << "failed to parse Txt2:" << error.errorMessage;
        return ret;
    }

    const QCborValue rootValue(root);
    QList<ListStyle> listStyles;
    const auto listStyleArray = path(rootValue, { "0"_L1, "9"_L1, "0"_L1 }).toArray();
    for (const auto &entry : listStyleArray)
        listStyles.append(makeListStyle(entry.toMap().value("0"_L1).toMap()));

    const auto styleSheets = path(rootValue, { "0"_L1, "6"_L1, "0"_L1 }).toArray();

    const auto textObjects = path(rootValue, { "1"_L1, "1"_L1 }).toArray();
    for (qsizetype ti = 0; ti < textObjects.size(); ++ti) {
        const auto object = textObjects.at(ti).toMap().value("0"_L1).toMap();
        QPsdTextListInfo info;
        info.d->textObjectIndex = int(ti);
        info.d->listStyles = listStyles;
        info.d->text = object.value("0"_L1).toString();

        // Paragraph runs: (start, sheet)
        struct Run { qint64 start; qint64 end; QCborMap sheet; };
        QList<Run> runs;
        {
            qint64 pos = 0;
            const auto runArray = path(object.value("5"_L1), { "0"_L1 }).toArray();
            const qint64 textSize = info.d->text.size();
            for (const auto &r : runArray) {
                if (pos >= textSize)
                    break;
                const auto run = r.toMap();
                // The length comes from the file: clamp it so that
                // pos + length cannot overflow.
                const auto length = qBound<qint64>(0, run.value("1"_L1).toInteger(), textSize - pos);
                runs.append({ pos, pos + length, path(run.value("0"_L1), { "0"_L1 }).toMap() });
                pos += length;
            }
        }

        const QString &text = info.d->text;
        // Per-level list state: style index and next item index.
        struct LevelState { int style; int next; };
        QList<LevelState> levels;
        qsizetype start = 0;
        while (start < text.size()) {
            qsizetype end = text.indexOf(u'\r', start);
            if (end < 0)
                end = text.size();
            Paragraph p;
            p.start = int(start);
            p.length = int(end - start);
            p.text = text.mid(start, end - start);

            QCborMap sheet;
            for (const auto &run : runs) {
                if (start >= run.start && start < run.end) {
                    sheet = run.sheet;
                    break;
                }
            }
            p.firstLineIndent = paragraphProperty(sheet, styleSheets, "1"_L1).toDouble();
            p.startIndent = paragraphProperty(sheet, styleSheets, "2"_L1).toDouble();
            p.endIndent = paragraphProperty(sheet, styleSheets, "3"_L1).toDouble();

            const auto styleValue = paragraphProperty(sheet, styleSheets, "36"_L1);
            if (styleValue.isInteger()) {
                p.isListItem = true;
                // Txt2 is untrusted: keep the index in int range (-1 marks
                // an invalid one; out-of-range indices are rejected below).
                p.storedListStyleIndex = int(qBound(qint64(-1), styleValue.toInteger(), qint64(std::numeric_limits<int>::max())));
                if (p.storedListStyleIndex >= listStyles.size())
                    qCDebug(lcQPsdTextListInfo) << "list style index out of range" << p.storedListStyleIndex;
                // The level sizes the per-level state below, so an untrusted
                // value must not grow it without bound.
                p.level = int(qBound(qint64(0), paragraphProperty(sheet, styleSheets, "37"_L1).toInteger(), MaximumListLevel));

                if (levels.size() > p.level + 1)
                    levels.resize(p.level + 1);
                while (levels.size() <= p.level)
                    levels.append({ -1, 0 });
                // Nested items are shown with the style of their level-0 item
                p.listStyleIndex = (p.level > 0 && levels.first().style >= 0)
                        ? levels.first().style
                        : p.storedListStyleIndex;
                auto &state = levels[p.level];
                if (state.style != p.listStyleIndex) {
                    state.style = p.listStyleIndex;
                    state.next = 0;
                }
                p.itemIndex = state.next++;
            } else {
                levels.clear();
            }

            info.d->paragraphs.append(p);
            start = end + 1;
        }
        ret.append(info);
    }
    return ret;
}

QMap<int, QPsdTextListInfo> QPsdTextListInfo::fromParser(const QPsdParser &parser)
{
    QMap<int, QPsdTextListInfo> ret;
    const auto layerAndMask = parser.layerAndMaskInformation();
    const auto txt2 = layerAndMask.additionalLayerInformation().value("Txt2"_ba).toByteArray();
    const auto objects = fromTxt2(txt2);
    if (objects.isEmpty())
        return ret;

    const auto records = layerAndMask.layerInfo().records();
    struct TextLayer { int record; qint64 textIndex; QString text; };
    QList<TextLayer> textLayers;
    for (qsizetype i = 0; i < records.size(); ++i) {
        const auto ali = records.at(i).additionalLayerInformation();
        if (!ali.contains("TySh"_ba))
            continue;
        const auto textData = ali.value("TySh"_ba).value<QPsdTypeToolObjectSetting>().textData().data();
        TextLayer layer { int(i), -1, {} };
        bool ok = false;
        const auto textIndex = textData.value("TextIndex"_ba).toLongLong(&ok);
        if (ok)
            layer.textIndex = textIndex;
        const auto engineDataBytes = textData.value("EngineData"_ba).toByteArray();
        if (!engineDataBytes.isEmpty()) {
            const auto engineData = QPsdEngineDataParser::parseEngineData(engineDataBytes);
            layer.text = normalizedText(path(QCborValue(engineData), { "EngineDict"_L1, "Editor"_L1, "Text"_L1 }).toString());
        }
        textLayers.append(layer);
    }

    QList<bool> used(objects.size(), false);
    // 1. The TySh descriptor key TextIndex is the index of the text object.
    QList<TextLayer> unmatched;
    for (const auto &layer : std::as_const(textLayers)) {
        if (layer.textIndex >= 0 && layer.textIndex < objects.size() && !used.at(layer.textIndex)) {
            used[layer.textIndex] = true;
            ret.insert(layer.record, objects.at(layer.textIndex));
        } else {
            unmatched.append(layer);
        }
    }
    // 2. Without TextIndex: the first unused text object with the same text.
    for (const auto &layer : std::as_const(unmatched)) {
        for (qsizetype o = 0; o < objects.size(); ++o) {
            if (!used.at(o) && normalizedText(objects.at(o).text()) == layer.text) {
                used[o] = true;
                ret.insert(layer.record, objects.at(o));
                qCDebug(lcQPsdTextListInfo) << "layer record" << layer.record
                                            << "matched by text to text object" << o;
                break;
            }
        }
        if (!ret.contains(layer.record))
            qCDebug(lcQPsdTextListInfo) << "no Txt2 text object for layer record" << layer.record;
    }
    return ret;
}

QT_END_NAMESPACE
