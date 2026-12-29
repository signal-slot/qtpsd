// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef QPSDTEXTLAYERITEM_H
#define QPSDTEXTLAYERITEM_H

#include <QtPsdGui/qpsdabstractlayeritem.h>

#include <QtCore/QCborMap>
#include <QtGui/QColor>
#include <QtGui/QFont>
#include <QtGui/QPainterPath>
#include <QtGui/QTransform>

#include <QtPsdCore/QPsdTextListInfo>
#include <QtPsdGui/qpsdtextwarp.h>

QT_BEGIN_NAMESPACE

class Q_PSDGUI_EXPORT QPsdTextLayerItem : public QPsdAbstractLayerItem
{
public:
    struct Run {
        QString text;
        QFont font;
        QString originalFontName;  // Original font name from PSD (e.g., "MyriadPro-Bold")
        QColor color;
        Qt::Alignment alignment = Qt::AlignVCenter;
        // Justification 6 (justify all): the last line of the paragraph is
        // stretched to the full width too (Qt::AlignJustify leaves it alone).
        // Justified lines are stretched as justifiedSpacing() describes.
        bool justifyAll = false;
        // Horizontal alignment of the last line of a justified paragraph
        // (alignment contains Qt::AlignJustify and justifyAll is false):
        // Qt::AlignLeft, Qt::AlignRight or Qt::AlignHCenter for Photoshop's
        // "Justify Last Left / Right / Centered" (Justification 3, 4, 5).
        // Point text, which never wraps, aligns every line this way.
        Qt::Alignment lastLineAlignment = Qt::AlignLeft;
        // Word spacing limit of a justified line, as a ratio of the space
        // width (the last value of the paragraph's WordSpacing, 133% by
        // default). See justifiedSpacing().
        qreal maxWordSpacing = 1.33;
        qreal lineHeight = -1;  // px; -1 = auto leading (see autoLeading)
        // Auto leading ratio used when lineHeight is -1: the line advance is
        // autoLeading × font size (Photoshop's "Auto" leading, 1.2 by default).
        // 0 = use the font's natural line height (QFontMetrics::height()).
        qreal autoLeading = 0;

        // Character-level properties
        bool fauxBold = false;
        bool fauxItalic = false;
        bool underline = false;
        bool strikethrough = false;
        // The style run's Ligatures (liga/clig) and DiscretionaryLigatures
        // (dlig) engine-data flags; Photoshop's default is Ligatures on.
        // They reach `font` as OpenType features (liga/clig off, dlig on)
        // only when they differ from the default. Only the true case is
        // measured against Photoshop (every psd-zoo file has Ligatures
        // true); the false case is unmeasured against Photoshop.
        bool ligatures = true;
        bool discretionaryLigatures = false;
        int fontCaps = 0;          // 0=none, 1=smallCaps, 2=allCaps
        qreal baselineShift = 0;   // scaled points; positive = up
        qreal horizontalScale = 1.0; // 1.0 = 100%
        qreal verticalScale = 1.0;   // 1.0 = 100%

        // Paragraph-level properties
        qreal firstLineIndent = 0;  // scaled points
        qreal startIndent = 0;      // scaled points
        qreal endIndent = 0;        // scaled points
        qreal spaceBefore = 0;      // scaled points
        qreal spaceAfter = 0;       // scaled points

        // List item properties of the run's paragraph (bulleted / numbered
        // lists, read from the document's Txt2 engine data). Photoshop
        // draws the marker at the paragraph's start (or at the enclosing
        // list's position for nested lists) and indents every line of the
        // paragraph by the widest marker of the list plus listGap.
        int listLevel = -1;         // list tier, -1 = not a list item
        int listId = -1;            // items of one list share the id (unique in the layer)
        int listParentId = -1;      // id of the enclosing list, -1 for a top-level list
        bool listBullet = false;    // the marker is a bullet glyph
        QString listMarker;         // marker text; only on the paragraph's first run
        QFont listMarkerFont;       // marker font; size in document px like font
        qreal listGap = 0;          // space between marker column and text (px)
    };
    enum class TextType {
        PointText,
        ParagraphText
    };

    // The text descriptor's anti-aliasing method (AntA): None (Anno),
    // Sharp (antiAliasSharp), Crisp (AnCr), Strong (AnSt), Smooth (AnSm).
    // Other: anti-aliased with a method not listed here (the platform
    // LCD/gray methods), or no AntA at all.
    enum class AntiAliasMethod {
        None,
        Sharp,
        Crisp,
        Strong,
        Smooth,
        Other
    };

    // Horizontal alignment of a paragraph for Photoshop's Justification
    // value: 0 left, 1 right, 2 centre, 3 to 6 justified (Qt::AlignJustify)
    // with the last line left (3), right (4), centred (5) or justified too
    // (6, justifyAll). Unknown values are justified with the last line left.
    struct ParagraphAlignment {
        Qt::Alignment alignment = Qt::AlignLeft;
        Qt::Alignment lastLineAlignment = Qt::AlignLeft;
        bool justifyAll = false;
    };
    static ParagraphAlignment paragraphAlignment(int justification);

