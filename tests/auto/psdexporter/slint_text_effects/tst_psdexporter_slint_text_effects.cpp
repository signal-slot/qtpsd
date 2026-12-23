// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/QtPsdGui>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

using namespace Qt::StringLiterals;

// Text a Slint Text cannot express (list, rotated, ...) is drawn as an Image.
// The text layer's own raster has no layer effects, so a fallback text with
// effects (psd-zoo text/list_bullet_with_effect: a drop shadow) is drawn from
// its region of the Photoshop-merged composite instead, widened by the
// effects' reach. Checks the generated .slint, that the drop shadow is in the
// exported pixels, and that the pixels match the Photoshop-merged Image Data.
class tst_PsdExporterSlintTextEffects : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void listWithEffect();
    void listWithoutEffectUsesLayerRaster();

private:
    struct Exported {
        QString slint;
        QImage canvas; // every exported Image drawn over white
        QList<QPair<QRect, QString>> images;
    };
    bool exportFile(const QString &file, QTemporaryDir *dir, Exported *out);
    QPsdExporterPlugin *plugin = nullptr;
};

static QString zooPath(const QString &file)
{
    return QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + file);
}

static QImage imageData(const QString &file)
{
    QPsdParser parser;
    parser.load(zooPath(file));
    return QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                      parser.colorModeData(), parser.iccProfile())
        .convertToFormat(QImage::Format_ARGB32);
}

static int channelDiff(QRgb a, QRgb b)
{
    return qMax(qAbs(qRed(a) - qRed(b)), qMax(qAbs(qGreen(a) - qGreen(b)), qAbs(qBlue(a) - qBlue(b))));
}

void tst_PsdExporterSlintTextEffects::initTestCase()
{
    if (!QFile::exists(QFINDTESTDATA("../../3rdparty/psd-zoo/text/list_bullet_with_effect.psd"_L1)))
        QSKIP("psd-zoo submodule is not checked out");
    plugin = QPsdExporterPlugin::plugin("Slint");
    QVERIFY2(plugin, "Slint exporter plugin not found");
}

bool tst_PsdExporterSlintTextEffects::exportFile(const QString &file, QTemporaryDir *dir, Exported *out)
{
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(zooPath(file));
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    if (!plugin->exportTo(&model, dir->path(), config))
        return false;
    QFile slintFile(dir->filePath(u"MainWindow.slint"_s));
    if (!slintFile.open(QIODevice::ReadOnly | QIODevice::Text))
        return false;
    out->slint = QString::fromUtf8(slintFile.readAll());

    out->canvas = QImage(model.size(), QImage::Format_ARGB32);
    out->canvas.fill(Qt::white);
    QPainter painter(&out->canvas);
    const QRegularExpression imageRe(
        u"Image \\{\\s*height: (-?[0-9.]+)px;[^}]*?source: @image-url\\(\"([^\"]+)\"\\);\\s*"
        "width: (-?[0-9.]+)px;\\s*x: (-?[0-9.]+)px;\\s*y: (-?[0-9.]+)px;"_s);
    for (const auto &m : imageRe.globalMatch(out->slint)) {
        const QImage img(dir->filePath(m.captured(2)));
        if (img.isNull())
            return false;
        const QRect rect(qRound(m.captured(4).toDouble()), qRound(m.captured(5).toDouble()),
                         qRound(m.captured(3).toDouble()), qRound(m.captured(1).toDouble()));
        painter.drawImage(rect, img);
        out->images.append({ rect, m.captured(2) });
    }
    return true;
}

