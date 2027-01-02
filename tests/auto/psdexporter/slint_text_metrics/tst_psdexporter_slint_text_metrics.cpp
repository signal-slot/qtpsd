// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtCore/QDir>
#include <QtCore/QTemporaryDir>
#include <QtCore/QThreadPool>
#include <QtTest/QtTest>
#include <QtPsdGui/QPsdTextLayerItem>

#include <functional>

#include "renderdiff.h"
#include "slintcapture.h"
#include "../../shared/textface.h"

using namespace Qt::StringLiterals;

// Where the Slint exporter puts text: baselines, line pitch, paragraph spacing
// and the runs of a line. Each psd-zoo file is exported, rendered with
// slint-viewer (FemtoVG) under xvfb-run and compared with the Photoshop-merged
// Image Data by RenderDiff::inkOverlap, because the similarity metric of the
// other guards hardly sees thin text: a blank render scores about 90 there and
// 0 here.
// Run with QTPSD_SLINT_REPORT=1 to print the overlap, the similarity score and
// the reported omissions of the table and of every psd-zoo text/ file (or of
// another directory: QTPSD_SLINT_REPORT=canvas) instead of asserting the
// floors; QTPSD_SLINT_KEEP=<dir> also keeps the truth, the render and the
// .slint of each. QTPSD_SLINT_JOBS sets the number of parallel renders.
class tst_SlintTextMetrics : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void overlap_data();
    void overlap();
    void mixedRuns();
    void paragraphSpacing();
    void oneText_data();
    void oneText();
    void oneTextSpacing_data();
    void oneTextSpacing();
    void fontScaleRuns_data();
    void fontScaleRuns();
    void fontScaleParagraph_data();
    void fontScaleParagraph();
    void wrapped_data();
    void wrapped();
    void component_data();
    void component();

private:
    struct Result {
        SlintCapture::Score score;
        QImage truth;
        double overlap = 0;
    };
    using Edit = std::function<void(QPsdTextLayerItem *, QPsdExporterTreeItemModel::ExportHint *)>;
    bool exportEdited(const QString &file, const Edit &edit, QString *slint, QStringList *report,
                      const QSizeF &scale = { 1, 1 }, qreal fontScale = 1, const QString &outDir = {});

    QString m_zoo;
    QString m_root;
    QString m_skip;
    QTemporaryDir m_tmp;
    QHash<QString, Result> m_results;
    bool m_report = false;
};

struct Row { const char *file; double floor; };

// Floors are the measured overlap minus 1 (Linux, slint-viewer 1.19.1 FemtoVG,
// Roboto 2.138); before: the exporter that aligned the text in a box of Qt's
// font height and joined or stacked lines at Slint's own line pitch
static const Row rows[] = {
    {"text/align_left.psd", 89.5}, // measured 90.54, 76.65 before
    {"text/align_center.psd", 88.1}, // measured 89.12, 74.66 before
    {"text/align_right.psd", 88.7}, // measured 89.69, 75.55 before
    {"text/single_text_layer.psd", 91.3}, // measured 92.31, 79.59 before
    {"text/multiple_text_layers.psd", 90.8}, // measured 91.75, 78.02 before
    {"text/mixed_fonts.psd", 91.8}, // measured 92.78, 79.65 before
    {"text/mixed_styles.psd", 90.2}, // measured 91.24, 77.83 before
    {"text/positioned.psd", 88.8}, // measured 89.76, 73.44 before
    {"text/large_font.psd", 93.9}, // measured 94.92, 82.36 before
    {"text/small_font.psd", 75.6}, // measured 76.60, 76.60 before
    {"text/tracking.psd", 87.3}, // measured 88.35, 78.19 before
    {"text/with_color.psd", 90.2}, // measured 91.22, 73.76 before
    {"text/multiline.psd", 89.6}, // measured 90.57, 17.27 before
    {"text/leading.psd", 89.9}, // measured 90.93, 11.85 before
    {"text/paragraph_box.psd", 83.4}, // measured 84.41, 0.00 before
    {"text/paragraph_spacing.psd", 78.4}, // measured 79.39, 0.00 before
    {"text/paragraph_indent.psd", 78.2}, // measured 79.18, 0.00 before
    {"text/indent_lr.psd", 78.1}, // measured 79.07, 0.00 before
    {"text/hyphenation.psd", 78.8}, // measured 79.80, 0.00 before
    {"text/long_content.psd", 78.2}, // measured 79.15, 0.00 before
    {"document/dpi_300.psd", 93.2}, // measured 94.24, 79.67 before
    {"document/high_resolution.psd", 96.0}, // measured 97.05, 83.58 before
    {"document/resolution_150dpi.psd", 92.7}, // measured 93.71, 80.74 before
    {"document/resolution_600dpi.psd", 97.0}, // measured 98.02, 85.81 before
    {"canvas/landscape.psd", 90.4}, // measured 91.40, 87.06 before
    {"canvas/large.psd", 94.9}, // measured 95.90, 81.05 before
    {"canvas/portrait.psd", 91.4}, // measured 92.37, 88.03 before
};

