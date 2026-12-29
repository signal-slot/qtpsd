// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Font and screen size of the LVGL export of the psd-zoo canvas files whose
// only text is set in a font LVGL does not ship (Roboto at 48 px and more).
// The export must:
//   - declare a screen of the document's size,
//   - keep the text a native lv_label (owner, 2026-12-23: never an image of
//     the text), drawn with the nearest built-in Montserrat, and
//   - report what the label leaves out: the font family, and the size when
//     it is above the largest built-in Montserrat (48 px).
// A lower similarity score from the Montserrat stand-in is correct.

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
    QString type; // lv_obj, lv_image, lv_label, ...
    int x = 0, y = 0;
    int width = 0, height = 0;
    QString src; // path below the export directory
};

// Direct children of the root object, in creation (= paint) order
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
            if (m.captured(1) == "root"_L1)
                continue;
            byVar.insert(m.captured(1), objs.size());
            Obj o;
            o.type = m.captured(2);
            objs.append(o);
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

const QPsdTextLayerItem *findText(const QPsdExporterTreeItemModel &model, const QModelIndex &parent)
{
    for (int i = 0; i < model.rowCount(parent); ++i) {
        const QModelIndex index = model.index(i, 0, parent);
        if (const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(index)))
            return text;
        if (const auto *text = findText(model, index))
            return text;
    }
    return nullptr;
}

} // namespace

class tst_PsdExporterLvglCanvasFont : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void canvasFont_data();
    void canvasFont();

private:
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + rel); }
};

void tst_PsdExporterLvglCanvasFont::initTestCase()
{
    // The expectations are those of the built-in Montserrat fonts, whatever
    // font files the host has for TinyTTF
    qputenv("QTPSD_LVGL_TTF_FONTS", "0");
    if (zoo("canvas/portrait.psd"_L1).isEmpty())
        QSKIP("psd-zoo submodule is not available");
    QVERIFY(QPsdExporterPlugin::plugin("LVGL"));
}

void tst_PsdExporterLvglCanvasFont::canvasFont_data()
{
    QTest::addColumn<QString>("psd");
    QTest::newRow("canvas/portrait") << u"canvas/portrait.psd"_s;
    QTest::newRow("canvas/landscape") << u"canvas/landscape.psd"_s;
    QTest::newRow("canvas/large") << u"canvas/large.psd"_s;
}

void tst_PsdExporterLvglCanvasFont::canvasFont()
{
    QFETCH(QString, psd);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(zoo(psd));
    const QImage truth = guiModel.mergedImage().convertToFormat(QImage::Format_ARGB32);
    QVERIFY2(!truth.isNull(), "the file has no Image Data");
    QCOMPARE(truth.size(), model.size());

    // The premise: one text layer in a font LVGL has no built-in match for
    const QPsdTextLayerItem *text = findText(model, {});
    QVERIFY(text);
    QVERIFY(!text->runs().isEmpty());
    const QFont font = text->runs().first().font;
    qInfo().noquote() << psd << "text font" << font.family() << font.pointSizeF()
                      << "rect" << text->rect();
    QVERIFY(font.family().compare("Montserrat"_L1, Qt::CaseInsensitive) != 0);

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

    // Screen of the document's size
    QVERIFY2(code.contains(u"main_screen_width = %1;"_s.arg(model.size().width())), "screen width");
    QVERIFY2(code.contains(u"main_screen_height = %1;"_s.arg(model.size().height())), "screen height");
    QVERIFY2(code.contains(u"lv_obj_set_size(root, %1, %2)"_s.arg(model.size().width()).arg(model.size().height())),
             "root size");

    // One label with a built-in Montserrat; no image of the text
    QCOMPARE(code.count("lv_label_create("_L1), 1);
    static const QRegularExpression anyFont(uR"(lv_font_montserrat_(\d+))"_s);
    bool hasFont = false;
    for (auto it = anyFont.globalMatch(code); it.hasNext();) {
        const int size = it.next().captured(1).toInt();
        QVERIFY2(size >= 8 && size <= 48 && size % 2 == 0, qPrintable(QString::number(size)));
        hasFont = true;
    }
    QVERIFY(hasFont);
    const QList<Obj> objs = parseC(code);
    for (const Obj &o : objs) {
        if (o.type == "lv_image"_L1)
            QVERIFY2(QRect(o.x, o.y, o.width, o.height) != text->rect(), qPrintable(o.src));
    }
    QVERIFY(!code.contains("_baked"_L1));

    // The font is reported, and so is a size LVGL does not ship
    QStringList reported;
    for (const auto &u : QPsdExporterPlugin::plugin("LVGL")->unsupportedAttributes()) {
        QCOMPARE(u.layerName, text->name());
        reported << u.attribute;
    }
    bool family = false;
    bool size = false;
    for (const QString &r : std::as_const(reported)) {
        family |= r.startsWith("font family "_L1);
        size |= r.startsWith("font size "_L1);
    }
    QVERIFY2(family, qPrintable(reported.join(u", "_s)));
    if (font.pointSizeF() > 48)
        QVERIFY2(size, qPrintable(reported.join(u", "_s)));
}

QTEST_MAIN(tst_PsdExporterLvglCanvasFont)
#include "tst_psdexporter_lvgl_canvas_font.moc"
