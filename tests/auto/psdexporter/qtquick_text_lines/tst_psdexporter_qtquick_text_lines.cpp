// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>

#include <QtCore/QFileInfo>
#include <QtCore/QTemporaryDir>
#include <QtGui/QFontMetricsF>
#include <QtGui/QImage>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickView>
#include <QtTest/QtTest>

#include <algorithm>
#include <cmath>

#include "../../shared/textface.h"
#include "../shared/renderdiff.h"

using namespace Qt::Literals::StringLiterals;

// Where the QtQuick exporter draws the underline and strikeout of point text.
//
// composite() compares the pixel rows and columns of the lines with the
// Photoshop-merged Image Data of text/underline.psd and
// text/strikethrough.psd, the only psd-zoo files with such lines. The other
// functions set the underline or strikeout on the text of Photoshop files with
// a layout those two do not have (several lines or runs, scaled, rotated) and
// check that each line keeps the same place relative to the baseline.
class tst_QtQuickTextLines : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void composite_data();
    void composite();
    void severalLines_data();
    void severalLines();
    void severalRuns();
    void transformed_data();
    void transformed();
    void paragraphKeepsFontLines();

private:
    QString m_zoo;
};

namespace {

// The rule measured on the two composites, in em. Down is positive.
constexpr qreal underlineCentre = 0.15 + 0.8 / 36;
constexpr qreal strikeoutCentre = -0.5;

struct Document
{
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    QTemporaryDir out;
    QQuickView view;

    QPsdTextLayerItem *text(const QModelIndex &parent = {}) const
    {
        for (int row = 0; row < gui.rowCount(parent); ++row) {
            const QModelIndex index = gui.index(row, 0, parent);
            const auto *item = gui.layerItem(index);
            if (item && item->type() == QPsdAbstractLayerItem::Text)
                return const_cast<QPsdTextLayerItem *>(static_cast<const QPsdTextLayerItem *>(item));
            if (auto *found = text(index))
                return found;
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

    QList<QQuickItem *> texts(QQuickItem *parent = nullptr) const
    {
        QList<QQuickItem *> found;
        const auto children = (parent ? parent : view.rootObject())->childItems();
        for (QQuickItem *child : children) {
            if (child->inherits("QQuickText"))
                found.append(child);
            found += texts(child);
        }
        return found;
    }

    // The lines drawn in the Texts
    QList<QQuickItem *> lines() const
    {
        QList<QQuickItem *> found;
        for (QQuickItem *text : texts()) {
            for (QQuickItem *child : text->childItems()) {
                if (child->inherits("QQuickRectangle"))
                    found.append(child);
            }
        }
        return found;
    }

    bool hasFontLines() const
    {
        const auto items = texts();
        return std::any_of(items.cbegin(), items.cend(), [](const QQuickItem *item) {
            const QFont font = item->property("font").value<QFont>();
            return font.underline() || font.strikeOut();
        });
    }
};

int ink(const QImage &image, int x, int y)
{
    if (!image.rect().contains(x, y))
        return 0;
    const QColor c = image.pixelColor(x, y);
    return qRound((255 - qGray(c.rgb())) * c.alphaF());
}

// The rows a horizontal line covers between two columns: those with ink in
// every column
struct LineRows
{
    int first = -1;
    int last = -1;
    qreal centre = 0;
};

LineRows lineRows(const QImage &image, int left, int right)
{
    LineRows rows;
    qreal sum = 0;
    for (int y = 0; y < image.height(); ++y) {
        int least = 255;
        for (int x = left; x <= right; ++x)
            least = std::min(least, ink(image, x, y));
        if (least < 64)
            continue;
        if (rows.first < 0)
            rows.first = y;
        rows.last = y;
        rows.centre += least * (y + 0.5);
        sum += least;
    }
    if (sum > 0)
        rows.centre /= sum;
    return rows;
}

// Left and right column of the ink in the rows [top, bottom]
std::pair<int, int> inkColumns(const QImage &image, int top, int bottom)
{
    int left = -1;
    int right = -1;
    for (int x = 0; x < image.width(); ++x) {
        for (int y = top; y <= bottom; ++y) {
            if (ink(image, x, y) < 100)
                continue;
            if (left < 0)
                left = x;
            right = x;
            break;
        }
    }
    return { left, right };
}

QRectF sceneRect(const QQuickItem *item)
{
    return item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
}

QPointF sceneCentre(const QQuickItem *item)
{
    return item->mapToScene(QPointF(item->width() / 2, item->height() / 2));
}

qreal leadingOf(const QPsdTextLayerItem::Run &run)
{
    return run.lineHeight > 0 ? run.lineHeight : run.autoLeading * run.font.pointSizeF();
}

qreal advance(const QPsdTextLayerItem::Run &run, const QString &text)
{
    QFont font = run.font;
    font.setPixelSize(qRound(run.font.pointSizeF()));
    return QFontMetricsF(font).horizontalAdvance(text);
}

} // namespace

void tst_QtQuickTextLines::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/text/underline.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

void tst_QtQuickTextLines::composite_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("left"); // columns the line covers in the composite
    QTest::addColumn<int>("right");