// Exports every file on the main thread and renders them in parallel
void tst_SlintTextMetrics::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    m_root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
    if (!QFileInfo::exists(m_zoo + "/text/align_left.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
    QVERIFY(m_tmp.isValid());
    m_report = qEnvironmentVariableIsSet("QTPSD_SLINT_REPORT");
    m_skip = SlintCapture::skipReason(m_root);

    QStringList files;
    for (const Row &r : rows)
        files.append(QString::fromLatin1(r.file));
    if (m_report) {
        QString dir = qEnvironmentVariable("QTPSD_SLINT_REPORT");
        if (!QFileInfo(m_zoo + u'/' + dir).isDir())
            dir = u"text"_s;
        for (const QString &f : QDir(m_zoo + u'/' + dir).entryList({ "*.psd" }, QDir::Files, QDir::Name)) {
            if (!files.contains(dir + u'/' + f))
                files.append(dir + u'/' + f);
        }
    }
    for (const QString &file : std::as_const(files)) {
        Result &r = m_results[file];
        r.score = SlintCapture::exportScore(m_zoo + "/" + file, m_tmp.filePath(file));
        QVERIFY2(r.score.exported, qPrintable(file + ": " + r.score.log));
        r.truth = SlintCapture::decodeImageData(m_zoo + "/" + file);
    }
    if (!m_skip.isEmpty())
        return;

    bool ok = false;
    const int jobs = qEnvironmentVariableIntValue("QTPSD_SLINT_JOBS", &ok);
    QThreadPool pool;
    pool.setMaxThreadCount(ok ? qMax(1, jobs) : qBound(1, QThread::idealThreadCount() / 2, 4));
    for (auto it = m_results.begin(); it != m_results.end(); ++it) {
        Result *r = &it.value();
        const QString dir = m_tmp.filePath(it.key());
        pool.start([this, r, dir] {
            SlintCapture::renderScore(&r->score, r->truth, dir, m_root);
            if (r->score.rendered)
                r->overlap = RenderDiff::inkOverlap(r->truth, QImage(dir + u"/render.png"_s));
        });
    }
    pool.waitForDone();
    if (!m_report)
        return;
    const QString keep = qEnvironmentVariable("QTPSD_SLINT_KEEP");
    for (const QString &file : std::as_const(files)) {
        const Result &r = m_results[file];
        // stderr, not qInfo(): Qt Test drops messages after 2000
        fprintf(stderr, "OVERLAP %s %.2f score %.2f | %s\n", qPrintable(file), r.overlap, r.score.score,
                qPrintable(r.score.report.join(u"; "_s)));
        if (!keep.isEmpty()) {
            const QString base = keep + u'/' + QString(file).replace(u'/', u'_');
            r.truth.save(base + u".truth.png"_s);
            QFile::copy(m_tmp.filePath(file) + u"/render.png"_s, base + u".render.png"_s);
            QFile::copy(m_tmp.filePath(file) + u"/export/MainWindow.slint"_s, base + u".slint"_s);
        }
    }
}

void tst_SlintTextMetrics::overlap_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

void tst_SlintTextMetrics::overlap()
{
    QFETCH(QString, file);
    QFETCH(double, floor);
    const Result r = m_results.value(file);

    // All of it is drawn as Photoshop does, so nothing is reported, and the
    // text is no image
    QVERIFY2(r.score.report.isEmpty(), qPrintable(r.score.report.join(u"; "_s)));
    const QStringList unallowed = SlintCapture::unallowedImages(m_zoo + "/" + file, r.score.exportInfo.images);
    QVERIFY2(unallowed.isEmpty(), qPrintable(unallowed.join(u", "_s)));

    if (!m_skip.isEmpty())
        QSKIP(qPrintable(m_skip));
    QPSD_REQUIRE_FACES(TextFace::documentMismatch(m_zoo + "/" + file, TextFace::measuredFaces(true)));
    QVERIFY2(r.score.rendered, qPrintable(r.score.log.right(2000)));
    if (m_report)
        return;
    QVERIFY2(r.overlap >= floor, qPrintable(u"%1: %2 < %3"_s.arg(file).arg(r.overlap).arg(floor)));
}

// The Text elements of a .slint file with the position of their first baseline
// in the window
struct Placed { QString text; double x = 0; double baseline = 0; QHash<QString, QString> raw; };

static QList<Placed> placedTexts(const QString &slint)
{
    static const QRegularExpression property(u"^([a-z-]+): (.*);$"_s);
    struct Open { bool isText; QPointF origin; Placed placed; };
    QList<Open> stack;
    QList<Placed> ret;
    for (const QString &raw : slint.split(u'\n')) {
        const QString line = raw.trimmed();
        if (line.endsWith(u'{')) {
            // Properties come before the children: the parent's place is known
            const QPointF origin = stack.isEmpty() ? QPointF()
                : stack.last().origin + QPointF(stack.last().placed.x, stack.last().placed.baseline);
            stack.append({ line == "Text {"_L1 || line.endsWith(":= Text {"_L1), origin, {} });
        } else if (line == "}"_L1 && !stack.isEmpty()) {
            Open done = stack.takeLast();
            if (done.isText) {
                done.placed.x += done.origin.x();
                done.placed.baseline += done.origin.y();
                ret.append(done.placed);
            }
        } else if (const auto m = property.match(line); m.hasMatch() && !stack.isEmpty()) {
            Placed &placed = stack.last().placed;
            const QString value = m.captured(2);
            placed.raw.insert(m.captured(1), value);
            const double number = value.left(value.indexOf("px"_L1)).toDouble();
            if (m.captured(1) == "text"_L1)
                placed.text = value;
            else if (m.captured(1) == "x"_L1)
                placed.x = number;
            else if (m.captured(1) == "y"_L1)
                placed.baseline = number;
        }
    }
    return ret;
}

static QPsdTextLayerItem *findTextLayer(QPsdExporterTreeItemModel *model, QModelIndex *index)
{
    for (int r = 0; r < model->rowCount(); ++r) {
        *index = model->index(r, 0);
        auto *item = const_cast<QPsdAbstractLayerItem *>(model->layerItem(*index));
        if (item->type() == QPsdAbstractLayerItem::Text)
            return static_cast<QPsdTextLayerItem *>(item);
    }
    return nullptr;
}

// Exports file after edit() changed its text layer and the layer's hint, to
// outDir when the files are to be kept
bool tst_SlintTextMetrics::exportEdited(const QString &file, const Edit &edit, QString *slint, QStringList *report,
                                       const QSizeF &scale, qreal fontScale, const QString &outDir)
{
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(m_zoo + u'/' + file);
    QModelIndex index;
    QPsdTextLayerItem *text = findTextLayer(&model, &index);
    if (!text)
        return false;
    auto hint = model.layerHint(index);
    edit(text, &hint);
    model.setLayerHint(index, hint);

    QTemporaryDir tmp;
    const QDir dir(outDir.isEmpty() ? tmp.path() : outDir);
    auto *plugin = QPsdExporterPlugin::plugin("Slint");
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = QSize(qRound(model.size().width() * scale.width()),
                              qRound(model.size().height() * scale.height()));
    config.fontScaleFactor = fontScale;
    if (!tmp.isValid() || !dir.mkpath(u"."_s) || !plugin->exportTo(&model, dir.path(), config))
        return false;
    QFile f(dir.filePath(u"MainWindow.slint"_s));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return false;
    *slint = QString::fromUtf8(f.readAll());
    report->clear();
    for (const auto &u : plugin->unsupportedAttributes())
        report->append(u.attribute);
    return true;
}

// Lines and the runs in them: one Text each, on the line's baseline, the next
// run where the one before it ends. A line break inside, at the start or at the
// end of a run breaks the line
void tst_SlintTextMetrics::mixedRuns()
{
    QString slint;
    QStringList report;
    QPointF origin;
    double left = 0;
    QVERIFY(exportEdited(u"text/align_left.psd"_s, [&](QPsdTextLayerItem *text, auto *) {
        origin = text->textOrigin();
        left = text->bounds().toRect().left();
        QPsdTextLayerItem::Run big = text->runs().first();
        big.autoLeading = 1.5;
        big.lineHeight = -1;
        big.font.setPointSizeF(20.5);
        QPsdTextLayerItem::Run small = big;
        small.font.setPointSizeF(10);
        small.font.setLetterSpacing(QFont::AbsoluteSpacing, 1.25);
        big.text = u"One "_s;
        small.text = u"two\nthree"_s;
        QPsdTextLayerItem::Run last = big;
        last.text = u"\nfour\n"_s;
        QPsdTextLayerItem::Run end = small;
        end.text = u"five"_s;
        text->setRuns({ big, small, last, end });
    }, &slint, &report));

    const auto texts = placedTexts(slint);
    QCOMPARE(texts.size(), 5);
    const auto text = [&](int i) { return texts.at(i).text; };
    QCOMPARE(text(0), u"\"One \""_s);
    QCOMPARE(text(1), u"\"two\""_s);
    QCOMPARE(text(2), u"\"three\""_s);
    QCOMPARE(text(3), u"\"four\""_s);
    QCOMPARE(text(4), u"\"five\""_s);
    // The leading of a line is the largest of its runs
    const double first = qRound(origin.y());
    QCOMPARE(texts.at(0).baseline, first);
    QCOMPARE(texts.at(1).baseline, first);
    QVERIFY(qAbs(texts.at(2).baseline - (first + 30.75)) <= 1); // ended by last's '\n'
    QCOMPARE_GT(texts.at(3).baseline, texts.at(2).baseline);
    QVERIFY(qAbs(texts.at(4).baseline - texts.at(3).baseline - 15) <= 1);
    // Whole pixels only
    for (const Placed &placed : texts)
        QCOMPARE(placed.baseline, std::round(placed.baseline));

    QCOMPARE(texts.at(0).x, left);
    QFont font(texts.at(0).raw.value(u"font-family"_s).remove(u'"'));
    font.setPixelSize(2050);
    font.setHintingPreference(QFont::PreferNoHinting);
    const double advance = QFontMetricsF(font).horizontalAdvance(u"One "_s) / 100;
    QVERIFY2(qAbs(texts.at(1).x - left - advance) < 0.15,
             qPrintable(u"%1 != %2"_s.arg(texts.at(1).x - left).arg(advance)));
    // Fractions reach the .slint
    QCOMPARE(texts.at(0).raw.value(u"font-size"_s), u"20.5px"_s);
    QCOMPARE(texts.at(1).raw.value(u"letter-spacing"_s), u"1.25px"_s);
    QVERIFY(!slint.contains("Layout {"_L1));
}

// Paragraph spacing counts at a paragraph's end, not at a forced line break
void tst_SlintTextMetrics::paragraphSpacing()
{
    QString slint;
    QStringList report;
    QVERIFY(exportEdited(u"text/align_left.psd"_s, [&](QPsdTextLayerItem *text, auto *) {
        QPsdTextLayerItem::Run run = text->runs().first();
        run.text = u"a\nb"_s;
        run.lineHeight = 30;
        run.spaceBefore = 3;
        run.spaceAfter = 4;
        text->setRuns({ run });
    }, &slint, &report));
    const auto texts = placedTexts(slint);
    QCOMPARE(texts.size(), 2);
    QCOMPARE(texts.at(1).baseline - texts.at(0).baseline, 37.0);
    QVERIFY2(report.isEmpty(), qPrintable(report.join(u", "_s)));
}

// An exported text or color property and a translatable text need a single
// Text for all lines; Slint's own line pitch is reported then
void tst_SlintTextMetrics::oneText_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QStringList>("properties");
    QTest::addColumn<QString>("expected");
    QTest::addColumn<bool>("leading");
    const QStringList exported { u"text"_s, u"color"_s };
    const QStringList tr { u"translatable"_s };
    QTest::newRow("exported line") << u"text/align_left.psd"_s << exported
        << u"in-out property<string> label-text: \"Left Align\";"_s << false;
    QTest::newRow("exported lines") << u"text/leading.psd"_s << exported
        << u"in-out property<string> label-text: \"Line A\\nLine B\\nLine C\";"_s << true;
    QTest::newRow("translatable line") << u"text/align_left.psd"_s << tr << u"text: @tr(\"Left Align\");"_s << false;
    QTest::newRow("translatable lines") << u"text/leading.psd"_s << tr
        << u"text: @tr(\"Line A\\nLine B\\nLine C\");"_s << true;
}

