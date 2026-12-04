// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>

#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/QPsdFolderLayerItem>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

using namespace Qt::StringLiterals;

class tst_FolderRender : public QObject
{
    Q_OBJECT
private slots:
    void groupRasterMask();
    void groupRasterMaskScaled();

private:
    QImage render(const QString &path, qreal scale, QImage *merged = nullptr);
};

static QString maskedGroupFile()
{
    return QFINDTESTDATA("../../3rdparty/psd-tools/tests/psd_files/masks3.psd");
}

QImage tst_FolderRender::render(const QString &path, qreal scale, QImage *merged)
{
    QPsdParser parser;
    parser.load(path);
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    if (merged)
        *merged = model.mergedImage();

    QPsdView view;
    const QSize canvas = model.size();
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvas.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvas);
    view.setModel(&model);

    QImage out(canvas * scale, QImage::Format_ARGB32);
    out.fill(Qt::transparent);
    QPainter painter(&out);
    view.render(&painter);
    return out;
}

// masks3.psd: a group whose raster mask carves "MASK" out of its content.
// The mask belongs to the group, so QPsdView must apply it to the composited
// group; without it the lettering is missing.
static void checkAgainstMerged(const QImage &rendered, const QImage &merged, int scale)
{
    const QImage ref = merged.convertToFormat(QImage::Format_ARGB32);
    qint64 total = 0;
    for (int y = 13; y < 21; ++y) {
        for (int x = 2; x < 29; ++x) {
            const QRgb a = rendered.pixel(x * scale, y * scale);
            const QRgb b = ref.pixel(x, y);
            total += qAbs(qGray(a) - qGray(b));
        }
    }
    const double mean = double(total) / (27 * 8);
    QVERIFY2(mean < 10, qPrintable(u"mean gray difference inside the group mask: %1"_s.arg(mean)));
}

void tst_FolderRender::groupRasterMask()
{
    const QString path = maskedGroupFile();
    if (path.isEmpty())
        QSKIP("psd-tools submodule is not checked out");
    QImage merged;
    const QImage rendered = render(path, 1.0, &merged);
    QVERIFY(!rendered.isNull());
    QVERIFY(!merged.isNull());
    checkAgainstMerged(rendered, merged, 1);
}

void tst_FolderRender::groupRasterMaskScaled()
{
    const QString path = maskedGroupFile();
    if (path.isEmpty())
        QSKIP("psd-tools submodule is not checked out");
    QImage merged;
    const QImage rendered = render(path, 2.0, &merged);
    QVERIFY(!rendered.isNull());
    checkAgainstMerged(rendered, merged, 2);
}

QTEST_MAIN(tst_FolderRender)
#include "tst_folderrender.moc"
