// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/qpsdlayerandmaskinformation.h>
#include <QtPsdCore/qpsdlayerinfo.h>
#include <QtPsdCore/qpsdlayerrecord.h>
#include <QtPsdGui/QPsdTextLayerItem>

using namespace Qt::StringLiterals;

// Text transform: the rotation is exposed and the run sizes use the
// rotation-free scale of the transform.
class tst_TextTransform : public QObject
{
    Q_OBJECT
private slots:
    void rotated();
    void unrotated();
    void setTransform();
    void sizes_data();
    void sizes();
};

static QList<QPsdTextLayerItem *> load(const QString &name, QPsdParser &parser)
{
    const QString dir = QFINDTESTDATA("../../3rdparty/psd-zoo/text");
    QList<QPsdTextLayerItem *> ret;
    const QString path = QDir(dir).filePath(name + u".psd"_s);
    if (dir.isEmpty() || !QFileInfo::exists(path))
        return ret;
    parser.load(path);
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    for (int i = 0; i < records.size(); ++i) {
        if (!records.at(i).additionalLayerInformation().contains("TySh"))
            continue;
        ret.append(new QPsdTextLayerItem(records.at(i)));
    }
    return ret;
}

void tst_TextTransform::rotated()
{
    QPsdParser parser;
    const auto layers = load(u"rotated"_s, parser);
    if (layers.isEmpty())
        QSKIP("rotated.psd not available");
    const auto *layer = layers.first();
    QVERIFY(qAbs(layer->rotationAngle() - 45.0) < 0.5);
    QVERIFY(qAbs(layer->transform().m11() - 0.7071) < 0.001);
    const auto runs = layer->runs();
    QVERIFY(!runs.isEmpty());
    for (const auto &run : runs)
        QVERIFY2(qAbs(run.font.pointSizeF() - 30.0) < 0.1, qPrintable(QString::number(run.font.pointSizeF())));
    qDeleteAll(layers);
}

void tst_TextTransform::setTransform()
{
    QPsdTextLayerItem item;
    QTransform t;
    t.translate(120.0, 45.0);
    t.rotate(38.0);
    item.setTransform(t);
    QCOMPARE(item.transform(), t);
    QVERIFY(qAbs(item.rotationAngle() - 38.0) < 1e-9);
    QCOMPARE(item.textOrigin(), QPointF(120.0, 45.0));
}

void tst_TextTransform::unrotated()
{
    QPsdParser parser;
    const auto layers = load(u"single_text_layer"_s, parser);
    if (layers.isEmpty())
        QSKIP("single_text_layer.psd not available");
    QCOMPARE(layers.first()->rotationAngle(), 0.0);
    QCOMPARE(layers.first()->runs().first().font.pointSizeF(), 24.0);
    qDeleteAll(layers);
}

void tst_TextTransform::sizes_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<qreal>("size");
        QTest::newRow("align_center") << u"align_center"_s << 24.0;
    QTest::newRow("align_justify") << u"align_justify"_s << 14.0;
    QTest::newRow("align_left") << u"align_left"_s << 24.0;
    QTest::newRow("align_right") << u"align_right"_s << 24.0;
    QTest::newRow("all_caps") << u"all_caps"_s << 36.0;
    QTest::newRow("anti_alias_crisp") << u"anti_alias_crisp"_s << 36.0;
    QTest::newRow("anti_alias_none") << u"anti_alias_none"_s << 36.0;
    QTest::newRow("anti_alias_sharp") << u"anti_alias_sharp"_s << 36.0;
    QTest::newRow("anti_alias_smooth") << u"anti_alias_smooth"_s << 36.0;
    QTest::newRow("anti_alias_strong") << u"anti_alias_strong"_s << 36.0;
    QTest::newRow("baseline_shift") << u"baseline_shift"_s << 36.0;
    QTest::newRow("bold") << u"bold"_s << 36.0;
    QTest::newRow("drop_shadow") << u"drop_shadow"_s << 36.0;
    QTest::newRow("emoji") << u"emoji"_s << 36.0;
    QTest::newRow("faux_bold") << u"faux_bold"_s << 30.0;
    QTest::newRow("faux_italic") << u"faux_italic"_s << 30.0;
    QTest::newRow("horizontal_scale") << u"horizontal_scale"_s << 36.0;
    QTest::newRow("hyphenation") << u"hyphenation"_s << 14.0;
    QTest::newRow("indent_lr") << u"indent_lr"_s << 12.0;
    QTest::newRow("italic") << u"italic"_s << 36.0;
    QTest::newRow("justify_all") << u"justify_all"_s << 14.0;
    QTest::newRow("large_font") << u"large_font"_s << 72.0;
    QTest::newRow("leading") << u"leading"_s << 24.0;
    QTest::newRow("long_content") << u"long_content"_s << 12.0;
    QTest::newRow("mixed_fonts") << u"mixed_fonts"_s << 24.0;
    QTest::newRow("mixed_styles") << u"mixed_styles"_s << 24.0;
    QTest::newRow("multiline") << u"multiline"_s << 24.0;
    QTest::newRow("multiple_text_layers") << u"multiple_text_layers"_s << 24.0;
    QTest::newRow("nobreak") << u"nobreak"_s << 14.0;
    QTest::newRow("paragraph_box") << u"paragraph_box"_s << 16.0;
    QTest::newRow("paragraph_indent") << u"paragraph_indent"_s << 14.0;
    QTest::newRow("paragraph_spacing") << u"paragraph_spacing"_s << 14.0;
    QTest::newRow("positioned") << u"positioned"_s << 24.0;
    QTest::newRow("single_text_layer") << u"single_text_layer"_s << 24.0;
    QTest::newRow("small_caps") << u"small_caps"_s << 36.0;
    QTest::newRow("small_font") << u"small_font"_s << 8.0;
    QTest::newRow("strikethrough") << u"strikethrough"_s << 30.0;
    QTest::newRow("tracking") << u"tracking"_s << 36.0;
    QTest::newRow("underline") << u"underline"_s << 36.0;
    QTest::newRow("vertical_scale") << u"vertical_scale"_s << 36.0;
    QTest::newRow("white_on_black") << u"white_on_black"_s << 36.0;
    QTest::newRow("with_color") << u"with_color"_s << 24.0;
    QTest::newRow("with_effect") << u"with_effect"_s << 48.0;
}

void tst_TextTransform::sizes()
{
    QFETCH(QString, name);
    QFETCH(qreal, size);
    QPsdParser parser;
    const auto layers = load(name, parser);
    if (layers.isEmpty())
        QSKIP("file not available");
    QCOMPARE(layers.first()->rotationAngle(), 0.0);
    QVERIFY(!layers.first()->runs().isEmpty());
    QVERIFY2(qAbs(layers.first()->runs().first().font.pointSizeF() - size) < 0.01,
             qPrintable(QString::number(layers.first()->runs().first().font.pointSizeF())));
    qDeleteAll(layers);
}

QTEST_MAIN(tst_TextTransform)
#include "tst_texttransform.moc"