void tst_SlintTextMetrics::oneText()
{
    QFETCH(QString, file);
    QFETCH(QStringList, properties);
    QFETCH(QString, expected);
    QFETCH(bool, leading);

    QString slint;
    QStringList report;
    QVERIFY(exportEdited(file, [&](QPsdTextLayerItem *, auto *hint) {
        hint->id = u"label"_s;
        hint->properties = QSet<QString>(properties.cbegin(), properties.cend());
    }, &slint, &report));
    QVERIFY2(slint.contains(expected), qPrintable(slint));
    const auto texts = placedTexts(slint);
    QCOMPARE(texts.size(), 1);
    if (properties.contains(u"text"_s)) {
        QCOMPARE(texts.first().text, u"root.label-text"_s);
        QCOMPARE(texts.first().raw.value(u"color"_s), u"root.label-color"_s);
    }
    QCOMPARE(report.contains(u"leading"_s), leading);
}

// The one Text an exported property or a translation needs cannot set its
// paragraphs apart: reported, unless the line break is not a paragraph's end
void tst_SlintTextMetrics::oneTextSpacing_data()
{
    QTest::addColumn<QString>("lines");
    QTest::addColumn<QString>("property");
    QTest::addColumn<double>("before");
    QTest::addColumn<double>("after");
    QTest::addColumn<bool>("reported");
    QTest::newRow("text, both") << u"First para\nSecond para"_s << u"text"_s << 20.0 << 20.0 << true;
    QTest::newRow("text, before") << u"First para\nSecond para"_s << u"text"_s << 20.0 << 0.0 << true;
    QTest::newRow("color, after") << u"First para\nSecond para"_s << u"color"_s << 0.0 << 20.0 << true;
    QTest::newRow("translatable") << u"First para\nSecond para"_s << u"translatable"_s << 20.0 << 20.0 << true;
    QTest::newRow("no spacing") << u"First para\nSecond para"_s << u"text"_s << 0.0 << 0.0 << false;
    QTest::newRow("one paragraph") << u"First para\n"_s << u"text"_s << 20.0 << 20.0 << false;
    QTest::newRow("no property") << u"First para\nSecond para"_s << QString() << 20.0 << 20.0 << false;
}

