// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>

#include <QtCore/QFileInfo>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickView>
#include <QtTest/QtTest>

#include <cmath>

#include "../../shared/textface.h"
#include "../shared/renderdiff.h"

using namespace Qt::Literals::StringLiterals;

// Where the QtQuick exporter puts the paragraph (box) text of Photoshop files.
//
// Photoshop's rule, which the Photoshop-merged Image Data of every psd-zoo
// file with visible paragraph text follows to the pixel:
//
//   baseline(n) = floor(boxTop + 0.75 * fontSize + n * leading + 0.5)
//
// boxTop is the top of the text box, leading the one set in Photoshop or the
// auto leading ratio times the font size. 0.75 em is the height of the "d" of
// Roboto, the font of all these files.
//
// geometry() checks the exported Text against the rule, baselines() checks the
// rule against the ink of the Photoshop composite and then the rendered export
// against both. List rows (text/list_*_paragraph_box) are laid out by other
// code and are not covered.
class tst_QtQuickParagraphPlacement : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void geometry_data();
    void geometry();
    void baselines_data();
    void baselines();
    void severalRuns();

private:
    QString m_zoo;
};

namespace {

struct Document
{
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    QTemporaryDir out;
    QQuickView view;

    // The only paragraph text layer of the document
    QPsdTextLayerItem *paragraph(const QModelIndex &parent = {}) const
    {
        for (int row = 0; row < gui.rowCount(parent); ++row) {
            const QModelIndex index = gui.index(row, 0, parent);
            const auto *item = gui.layerItem(index);
            if (item && item->type() == QPsdAbstractLayerItem::Text) {
                auto *text = const_cast<QPsdTextLayerItem *>(static_cast<const QPsdTextLayerItem *>(item));
                if (text->textType() == QPsdTextLayerItem::TextType::ParagraphText)
                    return text;
            }
            if (auto *text = paragraph(index))
                return text;
        }
        return nullptr;
    }

    void load(const QString &psd)
    {
        model.setSourceModel(&gui);
        model.load(psd);
    }

    bool show()
    {
        QPsdExporterPlugin::ExportConfig config;
        config.targetSize = model.size();
        auto exporter = QPsdExporterPlugin::plugin("QtQuick");
        if (!out.isValid() || !exporter || !exporter->exportTo(&model, out.path(), config))
            return false;
        view.setSource(QUrl::fromLocalFile(out.filePath("MainWindow.ui.qml")));
        if (view.status() != QQuickView::Ready)
            return false;
        view.setColor(Qt::white);
        view.resize(model.size());
        view.show();
        return QTest::qWaitFor([&] { return view.isExposed(); }, 5000);
    }

    // The exported Texts that wrap, i.e. those of the paragraph
    QList<QQuickItem *> wrappedTexts(QQuickItem *parent = nullptr) const
    {
        QList<QQuickItem *> texts;
        const auto children = (parent ? parent : view.rootObject())->childItems();
        for (QQuickItem *child : children) {
            if (child->property("wrapMode").toInt() == 1 /* Text.WordWrap */ && child->property("text").isValid())
                texts.append(child);
            texts += wrappedTexts(child);
        }
        return texts;
    }
};

qreal leadingOf(const QPsdTextLayerItem::Run &run)
{
    return run.lineHeight > 0 ? run.lineHeight : run.autoLeading * run.font.pointSizeF();
}

int photoshopBaseline(const QPsdTextLayerItem *text, int line)
{
    const auto run = text->runs().first();
    return int(std::floor(text->textFrame().top() + 0.75 * run.font.pointSizeF() + line * leadingOf(run) + 0.5));
}

// Dark pixels of the paragraph's part of each row
QList<qint64> rowInk(const QImage &image, const QRect &box)
{
    const QList<QRgb> data = RenderDiff::Detail::overWhite(image);
    QList<qint64> rows(image.height(), 0);
    for (int y = 0; y < image.height(); ++y) {
        for (int x = qMax(0, box.left()); x <= qMin(image.width() - 1, box.right()); ++x)
            rows[y] += 255 - qGray(data.at(qsizetype(y) * image.width() + x));
    }
    return rows;
}

// The leftmost column with ink
int leftInk(const QImage &image, const QRect &box)
{
    const QList<QRgb> data = RenderDiff::Detail::overWhite(image);
    for (int x = qMax(0, box.left()); x <= qMin(image.width() - 1, box.right()); ++x) {
        for (int y = qMax(0, box.top()); y <= qMin(image.height() - 1, box.bottom()); ++y) {
            if (qGray(data.at(qsizetype(y) * image.width() + x)) < 128)
                return x;
        }
    }
    return -1;
}

// The baseline of the line of text around `expected`: most letters end on it,
// so the ink falls most from the row above it to the row below. -1 when there
// is no ink around it.
int inkBaseline(const QList<qint64> &rows, int expected, int reach)
{
    int baseline = -1;
    qint64 largestFall = 0;
    for (int y = qMax(1, expected - reach); y <= qMin(int(rows.size()) - 1, expected + reach); ++y) {
        const qint64 fall = rows.at(y - 1) - rows.at(y);
        if (fall > largestFall) {
            largestFall = fall;
            baseline = y;
        }
    }
    return baseline;
}

} // namespace

void tst_QtQuickParagraphPlacement::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/text/paragraph_box.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

void tst_QtQuickParagraphPlacement::geometry_data()
{
    QTest::addColumn<QString>("file");
    for (const char *file : { "misc/complex_layout", "text/align_justify", "text/hyphenation", "text/indent_lr",
                              "text/justify_all", "text/long_content", "text/nobreak", "text/paragraph_box",
                              "text/paragraph_indent", "text/paragraph_spacing" })
        QTest::newRow(file) << QString::fromLatin1(file) + ".psd"_L1;
}

