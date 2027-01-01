// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// LVGL text is always a native lv_label, never an image of the text layer
// (owner, 2026-12-23: what LVGL cannot express stays unsupported). What
// lv_label cannot draw with the built-in Montserrat (another font, bold,
// italic, faux styles, emoji, anti-aliasing None or Strong, layer effects)
// is left out of the label and reported as "layer name + attribute"
// (QPsdExporterPlugin::reportUnsupported). Underline, strikethrough and
// tracking are native label styles; glyph scale and the rotation of point
// text are label transforms; a baseline shift moves the label; small caps
// are an lv_spangroup of capitals at two sizes.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>

#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <functional>

using namespace Qt::StringLiterals;

class tst_PsdExporterLvglText : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void textIsLabel_data();
    void textIsLabel();
    void glyphPlacement_data();
    void glyphPlacement();
    void glyphPlacementKept_data();
    void glyphPlacementKept();
    void glyphPlacementShadow();

private:
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/" + rel); }
    // main_screen.c of the file exported with the host's font files (TinyTTF);
    // null when the export has none
    QString sourceWithFonts(const QString &file, QStringList *reported = nullptr) const;
    // The pens of every placed text of the code: x in quarter pixels and the
    // base line's y per code point
    static QList<QList<QPoint>> pens(const QString &source);
};

void tst_PsdExporterLvglText::initTestCase()
{
    // The expectations are those of the built-in Montserrat fonts, whatever
    // font files the host has for TinyTTF
    qputenv("QTPSD_LVGL_TTF_FONTS", "0");
    if (zoo("text/align_left.psd").isEmpty())
        QSKIP("psd-zoo submodule is not available");
    QVERIFY(QPsdExporterPlugin::plugin("LVGL"));
}

void tst_PsdExporterLvglText::textIsLabel_data()
{
    QTest::addColumn<QString>("file");
    // Attributes that must be reported for the text layer
    QTest::addColumn<QStringList>("reported");
    // Code the label must contain
    QTest::addColumn<QString>("code");

    QTest::newRow("nobreak") << u"text/nobreak.psd"_s << QStringList() << QString();
    for (const char *name : {"align_left", "align_center", "align_right", "all_caps", "paragraph_box"})
        QTest::newRow(name) << u"text/%1.psd"_s.arg(QLatin1StringView(name)) << QStringList { u"font family"_s } << QString();
    QTest::newRow("tracking") << u"text/tracking.psd"_s << QStringList { u"font family"_s }
                              << u"lv_obj_set_style_text_letter_space("_s;
    QTest::newRow("underline") << u"text/underline.psd"_s << QStringList { u"font family"_s }
                               << u"LV_TEXT_DECOR_UNDERLINE"_s;
    QTest::newRow("strikethrough") << u"text/strikethrough.psd"_s << QStringList { u"font family"_s }
                                   << u"LV_TEXT_DECOR_STRIKETHROUGH"_s;
    QTest::newRow("anti_alias_none") << u"text/anti_alias_none.psd"_s << QStringList { u"anti-aliasing None"_s } << QString();
    QTest::newRow("anti_alias_strong") << u"text/anti_alias_strong.psd"_s << QStringList { u"anti-aliasing Strong"_s } << QString();
    // Glyph scale is a label transform (tst_psdexporter_lvgl_text_transform)
    QTest::newRow("horizontal_scale") << u"text/horizontal_scale.psd"_s << QStringList { u"font family"_s }
                                      << u"lv_obj_set_style_transform_scale_x("_s;
    QTest::newRow("vertical_scale") << u"text/vertical_scale.psd"_s << QStringList { u"font family"_s }
                                    << u"lv_obj_set_style_transform_scale_y("_s;
    QTest::newRow("small_caps") << u"text/small_caps.psd"_s << QStringList { u"font family"_s }
                                << u"lv_spangroup_create("_s;
    QTest::newRow("baseline_shift") << u"text/baseline_shift.psd"_s << QStringList { u"font family"_s } << QString();
    QTest::newRow("faux_bold") << u"text/faux_bold.psd"_s << QStringList { u"faux bold"_s } << QString();
    QTest::newRow("faux_italic") << u"text/faux_italic.psd"_s << QStringList { u"faux italic"_s } << QString();
    QTest::newRow("emoji") << u"text/emoji.psd"_s << QStringList { u"color emoji glyphs"_s } << QString();
    QTest::newRow("bold") << u"text/bold.psd"_s << QStringList { u"font family"_s } << QString();
    QTest::newRow("italic") << u"text/italic.psd"_s << QStringList { u"font family"_s } << QString();
    QTest::newRow("drop_shadow") << u"text/drop_shadow.psd"_s << QStringList { u"drop shadow effect"_s } << QString();
    QTest::newRow("with_effect") << u"text/with_effect.psd"_s
                                 << QStringList { u"drop shadow effect"_s, u"font weight bold"_s } << QString();
}

