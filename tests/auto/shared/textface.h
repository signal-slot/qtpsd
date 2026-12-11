// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef QTPSD_TESTS_TEXTFACE_H
#define QTPSD_TESTS_TEXTFACE_H

// The one rule of the text guards (tests that render text and compare its
// pixels, ink or a similarity score with Photoshop's composite or renders):
//
//   A guard states the exact face it needs: family, style and, where the
//   guard is a similarity floor, the version of the font file. It checks that
//   this is the face the host really resolved, and QSKIPs otherwise, naming
//   both the needed and the resolved face. It never measures a face the host
//   silently substituted.
//
//   For a pixel guard the face includes the rasterizer: the same font file
//   draws other pixels (hinting, gamma, colour bitmap scaling, advances)
//   through another font engine. The thresholds were validated with FreeType
//   on Linux (fontconfig), so a face check also needs that engine
//   (validatedEngine()) and QSKIPs on any other one (Windows, macOS), naming
//   the needed face and engine and what the host resolved. A guard whose
//   thresholds have been validated on every CI host's engine says so per face
//   (Face::anyEngine).
//
// The resolved face is read from the font file Qt really opened (its 'name'
// and 'head' tables, through QRawFont), not from the family Qt was asked for:
// a fallback (Noto Sans for a missing Roboto, or an application font when
// fontconfig has no fonts at all) must not pass for the face. A different
// version of a face is a different face for a similarity floor.
//
// Which face a document needs is stated per PostScript name (FaceTable):
// measuredFaces() lists the faces the floors and ink numbers of the psd-zoo
// guards were measured with; a guard that pins every font of a document to
// the bundled test font states that face for every name instead.
//
//     QPSD_REQUIRE_FACES(TextFace::mismatch(font, face, text)); // one font
//     QPSD_REQUIRE_FACES(TextFace::modelMismatch(model, table));
//     QPSD_REQUIRE_FACES(TextFace::documentMismatch(path, table));
//     QPSD_REQUIRE_FACES(TextFace::fallbackMismatch(font, text, face)); // a fallback face
//
// A test font a guard registers with QFontDatabase::addApplicationFont() is a
// candidate for every family the host cannot match, so it is registered only
// while a guard that asks for it by name runs (tst_textlayout's pinned
// checks) or by a test whose every text check is pinned to it
// (tst_textparagraph); the face check above catches it anywhere else.

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QHash>
#include <QtCore/QRegularExpression>
#include <QtCore/QModelIndex>
#include <QtCore/QString>
#include <QtCore/QSysInfo>
#include <QtCore/QStringList>
#include <QtCore/QtEndian>
#include <QtGui/QFont>
#include <QtGui/QFontInfo>
#include <QtGui/QGuiApplication>
#include <QtGui/QGlyphRun>
#include <QtGui/QRawFont>
#include <QtGui/QTextLayout>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtTest/qtestcase.h>

namespace TextFace {

using namespace Qt::Literals::StringLiterals;

// The font engine the thresholds of the text guards were validated with
inline QString validatedEngine()
{
    return u"FreeType (fontconfig, Linux)"_s;
}

// Whether this host draws text with validatedEngine(). On Linux every Qt
// platform plugin (xcb, wayland, offscreen) resolves fonts through fontconfig
// and rasterizes them with FreeType; Windows (DirectWrite, GDI, or FreeType
// over the Windows font database) and macOS (Core Text) do not.
//
// QPSD_TEXT_GUARD_ENGINE=other makes this host count as another engine, to
// see on Linux which guards skip on Windows and macOS.
inline bool hostHasValidatedEngine()
{
    if (qEnvironmentVariable("QPSD_TEXT_GUARD_ENGINE") == "other"_L1)
        return false;
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    return true;
#else
    return false;
#endif
}

// The engine this host draws text with, for the skip messages
inline QString hostEngine()
{
    const QString platform = QGuiApplication::platformName();
    QString engine;
    if (qEnvironmentVariable("QPSD_TEXT_GUARD_ENGINE") == "other"_L1) {
        engine = u"another engine (QPSD_TEXT_GUARD_ENGINE=other)"_s;
    } else {
#if defined(Q_OS_WIN)
        engine = u"the Windows font engine (DirectWrite, GDI or FreeType over the Windows font database)"_s;
#elif defined(Q_OS_DARWIN)
        engine = u"the Apple font engine (Core Text)"_s;
#elif defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
        engine = validatedEngine();
#else
        engine = u"the font engine of %1"_s.arg(QSysInfo::productType());
#endif
    }
    return u"%1, QPA platform \"%2\""_s.arg(engine, platform);
}

// What a guard needs
struct Face {
    QString family;  // family of the font file, e.g. "Roboto"
    QString style;   // style of the font file, e.g. "Regular", "Bold"
    QString version; // head.fontRevision with three decimals, e.g. "2.138";
                     // empty: any version (ink and layout guards only)
    bool anyEngine = false; // the thresholds hold with every CI host's font
                            // engine; false: validatedEngine() only