void tst_SlintTextMetrics::oneTextSpacing()
{
    QFETCH(QString, lines);
    QFETCH(QString, property);
    QFETCH(double, before);
    QFETCH(double, after);
    QFETCH(bool, reported);

    QString slint;
    QStringList report;
    QVERIFY(exportEdited(u"text/align_left.psd"_s, [&](QPsdTextLayerItem *text, auto *hint) {
        QPsdTextLayerItem::Run run = text->runs().first();
        run.text = lines;
        run.spaceBefore = before;
        run.spaceAfter = after;
        text->setRuns({ run });
        hint->id = u"label"_s;
        if (!property.isEmpty())
            hint->properties = { property };
    }, &slint, &report));
    const bool two = property.isEmpty() && lines.contains(u"Second"_s);
    QCOMPARE(placedTexts(slint).size(), two ? 2 : 1);
    QCOMPARE(report.count(u"paragraph spacing"_s), reported ? 1 : 0);
}

static double advanceOf(const Placed &placed, const QString &text)
{
    QFont font(placed.raw.value(u"font-family"_s).remove(u'"'));
    font.setPixelSize(2000);
    font.setHintingPreference(QFont::PreferNoHinting);
    return QFontMetricsF(font).horizontalAdvance(text) / 2000
        * placed.raw.value(u"font-size"_s).remove(u"px"_s).toDouble();
}