    QTest::newRow("underline") << "text/underline.psd" << 30 << 180;
    QTest::newRow("strikethrough") << "text/strikethrough.psd" << 20 << 198;
}

void tst_QtQuickTextLines::composite()
{
    QFETCH(QString, file);
    QFETCH(int, left);
    QFETCH(int, right);

    Document document;
    document.load(m_zoo + "/" + file);
    QPSD_REQUIRE_FACES(TextFace::modelMismatch(document.gui, TextFace::measuredFaces(false)));
    QVERIFY(document.show());
    const QImage truth = document.gui.mergedImage();
    const QImage rendered = document.view.grabWindow();
    QVERIFY(!truth.isNull());
    QCOMPARE(rendered.size(), truth.size());

    const LineRows expected = lineRows(truth, left, right);
    QVERIFY(expected.first >= 0);
    // Narrowed by the one pixel the ends may differ
    const LineRows actual = lineRows(rendered, left + 1, right - 1);
    const QString found = u"rows %1-%2 (centre %3), Photoshop %4-%5 (%6)"_s
        .arg(actual.first).arg(actual.last).arg(actual.centre)
        .arg(expected.first).arg(expected.last).arg(expected.centre);
    QVERIFY2(actual.first >= 0, qPrintable(found));
    QVERIFY2(qAbs(actual.first - expected.first) <= 1, qPrintable(found));
    QVERIFY2(qAbs(actual.last - expected.last) <= 1, qPrintable(found));
    QVERIFY2(qAbs(actual.centre - expected.centre) <= 0.5, qPrintable(found));

    const auto expectedColumns = inkColumns(truth, expected.first, expected.last);
    const auto actualColumns = inkColumns(rendered, actual.first, actual.last);
    QVERIFY(qAbs(actualColumns.first - expectedColumns.first) <= 1);
    QVERIFY(qAbs(actualColumns.second - expectedColumns.second) <= 1);

    QCOMPARE(document.lines().size(), 1);
    QVERIFY(!document.hasFontLines());
}

void tst_QtQuickTextLines::severalLines_data()
{
    QTest::addColumn<int>("alignment");
    QTest::newRow("left") << int(Qt::AlignLeft);
    QTest::newRow("centre") << int(Qt::AlignHCenter);
    QTest::newRow("right") << int(Qt::AlignRight);
}

// One run, lines of different widths and an empty one
void tst_QtQuickTextLines::severalLines()
{
    QFETCH(int, alignment);

    Document document;
    document.load(m_zoo + "/text/multiline.psd");
    auto *text = document.text();
    QVERIFY(text);
    QPSD_REQUIRE_FACES(TextFace::modelMismatch(document.gui, TextFace::measuredFaces(false)));
    auto run = text->runs().first();
    run.text = u"HHHHHHHH\nHHH\n\nHHHHH"_s;
    run.alignment = Qt::Alignment(alignment);
    run.underline = true;
    run.strikethrough = true;
    text->setRuns({ run });
    QVERIFY(document.show());
    const QImage rendered = document.view.grabWindow();

    QCOMPARE(document.texts().size(), 1);
    const QQuickItem *item = document.texts().first();
    const auto lines = document.lines();
    QCOMPARE(lines.size(), 6);
    QVERIFY(!document.hasFontLines());
    const qreal size = run.font.pointSizeF();
    const QStringList strings = run.text.split(u'\n');
    qsizetype next = 0;
    for (qsizetype i = 0; i < strings.size(); ++i) {
        if (strings.at(i).isEmpty())
            continue;
        const qreal baseline = std::round(text->textOrigin().y() + i * leadingOf(run));
        for (const qreal centre : { underlineCentre, strikeoutCentre }) {
            const QQuickItem *line = lines.at(next++);
            QCOMPARE(line->property("color"), item->property("color"));
            const QRectF rect = sceneRect(line);
            const QString found = u"line %1: %2, %3 wide, baseline %4"_s
                .arg(i).arg(rect.center().y()).arg(rect.width()).arg(baseline);
            QVERIFY2(qAbs(rect.center().y() - (baseline + centre * size)) <= 1, qPrintable(found));
            QVERIFY2(qAbs(rect.width() - advance(run, strings.at(i))) < 0.5, qPrintable(found));
            // The glyphs between the two lines start and end with it: an H
            // has a side bearing of less than 0.1 em
            const auto glyphs = inkColumns(rendered, int(baseline - 0.3 * size), int(baseline) - 2);
            const QString columns = u"line %1: %2 to %3, glyphs %4 to %5"_s
                .arg(i).arg(rect.left()).arg(rect.right()).arg(glyphs.first).arg(glyphs.second);
            QVERIFY2(glyphs.first >= rect.left() - 1 && glyphs.first <= rect.left() + 0.1 * size + 1, qPrintable(columns));
            QVERIFY2(glyphs.second <= rect.right() + 1 && glyphs.second >= rect.right() - 0.1 * size - 2, qPrintable(columns));
        }
    }
}

// Runs of different sizes, colours and decorations on two lines
void tst_QtQuickTextLines::severalRuns()
{
    Document document;
    document.load(m_zoo + "/text/multiline.psd");
    auto *text = document.text();
    QVERIFY(text);
    QPSD_REQUIRE_FACES(TextFace::modelMismatch(document.gui, TextFace::measuredFaces(false)));
    const auto original = text->runs().first();
    const auto piece = [&](const QString &string, qreal size, const QColor &color, bool underline, bool strikeout) {
        auto run = original;
        run.text = string;
        run.font.setPointSizeF(original.font.pointSizeF() * size);
        run.color = color;
        run.underline = underline;
        run.strikethrough = strikeout;
        run.lineHeight = 30;
        return run;
    };
    const QList<QPsdTextLayerItem::Run> runs {
        piece(u"One "_s, 1, Qt::red, true, false),
        piece(u"two "_s, 0.75, Qt::blue, true, false),
        piece(u"six\nten"_s, 1, Qt::black, false, true),
        piece(u" end"_s, 1, Qt::black, false, false),
    };
    text->setRuns(runs);
    QVERIFY(document.show());
    QVERIFY(!document.hasFontLines());

    const struct { int run; int line; QString text; qreal centre; } expected[] = {
        { 0, 0, u"One "_s, underlineCentre },
        { 1, 0, u"two "_s, underlineCentre },
        { 2, 0, u"six"_s, strikeoutCentre },
        { 2, 1, u"ten"_s, strikeoutCentre },
    };
    const auto lines = document.lines();
    QCOMPARE(lines.size(), qsizetype(std::size(expected)));
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const auto &e = expected[i];
        const auto &run = runs.at(e.run);
        const QRectF rect = sceneRect(lines.at(i));
        const QString found = u"line %1: %2, %3 wide"_s.arg(i).arg(rect.center().y()).arg(rect.width());
        const qreal baseline = std::round(text->textOrigin().y()) + e.line * 30;
        QVERIFY2(qAbs(rect.center().y() - (baseline + e.centre * run.font.pointSizeF())) <= 1, qPrintable(found));
        QVERIFY2(qAbs(rect.width() - advance(run, e.text)) <= 1, qPrintable(found));
        QCOMPARE(lines.at(i)->property("color").value<QColor>(), run.color);
    }
    // The underlines of neighbouring runs meet
    QCOMPARE(sceneRect(lines.at(0)).right(), sceneRect(lines.at(1)).left());
}