    QString describe() const
    {
        QString s = u"\""_s + family + u' ' + style + u'"';
        if (!version.isEmpty())
            s += u" version "_s + version;
        if (!anyEngine)
            s += u" drawn by "_s + validatedEngine();
        return s;
    }
};

// PostScript name (as in the document) -> the face it needs. The key "*"
// applies to every name the table does not list.
using FaceTable = QHash<QString, Face>;

// PostScript name the list bullets are drawn with (QPsdTextLayerItem:
// Photoshop draws bullets in Times New Roman)
inline QString bulletFontName() { return u"TimesNewRomanPSMT"_s; }

// The faces the floors and ink numbers of the psd-zoo text guards were
// measured with: Ubuntu 26.04, fonts-roboto(-unhinted) 2:0~20170802-6,
// fonts-noto-color-emoji 2.051-1build1, fonts-noto-core 20201225-2build1,
// fonts-liberation 1:2.1.5-3build1; the CI runner (pull request #1170) has the
// same packages. withVersion: the guard is a similarity floor.
inline FaceTable measuredFaces(bool withVersion)
{
    const auto v = [withVersion](const char *version) {
        return withVersion ? QString::fromLatin1(version) : QString();
    };
    return {
        { u"Roboto-Regular"_s, { u"Roboto"_s, u"Regular"_s, v("2.138") } },
        { u"Roboto-Bold"_s, { u"Roboto"_s, u"Bold"_s, v("2.138") } },
        { u"Roboto-Italic"_s, { u"Roboto"_s, u"Italic"_s, v("2.138") } },
        { u"NotoColorEmoji-SVG"_s, { u"Noto Color Emoji"_s, u"Regular"_s, v("2.051") } },
        // Neither the measurement machine nor CI has a Japanese Noto face:
        // the scores were measured with Noto Sans standing in for it (only
        // white space of text/emoji.psd is set in it)
        { u"NotoSansJP-Regular"_s, { u"Noto Sans"_s, u"Regular"_s, v("2.004") } },
        // List bullets
        { bulletFontName(), { u"Liberation Serif"_s, u"Regular"_s, v("2.100") } },
    };
}

// What the host resolved
struct Resolved {
    bool valid = false;
    QString family;    // from the font file's name table
    QString style;
    QString version;   // head.fontRevision
    QString requested; // the families the QFont asked for
    QString problem;   // why not valid: what could not be read