// The advances, the line pitch and the paragraph spacing follow the size the
// font is drawn with, which the export's font scale and a target of another
// aspect ratio take away from the scale of the document
void tst_SlintTextMetrics::fontScaleRuns_data()
{
    QTest::addColumn<QSizeF>("scale");
    QTest::addColumn<double>("fontScale");
    QTest::addColumn<int>("alignment");
    for (const auto &[name, alignment] : { std::pair("left", Qt::AlignLeft), std::pair("center", Qt::AlignHCenter),
                                           std::pair("right", Qt::AlignRight) }) {
        QTest::addRow("%s, plain", name) << QSizeF(1, 1) << 1.0 << int(alignment);
        QTest::addRow("%s, double", name) << QSizeF(2, 2) << 1.0 << int(alignment);
        QTest::addRow("%s, font 1.5", name) << QSizeF(1, 1) << 1.5 << int(alignment);
        QTest::addRow("%s, font 0.5", name) << QSizeF(1, 1) << 0.5 << int(alignment);
        QTest::addRow("%s, tall", name) << QSizeF(1, 2) << 1.0 << int(alignment);
        QTest::addRow("%s, wide, font 1.5", name) << QSizeF(2, 1) << 1.5 << int(alignment);
    }
}

void tst_SlintTextMetrics::fontScaleRuns()
{
    QFETCH(QSizeF, scale);
    QFETCH(double, fontScale);
    QFETCH(int, alignment);
    const double font = scale.height() * fontScale;

    QString slint;
    QStringList report;
    QRectF bounds;
    QPointF origin;
    double size = 0;
    QVERIFY(exportEdited(u"text/align_left.psd"_s, [&](QPsdTextLayerItem *text, auto *) {
        bounds = text->bounds().toRect();
        origin = text->textOrigin();
        QPsdTextLayerItem::Run first = text->runs().first();
        size = first.font.pointSizeF();
        first.alignment = Qt::Alignment(alignment);
        first.lineHeight = 30;
        first.spaceAfter = 10;
        QPsdTextLayerItem::Run second = first;
        first.text = u"WWWWWWWW "_s;
        second.text = u"MMMM\nnext"_s;
        text->setRuns({ first, second });
    }, &slint, &report, scale, fontScale));
    QVERIFY2(report.isEmpty(), qPrintable(report.join(u", "_s)));

    const auto texts = placedTexts(slint);
    QCOMPARE(texts.size(), 3);
    const auto number = [&](int i, const QString &key) {
        return texts.at(i).raw.value(key).remove(u"px"_s).toDouble();
    };
    QVERIFY(qAbs(number(0, u"font-size"_s) - size * font) < 0.01);
    const double first = advanceOf(texts.at(0), u"WWWWWWWW "_s);
    const double line = first + advanceOf(texts.at(1), u"MMMM"_s);
    QVERIFY2(qAbs(texts.at(1).x - texts.at(0).x - first) < 0.3, qPrintable(slint));
    // The line keeps its alignment point
    const double at = alignment == Qt::AlignRight ? 1 : alignment == Qt::AlignHCenter ? 0.5 : 0;
    const double anchor = (bounds.left() + bounds.width() * at) * scale.width();
    QVERIFY2(qAbs(texts.at(0).x + line * at - anchor) < 0.3, qPrintable(slint));
    // So does the box of the line of one run, which is as wide as its glyphs' scale
    QVERIFY(qAbs(number(2, u"width"_s) - bounds.width() * font) < 0.01);
    QVERIFY(qAbs(texts.at(2).x + number(2, u"width"_s) * at - anchor) < 0.01);

    QCOMPARE(texts.at(0).baseline, double(qRound(origin.y() * scale.height())));
    QCOMPARE(texts.at(1).baseline, texts.at(0).baseline);
    QVERIFY(qAbs(texts.at(2).baseline - texts.at(0).baseline - 40 * font) <= 1);
}