void tst_QtQuickParagraphPlacement::geometry()
{
    QFETCH(QString, file);

    Document document;
    document.load(m_zoo + "/" + file);
    const auto *text = document.paragraph();
    QVERIFY(text);
    QPSD_REQUIRE_FACES(TextFace::modelMismatch(document.gui, TextFace::measuredFaces(false)));
    QVERIFY(document.show());

    const auto items = document.wrappedTexts();
    QCOMPARE(items.size(), 1);
    const QQuickItem *item = items.first();
    const QPointF position = item->mapToScene(QPointF(0, 0));
    const QRectF frame = text->textFrame();
    QCOMPARE(position.x(), std::round(frame.left()));
    QCOMPARE(item->width(), std::round(frame.width()));
    QCOMPARE(position.y() + std::round(item->baselineOffset()), photoshopBaseline(text, 0));
    QCOMPARE(item->property("lineHeightMode").toInt(), 1); // Text.FixedHeight
    QCOMPARE(item->property("lineHeight").toReal(), leadingOf(text->runs().first()));
    QCOMPARE(item->property("verticalAlignment").toInt(), int(Qt::AlignTop));
}

void tst_QtQuickParagraphPlacement::baselines_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("lines"); // in the composite

    QTest::newRow("misc/complex_layout") << "misc/complex_layout.psd" << 2;
    QTest::newRow("text/align_justify") << "text/align_justify.psd" << 2;
    QTest::newRow("text/hyphenation") << "text/hyphenation.psd" << 4;
    QTest::newRow("text/indent_lr") << "text/indent_lr.psd" << 2;
    QTest::newRow("text/justify_all") << "text/justify_all.psd" << 2;
    QTest::newRow("text/long_content") << "text/long_content.psd" << 9;
    QTest::newRow("text/paragraph_box") << "text/paragraph_box.psd" << 3;
    QTest::newRow("text/paragraph_indent") << "text/paragraph_indent.psd" << 2;
    QTest::newRow("text/paragraph_spacing") << "text/paragraph_spacing.psd" << 1;
}

void tst_QtQuickParagraphPlacement::baselines()
{
    QFETCH(QString, file);
    QFETCH(int, lines);

    Document document;
    document.load(m_zoo + "/" + file);
    const auto *text = document.paragraph();
    QVERIFY(text);
    QPSD_REQUIRE_FACES(TextFace::modelMismatch(document.gui, TextFace::measuredFaces(false)));
    QVERIFY(document.show());
    const QImage truth = document.gui.mergedImage();
    const QImage rendered = document.view.grabWindow();
    QVERIFY(!truth.isNull());
    QCOMPARE(rendered.size(), truth.size());

    const QRect box = text->textFrame().toRect();
    const auto truthInk = rowInk(truth, box);
    const auto renderInk = rowInk(rendered, box);
    // Half a line up and down reaches neither neighbour's baseline
    const int reach = int(leadingOf(text->runs().first()) / 2) - 1;
    QList<int> expected, photoshop, exported;
    for (int line = 0; photoshopBaseline(text, line) <= box.bottom(); ++line) {
        const int baseline = photoshopBaseline(text, line);
        const int inTruth = inkBaseline(truthInk, baseline, reach);
        const int inExport = inkBaseline(renderInk, baseline, reach);
        if (inTruth < 0 && inExport < 0)
            break;
        expected.append(baseline);
        photoshop.append(inTruth);
        exported.append(inExport);
    }
    QCOMPARE(photoshop, expected);
    QCOMPARE(exported, expected);
    QCOMPARE(expected.size(), lines);
    QVERIFY(qAbs(leftInk(rendered, box) - leftInk(truth, box)) <= 1);
}

// Text in several runs is exported as rows of Texts; no psd-zoo file has a
// paragraph box with several runs that is not a list. The runs of a Photoshop
// file are split here, with an empty line in between, and must stay on the
// baselines of the rule.
void tst_QtQuickParagraphPlacement::severalRuns()
{
    Document document;
    document.load(m_zoo + "/text/paragraph_box.psd");
    auto *text = document.paragraph();
    QVERIFY(text);
    QPSD_REQUIRE_FACES(TextFace::modelMismatch(document.gui, TextFace::measuredFaces(false)));

    auto run = text->runs().first();
    QPsdTextLayerItem::Run small = run;
    run.text = u"One "_s;
    small.text = u"two\n\n"_s;
    small.font.setPointSizeF(run.font.pointSizeF() / 2);
    small.lineHeight = leadingOf(run);
    small.color = Qt::red;
    QPsdTextLayerItem::Run last = run;
    last.text = u"Three"_s;
    text->setRuns({ run, small, last });
    QVERIFY(document.show());

    const auto items = document.wrappedTexts();
    QCOMPARE(items.size(), 3);
    const int lines[] = { 0, 0, 2 };
    for (int i = 0; i < 3; ++i) {
        const QQuickItem *item = items.at(i);
        const QPointF position = item->mapToScene(QPointF(0, 0));
        QCOMPARE(std::round(position.y() + item->baselineOffset()), photoshopBaseline(text, lines[i]));
        QCOMPARE(item->property("lineHeightMode").toInt(), 1); // Text.FixedHeight
        QCOMPARE(item->property("verticalAlignment").toInt(), int(Qt::AlignTop));
    }
    QCOMPARE(items.first()->mapToScene(QPointF(0, 0)).x(), std::round(text->textFrame().left()));
}

QTEST_MAIN(tst_QtQuickParagraphPlacement)
#include "tst_psdexporter_qtquick_paragraph_placement.moc"
