// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativereport.h"

#include <QtCore/QDir>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Text approximations the React Native exporter cannot draw are reported
// through reportUnsupported() as layer name + attribute (outputText in
// src/plugins/psdexporter/reactnative/reactnative.cpp): mixed paragraph
// alignment, mixed leading, fractional widths, system layout, justification
// spacing and type on a path. The report is asserted on the psd-zoo text
// files that carry the value, and no such line on the ones that do not.
class tst_ReactNativeReportText : public QObject
{
    Q_OBJECT
private slots:
    void report_data();
    void report();
};

static const QStringList &textAttributes()
{
    static const QStringList list = {
        u"mixed paragraph alignment"_s, u"mixed leading"_s, u"fractional widths"_s,
        u"system layout"_s, u"justification spacing"_s, u"type on a path"_s,
    };
    return list;
}

static QStringList exportReport(const QString &file)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(QStringLiteral(PSD_ZOO_DIR) + u'/' + file);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QTemporaryDir out;
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    if (!out.isValid() || !plugin || !plugin->exportTo(&model, out.path(), config))
        return { u"EXPORT FAILED"_s };
    const QString reported = ReactNativeReport::reported(plugin);
    QStringList lines;
    for (const QString &line : reported.split(u'\n', Qt::SkipEmptyParts)) {
        for (const QString &attribute : textAttributes()) {
            if (line.endsWith(u": "_s + attribute))
                lines.append(line);
        }
    }
    return lines;
}

static bool available()
{
    return QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR) + u"/text/align_left.psd"_s)
        && QPsdExporterPlugin::keys().contains("ReactNative");
}

