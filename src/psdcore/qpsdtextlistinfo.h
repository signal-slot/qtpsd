// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef QPSDTEXTLISTINFO_H
#define QPSDTEXTLISTINFO_H

#include <QtPsdCore/qpsdcoreglobal.h>

#include <QtCore/QByteArray>
#include <QtCore/QList>
#include <QtCore/QMap>
#include <QtCore/QSharedDataPointer>
#include <QtCore/QString>

QT_BEGIN_NAMESPACE

class QPsdParser;

/*!
 * \class QPsdTextListInfo
 * \brief Bulleted / numbered list information of one text object.
 *
 * Photoshop stores list definitions only in the document-level global
 * additional layer information block \c Txt2 (numeric-key text engine
 * data); the per-layer \c TySh engine data carries no list keys. This class
 * reads them from \c Txt2 with QPsdEngineDataParser.
 *
 * \section1 Layout of Txt2 (the parts used here)
 *
 * The block is a sequence of top-level entries \c{/98 << >> /0 << >> /1 << >>}
 * and is wrapped in \c{<< >>} before parsing.
 *
 * \list
 * \li \c{/0/9/0[i]/0} is the document list-style table. Each entry has
 *     \c{/0} the style name (e.g. \c kPredefinedNumericListStyleTag),
 *     \c{/6} the kind id (1 decimal, 2 upper alpha, 3 lower alpha,
 *     4 upper roman, 5 lower roman, 6 bullet, 7 decimal with one leading
 *     zero, 8 decimal with two leading zeros) and \c{/9} a string that is
 *     empty for all predefined styles.
 * \li \c{/0/6/0[i]/0} is the paragraph style-sheet table (\c{/0} name,
 *     \c{/5} properties, \c{/6} parent index).
 * \li \c{/1/1[i]/0} is text object \e i: \c{/0} its text (paragraphs end
 *     with \c{\\r}), \c{/5/0[]} its paragraph runs. Each run has \c{/1} the
 *     run length in UTF-16 code units and \c{/0/0} a paragraph sheet with
 *     \c{/5} properties and \c{/6} the parent style-sheet index.
 * \endlist
 *
 * Paragraph properties use the same order as the named \c TySh keys:
 * \c{/0} Justification, \c{/1} FirstLineIndent, \c{/2} StartIndent,
 * \c{/3} EndIndent, \c{/4} SpaceBefore, \c{/5} SpaceAfter. The list keys
 * are \c{/36} (index into the list-style table, or the name \c{/nil} for a
 * paragraph that is not a list item) and \c{/37} (list tier / level,
 * 0-based). A key missing from a run is taken from its parent style sheet.
 *
 * \section1 Mapping text objects to layers
 *
 * Each text layer's \c TySh text descriptor has the key \c TextIndex: the
 * index of its text object in \c{/1/1}. That is the only link; the order
 * of the text objects is not the layer order (in psd-zoo
 * text/multiple_text_layers the layer records Top, Middle, Bottom have
 * TextIndex 2, 1, 0) and the \c TySh engine data text may even be empty
 * while Txt2 holds the real text (text/nobreak). fromParser() uses
 * \c TextIndex; only for a layer without it (or with an index that is out
 * of range or already taken) it falls back to the first unused text object
 * whose text equals the \c TySh \c{/EngineDict/Editor/Text}. A layer
 * that matches nothing gets no entry. Paragraphs are then the
 * \c{\\r}-separated parts of the text object text, and each paragraph
 * takes the paragraph run that covers its first character.
 *
 * \section1 Shown style
 *
 * A nested item (level > 0) is shown with the style of the level-0 item
 * that starts its list, not with its own stored style: in psd-zoo
 * text/list_numbered_nested_alpha the level-1 paragraphs store the
 * lower-alpha style but Photoshop draws "1." and "2.". Paragraph::
 * listStyleIndex is the shown style, Paragraph::storedListStyleIndex the
 * stored one. A list that starts below level 0 uses its own stored style.
 *
 * \section1 Item index
 *
 * Txt2 stores no explicit index or start value for list items. The item
 * index is derived the way the list is shown: within one text object,
 * consecutive list paragraphs at the same level and with the same shown
 * style count up from 0; a paragraph at a shallower level ends the deeper
 * lists; a paragraph at the same level with another shown style, or a
 * paragraph that is not a list item, starts a new list.
 */
class Q_PSDCORE_EXPORT QPsdTextListInfo
{
public:
    enum class Kind {
        None,
        Bullet,
        Decimal,
        UpperAlpha,
        LowerAlpha,
        UpperRoman,
        LowerRoman,
    };

    struct ListStyle {
        //! Name of the style, e.g. "kPredefinedBulletListStyleTag".
        QString name;
        //! Raw kind id (/6) as stored in Txt2.
        int kindId = 0;
        Kind kind = Kind::None;
        //! Bullet character for Kind::Bullet at level 0 (derived from the
        //! style name; Txt2 stores no glyph). Photoshop draws deeper levels
        //! of kPredefinedBulletListStyleTag with other glyphs: level 1
        //! U+25AA (filled square), level 2 U+25E6 (white bullet), as seen in
        //! psd-zoo text/list_bullet_three_tiers.
        QString bullet;
        //! First number of the list. Txt2 stores none for predefined styles.
        int startValue = 1;
        //! Minimum digit count for Kind::Decimal (2 = "01", 3 = "001").
        int minimumDigits = 1;
        QString prefix;
        QString suffix;
    };

    struct Paragraph {
        //! Offset and length of the paragraph text (without the trailing \\r)
        //! in text(), in UTF-16 code units.
        int start = 0;
        int length = 0;
        QString text;
        bool isListItem = false;
        //! Index into listStyles() of the style the item is shown with,
        //! -1 when not a list item. See "Shown style" above.
        int listStyleIndex = -1;
        //! Index into listStyles() as stored in the paragraph (/36), -1 when
        //! not a list item.
        int storedListStyleIndex = -1;
        //! List tier, 0 for the outermost level (clamped to 0..9).
        int level = 0;
        //! 0-based index of the item within its list, -1 when not a list item.
        int itemIndex = -1;
        //! Indents in points as stored in the paragraph properties.
        qreal firstLineIndent = 0;
        qreal startIndent = 0;
        qreal endIndent = 0;
    };

    QPsdTextListInfo();
    QPsdTextListInfo(const QPsdTextListInfo &other);
    QPsdTextListInfo &operator=(const QPsdTextListInfo &other);
    ~QPsdTextListInfo();

    bool isValid() const;
    //! Index of the text object in Txt2.
    int textObjectIndex() const;
    //! Text of the text object, paragraphs separated by \\r.
    QString text() const;
    QList<Paragraph> paragraphs() const;
    //! The document list-style table (shared by all text objects).
    QList<ListStyle> listStyles() const;
    //! Returns the style of \a paragraph, or a style with Kind::None.
    ListStyle listStyle(const Paragraph &paragraph) const;
    bool hasListItems() const;

    //! Parses the raw \c Txt2 bytes; returns one entry per text object.
    static QList<QPsdTextListInfo> fromTxt2(const QByteArray &txt2);
    //! Returns the list info of each text layer, keyed by the index of the
    //! layer record in QPsdLayerInfo::records().
    static QMap<int, QPsdTextListInfo> fromParser(const QPsdParser &parser);

private:
    class Private;
    QSharedDataPointer<Private> d;
};

QT_END_NAMESPACE

#endif // QPSDTEXTLISTINFO_H