void tst_PsdExporterLvglText::textIsLabel()
{
    QFETCH(QString, file);
    QFETCH(QStringList, reported);
    QFETCH(QString, code);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(file));
    QVERIFY(model.rowCount() > 0);

    // The names of the text layers with characters, and how many other
    // layers may show an image
    QStringList textLayers;
    int otherLayers = 0;
    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int r = 0; r < model.rowCount(parent); ++r) {
            const QModelIndex index = model.index(r, 0, parent);
            const auto *item = model.layerItem(index);
            if (item && item->type() == QPsdAbstractLayerItem::Text
                && !static_cast<const QPsdTextLayerItem *>(item)->runs().isEmpty())
                textLayers << item->name();
            else if (item && item->type() != QPsdAbstractLayerItem::Folder && item->type() != QPsdAbstractLayerItem::Text)
                ++otherLayers;
            walk(index);
        }
    };
    walk({});
    QVERIFY(!textLayers.isEmpty());

    QTemporaryDir tmp;
    auto *plugin = QPsdExporterPlugin::plugin("LVGL");
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(plugin->exportTo(&model, tmp.path(), config));
    QFile f(tmp.filePath(u"main_screen.c"_s));
    QVERIFY(f.open(QFile::ReadOnly));
    const QString source = QString::fromUtf8(f.readAll());

    // Every text layer is a label (or a span group), and no image is
    // generated for it: the images belong to the other layers (the
    // background)
    // The copies that draw a drop shadow are commented as such
    QCOMPARE(source.count("lv_label_create("_L1) + source.count("lv_spangroup_create("_L1)
                 - source.count("/* drop shadow of the text */"_L1),
             textLayers.size());
    const int imageObjects = source.count("lv_image_create("_L1);
    QVERIFY2(imageObjects <= otherLayers, qPrintable(u"%1 images for %2 other layers"_s.arg(imageObjects).arg(otherLayers)));
    const QDir images(tmp.filePath(u"images"_s));
    QVERIFY2(images.entryList(QDir::Files).size() <= otherLayers, qPrintable(images.entryList(QDir::Files).join(u", "_s)));
    if (!code.isEmpty())
        QVERIFY2(source.contains(code), qPrintable(code));

    // What the label leaves out is reported for the text layer
    const auto omitted = plugin->unsupportedAttributes();
    for (const QString &attribute : std::as_const(reported)) {
        bool found = false;
        for (const auto &u : omitted)
            found |= textLayers.contains(u.layerName) && u.attribute.startsWith(attribute);
        QVERIFY2(found, qPrintable(u"'%1' is not reported for %2"_s.arg(attribute, textLayers.join(u", "_s))));
    }
    // Native label styles are not reported
    for (const auto &u : omitted) {
        QVERIFY2(u.attribute != "underline"_L1 && u.attribute != "strikethrough"_L1 && u.attribute != "tracking"_L1
                     && u.attribute != "small caps"_L1 && u.attribute != "baseline shift"_L1,
                 qPrintable(u.attribute));
    }
    if (!omitted.isEmpty())
        QVERIFY(QFile::exists(tmp.filePath(QPsdExporterPlugin::unsupportedReportFileName())));
}