// Paragraph text wraps for the size it is drawn with and loses no word
void tst_SlintTextMetrics::fontScaleParagraph_data()
{
    QTest::addColumn<QSizeF>("scale");
    QTest::addColumn<double>("fontScale");
    QTest::addColumn<QString>("property");
    QTest::newRow("plain") << QSizeF(1, 1) << 1.0 << QString();
    QTest::newRow("font 1.5") << QSizeF(1, 1) << 1.5 << QString();
    QTest::newRow("font 3") << QSizeF(1, 1) << 3.0 << QString();
    QTest::newRow("font 0.5") << QSizeF(1, 1) << 0.5 << QString();
    QTest::newRow("tall") << QSizeF(1, 2) << 1.0 << QString();
    QTest::newRow("wide") << QSizeF(2, 1) << 1.0 << QString();
    QTest::newRow("font 1.5, text") << QSizeF(1, 1) << 1.5 << u"text"_s;
}

void tst_SlintTextMetrics::fontScaleParagraph()
{
    QFETCH(QSizeF, scale);
    QFETCH(double, fontScale);
    QFETCH(QString, property);
    const double font = scale.height() * fontScale;

    QString slint;
    QStringList report;
    QString source;
    QRectF frame;
    double pitch = 0;
    QVERIFY(exportEdited(u"text/paragraph_box.psd"_s, [&](QPsdTextLayerItem *text, auto *hint) {
        frame = text->textFrame();
        const auto run = text->runs().first();
        source = run.text.simplified();
        pitch = (run.lineHeight > 0 ? run.lineHeight : run.autoLeading * run.font.pointSizeF()) * font;
        hint->id = u"label"_s;
        if (!property.isEmpty())
            hint->properties = { property };
    }, &slint, &report, scale, fontScale));

    const auto texts = placedTexts(slint);
    if (!property.isEmpty()) {
        // One Text, which is not cut off at the bottom of the box
        QCOMPARE(texts.size(), 1);
        QCOMPARE(texts.first().raw.value(u"wrap"_s), u"word-wrap"_s);
        QVERIFY(!texts.first().raw.contains(u"height"_s));
        QCOMPARE(report, QStringList { u"leading"_s });
        return;
    }
    QVERIFY2(report.isEmpty(), qPrintable(report.join(u", "_s)));
    QStringList words;
    for (qsizetype i = 0; i < texts.size(); ++i) {
        const Placed &placed = texts.at(i);
        const QString text = QString(placed.text).remove(u'"');
        words.append(text);
        if (placed.raw.contains(u"wrap"_s))
            continue;
        const double width = placed.raw.value(u"width"_s).remove(u"px"_s).toDouble();
        QVERIFY2(advanceOf(placed, text) <= width + 0.5, qPrintable(slint));
        QVERIFY(width <= frame.width() * scale.width() + 0.01 || !text.contains(u' '));
        QVERIFY(qAbs(placed.x - frame.left() * scale.width()) < 0.01);
        if (i > 0)
            QVERIFY(qAbs(placed.baseline - texts.at(i - 1).baseline - pitch) <= 1);
    }
    QCOMPARE(words.join(u' '), source);
}

