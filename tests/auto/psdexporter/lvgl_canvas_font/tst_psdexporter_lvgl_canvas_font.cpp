// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Font and screen size of the LVGL export of the psd-zoo canvas files whose
// only text is set in a font LVGL does not ship (Roboto at 48 px and more).
// Exporting that text as an lv_label replaced the font with
// lv_font_montserrat_48 and cost these files 30 to 50 points against the
// Photoshop-merged Image Data. The export must instead:
//   - declare a screen of the document's size,
//   - keep the text out of lv_label (no Montserrat stand-in), and
//   - reproduce the Image Data over the whole screen when its objects are
//     composed the way LVGL draws them (sRGB source-over, in creation order).
// The Image Data inside each file is the only ground truth used here.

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

struct Score {
    qreal within = 0; // fraction of the pixels within the tolerance
    int maxDiff = 0;  // largest channel difference, in levels
};

Score compare(const QImage &a, const QImage &b, const QRect &area, int tolerance)
{
    Score s;
    qint64 good = 0;
    for (int y = area.top(); y <= area.bottom(); ++y) {
        const QRgb *l1 = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const QRgb *l2 = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        for (int x = area.left(); x <= area.right(); ++x) {
            const int d = qMax(qAbs(qRed(l1[x]) - qRed(l2[x])),
                               qMax(qAbs(qGreen(l1[x]) - qGreen(l2[x])), qAbs(qBlue(l1[x]) - qBlue(l2[x]))));
            s.maxDiff = qMax(s.maxDiff, d);
            if (d <= tolerance)
                ++good;
        }
    }
    s.within = qreal(good) / qMax<qint64>(1, qint64(area.width()) * area.height());
    return s;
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
    const QString code = QString::fromUtf8(file.readAll());

    // Screen of the document's size
    QVERIFY2(code.contains(u"main_screen_width = %1;"_s.arg(model.size().width())), "screen width");
    QVERIFY2(code.contains(u"main_screen_height = %1;"_s.arg(model.size().height())), "screen height");
    QVERIFY2(code.contains(u"lv_obj_set_size(root, %1, %2)"_s.arg(model.size().width()).arg(model.size().height())),
             "root size");

    // No label and no Montserrat stand-in for the document's font
    QVERIFY2(!code.contains("lv_label_create"_L1), "the text must not become an lv_label");
    QVERIFY2(!code.contains("lv_font_montserrat"_L1), "no Montserrat font may stand in for the text");

    // The text is an lv_image at its layer's rect
    const QList<Obj> objs = parseC(code);
    bool textImage = false;
    for (const Obj &o : objs)
        textImage = textImage || (o.type == "lv_image"_L1 && QRect(o.x, o.y, o.width, o.height) == text->rect());
    QVERIFY2(textImage, "the text must become an lv_image at the layer's rect");

    // Compose the screen as LVGL draws these exports (only lv_image objects
    // here) and compare it with the Image Data
    QImage screen(model.size(), QImage::Format_ARGB32_Premultiplied);
    screen.fill(Qt::transparent);
    {
        QPainter p(&screen);
        for (const Obj &o : objs) {
            QVERIFY2(o.type == "lv_image"_L1, qPrintable(u"unexpected object "_s + o.type));
            const QImage img(dir.filePath(o.src));
            QVERIFY2(!img.isNull(), qPrintable(o.src));
            QCOMPARE(img.size(), QSize(o.width, o.height));
            p.drawImage(QPoint(o.x, o.y), img);
        }
    }
    const QImage composed = screen.convertToFormat(QImage::Format_ARGB32);

    // Measured: both comparisons are pixel identical (0 levels) on all three
    // files. 2 levels leave room for the per-pixel text gamma remap; a
    // Montserrat label scored 46 to 63% on these files in the psd-zoo report.
    constexpr int Tolerance = 2;
    const Score whole = compare(composed, truth, truth.rect(), Tolerance);
    const Score inText = compare(composed, truth, text->rect().intersected(truth.rect()), Tolerance);
    qInfo().noquote() << psd << u"within %1 levels: screen %2 (max %3), text rect %4 (max %5)"_s
                                     .arg(Tolerance).arg(whole.within, 0, 'f', 4).arg(whole.maxDiff)
                                     .arg(inText.within, 0, 'f', 4).arg(inText.maxDiff);
    QVERIFY2(whole.within >= 1.0, qPrintable(QString::number(whole.within)));
    QVERIFY2(inText.maxDiff <= Tolerance, qPrintable(QString::number(inText.maxDiff)));
}

QTEST_MAIN(tst_PsdExporterLvglCanvasFont)
#include "tst_psdexporter_lvgl_canvas_font.moc"
