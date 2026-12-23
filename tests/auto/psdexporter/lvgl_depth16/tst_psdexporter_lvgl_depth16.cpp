// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// color_mode/depth_16bit_layers failed to render in LVGL because the exporter
// wrote 16-bit-per-channel PNGs, which LVGL's PNG decoder cannot handle.
// Exports the file with the LVGL exporter, checks that every written image is
// an 8-bit PNG, then composites the images the way the generated
// main_screen.c places them and compares the result with the
// Photoshop-merged Image Data. Baked images (images/*_baked.png,
// images/merged.png) are also compared with their own Image Data region.
// Only the psd-zoo file and its Image Data are used.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QHash>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

namespace {

struct Placed {
    QString parent;
    QPoint pos;
    QSize size;
    QString src;
    int opa = 255;
};

// Mean absolute RGB error over the pixels that are opaque in the truth;
// pixels the candidate leaves uncovered (alpha < 255) are counted in
// uncovered.
double meanError(const QImage &truth, const QImage &candidate, const QPoint &offset, qint64 *uncovered)
{
    qint64 sum = 0, n = 0, holes = 0;
    for (int y = 0; y < candidate.height(); ++y) {
        const int ty = y + offset.y();
        if (ty < 0 || ty >= truth.height())
            continue;
        const QRgb *a = reinterpret_cast<const QRgb *>(truth.constScanLine(ty));
        const QRgb *b = reinterpret_cast<const QRgb *>(candidate.constScanLine(y));
        for (int x = 0; x < candidate.width(); ++x) {
            const int tx = x + offset.x();
            if (tx < 0 || tx >= truth.width() || qAlpha(a[tx]) < 255)
                continue;
            if (qAlpha(b[x]) < 255) {
                ++holes;
                continue;
            }
            sum += qAbs(qRed(a[tx]) - qRed(b[x])) + qAbs(qGreen(a[tx]) - qGreen(b[x]))
                 + qAbs(qBlue(a[tx]) - qBlue(b[x]));
            n += 3;
        }
    }
    if (uncovered)
        *uncovered = holes;
    return n > 0 ? double(sum) / double(n) : 1e9;
}

} // namespace

class tst_PsdExporterLvglDepth16 : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void depth16Layers();

private:
    QString zoo(const QString &rel) const { return QFINDTESTDATA("../../3rdparty/psd-zoo/" + rel); }
};

void tst_PsdExporterLvglDepth16::initTestCase()
{
    if (zoo("color_mode/depth_16bit_layers.psd").isEmpty())
        QSKIP("psd-zoo submodule is not available");
    QVERIFY(QPsdExporterPlugin::plugin("LVGL"));
}