// A clip or a TouchArea around the text moves its element: the baseline stays
void tst_SlintTextMetrics::wrapped_data()
{
    QTest::addColumn<bool>("clipped");
    QTest::newRow("vector mask") << true;
    QTest::newRow("interactive") << false;
}

void tst_SlintTextMetrics::wrapped()
{
    QFETCH(bool, clipped);
    QString slint;
    QStringList report;
    QPointF origin;
    double left = 0;
    QVERIFY(exportEdited(u"text/align_left.psd"_s, [&](QPsdTextLayerItem *text, auto *hint) {
        origin = text->textOrigin();
        left = text->bounds().toRect().left();
        if (clipped) {
            QPsdAbstractLayerItem::PathInfo mask;
            mask.type = QPsdAbstractLayerItem::PathInfo::Rectangle;
            mask.rect = QRectF(5, 2, 40, 10);
            text->setVectorMask(mask);
        } else {
            hint->id = u"label"_s;
            hint->interactive = true;
        }
    }, &slint, &report));
    QVERIFY2(slint.contains(clipped ? "clip: true;"_L1 : "TouchArea {"_L1), qPrintable(slint));
    const auto texts = placedTexts(slint);
    QCOMPARE(texts.size(), 1);
    QCOMPARE(texts.first().baseline, double(qRound(origin.y())));
    QCOMPARE(texts.first().x, left);
}

// The properties of the first element that `head` opens, without its children
static QHash<QString, QString> elementProperties(const QString &slint, const QString &head)
{
    static const QRegularExpression property(u"^([a-z-]+): (.*);$"_s);
    QHash<QString, QString> ret;
    bool inside = false;
    for (const QString &raw : slint.split(u'\n')) {
        const QString line = raw.trimmed();
        if (!inside) {
            inside = line.startsWith(head) && line.endsWith(u'{');
            continue;
        }
        if (line.endsWith(u'{') || line == "}"_L1)
            break;
        if (const auto m = property.match(line); m.hasMatch())
            ret.insert(m.captured(1), m.captured(2));
    }
    return ret;
}

// A text with the Component hint is a file of its own, whose instance in the
// MainWindow replaces the place its root has: it is drawn where the text
// without the hint is
void tst_SlintTextMetrics::component_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("kind");
    QTest::addColumn<double>("floor"); // of the overlap; 0 where the text is not Photoshop's

    // The floors of overlap_data()
    QTest::newRow("line") << u"text/align_left.psd"_s << QString() << 89.5;
    QTest::newRow("large line") << u"text/large_font.psd"_s << QString() << 93.9;
    QTest::newRow("lines") << u"text/multiline.psd"_s << QString() << 89.6;
    QTest::newRow("paragraph") << u"text/paragraph_box.psd"_s << QString() << 83.4;
    QTest::newRow("exported line") << u"text/align_left.psd"_s << u"exported"_s << 89.5;
    QTest::newRow("interactive line") << u"text/align_left.psd"_s << u"interactive"_s << 89.5;
    QTest::newRow("masked line") << u"text/align_left.psd"_s << u"masked"_s << 89.5;
    QTest::newRow("runs") << u"text/align_left.psd"_s << u"runs"_s << 0.0;
    QTest::newRow("wrapping paragraph") << u"text/paragraph_box.psd"_s << u"natural"_s << 0.0;
    QTest::newRow("rotated") << u"text/rotated.psd"_s << QString() << 0.0;
}