void tst_ReactNativeReportText::report_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QStringList>("lines");
    // No psd-zoo file carries one of these values (checked over text/ and
    // text_warp/: one paragraph alignment, one leading, fractional widths
    // on, system layout off, default justification limit, no text path), so
    // every row expects no line; a file that gains a value needs its line here.
    QTest::newRow("text/align_center") << u"text/align_center.psd"_s << QStringList();
    QTest::newRow("text/align_justify") << u"text/align_justify.psd"_s << QStringList();
    QTest::newRow("text/align_left") << u"text/align_left.psd"_s << QStringList();
    QTest::newRow("text/align_right") << u"text/align_right.psd"_s << QStringList();
    QTest::newRow("text/all_caps") << u"text/all_caps.psd"_s << QStringList();
    QTest::newRow("text/anti_alias_crisp") << u"text/anti_alias_crisp.psd"_s << QStringList();
    QTest::newRow("text/anti_alias_none") << u"text/anti_alias_none.psd"_s << QStringList();
    QTest::newRow("text/anti_alias_sharp") << u"text/anti_alias_sharp.psd"_s << QStringList();
    QTest::newRow("text/anti_alias_smooth") << u"text/anti_alias_smooth.psd"_s << QStringList();
    QTest::newRow("text/anti_alias_strong") << u"text/anti_alias_strong.psd"_s << QStringList();
    QTest::newRow("text/baseline_shift") << u"text/baseline_shift.psd"_s << QStringList();
    QTest::newRow("text/bold") << u"text/bold.psd"_s << QStringList();
    QTest::newRow("text/drop_shadow") << u"text/drop_shadow.psd"_s << QStringList();
    QTest::newRow("text/emoji") << u"text/emoji.psd"_s << QStringList();
    QTest::newRow("text/faux_bold") << u"text/faux_bold.psd"_s << QStringList();
    QTest::newRow("text/faux_italic") << u"text/faux_italic.psd"_s << QStringList();
    QTest::newRow("text/horizontal_scale") << u"text/horizontal_scale.psd"_s << QStringList();
    QTest::newRow("text/hyphenation") << u"text/hyphenation.psd"_s << QStringList();
    QTest::newRow("text/indent_lr") << u"text/indent_lr.psd"_s << QStringList();
    QTest::newRow("text/italic") << u"text/italic.psd"_s << QStringList();
    QTest::newRow("text/justify_all") << u"text/justify_all.psd"_s << QStringList();
    QTest::newRow("text/large_font") << u"text/large_font.psd"_s << QStringList();
    QTest::newRow("text/leading") << u"text/leading.psd"_s << QStringList();
    QTest::newRow("text/list_alpha_lower") << u"text/list_alpha_lower.psd"_s << QStringList();
    QTest::newRow("text/list_alpha_upper") << u"text/list_alpha_upper.psd"_s << QStringList();
    QTest::newRow("text/list_bullet") << u"text/list_bullet.psd"_s << QStringList();
    QTest::newRow("text/list_bullet_bold_font") << u"text/list_bullet_bold_font.psd"_s << QStringList();
    QTest::newRow("text/list_bullet_centered") << u"text/list_bullet_centered.psd"_s << QStringList();
    QTest::newRow("text/list_bullet_colored") << u"text/list_bullet_colored.psd"_s << QStringList();
    QTest::newRow("text/list_bullet_paragraph_box") << u"text/list_bullet_paragraph_box.psd"_s << QStringList();
    QTest::newRow("text/list_bullet_three_tiers") << u"text/list_bullet_three_tiers.psd"_s << QStringList();
    QTest::newRow("text/list_bullet_with_effect") << u"text/list_bullet_with_effect.psd"_s << QStringList();
    QTest::newRow("text/list_mixed_with_plain") << u"text/list_mixed_with_plain.psd"_s << QStringList();
    QTest::newRow("text/list_nested") << u"text/list_nested.psd"_s << QStringList();
    QTest::newRow("text/list_numbered") << u"text/list_numbered.psd"_s << QStringList();
    QTest::newRow("text/list_numbered_long") << u"text/list_numbered_long.psd"_s << QStringList();
    QTest::newRow("text/list_numbered_mixed_fonts") << u"text/list_numbered_mixed_fonts.psd"_s << QStringList();
    QTest::newRow("text/list_numbered_nested_alpha") << u"text/list_numbered_nested_alpha.psd"_s << QStringList();
    QTest::newRow("text/list_numbered_paragraph_box") << u"text/list_numbered_paragraph_box.psd"_s << QStringList();
    QTest::newRow("text/list_numbered_zero_prefix") << u"text/list_numbered_zero_prefix.psd"_s << QStringList();
    QTest::newRow("text/list_roman_lower") << u"text/list_roman_lower.psd"_s << QStringList();
    QTest::newRow("text/list_roman_upper") << u"text/list_roman_upper.psd"_s << QStringList();
    QTest::newRow("text/list_two_layers") << u"text/list_two_layers.psd"_s << QStringList();
    QTest::newRow("text/long_content") << u"text/long_content.psd"_s << QStringList();
    QTest::newRow("text/mixed_fonts") << u"text/mixed_fonts.psd"_s << QStringList();
    QTest::newRow("text/mixed_styles") << u"text/mixed_styles.psd"_s << QStringList();
    QTest::newRow("text/multiline") << u"text/multiline.psd"_s << QStringList();
    QTest::newRow("text/multiple_text_layers") << u"text/multiple_text_layers.psd"_s << QStringList();
    QTest::newRow("text/nobreak") << u"text/nobreak.psd"_s << QStringList();
    QTest::newRow("text/on_shape") << u"text/on_shape.psd"_s << QStringList();
    QTest::newRow("text/paragraph_box") << u"text/paragraph_box.psd"_s << QStringList();
    QTest::newRow("text/paragraph_indent") << u"text/paragraph_indent.psd"_s << QStringList();
    QTest::newRow("text/paragraph_spacing") << u"text/paragraph_spacing.psd"_s << QStringList();
    QTest::newRow("text/positioned") << u"text/positioned.psd"_s << QStringList();
    QTest::newRow("text/rasterized") << u"text/rasterized.psd"_s << QStringList();
    QTest::newRow("text/rotated") << u"text/rotated.psd"_s << QStringList();
    QTest::newRow("text/single_text_layer") << u"text/single_text_layer.psd"_s << QStringList();
    QTest::newRow("text/small_caps") << u"text/small_caps.psd"_s << QStringList();
    QTest::newRow("text/small_font") << u"text/small_font.psd"_s << QStringList();
    QTest::newRow("text/strikethrough") << u"text/strikethrough.psd"_s << QStringList();
    QTest::newRow("text/tracking") << u"text/tracking.psd"_s << QStringList();
    QTest::newRow("text/underline") << u"text/underline.psd"_s << QStringList();
    QTest::newRow("text/vertical") << u"text/vertical.psd"_s << QStringList();
    QTest::newRow("text/vertical_scale") << u"text/vertical_scale.psd"_s << QStringList();
    QTest::newRow("text/white_on_black") << u"text/white_on_black.psd"_s << QStringList();
    QTest::newRow("text/with_color") << u"text/with_color.psd"_s << QStringList();
    QTest::newRow("text/with_effect") << u"text/with_effect.psd"_s << QStringList();
    QTest::newRow("text_warp/arc") << u"text_warp/arc.psd"_s << QStringList();
    QTest::newRow("text_warp/arclower") << u"text_warp/arclower.psd"_s << QStringList();
    QTest::newRow("text_warp/arcupper") << u"text_warp/arcupper.psd"_s << QStringList();
    QTest::newRow("text_warp/bulge") << u"text_warp/bulge.psd"_s << QStringList();
    QTest::newRow("text_warp/fish") << u"text_warp/fish.psd"_s << QStringList();
    QTest::newRow("text_warp/fisheye") << u"text_warp/fisheye.psd"_s << QStringList();
    QTest::newRow("text_warp/flag") << u"text_warp/flag.psd"_s << QStringList();
    QTest::newRow("text_warp/hdistort") << u"text_warp/hdistort.psd"_s << QStringList();
    QTest::newRow("text_warp/inflate") << u"text_warp/inflate.psd"_s << QStringList();
    QTest::newRow("text_warp/negative") << u"text_warp/negative.psd"_s << QStringList();
    QTest::newRow("text_warp/rise") << u"text_warp/rise.psd"_s << QStringList();
    QTest::newRow("text_warp/shelllower") << u"text_warp/shelllower.psd"_s << QStringList();
    QTest::newRow("text_warp/shellupper") << u"text_warp/shellupper.psd"_s << QStringList();
    QTest::newRow("text_warp/squeeze") << u"text_warp/squeeze.psd"_s << QStringList();
    QTest::newRow("text_warp/twist") << u"text_warp/twist.psd"_s << QStringList();
    QTest::newRow("text_warp/vdistort") << u"text_warp/vdistort.psd"_s << QStringList();
    QTest::newRow("text_warp/wave") << u"text_warp/wave.psd"_s << QStringList();
}

void tst_ReactNativeReportText::report()
{
    if (!available())
        QSKIP("psd-zoo submodule or the ReactNative exporter is not available");
    QFETCH(QString, file);
    QFETCH(QStringList, lines);
    QCOMPARE(exportReport(file).join(u"; "_s), lines.join(u"; "_s));
}

QTEST_MAIN(tst_ReactNativeReportText)
#include "tst_psdexporter_reactnative_report_text.moc"