QString tst_PsdExporterLvglText::sourceWithFonts(const QString &file, QStringList *reported) const
{
    struct Fonts {
        Fonts() { qunsetenv("QTPSD_LVGL_TTF_FONTS"); }
        ~Fonts() { qputenv("QTPSD_LVGL_TTF_FONTS", "0"); } // as initTestCase
    } fonts;
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(file));
    QTemporaryDir tmp;
    auto *plugin = QPsdExporterPlugin::plugin("LVGL");
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    if (model.rowCount() == 0 || !plugin->exportTo(&model, tmp.path(), config))
        return {};
    if (reported) {
        for (const auto &u : plugin->unsupportedAttributes())
            reported->append(u.attribute);
    }
    if (QDir(tmp.filePath(u"fonts"_s)).entryList(QDir::Files).isEmpty())
        return {};
    QFile f(tmp.filePath(u"main_screen.c"_s));
    if (!f.open(QFile::ReadOnly))
        return {};
    return QString::fromUtf8(f.readAll());
}

QList<QList<QPoint>> tst_PsdExporterLvglText::pens(const QString &source)
{
    QList<QList<QPoint>> texts;
    static const QRegularExpression array(uR"re(static const int16_t pens\[\] = \{([^}]*)\};)re"_s);
    auto it = array.globalMatch(source);
    while (it.hasNext()) {
        const QStringList values = it.next().captured(1).split(u',', Qt::SkipEmptyParts);
        QList<int> numbers;
        for (const QString &value : values) {
            if (!value.trimmed().isEmpty())
                numbers.append(value.trimmed().toInt());
        }
        QList<QPoint> text;
        for (qsizetype i = 0; i + 1 < numbers.size(); i += 2)
            text.append(QPoint(numbers.at(i), numbers.at(i + 1)));
        texts.append(text);
    }
    return texts;
}

// Plain horizontal point text drawn from its own font file: the label or span
// group keeps its text as one string (one per span) and draws every glyph at
// the pen the exporter computed, in quarter pixels, from the font file loaded
// at 4 times the size. Nothing is reported for it, and no image is made.
void tst_PsdExporterLvglText::glyphPlacement_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QStringList>("texts"); // of the label, or of the spans
    QTest::addColumn<int>("size");          // px, of the first font

    QTest::newRow("align_left") << u"text/align_left.psd"_s << QStringList { u"Left Align"_s } << 24;
    QTest::newRow("align_center") << u"text/align_center.psd"_s << QStringList { u"Center Align"_s } << 24;
    QTest::newRow("align_right") << u"text/align_right.psd"_s << QStringList { u"Right Align"_s } << 24;
    QTest::newRow("all_caps") << u"text/all_caps.psd"_s << QStringList { u"ALL CAPS"_s } << 36;
    QTest::newRow("small_font") << u"text/small_font.psd"_s << QStringList { u"Tiny text at 8pt"_s } << 8;
    QTest::newRow("tracking") << u"text/tracking.psd"_s << QStringList { u"Tracking"_s } << 36;
    QTest::newRow("multiline") << u"text/multiline.psd"_s << QStringList() << 0;
    QTest::newRow("mixed_styles") << u"text/mixed_styles.psd"_s << QStringList() << 0;
}

