// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include "lvglcapture.h"

using namespace Qt::StringLiterals;

// A text layer whose runs differ in size, color, letter space or decoration
// is an lv_spangroup with one styled span per run (LVGL exporter,
// outputTextSpans); "mixed run styles" is no longer reported for what the
// spans draw. Runs of one style stay one lv_label.
class tst_LvglTextSpans : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void colors();
    void sizesAndLetterSpace();
    void singleStyleStaysLabel();

private:
    struct Result {
        LvglCapture::Export e;
        QString code;
        QString header;
    };
    static Result exportFile(const QString &psd, const QString &outDir);
    // The spans of the n-th span group: the value captured by `pattern` in
    // each span block, in order
    static QStringList spanValues(const QString &code, const QString &pattern, int group = 0);
    static QStringList reported(const LvglCapture::Export &e, const QString &layer);
};

void tst_LvglTextSpans::initTestCase()
{
    // The expectations are those of the built-in Montserrat fonts, whatever
    // font files the host has for TinyTTF
    qputenv("QTPSD_LVGL_TTF_FONTS", "0");
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR) + u"/text/list_bullet_colored.psd"_s))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("LVGL"));
}

tst_LvglTextSpans::Result tst_LvglTextSpans::exportFile(const QString &psd, const QString &outDir)
{
    Result r;
    r.e = LvglCapture::exportLvgl(psd, outDir);
    QFile c(outDir + u"/main_screen.c"_s);
    if (c.open(QIODevice::ReadOnly))
        r.code = QString::fromUtf8(c.readAll());
    QFile h(outDir + u"/main_screen.h"_s);
    if (h.open(QIODevice::ReadOnly))
        r.header = QString::fromUtf8(h.readAll());
    return r;
}

QStringList tst_LvglTextSpans::spanValues(const QString &code, const QString &pattern, int group)
{
    const QStringList groups = code.split(u"lv_spangroup_create("_s);
    if (groups.size() <= group + 1)
        return {};
    QString body = groups.at(group + 1);
    body.truncate(body.indexOf(u"lv_spangroup_refresh("_s));
    QStringList values;
    const QStringList spans = body.split(u"lv_spangroup_add_span("_s).mid(1);
    const QRegularExpression re(pattern);
    for (const QString &span : spans) {
        const auto m = re.match(span);
        values.append(m.hasMatch() ? m.captured(1) : QString());
    }
    return values;
}

QStringList tst_LvglTextSpans::reported(const LvglCapture::Export &e, const QString &layer)
{
    QStringList attributes;
    for (const auto &u : e.report) {
        if (u.layerName == layer)
            attributes.append(u.attribute);
    }
    return attributes;
}

