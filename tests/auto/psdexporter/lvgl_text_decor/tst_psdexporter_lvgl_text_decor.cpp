// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Underlined and tracked text in the LVGL exporter. lv_label has an
// underline decoration and a letter space, so such text is a native label
// with LV_TEXT_DECOR_UNDERLINE and lv_obj_set_style_text_letter_space, not
// an image of the text layer (owner, 2026-12-23: no raster fallbacks). The
// decoration and the tracking are not reported; LVGL draws them with its own
// underline position and thickness, and with Montserrat instead of the PSD
// font, which is reported.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>

#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

namespace {

struct Obj {
    QString type; // lv_obj, lv_image, lv_label or lv_button
    int x = 0, y = 0;
    int width = 0, height = 0;
    QString src; // path below the export directory
};

// Objects of the generated C code, in creation (= paint) order
QList<Obj> parseC(const QString &code)
{
    QList<Obj> objs;
    QHash<QString, qsizetype> byVar;
    static const QRegularExpression create(R"(lv_obj_t \* (\w+) = (lv_\w+)_create\()");
    static const QRegularExpression pos(R"(lv_obj_set_pos\((\w+), (-?\d+), (-?\d+)\))");
    static const QRegularExpression size(R"(lv_obj_set_size\((\w+), (\d+), (\d+)\))");
    static const QRegularExpression src("lv_image_set_src\\((\\w+), \"A:([^\"]+)\"\\)");
    for (const QString &line : code.split(u'\n')) {
        const QString t = line.trimmed();
        if (const auto m = create.match(t); m.hasMatch()) {
            byVar.insert(m.captured(1), objs.size());
            objs.append(Obj { m.captured(2) });
            continue;
        }
        auto obj = [&](const QRegularExpressionMatch &m) -> Obj * {
            const auto it = byVar.constFind(m.captured(1));
            return it == byVar.constEnd() ? nullptr : &objs[*it];
        };
        if (const auto m = pos.match(t); m.hasMatch()) {
            if (Obj *o = obj(m)) { o->x = m.captured(2).toInt(); o->y = m.captured(3).toInt(); }
        } else if (const auto m = size.match(t); m.hasMatch()) {
            if (Obj *o = obj(m)) { o->width = m.captured(2).toInt(); o->height = m.captured(3).toInt(); }
        } else if (const auto m = src.match(t); m.hasMatch()) {
            if (Obj *o = obj(m)) o->src = m.captured(2);
        }
    }
    return objs;
}

const QPsdTextLayerItem *findText(const QPsdExporterTreeItemModel &model, const QModelIndex &parent, int *count)
{
    const QPsdTextLayerItem *found = nullptr;
    for (int i = 0; i < model.rowCount(parent); ++i) {
        const QModelIndex index = model.index(i, 0, parent);
        if (const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(index))) {
            ++*count;
            found = text;
        }
        if (const auto *child = findText(model, index, count))
            found = child;
    }
    return found;
}

// Tracking set on the run's font
bool tracked(const QFont &f)
{
    const qreal ls = f.letterSpacing();
    return f.letterSpacingType() == QFont::AbsoluteSpacing
        ? qAbs(ls) > 0.01
        : (ls > 0.01 && qAbs(ls - 100.0) > 0.01);
}

} // namespace

class tst_PsdExporterLvglTextDecor : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void decor_data();
    void decor();

private:
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + rel); }
};

void tst_PsdExporterLvglTextDecor::initTestCase()
{
    // The expectations are those of the built-in Montserrat fonts, whatever
    // font files the host has for TinyTTF
    qputenv("QTPSD_LVGL_TTF_FONTS", "0");
    if (zoo("text/underline.psd"_L1).isEmpty() || zoo("text/tracking.psd"_L1).isEmpty())
        QSKIP("psd-zoo submodule is not available");
    QVERIFY(QPsdExporterPlugin::plugin("LVGL"));
}

void tst_PsdExporterLvglTextDecor::decor_data()
{
    QTest::addColumn<QString>("psd");
    QTest::addColumn<bool>("underline");
    QTest::newRow("text/underline") << u"text/underline.psd"_s << true;
    QTest::newRow("text/tracking") << u"text/tracking.psd"_s << false;
}

void tst_PsdExporterLvglTextDecor::decor()
{
    QFETCH(QString, psd);
    QFETCH(bool, underline);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(psd));
    const QImage truth = guiModel.mergedImage().convertToFormat(QImage::Format_ARGB32);
    QVERIFY2(!truth.isNull(), "the file has no Image Data");
    QCOMPARE(truth.size(), model.size());

    int textCount = 0;
    const QPsdTextLayerItem *text = findText(model, {}, &textCount);
    QCOMPARE(textCount, 1);
    QVERIFY(text);
    QVERIFY(!text->image().isNull());
    const QRect textRect = text->rect();

    // The file exercises what it is named after
    bool hasDecor = false;
    for (const auto &run : text->runs())
        hasDecor = hasDecor || (underline ? run.underline : tracked(run.font));
    QVERIFY2(hasDecor, underline ? "no underlined run" : "no tracked run");

    QTemporaryDir tmp;
    tmp.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    QVERIFY(tmp.isValid());
    const QDir dir(tmp.path());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(QPsdExporterPlugin::plugin("LVGL")->exportTo(&model, dir.absolutePath(), config));
    QFile file(dir.filePath(u"main_screen.c"_s));
    QVERIFY(file.open(QFile::ReadOnly));
    const QString code = QString::fromUtf8(file.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));

    // A label with LVGL's own decoration or letter spacing; no image of the text
    QCOMPARE(code.count("lv_label_create("_L1), 1);
    if (underline)
        QVERIFY(code.contains("lv_obj_set_style_text_decor("_L1) && code.contains("LV_TEXT_DECOR_UNDERLINE"_L1));
    else
        QVERIFY(code.contains("lv_obj_set_style_text_letter_space("_L1));
    const QList<Obj> objs = parseC(code);
    for (const Obj &o : objs) {
        if (o.type == "lv_image"_L1)
            QVERIFY2(QRect(o.x, o.y, o.width, o.height) != textRect, qPrintable(o.src));
    }
    QVERIFY(!code.contains("_baked"_L1));

    // Decoration and tracking are drawn; the font is left out and reported
    bool font = false;
    for (const auto &u : QPsdExporterPlugin::plugin("LVGL")->unsupportedAttributes()) {
        QCOMPARE(u.layerName, text->name());
        QVERIFY2(u.attribute != "underline"_L1 && u.attribute != "tracking"_L1, qPrintable(u.attribute));
        font |= u.attribute.startsWith("font family "_L1);
    }
    QVERIFY(font);
}

QTEST_MAIN(tst_PsdExporterLvglTextDecor)
#include "tst_psdexporter_lvgl_text_decor.moc"