    QString describe() const
    {
        QString s;
        if (!valid)
            s = u"%1 (asked for \"%2\")"_s.arg(problem, requested);
        else
            s = u"\"%1 %2\" version %3 (asked for \"%4\")"_s.arg(family, style, version, requested);
        return s + u" drawn by "_s + hostEngine();
    }
};

namespace detail {

inline QString headRevision(const QRawFont &raw)
{
    const QByteArray head = raw.fontTable("head");
    if (head.size() < 8)
        return {};
    const qint32 fixed = qFromBigEndian<qint32>(head.constData() + 4);
    return QString::number(fixed / 65536.0, 'f', 3);
}

// Name record `id` of an sfnt 'name' table: Windows Unicode English first,
// then any Windows Unicode, then Macintosh Roman
inline QString nameRecord(const QByteArray &name, quint16 id)
{
    if (name.size() < 6)
        return {};
    const auto *d = reinterpret_cast<const uchar *>(name.constData());
    const quint16 count = qFromBigEndian<quint16>(d + 2);
    const quint16 storage = qFromBigEndian<quint16>(d + 4);
    QString windowsEnglish, windowsAny, mac;
    for (quint16 i = 0; i < count; ++i) {
        const qsizetype rec = 6 + qsizetype(i) * 12;
        if (rec + 12 > name.size())
            break;
        const quint16 platform = qFromBigEndian<quint16>(d + rec);
        const quint16 encoding = qFromBigEndian<quint16>(d + rec + 2);
        const quint16 language = qFromBigEndian<quint16>(d + rec + 4);
        const quint16 nameId = qFromBigEndian<quint16>(d + rec + 6);
        const quint16 length = qFromBigEndian<quint16>(d + rec + 8);
        const quint16 offset = qFromBigEndian<quint16>(d + rec + 10);
        if (nameId != id)
            continue;
        const qsizetype start = qsizetype(storage) + offset;
        if (start + length > name.size())
            continue;
        if (platform == 3 && (encoding == 1 || encoding == 10)) {
            QString s;
            for (int k = 0; k + 1 < length; k += 2)
                s += QChar(qFromBigEndian<quint16>(d + start + k));
            if (language == 0x409 && windowsEnglish.isEmpty())
                windowsEnglish = s;
            else if (windowsAny.isEmpty())
                windowsAny = s;
        } else if (platform == 1 && encoding == 0 && mac.isEmpty()) {
            mac = QString::fromLatin1(name.constData() + start, length);
        }
    }
    if (!windowsEnglish.isEmpty())
        return windowsEnglish;
    if (!windowsAny.isEmpty())
        return windowsAny;
    return mac;
}

inline bool hasNoGlyphOfItsOwn(uint c)
{
    // White space, line and paragraph ends (ETX is Photoshop's Shift+Enter),
    // joiners and variation selectors
    return QChar::isSpace(c) || c == 0x03 || c == 0x200D || c == 0x200C
        || (c >= 0xFE00 && c <= 0xFE0F) || c == 0x2028 || c == 0x2029;
}

} // namespace detail

// The face Qt really opened for `font` (its primary face; characters that
// face lacks are drawn by other faces, see mismatch())
inline Resolved resolve(const QRawFont &raw, const QFont &font)
{
    Resolved r;
    r.requested = font.families().isEmpty() ? font.family() : font.families().join(u", ");
    if (!raw.isValid()) {
        r.problem = u"no face (Qt opened no font for it)"_s;
        return r;
    }
    // No name table: no font file at all (with no font installed Qt draws
    // boxes with a face of its own, whose QRawFont::familyName() crashes), or
    // a font engine that does not hand out the tables of its fonts. Either
    // way which face this is cannot be told: the guard skips.
    const QByteArray name = raw.fontTable("name");
    if (name.isEmpty()) {
        r.problem = u"a face whose 'name' table the font engine does not provide, so which face it is cannot be checked"_s;
        return r;
    }
    // Typographic family/subfamily (16/17) when present, else 1/2
    r.family = detail::nameRecord(name, 16);
    if (r.family.isEmpty())
        r.family = detail::nameRecord(name, 1);
    r.style = detail::nameRecord(name, 17);
    if (r.style.isEmpty())
        r.style = detail::nameRecord(name, 2);
    r.version = detail::headRevision(raw);
    r.valid = !r.family.isEmpty();
    if (!r.valid)
        r.problem = u"a face whose 'name' table names no family, so which face it is cannot be checked"_s;
    else if (r.version.isEmpty())
        r.version = u"unknown (no 'head' table)"_s;
    return r;
}

inline Resolved resolve(const QFont &font)
{
    return resolve(QRawFont::fromFont(font), font);
}

// Empty when `font` resolves to `need` and that face has a glyph for every
// character of `text`; otherwise why not, naming the needed and the resolved
// face. `what` names the text the font is for in the message.
inline QString mismatch(const QFont &font, const Face &need, const QString &text = {},
                        const QString &what = {})
{
    const QString subject = what.isEmpty() ? QString() : what + u": "_s;
    const Resolved got = resolve(font);
    if (!need.anyEngine && !hostHasValidatedEngine())
        return subject + u"needs the face %1, the host resolved %2"_s.arg(need.describe(), got.describe());
    if (!got.valid || got.family != need.family || got.style != need.style
        || (!need.version.isEmpty() && got.version != need.version)) {
        return subject + u"needs the face %1, the host resolved %2"_s.arg(need.describe(), got.describe());
    }
    const QRawFont raw = QRawFont::fromFont(font);
    const QList<uint> ucs4 = text.toUcs4();
    for (const uint c : ucs4) {
        if (!detail::hasNoGlyphOfItsOwn(c) && !raw.supportsCharacter(c)) {
            return subject + u"the face %1 has no glyph for U+%2, which the host would draw with another face"_s
                                 .arg(need.describe()).arg(c, 4, 16, QLatin1Char('0'));
        }
    }
    return {};
}

// Empty when every glyph Qt draws for `text` in `font` comes from `need`,
// fallback faces included (what QTextLayout lays the text out with: a colour
// emoji in a Roboto run is drawn by whatever face the host falls back to);
// otherwise why not, naming the needed and the resolved face.
inline QString fallbackMismatch(const QFont &font, const QString &text, const Face &need,
                                const QString &what = {})
{
    const QString subject = what.isEmpty() ? QString() : what + u": "_s;
    if (!need.anyEngine && !hostHasValidatedEngine()) {
        return subject + u"needs the face %1, the host draws with %2"_s
                             .arg(need.describe(), resolve(font).describe());
    }
    QTextLayout layout(text, font);
    layout.beginLayout();
    while (layout.createLine().isValid()) { }
    layout.endLayout();
    const QList<QGlyphRun> runs = layout.glyphRuns();
    if (runs.isEmpty())
        return subject + u"needs the face %1, the host draws no glyph at all"_s.arg(need.describe());
    for (const QGlyphRun &run : runs) {
        const Resolved got = resolve(run.rawFont(), font);
        if (!got.valid || got.family != need.family || got.style != need.style
            || (!need.version.isEmpty() && got.version != need.version)) {
            return subject + u"needs the face %1, the host draws with %2"_s.arg(need.describe(), got.describe());
        }
    }
    return {};
}

// Checks the run's font against the table entry of its PostScript name, and
// the bullet font of a bulleted list item against the bullet entry
inline QString runMismatch(const QPsdTextLayerItem::Run &run, const FaceTable &table)
{
    const auto lookup = [&table](const QString &postScriptName, Face *face) {
        auto it = table.constFind(postScriptName);
        if (it == table.cend())
            it = table.constFind(u"*"_s);
        if (it == table.cend())
            return false;
        *face = *it;
        return true;
    };
    Face face;
    const QString what = u"%1 (\"%2\")"_s.arg(run.originalFontName, run.text.left(24).simplified());
    if (!lookup(run.originalFontName, &face))
        return what + u": the guard states no face for this font, the host resolved %1"_s
                          .arg(resolve(run.font).describe());
    if (const QString problem = mismatch(run.font, face, run.text, what); !problem.isEmpty())
        return problem;
    if (run.listBullet && !run.listMarker.isEmpty()) {
        const QString bulletWhat = u"list bullet %1"_s.arg(bulletFontName());
        if (!lookup(bulletFontName(), &face))
            return bulletWhat + u": the guard states no face for it"_s;
        if (const QString problem = mismatch(run.listMarkerFont, face, run.listMarker, bulletWhat);
            !problem.isEmpty())
            return problem;
    }
    return {};
}

// Every run of every text layer of `model`
template <typename Model>
QString modelMismatch(const Model &model, const FaceTable &table, const QModelIndex &parent = {})
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (item && item->type() == QPsdAbstractLayerItem::Text) {
            const QList<QPsdTextLayerItem::Run> runs = static_cast<const QPsdTextLayerItem *>(item)->runs();
            for (const auto &run : runs) {
                if (const QString problem = runMismatch(run, table); !problem.isEmpty())
                    return problem;
            }
        }
        if (const QString problem = modelMismatch(model, table, index); !problem.isEmpty())
            return problem;
    }
    return {};
}

