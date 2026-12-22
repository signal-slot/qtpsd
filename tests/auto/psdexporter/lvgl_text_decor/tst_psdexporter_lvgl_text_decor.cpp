// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Underlined and tracked text in the LVGL exporter. lv_label has a
// letter_space and an underline decoration, but they do not follow
// Photoshop's tracking units, underline position and thickness, and the
// label could only draw the built-in Montserrat anyway, so such text is
// exported as an lv_image of the text layer's raster (lvglCannotExpressText()
// in lvgl.cpp). This suite checks that decision in the generated C for
// text/underline and text/tracking of psd-zoo, and that the exported images,
// composed the way LVGL draws them, reproduce the Photoshop-merged Image Data
// of the whole canvas, the underline stroke included. The Image Data is the
// only ground truth used here.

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

// Same rule as lvglCannotExpressText(): tracking set on the run's font
bool tracked(const QFont &f)
{
    const qreal ls = f.letterSpacing();
    return f.letterSpacingType() == QFont::AbsoluteSpacing
        ? qAbs(ls) > 0.01
        : (ls > 0.01 && qAbs(ls - 100.0) > 0.01);
}

int channelDiff(QRgb a, QRgb b)
{
    return qMax(qAbs(qRed(a) - qRed(b)), qMax(qAbs(qGreen(a) - qGreen(b)), qAbs(qBlue(a) - qBlue(b))));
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
    const QString code = QString::fromUtf8(file.readAll());

    // The image fallback, not a label with LVGL's own decoration or letter
    // spacing
    QVERIFY2(!code.contains("lv_label_create"_L1), "the text must not become an lv_label");
    QVERIFY(!code.contains("text_decor"_L1));
    QVERIFY(!code.contains("LV_TEXT_DECOR"_L1));
    QVERIFY(!code.contains("letter_space"_L1));
    const QList<Obj> objs = parseC(code);
    const Obj *image = nullptr;
    for (const Obj &o : objs) {
        if (o.type == "lv_image"_L1 && QRect(o.x, o.y, o.width, o.height) == textRect)
            image = &o;
    }
    QVERIFY2(image, "the text must become an lv_image at the layer's rect");
    QVERIFY(image->src.startsWith("images/"_L1));
    const QImage png(dir.filePath(image->src));
    QCOMPARE(png.size(), textRect.size());

    // Compose every lv_image in paint order, as LVGL blends them (sRGB
    // source-over); the other objects of these files draw nothing
    QImage canvas(model.size(), QImage::Format_ARGB32_Premultiplied);
    canvas.fill(Qt::transparent);
    {
        QPainter p(&canvas);
        for (const Obj &o : objs) {
            if (o.type != "lv_image"_L1)
                continue;
            const QImage img(dir.filePath(o.src));
            QVERIFY2(!img.isNull(), qPrintable(o.src));
            p.drawImage(QPoint(o.x, o.y), img);
        }
    }
    const QImage exported = canvas.convertToFormat(QImage::Format_ARGB32);

    // Every pixel of the canvas within 2 levels of the Image Data (measured:
    // 0 on both files). A label instead of the image fails this.
    constexpr int Tolerance = 2;
    int maxDiff = 0;
    QPoint worst;
    for (int y = 0; y < truth.height(); ++y) {
        const QRgb *t = reinterpret_cast<const QRgb *>(truth.constScanLine(y));
        const QRgb *e = reinterpret_cast<const QRgb *>(exported.constScanLine(y));
        for (int x = 0; x < truth.width(); ++x) {
            QVERIFY2(qAlpha(t[x]) == 255, "the Image Data must be opaque");
            const int d = channelDiff(t[x], e[x]);
            if (d > maxDiff) {
                maxDiff = d;
                worst = QPoint(x, y);
            }
        }
    }
    qInfo().noquote() << psd << u"largest difference to the Image Data: %1 levels at %2,%3"_s
                                     .arg(maxDiff).arg(worst.x()).arg(worst.y());
    QVERIFY2(maxDiff <= Tolerance, qPrintable(u"%1 levels at %2,%3"_s.arg(maxDiff).arg(worst.x()).arg(worst.y())));

    if (underline) {
        // The Image Data has the underline: a row in the text's rect that
        // differs from the backdrop over most of the text's width without a
        // gap, which glyph rows never do. The export has the same row.
        const QRgb backdrop = truth.pixel(textRect.left() > 0 ? textRect.left() - 1 : textRect.right() + 1,
                                          textRect.center().y());
        auto longestRun = [&](const QImage &img, int y) {
            int longest = 0, current = 0;
            for (int x = textRect.left(); x <= textRect.right(); ++x) {
                current = channelDiff(img.pixel(x, y), backdrop) > 64 ? current + 1 : 0;
                longest = qMax(longest, current);
            }
            return longest;
        };
        int stroke = -1;
        for (int y = textRect.top(); y <= textRect.bottom() && stroke < 0; ++y) {
            if (longestRun(truth, y) >= textRect.width() * 3 / 4)
                stroke = y;
        }
        QVERIFY2(stroke >= 0, "no underline stroke in the Image Data");
        QVERIFY(longestRun(exported, stroke) >= textRect.width() * 3 / 4);
    }
}

QTEST_MAIN(tst_PsdExporterLvglTextDecor)
#include "tst_psdexporter_lvgl_text_decor.moc"