void tst_PsdExporterSlintTextEffects::listWithEffect()
{
    const QString file = u"text/list_bullet_with_effect.psd"_s;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    Exported exported;
    QVERIFY2(exportFile(file, &dir, &exported), qPrintable(file + u": export failed"_s));

    // The list text still takes the raster fallback (no native Text)
    QVERIFY2(!exported.slint.contains(QRegularExpression(u"\\bText \\{"_s)), qPrintable(exported.slint));

    // The text layer and its own raster (what the fallback drew before)
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(zooPath(file));
    const QPsdAbstractLayerItem *textItem = nullptr;
    for (int r = 0; r < model.rowCount(); ++r) {
        const auto *it = model.layerItem(model.index(r, 0));
        if (it && it->type() == QPsdAbstractLayerItem::Text)
            textItem = it;
    }
    QVERIFY(textItem);
    QVERIFY2(!textItem->dropShadow().isEmpty(), "the fixture's text layer should have a drop shadow");
    const QRect textRect = textItem->rect();

    // The text is a baked Image covering its raster and the shadow around it
    QRect bakedRect;
    for (const auto &image : std::as_const(exported.images)) {
        if (image.second.endsWith("_baked.png"_L1))
            bakedRect = image.first;
    }
    QVERIFY2(bakedRect.isValid(), qPrintable(u"no baked text Image in\n"_s + exported.slint));
    QVERIFY2(bakedRect.contains(textRect) && bakedRect != textRect,
             qPrintable(u"baked rect %1,%2 %3x%4 should widen the text rect %5,%6 %7x%8"_s
                        .arg(bakedRect.x()).arg(bakedRect.y()).arg(bakedRect.width()).arg(bakedRect.height())
                        .arg(textRect.x()).arg(textRect.y()).arg(textRect.width()).arg(textRect.height())));

    const QImage truth = imageData(file);
    QVERIFY(!truth.isNull());
    QCOMPARE(truth.size(), exported.canvas.size());

    // The old fallback: the exported background plus the bare layer raster
    QImage noEffect(truth.size(), QImage::Format_ARGB32);
    noEffect.fill(Qt::white);
    {
        QPainter painter(&noEffect);
        for (const auto &image : std::as_const(exported.images)) {
            if (!image.second.endsWith("_baked.png"_L1))
                painter.drawImage(image.first, QImage(dir.filePath(image.second)));
        }
        painter.drawImage(textRect.topLeft(), textItem->image());
    }

    // Effect pixels: where Photoshop's composite differs from the bare text
    // raster over the background. They must be in the export.
    const QRect region = bakedRect.intersected(truth.rect());
    int effectPixels = 0;
    int effectMatched = 0;
    qint64 diff = 0;
    for (int y = region.top(); y <= region.bottom(); ++y) {
        const QRgb *t = reinterpret_cast<const QRgb *>(truth.constScanLine(y));
        const QRgb *e = reinterpret_cast<const QRgb *>(exported.canvas.constScanLine(y));
        const QRgb *n = reinterpret_cast<const QRgb *>(noEffect.constScanLine(y));
        for (int x = region.left(); x <= region.right(); ++x) {
            diff += qAbs(qRed(t[x]) - qRed(e[x])) + qAbs(qGreen(t[x]) - qGreen(e[x]))
                    + qAbs(qBlue(t[x]) - qBlue(e[x]));
            if (channelDiff(t[x], n[x]) > 32) {
                ++effectPixels;
                if (channelDiff(t[x], e[x]) <= 8)
                    ++effectMatched;
            }
        }
    }
    const double mean = double(diff) / (3.0 * region.width() * region.height());
    qDebug() << file << region << "mean abs diff" << mean << "effect pixels" << effectPixels
             << "matched" << effectMatched;
    QVERIFY2(effectPixels >= 200, qPrintable(u"only %1 effect pixels"_s.arg(effectPixels)));
    QVERIFY2(effectMatched >= effectPixels * 0.98,
             qPrintable(u"drop shadow missing: %1 of %2 effect pixels match the Image Data"_s
                        .arg(effectMatched).arg(effectPixels)));
    // The baked region is cut from the merged composite: only PNG round-off
    QVERIFY2(mean < 1.0, qPrintable(u"mean abs difference %1"_s.arg(mean)));
}

// List text without layer effects keeps drawing its own layer raster.
void tst_PsdExporterSlintTextEffects::listWithoutEffectUsesLayerRaster()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    Exported exported;
    QVERIFY(exportFile(u"text/list_bullet.psd"_s, &dir, &exported));
    QVERIFY(!exported.slint.contains(QRegularExpression(u"\\bText \\{"_s)));
    QVERIFY(exported.images.size() >= 2);
    for (const auto &image : std::as_const(exported.images))
        QVERIFY2(!image.second.endsWith("_baked.png"_L1), qPrintable(image.second));
}

QTEST_MAIN(tst_PsdExporterSlintTextEffects)
#include "tst_psdexporter_slint_text_effects.moc"