// Every run of the document at `path`, with the fonts resolved the way the
// renderers of the document resolve them (QPsdFontMapper, with the mappings
// it has for `path`)
inline QString documentMismatch(const QString &path, const FaceTable &table)
{
    QPsdParser parser;
    parser.load(path);
    QPsdTextLayerItem::setCurrentPsdPath(path);
    QPsdGuiLayerTreeItemModel model;
    model.fromParser(parser);
    return modelMismatch(model, table);
}

// Whether the QML files an exporter wrote to `dir` draw text with a font
// (a Text item). Text an exporter bakes into an image (warped text, for
// example) carries Photoshop's own glyph pixels and needs no face.
inline bool qmlDrawsText(const QString &dir)
{
    static const QRegularExpression textItem(u"(^|[\\s{;])Text\\s*\\{"_s,
                                                QRegularExpression::MultilineOption);
    const QStringList files = QDir(dir).entryList({ u"*.qml"_s }, QDir::Files);
    for (const QString &name : files) {
        QFile file(QDir(dir).filePath(name));
        if (file.open(QIODevice::ReadOnly) && QString::fromUtf8(file.readAll()).contains(textItem))
            return true;
    }
    return false;
}

// For an export to QML in `dir` of the document `model` holds: empty when
// the QML draws no text with a font, or when every run of the document
// resolves to the face `table` states for it (the exporter writes the
// families QPsdFontMapper resolved, and Qt Quick resolves them the same way)
inline QString qmlMismatch(const QString &dir, const QPsdGuiLayerTreeItemModel &model,
                           const FaceTable &table)
{
    if (!qmlDrawsText(dir))
        return {};
    return modelMismatch(model, table);
}

// The same for the document at `path`, loaded again
inline QString qmlMismatch(const QString &dir, const QString &path, const FaceTable &table)
{
    if (!qmlDrawsText(dir))
        return {};
    return documentMismatch(path, table);
}

} // namespace TextFace

// QSKIPs the current test function when `problem` (from modelMismatch() or
// documentMismatch()) is not empty
#define QPSD_REQUIRE_FACES(problem)                                                   \
    do {                                                                              \
        const QString qpsdFaceProblem_ = (problem);                                   \
        if (!qpsdFaceProblem_.isEmpty())                                              \
            QSKIP(qPrintable(qpsdFaceProblem_));                                      \
    } while (false)

#endif // QTPSD_TESTS_TEXTFACE_H