void tst_PsdExporterLvglText::glyphPlacement()
{
    QFETCH(QString, file);
    QFETCH(QStringList, texts);
    QFETCH(int, size);
    QStringList reported;
    const QString source = sourceWithFonts(file, &reported);
    if (source.isNull())
        QSKIP("the host has no file of the text's font");

    // The object's own text: a label's, or those of the spans
    QStringList shown;
    static const QRegularExpression setText(uR"re(lv_(?:label_set_text\(obj_\d+|span_set_text\(span), "((?:[^"\\]|\\.)*)"\);)re"_s);
    auto it = setText.globalMatch(source);
    while (it.hasNext())
        shown.append(it.next().captured(1));
    QVERIFY2(!shown.isEmpty(), qPrintable(source));
    if (!texts.isEmpty())
        QCOMPARE(shown, texts);
    const bool spans = source.contains("lv_spangroup_create("_L1);
    QCOMPARE(source.count("lv_label_create("_L1) + source.count("lv_spangroup_create("_L1), 1);

    // One placed text, one placed font per label or span
    QCOMPARE(source.count("main_screen_place_glyphs(obj_"_L1), 1);
    static const QRegularExpression fontList(uR"re(static main_screen_placed_font_t \* const fonts\[\] = \{ ([^}]*) \};)re"_s);
    const auto fonts = fontList.match(source);
    QVERIFY2(fonts.hasMatch(), qPrintable(source));
    QCOMPARE(fonts.captured(1).split(", "_L1).size(), spans ? shown.size() : 1);
    // The font file at the text's size, and at 4 times that for the glyphs
    static const QRegularExpression face(uR"re(_x4 = main_screen_placed_face\(MAIN_SCREEN_FONT_DIR "[^"]+", (\d+)\);)re"_s);
    const auto faceMatch = face.match(source);
    QVERIFY2(faceMatch.hasMatch(), qPrintable(source));
    if (size > 0)
        QCOMPARE(faceMatch.captured(1).toInt(), 4 * size);
    QVERIFY(source.contains("#include \"lvgl_private.h\""_L1));

    // A pen per code point ("\n" is one character in the C string)
    const auto placed = pens(source);
    QCOMPARE(placed.size(), 1);
    QString all = shown.join(QString());
    all.replace("\\n"_L1, "\n"_L1);
    QCOMPARE(placed.first().size(), all.toUcs4().size());
    // The glyphs of a line stand on one base line from left to right, the
    // lines below each other; white space has no pen
    QPoint before(-1, -1);
    bool fractions = false;
    int lines = 0;
    for (qsizetype i = 0; i < all.size(); ++i) {
        const QPoint pen = placed.first().at(i);
        if (all.at(i).isSpace()) {
            QCOMPARE(pen, QPoint(0, 0));
            if (all.at(i) == u'\n')
                before = QPoint(-1, before.y());
            continue;
        }
        QVERIFY2(pen.x() >= 0 && pen.y() > 0, qPrintable(u"%1 %2"_s.arg(pen.x()).arg(pen.y())));
        if (before.x() >= 0) {
            QVERIFY2(pen.x() > before.x(), qPrintable(u"%1 after %2"_s.arg(pen.x()).arg(before.x())));
            QCOMPARE(pen.y(), before.y());
        } else {
            QVERIFY2(pen.y() > before.y(), qPrintable(u"%1 below %2"_s.arg(pen.y()).arg(before.y())));
            ++lines;
        }
        fractions = fractions || pen.x() % 4 != 0;
        before = pen;
    }
    QCOMPARE(lines, all.count(u'\n') + 1);
    // Photoshop's glyph grid: whole pixels from 32 px, fractions below
    if (size >= 32)
        QVERIFY(!fractions);
    else if (size > 0)
        QVERIFY(fractions);

    // The placement is how the text is drawn, not an omission
    for (const QString &attribute : std::as_const(reported))
        QVERIFY2(!attribute.contains("glyph"_L1) && !attribute.contains("tracking"_L1), qPrintable(attribute));
    QVERIFY(!source.contains("lv_image_create("_L1) || source.count("lv_image_create("_L1) == 1); // the background
}

// What the placed glyphs do not draw keeps LVGL's own text layout: the
// label's decoration, letter space, slanting or shifting font and transform,
// wrapped and justified lines, list items, warped and vertical text,
// anti-aliasing Strong, sizes above 150 px and the built-in Montserrat
void tst_PsdExporterLvglText::glyphPlacementKept_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<bool>("fonts"); // exported with the host's font files
    for (const char *name : { "text/anti_alias_strong", "text/underline", "text/strikethrough", "text/faux_bold",
                              "text/bold", "text/faux_italic", "text/small_caps", "text/baseline_shift", "text/rotated",
                              "text/horizontal_scale", "text/vertical_scale", "text/vertical", "text/paragraph_box",
                              "text/align_justify", "text/justify_all", "text/list_bullet", "text/list_numbered",
                              "text_warp/arc", "document/resolution_600dpi" })
        QTest::newRow(name) << u"%1.psd"_s.arg(QLatin1StringView(name)) << true;
    QTest::newRow("Montserrat") << u"text/align_left.psd"_s << false;
}

void tst_PsdExporterLvglText::glyphPlacementKept()
{
    QFETCH(QString, file);
    QFETCH(bool, fonts);
    QString source;
    if (fonts) {
        source = sourceWithFonts(file);
        if (source.isNull())
            QSKIP("the host has no file of the text's font");
    } else {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&guiModel);
        model.load(zoo(file));
        QTemporaryDir tmp;
        QPsdExporterPlugin::ExportConfig config;
        config.targetSize = model.size();
        QVERIFY(QPsdExporterPlugin::plugin("LVGL")->exportTo(&model, tmp.path(), config));
        QFile f(tmp.filePath(u"main_screen.c"_s));
        QVERIFY(f.open(QFile::ReadOnly));
        source = QString::fromUtf8(f.readAll());
    }
    QVERIFY(source.contains("lv_label_create("_L1) || source.contains("lv_spangroup_create("_L1));
    QVERIFY2(!source.contains("_place_glyphs("_L1) && !source.contains("_placed_face("_L1), qPrintable(source));
}