// psd-zoo text/list_bullet_colored.psd: one point text, three runs of one
// size in red, green and blue, one line each
void tst_LvglTextSpans::colors()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const Result r = exportFile(QStringLiteral(PSD_ZOO_DIR) + u"/text/list_bullet_colored.psd"_s, tmp.path());
    QVERIFY2(r.e.ok, qPrintable(r.e.error));

    QCOMPARE(r.code.count(u"lv_spangroup_create("_s), 1);
    QCOMPARE(r.code.count(u"lv_label_create("_s), 0);
    QCOMPARE(r.code.count(u"lv_spangroup_refresh("_s), 1);
    // Mode and align are deprecated in LVGL 9.4 (they log a warning)
    QVERIFY(!r.code.contains(u"lv_spangroup_set_mode"_s));
    QVERIFY(!r.code.contains(u"lv_spangroup_set_align"_s));

    // Every span keeps its run's line break
    QCOMPARE(spanValues(r.code, uR"re(lv_span_set_text\(span, "(.*)"\);)re"_s),
             QStringList({ u"Red\\n"_s, u"Green\\n"_s, u"Blue"_s }));
    QCOMPARE(spanValues(r.code, uR"re(lv_style_set_text_color\(span_style, lv_color_hex\((0x[0-9a-f]+)\)\);)re"_s),
             QStringList({ u"0xdc0000"_s, u"0x009600"_s, u"0x0000dc"_s }));
    QCOMPARE(spanValues(r.code, uR"re(lv_style_set_text_font\(span_style, (&lv_font_montserrat_\d+)\);)re"_s),
             QStringList(3, u"&lv_font_montserrat_24"_s));

    // Group: left aligned, Photoshop's auto leading (1.2 × 24 = 29 px) over
    // Montserrat 24's 27 px line height, three lines high, the first
    // baseline on the text origin
    const QString group = r.code.mid(r.code.indexOf(u"lv_spangroup_create("_s));
    QVERIFY(group.contains(u"lv_obj_set_style_text_align(obj_2, LV_TEXT_ALIGN_LEFT, 0);"_s));
    QVERIFY(group.contains(u"lv_obj_set_style_text_line_space(obj_2, 2, 0);"_s));
    QVERIFY(group.contains(u"lv_obj_set_size(obj_2, LV_SIZE_CONTENT, 85);"_s));

    // The header asks for LV_USE_SPAN
    QVERIFY(r.header.contains(u"#if !LV_USE_SPAN"_s));
    QVERIFY(r.header.contains(u"#error"_s));

    // Narrowed report: colors and the list markers, each in its run's color,
    // are drawn; the font family is still left out
    const QStringList omitted = reported(r.e, u"Red Green Blue"_s);
    QVERIFY2(!omitted.contains(u"mixed run styles"_s), qPrintable(omitted.join(u", "_s)));
    QVERIFY2(omitted.contains(u"font family Roboto-Regular"_s), qPrintable(omitted.join(u", "_s)));
    QVERIFY2(!omitted.contains(u"list marker"_s), qPrintable(omitted.join(u", "_s)));
    QCOMPARE(r.code.count(u"/* list marker */"_s), 3);
    for (const auto color : { "0xdc0000"_L1, "0x009600"_L1, "0x0000dc"_L1 })
        QVERIFY2(r.code.contains(QRegularExpression(u"_set_style_bg_color\\(obj_\\d+, lv_color_hex\\(%1\\)"_s.arg(color))),
                 qPrintable(r.code));
}

// Regression data simple/newline.psd: "文字列中に 別フォント" mixes 30, 16 and
// 18 px runs with their own tracking
void tst_LvglTextSpans::sizesAndLetterSpace()
{
    const QString psd = QStringLiteral(REGRESSION_DATA_DIR) + u"/simple/newline.psd"_s;
    if (!QFileInfo::exists(psd))
        QSKIP("regression data is missing");
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const Result r = exportFile(psd, tmp.path());
    QVERIFY2(r.e.ok, qPrintable(r.e.error));

    QCOMPARE(r.code.count(u"lv_spangroup_create("_s), 1);
    QCOMPARE(spanValues(r.code, uR"re(lv_span_set_text\(span, "(.*)"\);)re"_s),
             QStringList({ u"文字列"_s, u"中"_s, u"に\\n別"_s, u"フォント"_s }));
    QCOMPARE(spanValues(r.code, uR"re(lv_style_set_text_font\(span_style, (&lv_font_montserrat_\d+)\);)re"_s),
             QStringList({ u"&lv_font_montserrat_30"_s, u"&lv_font_montserrat_16"_s,
                           u"&lv_font_montserrat_30"_s, u"&lv_font_montserrat_18"_s }));
    QCOMPARE(spanValues(r.code, uR"re(lv_style_set_text_letter_space\(span_style, (-?\d+)\);)re"_s),
             QStringList({ u"3"_s, u"2"_s, u"3"_s, u"2"_s }));

    const QStringList omitted = reported(r.e, u"文字列中に 別フォント"_s);
    QVERIFY2(!omitted.contains(u"mixed run styles"_s), qPrintable(omitted.join(u", "_s)));
    QVERIFY2(omitted.contains(u"font family KozGoPr6N-Regular"_s), qPrintable(omitted.join(u", "_s)));
}

// Runs of one style are one label, and the header needs no span option
void tst_LvglTextSpans::singleStyleStaysLabel()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const Result r = exportFile(QStringLiteral(PSD_ZOO_DIR) + u"/text/single_text_layer.psd"_s, tmp.path());
    QVERIFY2(r.e.ok, qPrintable(r.e.error));
    QCOMPARE(r.code.count(u"lv_spangroup_create("_s), 0);
    QVERIFY(r.code.count(u"lv_label_create("_s) >= 1);
    QVERIFY(!r.header.contains(u"LV_USE_SPAN"_s));
}

QTEST_MAIN(tst_LvglTextSpans)
#include "tst_psdexporter_lvgl_text_spans.moc"