void tst_PsdExporterLvglDepth16::depth16Layers()
{
    const QString path = zoo("color_mode/depth_16bit_layers.psd");
    QVERIFY(!path.isEmpty());

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(path);
    const QImage truth = model.guiLayerTreeItemModel()->mergedImage().convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!truth.isNull());

    auto exporter = QPsdExporterPlugin::plugin("LVGL");
    QVERIFY(exporter);
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(exporter->exportTo(&model, tmp.path(), config));

    // Every written image is an 8-bit PNG that decodes.
    const QDir imagesDir(tmp.filePath("images"));
    const auto files = imagesDir.entryInfoList(QDir::Files);
    QVERIFY(!files.isEmpty());
    QHash<QString, QImage> images;
    for (const QFileInfo &fi : files) {
        QFile f(fi.absoluteFilePath());
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray head = f.read(26);
        QVERIFY2(head.size() >= 25 && head.startsWith("\x89PNG\r\n\x1a\n") && head.mid(12, 4) == "IHDR",
                 qPrintable(u"%1 is not a PNG"_s.arg(fi.fileName())));
        // IHDR: 8 signature + 4 length + 4 type + 4 width + 4 height, then the bit depth
        QVERIFY2(static_cast<quint8>(head.at(24)) == 8,
                 qPrintable(u"%1 has %2 bits per channel"_s.arg(fi.fileName()).arg(static_cast<quint8>(head.at(24)))));
        const QImage img(fi.absoluteFilePath());
        QVERIFY2(!img.isNull(), qPrintable(fi.fileName()));
        QVERIFY2(img.depth() <= 32, qPrintable(u"%1 decodes with depth %2"_s.arg(fi.fileName()).arg(img.depth())));
        images.insert(u"images/"_s + fi.fileName(), img.convertToFormat(QImage::Format_ARGB32_Premultiplied));
    }

    // Read the image objects of the generated screen in creation order.
    QFile cfile(tmp.filePath("main_screen.c"));
    QVERIFY(cfile.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString code = QString::fromUtf8(cfile.readAll());
    static const QRegularExpression createRe(uR"re(lv_obj_t \* (\w+) = lv_image_create\((\w+)\);)re"_s);
    static const QRegularExpression posRe(uR"re(lv_obj_set_pos\((\w+), (-?\d+), (-?\d+)\);)re"_s);
    static const QRegularExpression sizeRe(uR"re(lv_obj_set_size\((\w+), (\d+), (\d+)\);)re"_s);
    static const QRegularExpression srcRe(uR"re(lv_image_set_src\((\w+), "A:([^"]+)"\);)re"_s);
    static const QRegularExpression opaRe(uR"re(lv_obj_set_style_(?:image_)?opa(?:_layered)?\((\w+), (\d+), 0\);)re"_s);
    QStringList order;
    QHash<QString, Placed> placed;
    for (const QString &line : code.split(u'\n')) {
        if (auto m = createRe.match(line); m.hasMatch()) {
            order.append(m.captured(1));
            placed[m.captured(1)].parent = m.captured(2);
        } else if (auto m = posRe.match(line); m.hasMatch() && placed.contains(m.captured(1))) {
            placed[m.captured(1)].pos = QPoint(m.captured(2).toInt(), m.captured(3).toInt());
        } else if (auto m = sizeRe.match(line); m.hasMatch() && placed.contains(m.captured(1))) {
            placed[m.captured(1)].size = QSize(m.captured(2).toInt(), m.captured(3).toInt());
        } else if (auto m = srcRe.match(line); m.hasMatch() && placed.contains(m.captured(1))) {
            placed[m.captured(1)].src = m.captured(2);
        } else if (auto m = opaRe.match(line); m.hasMatch() && placed.contains(m.captured(1))) {
            placed[m.captured(1)].opa = m.captured(2).toInt();
        }
    }
    QVERIFY2(!order.isEmpty(), "main_screen.c creates no image");

    // Composite the images as placed and compare with the Image Data.
    QImage composite(truth.size(), QImage::Format_ARGB32_Premultiplied);
    composite.fill(Qt::transparent);
    {
        QPainter p(&composite);
        for (const QString &var : std::as_const(order)) {
            const Placed &o = placed[var];
            QVERIFY2(o.parent == "root"_L1,
                     qPrintable(u"%1 is nested in %2; the expected export is flat"_s.arg(var, o.parent)));
            QVERIFY2(images.contains(o.src), qPrintable(u"%1 was not written"_s.arg(o.src)));
            const QImage &img = images[o.src];
            QVERIFY2(!o.size.isValid() || o.size == img.size(),
                     qPrintable(u"%1 is %2x%3 but placed at %4x%5"_s.arg(o.src).arg(img.width()).arg(img.height())
                                        .arg(o.size.width()).arg(o.size.height())));
            p.setOpacity(o.opa / 255.0);
            p.drawImage(o.pos, img);
        }
    }
    qint64 holes = 0;
    const double compositeError = meanError(truth, composite.convertToFormat(QImage::Format_ARGB32), {}, &holes);
    QVERIFY2(holes == 0, qPrintable(u"%1 opaque Image Data pixels are left uncovered"_s.arg(holes)));
    QVERIFY2(compositeError < 1.0, qPrintable(u"composite mean error %1"_s.arg(compositeError)));

    // Baked images match their own region of the Image Data.
    for (const QString &var : std::as_const(order)) {
        const Placed &o = placed[var];
        if (!o.src.endsWith("_baked.png"_L1) && o.src != "images/merged.png"_L1)
            continue;
        const double e = meanError(truth, images[o.src].convertToFormat(QImage::Format_ARGB32), o.pos, nullptr);
        QVERIFY2(e < 1.0, qPrintable(u"%1 mean error %2"_s.arg(o.src).arg(e)));
    }
}

QTEST_MAIN(tst_PsdExporterLvglDepth16)
#include "tst_psdexporter_lvgl_depth16.moc"
