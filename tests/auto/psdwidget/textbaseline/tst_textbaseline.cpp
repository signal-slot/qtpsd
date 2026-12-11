// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Baseline shift of text runs. psd-zoo text/baseline_shift.psd is a
// Photoshop-authored document; its Photoshop-merged composite (the Image
// Data) is the reference. The document's font is mapped to the test font,
// whose glyph shapes differ from Photoshop's, so only the vertical position
// of the ink is compared: its row extent and the vertical ink centre of
// slices of the text line. It is the only psd-zoo file with a non-zero
// BaselineShift (point text, 36 px, shifted 10 px up). Without the shift
// the rendered ink sits 10 px below the composite's and the test fails.

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtGui/QFontDatabase>
#include <QtWidgets/QApplication>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdGui/QPsdFontMapper>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

using namespace Qt::Literals::StringLiterals;

namespace {

bool isInk(QRgb p)
{
    const int a = qAlpha(p);
    const int v = qMin(qMin(qRed(p), qGreen(p)), qBlue(p)) * a / 255 + 255 - a;
    return v < 160;
}

// Mean row of the ink in the columns x0..x1, or -1 without ink
qreal inkCentre(const QImage &image, int x0, int x1)
{
    qint64 sum = 0, n = 0;
    for (int y = 0; y < image.height(); ++y)
        for (int x = qMax(0, x0); x <= qMin(x1, image.width() - 1); ++x)
            if (isInk(image.pixel(x, y))) {
                sum += y;
                ++n;
            }
    return n ? qreal(sum) / n : -1;
}

}

class tst_TextBaseline : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void baselineShift();

private:
    void pinFonts(const QString &path, const QPsdWidgetTreeItemModel &model,
                  const QModelIndex &parent = {}) const;
    QString m_zooDir;
    QString m_fontFamily;
};

void tst_TextBaseline::initTestCase()
{
    m_zooDir = QFINDTESTDATA("../../3rdparty/psd-zoo/text/");
    if (m_zooDir.isEmpty())
        QSKIP("psd-zoo submodule not checked out");
    const QString fontFile = QFINDTESTDATA("../../psdexporter/regression/fonts/LINESeedJP_A_OTF_Rg.otf");
    QVERIFY2(!fontFile.isEmpty(), "test font not found");
    const int fontId = QFontDatabase::addApplicationFont(fontFile);
    QVERIFY2(fontId >= 0, qPrintable(fontFile));
    m_fontFamily = QFontDatabase::applicationFontFamilies(fontId).value(0);
    QVERIFY(!m_fontFamily.isEmpty());
    auto *fontMapper = QPsdFontMapper::instance();
    const auto mappings = fontMapper->globalMappings();
    for (auto it = mappings.cbegin(); it != mappings.cend(); ++it)
        fontMapper->removeGlobalMapping(it.key());
}

void tst_TextBaseline::pinFonts(const QString &path, const QPsdWidgetTreeItemModel &model,
                                const QModelIndex &parent) const
{
    auto *fontMapper = QPsdFontMapper::instance();
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (item && item->type() == QPsdAbstractLayerItem::Text) {
            QHash<QString, QString> mappings = fontMapper->contextMappings(path);
            for (const auto &run : static_cast<const QPsdTextLayerItem *>(item)->runs())
                if (!run.originalFontName.isEmpty())
                    mappings.insert(run.originalFontName, m_fontFamily);
            fontMapper->setContextMappings(path, mappings);
        }
        pinFonts(path, model, index);
    }
}

void tst_TextBaseline::baselineShift()
{
    const QString path = QDir(m_zooDir).filePath(u"baseline_shift.psd"_s);
    QVERIFY2(QFile::exists(path), qPrintable(path));
    QPsdTextLayerItem::setCurrentPsdPath(path);
    QPsdParser parser;
    parser.load(path);
    {
        QPsdWidgetTreeItemModel probe;
        probe.fromParser(parser);
        pinFonts(path, probe);
        QPsdFontMapper::instance()->clearCache();
    }
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);

    const QImage composite = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                        parser.colorModeData(), parser.iccProfile())
                                 .convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!composite.isNull());

    const QSize canvasSize = model.size();
    QPsdView view;
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvasSize.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvasSize);
    view.setModel(&model);
    QImage img(canvasSize, QImage::Format_ARGB32);
    img.fill(Qt::transparent);
    QPainter painter(&img);
    view.render(&painter);
    painter.end();
    QCOMPARE(img.size(), composite.size());

    // Decoded by qtpsd from the Photoshop-authored file: one run, shifted
    // 10 points up
    const QPsdTextLayerItem *text = nullptr;
    for (int row = 0; row < model.rowCount(); ++row) {
        const auto *item = model.layerItem(model.index(row, 0));
        if (item && item->type() == QPsdAbstractLayerItem::Text)
            text = static_cast<const QPsdTextLayerItem *>(item);
    }
    QVERIFY(text);
    const auto runs = text->runs();
    QCOMPARE(runs.size(), 1);
    QCOMPARE(runs.first().baselineShift, 10.0);

    // Without the shift the text sits on the baseline anchor; Photoshop's
    // composite and the rendering must both have the ink above it. The
    // glyph shapes differ (font), so the ink is compared by its vertical
    // extent and centre of mass over the whole word and over slices of it.
    auto extent = [](const QImage &image) {
        int top = image.height(), bottom = -1;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                if (isInk(image.pixel(x, y))) {
                    top = qMin(top, y);
                    bottom = qMax(bottom, y);
                }
        return QPair<int, int>(top, bottom);
    };
    const auto refExtent = extent(composite);
    const auto outExtent = extent(img);
    const QString info = u"composite ink rows %1..%2, rendered %3..%4"_s
        .arg(refExtent.first).arg(refExtent.second).arg(outExtent.first).arg(outExtent.second);
    QVERIFY2(refExtent.second >= 0 && outExtent.second >= 0, qPrintable(info));
    // The baseline anchor of the layer: its origin, 10 px below the shifted baseline
    const qreal anchor = text->textOrigin().y();
    QVERIFY2(qAbs((refExtent.second + 1) - (anchor - 10)) <= 4.0, qPrintable(info));
    QVERIFY2(qAbs(outExtent.second - refExtent.second) <= 3, qPrintable(info));
    QVERIFY2(qAbs(outExtent.first - refExtent.first) <= 4, qPrintable(info));

    const int w = composite.width();
    for (int i = 0; i < 12; ++i) {
        const qreal ref = inkCentre(composite, i * w / 12, (i + 1) * w / 12 - 1);
        const qreal out = inkCentre(img, i * w / 12, (i + 1) * w / 12 - 1);
        if (ref < 0)
            continue;
        const QString slice = u"slice %1: composite %2, rendered %3; %4"_s.arg(i).arg(ref).arg(out).arg(info);
        QVERIFY2(out >= 0, qPrintable(slice));
        QVERIFY2(qAbs(out - ref) <= 2.0, qPrintable(slice));
    }
}

QTEST_MAIN(tst_TextBaseline)
#include "tst_textbaseline.moc"