    // How a justified line is stretched by `extra` pixels, as Photoshop
    // does: when the word spaces (natural advances summing to `spaceWidth`)
    // can take it within maxWordSpacing times their width, only they widen;
    // otherwise the spaces keep their width and all of it is spread evenly
    // over the `gaps` gaps between the line's characters (spaces included)
    // as letter spacing, as is a line without spaces. wordSpacing is the
    // extra width per pixel of space advance, letterSpacing the extra width
    // per gap.
    struct JustifiedSpacing {
        qreal wordSpacing = 0;
        qreal letterSpacing = 0;
    };
    static JustifiedSpacing justifiedSpacing(qreal extra, qreal spaceWidth, int gaps,
                                             qreal maxWordSpacing = 1.33);

    QPsdTextLayerItem(const QPsdLayerRecord &record);
    // listInfo: the layer's list definitions (QPsdTextListInfo::fromParser());
    // its paragraphs are matched to the layer's paragraphs by index.
    QPsdTextLayerItem(const QPsdLayerRecord &record, const QPsdTextListInfo &listInfo);
    QPsdTextLayerItem();
    ~QPsdTextLayerItem() override;
    Type type() const override { return Text; }

    QList<Run> runs() const;
    QRectF bounds() const;
    TextType textType() const;

    // True when a Photoshop warp (arc, bulge, ...) is applied; the layer
    // raster contains the warped rendering, so consumers should prefer it
    // over re-laying-out the text runs.
    bool isWarped() const;

    // The warp itself: style, bend, distortions and where it moves a point
    // of the unwarped text (text space, before transform()). A null warp
    // when isWarped() is false.
    QPsdTextWarp textWarp() const;

    // False when the layer's anti-aliasing method is "None" (AntA Anno):
    // Photoshop draws its glyphs without anti-aliasing. The other methods
    // (Sharp, Crisp, Strong, Smooth, ...) are anti-aliased.
    bool isAntialiased() const;
    AntiAliasMethod antiAliasMethod() const;

    // False when "Fractional Widths" is off for the layer (the engine
    // data's UseFractionalGlyphWidths false): Photoshop then spaces the
    // glyphs in whole pixels instead of at their fractional advances. True
    // when the flag is on or missing.
    bool fractionalWidths() const;
    // True when "System Layout" is on (the text descriptor's textGridding
    // is not None): glyphs sit on whole pixels as well.
    bool systemLayout() const;

    // The writing direction of the text. Qt::Vertical for text that runs
    // top to bottom (psd-zoo text/vertical.psd), read from the text
    // descriptor's Ornt enum (Vrtc) and, when that is missing, from the
    // engine data's WritingDirection (2). Qt::Horizontal otherwise.
    Qt::Orientation orientation() const;

    // Returns the text origin point (tx, ty from the transform)
    // For point text, this is the baseline anchor position
    QPointF textOrigin() const;

    // The full text transform (text space -> document), translation included
    QTransform transform() const;
    // Sets the transform and the values derived from it (textOrigin from
    // dx/dy), for text built without TySh data (e.g. Figma imports)
    void setTransform(const QTransform &transform);

    // Rotation of the text baseline in degrees: atan2(m12, m11)
    qreal rotationAngle() const;

    // Returns the text frame rectangle in document coordinates
    // For ParagraphText, this is the box that defines wrapping area
    // For PointText, returns an empty rect
    QRectF textFrame() const;

    // Type on a path: the path the text runs along, in document
    // coordinates (empty when the text is not on a path), and the part of
    // it the text occupies, as distances along the path from its start.
    // Glyphs sit with their baseline on the path; glyphs that do not fit
    // before textPathEnd() are hidden, as in Photoshop.
    QPainterPath textPath() const;
    qreal textPathStart() const;
    qreal textPathEnd() const;
    void setTextPath(const QPainterPath &path, qreal start, qreal end);

    // The path of type on a path is not in the layer's own EngineData but
    // in the document-wide text engine data (the global "Txt2" additional
    // layer information). parseDocumentEngineData() parses that block once
    // per document; setDocumentEngineData() looks up this layer's text
    // frame and sets textPath() when the frame is a path. The text object
    // is found by the TextIndex of the layer's type tool data, and its
    // frame through the frame reference the text object stores, which
    // textFrameIndex() resolves (-1 when missing or out of range): frames
    // are not stored in TextIndex order.
    static QCborMap parseDocumentEngineData(const QByteArray &txt2);
    static int textFrameIndex(const QCborMap &documentEngineData, int textIndex);
    void setDocumentEngineData(const QCborMap &documentEngineData);

    // Positions, as indices into the concatenated text of runs(), of the '\n'
    // characters that are forced line breaks inside a paragraph (Shift+Enter,
    // stored as ETX in EngineData). Every other '\n' ends a paragraph, so
    // paragraph spacing and first-line indent apply only around those.
    QList<qsizetype> softLineBreaks() const;

    // Replaces the runs and clears softLineBreaks().
    void setRuns(const QList<Run> &runs);
    void setBounds(const QRectF &bounds);
    void setTextType(TextType type);
    void setTextOrigin(const QPointF &origin);
    void setTextFrame(const QRectF &frame);

    // Set the current PSD path context for font resolution (thread-local)
    static void setCurrentPsdPath(const QString &path);
    static QString currentPsdPath();

private:
    class Private;
    QScopedPointer<Private> d;
};

QT_END_NAMESPACE

#endif // QPSDTEXTLAYERITEM_H