void tst_QtQuickTextLines::transformed_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("rotated") << "text/rotated.psd";
    QTest::newRow("horizontal scale") << "text/horizontal_scale.psd";
    QTest::newRow("vertical scale") << "text/vertical_scale.psd";
    QTest::newRow("tracking") << "text/tracking.psd";
    QTest::newRow("faux italic") << "text/faux_italic.psd";
}

// The line goes with the text: it is parallel to the baseline through the text
// origin, at the same distance, and as long as the drawn text
void tst_QtQuickTextLines::transformed()
{
    QFETCH(QString, file);

    Document document;
    document.load(m_zoo + "/" + file);
    auto *text = document.text();
    QVERIFY(text);
    QPSD_REQUIRE_FACES(TextFace::modelMismatch(document.gui, TextFace::measuredFaces(false)));
    auto runs = text->runs();
    QCOMPARE(runs.size(), 1);
    runs.first().underline = true;
    runs.first().strikethrough = true;
    text->setRuns(runs);
    QVERIFY(document.show());

    const auto &run = runs.first();
    const qreal size = run.font.pointSizeF() * run.verticalScale;
    const auto lines = document.lines();
    QCOMPARE(lines.size(), 2);
    QCOMPARE(document.texts().size(), 1);
    const QQuickItem *item = document.texts().first();
    const qreal angle = qDegreesToRadians(text->rotationAngle());
    QCOMPARE(file == "text/rotated.psd"_L1, qAbs(angle) > 0.01);
    const QPointF along(std::cos(angle), std::sin(angle));
    const QPointF down(-along.y(), along.x());
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const QQuickItem *line = lines.at(i);
        const QPointF start = line->mapToScene(QPointF(0, line->height() / 2));
        const QPointF end = line->mapToScene(QPointF(line->width(), line->height() / 2));
        const qreal centre = i == 0 ? underlineCentre : strikeoutCentre;
        for (const QPointF &point : { start, end }) {
            const qreal distance = QPointF::dotProduct(point - text->textOrigin(), down);
            QVERIFY2(qAbs(distance - centre * size) <= 1,
                     qPrintable(u"line %1: %2 from the baseline, expected %3"_s.arg(i).arg(distance).arg(centre * size)));
        }
        const qreal length = QPointF::dotProduct(end - start, along);
        const QPointF textStart = item->mapToScene(QPointF(0, 0));
        const QPointF textEnd = item->mapToScene(QPointF(item->implicitWidth(), 0));
        QVERIFY(qAbs(length - QPointF::dotProduct(textEnd - textStart, along)) < 0.01);
    }
    QVERIFY(QPointF::dotProduct(sceneCentre(lines.at(0)) - sceneCentre(lines.at(1)), down) > 0);
}

// The line breaks of a text box are only known at run time
void tst_QtQuickTextLines::paragraphKeepsFontLines()
{
    Document document;
    document.load(m_zoo + "/text/paragraph_box.psd");
    auto *text = document.text();
    QVERIFY(text);
    auto runs = text->runs();
    runs.first().underline = true;
    runs.first().strikethrough = true;
    text->setRuns(runs);
    QVERIFY(document.show());
    QVERIFY(document.lines().isEmpty());
    QCOMPARE(document.texts().size(), 1);
    const QFont font = document.texts().first()->property("font").value<QFont>();
    QVERIFY(font.underline());
    QVERIFY(font.strikeOut());
}

QTEST_MAIN(tst_QtQuickTextLines)
#include "tst_psdexporter_qtquick_text_lines.moc"
