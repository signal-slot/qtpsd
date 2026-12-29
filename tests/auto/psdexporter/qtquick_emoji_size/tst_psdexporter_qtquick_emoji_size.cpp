// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdCore/QPsdParser>

#include <QtCore/QDir>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtQuick/QQuickView>
#include <QtTest/QtTest>

#include "../../shared/textface.h"

using namespace Qt::Literals::StringLiterals;

// The size of the emoji of text/emoji.psd exported to Qt Quick. Photoshop
// draws them from a colour emoji font (NotoColorEmoji-SVG) at its em, the
// font size over the head table's unitsPerEm; Qt draws a colour bitmap font
// (Noto Color Emoji, CBDT) at the size over the strike's bitmap height, about
// 15% smaller, unless the exporter corrects the pixel size. The expected
// boxes are the ink of each emoji in Photoshop's merged composite (the Image
// Data qtpsd decodes from the Photoshop-authored file).
//
// The emoji stay characters of a Text (no-rasterization policy, owner
// 2026-12-23); this test only measures where Qt Quick draws them.
class tst_QtQuickEmojiSize : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void emojiInkBoxes();

private:
    QString exportEmoji(QTemporaryDir &out) const;
    QImage imageData() const;
    static QImage render(const QString &dir, const QSize &size, QString *skipReason);
    static QList<QRect> glyphBoxes(const QImage &image);

    QString m_psd;
};

void tst_QtQuickEmojiSize::initTestCase()
{
    m_psd = QStringLiteral(PSD_ZOO_DIR "/text/emoji.psd");
    if (!QFileInfo::exists(m_psd))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

QString tst_QtQuickEmojiSize::exportEmoji(QTemporaryDir &out) const
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_psd);

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    const QString to = out.filePath(u"emoji"_s);
    QDir().mkpath(to);
    if (!exporter->exportTo(&model, to, config))
        return {};
    return to;
}

// Photoshop's merged composite (the Image Data) over white
QImage tst_QtQuickEmojiSize::imageData() const
{
    QPsdParser parser;
    parser.load(m_psd);
    const QImage decoded = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                      parser.colorModeData(), parser.iccProfile());
    if (decoded.isNull())
        return {};
    QImage flat(decoded.size(), QImage::Format_ARGB32);
    flat.fill(Qt::white);
    QPainter p(&flat);
    p.drawImage(0, 0, decoded);
    return flat;
}

// The exported QML rendered in process over white at `size`. Null (with
// `skipReason` set) when this environment cannot load or grab QML.
QImage tst_QtQuickEmojiSize::render(const QString &dir, const QSize &size, QString *skipReason)
{
    QQuickView view;
    view.setSource(QUrl::fromLocalFile(dir + "/MainWindow.ui.qml"));
    if (view.status() != QQuickView::Ready) {
        *skipReason = u"QML cannot be loaded in this environment"_s;
        return {};
    }
    view.setColor(Qt::white);
    view.resize(size);
    view.show();
    if (!QTest::qWaitForWindowExposed(&view)) {
        *skipReason = u"The QML window is not exposed in this environment"_s;
        return {};
    }
    const QImage grabbed = view.grabWindow();
    if (grabbed.isNull()) {
        *skipReason = u"Cannot grab the QML window in this environment"_s;
        return {};
    }
    QImage rendered(size, QImage::Format_ARGB32);
    rendered.fill(Qt::white);
    QPainter p(&rendered);
    p.drawImage(0, 0, grabbed);
    return rendered;
}

// Ink box of each glyph: the runs of columns that hold ink (a pixel clearly
// off the white background), each with the rows its ink spans. The emoji of
// text/emoji.psd stand apart on one line, so each run is one emoji.
QList<QRect> tst_QtQuickEmojiSize::glyphBoxes(const QImage &image)
{
    const QImage img = image.convertToFormat(QImage::Format_ARGB32);
    const auto isInk = [&img](int x, int y) {
        const QRgb c = reinterpret_cast<const QRgb *>(img.constScanLine(y))[x];
        return qRed(c) + qGreen(c) + qBlue(c) < 3 * 240;
    };
    QList<QRect> boxes;
    int start = -1;
    int top = img.height(), bottom = -1;
    for (int x = 0; x <= img.width(); ++x) {
        int colTop = img.height(), colBottom = -1;
        if (x < img.width()) {
            for (int y = 0; y < img.height(); ++y) {
                if (isInk(x, y)) {
                    colTop = std::min(colTop, y);
                    colBottom = y;
                }
            }
        }
        if (colBottom >= 0) {
            if (start < 0)
                start = x;
            top = std::min(top, colTop);
            bottom = std::max(bottom, colBottom);
        } else if (start >= 0) {
            boxes.append(QRect(QPoint(start, top), QPoint(x - 1, bottom)));
            start = -1;
            top = img.height();
            bottom = -1;
        }
    }
    return boxes;
}

void tst_QtQuickEmojiSize::emojiInkBoxes()
{
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportEmoji(out);
    QVERIFY(!dir.isEmpty());
    // The boxes depend on the emoji font file (its strikes and metrics) and
    // the rasterizer: measured with the faces of TextFace::measuredFaces
    QPSD_REQUIRE_FACES(TextFace::qmlMismatch(dir, m_psd, TextFace::measuredFaces(false)));

    const QImage truth = imageData();
    QVERIFY(!truth.isNull());
    QString skipReason;
    const QImage rendered = render(dir, truth.size(), &skipReason);
    if (rendered.isNull())
        QSKIP(qPrintable(skipReason));

    const QList<QRect> expected = glyphBoxes(truth);
    const QList<QRect> actual = glyphBoxes(rendered);
    qInfo() << "Photoshop" << expected;
    qInfo() << "Qt Quick " << actual;
    // 😀 🚀 ❤ 🌟
    QCOMPARE(expected.size(), 4);
    QCOMPARE(actual.size(), expected.size());

    // Hinting and the bitmap scaling of the two renderers differ by a pixel
    constexpr int tolerance = 2;
    auto near = [](int a, int b) { return std::abs(a - b) <= tolerance; };
    for (qsizetype i = 0; i < expected.size(); ++i) {
        const QRect &e = expected.at(i);
        const QRect &a = actual.at(i);
        const QByteArray where = u"emoji %1: Qt Quick %2,%3 %4x%5, Photoshop %6,%7 %8x%9"_s
            .arg(i).arg(a.x()).arg(a.y()).arg(a.width()).arg(a.height())
            .arg(e.x()).arg(e.y()).arg(e.width()).arg(e.height()).toUtf8();
        // The glyph's size
        QVERIFY2(near(a.height(), e.height()), where.constData());
        QVERIFY2(near(a.width(), e.width()), where.constData());
        // and its vertical place on the line
        QVERIFY2(near(a.top(), e.top()), where.constData());
        QVERIFY2(near(a.bottom(), e.bottom()), where.constData());
    }
    // The line starts where Photoshop starts it. The later emoji are not
    // checked horizontally: the spaces between them are set in
    // NotoSansJP-Regular, for which the measured faces have Noto Sans, whose
    // space is wider.
    QVERIFY2(near(actual.first().left(), expected.first().left()),
             qPrintable(u"%1 vs %2"_s.arg(actual.first().left()).arg(expected.first().left())));
}

QTEST_MAIN(tst_QtQuickEmojiSize)
#include "tst_psdexporter_qtquick_emoji_size.moc"