// The copy of a label that draws its drop shadow has the label's pens, so it
// stays under the glyphs, and a placed font without the text's own coverage
// table (the text gamma depends on the text's colors)
void tst_PsdExporterLvglText::glyphPlacementShadow()
{
    const QString source = sourceWithFonts(u"text/drop_shadow.psd"_s);
    if (source.isNull())
        QSKIP("the host has no file of the text's font");
    // One copy, or 3x3 for a shadow with a size
    const qsizetype copies = source.count("/* drop shadow of the text */"_L1);
    QVERIFY2(copies == 1 || copies == 9, qPrintable(QString::number(copies)));
    QCOMPARE(source.count("main_screen_place_glyphs(obj_"_L1), copies + 1);
    const auto placed = pens(source);
    QCOMPARE(placed.size(), copies + 1);
    QVERIFY(!placed.first().isEmpty());
    for (const auto &text : placed)
        QCOMPARE(text, placed.first());
    static const QRegularExpression fontList(uR"re(static main_screen_placed_font_t \* const fonts\[\] = \{ (\w+) \};)re"_s);
    auto it = fontList.globalMatch(source);
    QStringList fonts;
    while (it.hasNext())
        fonts.append(it.next().captured(1));
    QCOMPARE(fonts.size(), copies + 1);
    // The shadow's copies come first, behind the text
    for (qsizetype i = 0; i < copies; ++i)
        QVERIFY2(!fonts.at(i).contains("_ink"_L1), qPrintable(fonts.at(i)));
    for (const QString &font : std::as_const(fonts))
        QVERIFY2(source.contains(u"main_screen_placed_font(%1, "_s.arg(font)), qPrintable(font));
    if (fonts.last().contains("_ink"_L1))
        QVERIFY(fonts.last().startsWith(fonts.first()));
}

QTEST_MAIN(tst_PsdExporterLvglText)
#include "tst_psdexporter_lvgl_text.moc"