void tst_SlintTextMetrics::component()
{
    QFETCH(QString, file);
    QFETCH(QString, kind);
    QFETCH(double, floor);

    const auto edit = [&](bool component) {
        return [&kind, component](QPsdTextLayerItem *text, QPsdExporterTreeItemModel::ExportHint *hint) {
            if (kind == "runs"_L1) {
                QPsdTextLayerItem::Run first = text->runs().first();
                QPsdTextLayerItem::Run second = first;
                first.text = u"One "_s;
                second.text = u"two\nthree"_s;
                second.color = Qt::red;
                text->setRuns({ first, second });
            } else if (kind == "natural"_L1) {
                QPsdTextLayerItem::Run run = text->runs().first();
                run.lineHeight = -1;
                run.autoLeading = 0; // Slint's own pitch: one wrapping Text
                text->setRuns({ run });
            }
            if (!component)
                return;
            hint->type = QPsdExporterTreeItemModel::ExportHint::Component;
            hint->componentName = u"Label"_s;
            hint->id = u"label"_s;
            if (kind == "exported"_L1 || kind == "masked"_L1)
                hint->properties = { u"text"_s, u"color"_s };
            hint->interactive = kind == "interactive"_L1;
            if (kind == "masked"_L1) {
                // Left out and reported for a component
                QPsdAbstractLayerItem::PathInfo mask;
                mask.type = QPsdAbstractLayerItem::PathInfo::Rectangle;
                mask.rect = QRectF(5, 2, 40, 10);
                text->setVectorMask(mask);
            }
        };
    };
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QString plain;
    QString window;
    QStringList report;
    QVERIFY(exportEdited(file, edit(false), &plain, &report, { 1, 1 }, 1, dir.filePath(u"plain"_s)));
    QVERIFY(exportEdited(file, edit(true), &window, &report, { 1, 1 }, 1, dir.filePath(u"component"_s)));
    QCOMPARE(report.contains(u"vector mask"_s), kind == "masked"_L1);

    QFile label(dir.filePath(u"component/Label.slint"_s));
    QVERIFY(label.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString slint = QString::fromUtf8(label.readAll());
    const auto root = elementProperties(slint, u"export component Label"_s);
    const auto instance = elementProperties(window, u"label := Label"_s);
    QVERIFY2(root.contains(u"y"_s) && instance.contains(u"y"_s), qPrintable(slint + window));
    for (const QString &key : { u"x"_s, u"y"_s, u"width"_s, u"height"_s })
        QCOMPARE(instance.value(key), root.value(key));
    if (kind == "exported"_L1 || kind == "masked"_L1) {
        QVERIFY2(slint.contains("inherits Text {"_L1), qPrintable(slint));
        QVERIFY2(window.contains("in-out property<string> label-text: \"Left Align\";"_L1), qPrintable(window));
        QVERIFY2(window.contains("in-out property<color> label-color: #"_L1), qPrintable(window));
    }

    if (!m_skip.isEmpty())
        QSKIP(qPrintable(m_skip));
    const QImage truth = SlintCapture::decodeImageData(m_zoo + u'/' + file);
    QImage images[2];
    for (int i = 0; i < 2; ++i) {
        const QString out = dir.filePath(i ? u"component"_s : u"plain"_s);
        const auto render = SlintCapture::render(out, out + u".png"_s, m_root, truth.size());
        QVERIFY2(render.ok, qPrintable(render.log.right(2000)));
        images[i] = QImage(out + u".png"_s);
        QVERIFY(SlintCapture::Detail::singleColor(images[i]) == 0); // something is drawn
    }
    const double same = RenderDiff::inkOverlap(images[0], images[1]);
    QVERIFY2(same > 99.99, qPrintable(u"%1\n%2\n%3"_s.arg(same).arg(slint, window)));
    if (floor <= 0)
        return;
    QPSD_REQUIRE_FACES(TextFace::documentMismatch(m_zoo + u'/' + file, TextFace::measuredFaces(true)));
    const double overlap = RenderDiff::inkOverlap(truth, images[1]);
    QVERIFY2(overlap >= floor, qPrintable(u"%1 < %2"_s.arg(overlap).arg(floor)));
}

QTEST_MAIN(tst_SlintTextMetrics)
#include "tst_psdexporter_slint_text_metrics.moc"
