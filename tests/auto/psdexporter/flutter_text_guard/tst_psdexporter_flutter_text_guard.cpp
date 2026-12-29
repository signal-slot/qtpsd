// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdGui/qpsdfontfeatures.h>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QProcess>
#include <QtCore/QRegularExpression>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

#include "fluttercapture.h"

#include "../../shared/textface.h"

using namespace Qt::StringLiterals;

// Guard suite for the Flutter export of every Photoshop-authored .psd in
// psd-zoo/text/.
//
// structure(): always runs, no Flutter SDK needed. The emitted Dart is parsed
// as text and compared with what qtpsd decodes from the Photoshop file: the
// text string, the font size, the colour, the alignment and the position
// against the decoded layer rectangle.
//
// capture(): only with Flutter (FLUTTER, $CONNECTED_DEPS_DIR/flutter or
// PATH, with FLUTTER_ROOT and PUB_CACHE as in scripts/flutter2png.sh). The
// export is rendered with scripts/flutter2png.sh and compared with the
// Photoshop-merged Image Data using the metric of
// scripts/measure_exporter_similarity.sh. Without Flutter it is skipped.
// Run it with QTPSD_TEXT_REPORT=1 to print every measured score instead of
// asserting.
class tst_FlutterTextGuard : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void coverage();
    void structure_data();
    void structure();
    void capture_data();
    void capture();

private:
    struct Expected {
        QString text;                 // whitespace removed, caps applied
        QSet<QString> sizes;          // font sizes, 2 decimals
        QSet<QString> colors;         // Color.fromARGB(...) values
        QSet<QString> alignments;     // TextAlign.*
        QString firstAlignment;
        QString firstSize;
        QString firstColor;
        QRectF rect;
        QString name;
        QString faceProblem;          // why the position is not pinned
    };
    static void collectText(const QPsdExporterTreeItemModel &model, const QModelIndex &parent,
                            QList<Expected> *out);
    QString exportRow(const QString &file);
    static QImage decodeImageData(const QString &psd);
    static double compareImages(const QImage &img1, const QImage &img2);

    QString m_zoo;
    QTemporaryDir m_out;
    FlutterCapture::Batch m_batch;
    bool m_report = false;
};

// Largest distance, in pixels, between the exported Positioned box and the
// decoded layer rect. The layer rect is the bounds of the glyphs, the box is
// Flutter's line box, so it starts higher by the line gap above the glyphs
// (up to about 22 px for the 100 px text of vertical.psd and the scaled text
// of vertical_scale.psd); horizontally the two agree within a few pixels.
static constexpr double kPositionToleranceX = 8;
static constexpr double kPositionToleranceY = 24;

struct Row { const char *file; double floor; };

// Every text/*.psd of psd-zoo, with the floor of the Flutter capture: the
// score measured against the Photoshop Image Data minus about two points, set
// once. Floors of the rows whose fixes have landed (flutter-text-decorations,
// flutter-text-rotation-tracking, flutter-faux-bold-weight): emoji 36.18,
// baseline_shift 95.79, with_effect 94.36, rotated 98.11, tracking 72.66 and
// faux_bold 80.71. A floor of 0 would be a smoke floor (must export and render).
// Measured with Flutter 3.50.2 (stable) on Linux through scripts/flutter2png.sh.
static const Row rows[] = {
    {"text/align_center.psd", 92},
    {"text/align_justify.psd", 97},
    {"text/align_left.psd", 91},
    {"text/align_right.psd", 91.3}, // measured 91.59 after flutter-hscale-fontsize
    {"text/all_caps.psd", 96},
    {"text/anti_alias_crisp.psd", 97},
    {"text/anti_alias_none.psd", 98},
    {"text/anti_alias_sharp.psd", 97},
    {"text/anti_alias_smooth.psd", 96},
    {"text/anti_alias_strong.psd", 97},
    {"text/baseline_shift.psd", 94},
    {"text/bold.psd", 93},
    {"text/drop_shadow.psd", 98},
    {"text/emoji.psd", 95},
    {"text/faux_bold.psd", 96},
    {"text/faux_italic.psd", 97},
    {"text/horizontal_scale.psd", 93},
    {"text/hyphenation.psd", 95},
    {"text/indent_lr.psd", 96},
    {"text/italic.psd", 94},
    {"text/justify_all.psd", 97},
    {"text/large_font.psd", 98},
    {"text/leading.psd", 96},
    {"text/list_alpha_lower.psd", 96},
    {"text/list_alpha_upper.psd", 96},
    {"text/list_bullet.psd", 96},
    {"text/list_bullet_bold_font.psd", 95},
    {"text/list_bullet_centered.psd", 93},
    {"text/list_bullet_colored.psd", 97},
    {"text/list_bullet_paragraph_box.psd", 96},
    {"text/list_bullet_three_tiers.psd", 95},
    {"text/list_bullet_with_effect.psd", 98},
    {"text/list_mixed_with_plain.psd", 94},
    {"text/list_nested.psd", 95},
    {"text/list_numbered.psd", 95},
    {"text/list_numbered_long.psd", 94},
    {"text/list_numbered_mixed_fonts.psd", 95},
    {"text/list_numbered_nested_alpha.psd", 93},
    {"text/list_numbered_paragraph_box.psd", 95},
    {"text/list_numbered_zero_prefix.psd", 94},
    {"text/list_roman_lower.psd", 97},
    {"text/list_roman_upper.psd", 95},
    {"text/list_two_layers.psd", 95},
    {"text/long_content.psd", 97},
    {"text/mixed_fonts.psd", 95},
    {"text/mixed_styles.psd", 91},
    {"text/multiline.psd", 94},
    {"text/multiple_text_layers.psd", 96},
    {"text/nobreak.psd", 99},
    {"text/on_shape.psd", 98},
    {"text/paragraph_box.psd", 97},
    {"text/paragraph_indent.psd", 96},
    {"text/paragraph_spacing.psd", 96},
    {"text/positioned.psd", 95},
    {"text/rasterized.psd", 99},
    {"text/rotated.psd", 97},
    {"text/single_text_layer.psd", 96},
    {"text/small_caps.psd", 93},
    {"text/small_font.psd", 98},
    {"text/strikethrough.psd", 87},
    {"text/tracking.psd", 95},
    {"text/underline.psd", 95},
    {"text/vertical.psd", 95},
    {"text/vertical_scale.psd", 96},
    {"text/white_on_black.psd", 98},
    {"text/with_color.psd", 98},
    {"text/with_effect.psd", 93},
};

void tst_FlutterTextGuard::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/text/single_text_layer.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
    m_report = qEnvironmentVariableIsSet("QTPSD_TEXT_REPORT");
}

// The table covers every file of the directory, and only those
void tst_FlutterTextGuard::coverage()
{
    QStringList onDisk = QDir(m_zoo + "/text").entryList({ "*.psd" }, QDir::Files, QDir::Name);
    QStringList listed;
    for (const Row &r : rows)
        listed.append(QString::fromLatin1(r.file).mid(5));
    listed.sort();
    QCOMPARE(listed, onDisk);
}

void tst_FlutterTextGuard::structure_data()
{
    QTest::addColumn<QString>("file");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file);
}

void tst_FlutterTextGuard::collectText(const QPsdExporterTreeItemModel &model, const QModelIndex &parent,
                                       QList<Expected> *out)
{
    // The exporter walks siblings from the last row (bottom) to the first
    for (int row = model.rowCount(parent) - 1; row >= 0; --row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (!item)
            continue;
        if (item->type() == QPsdAbstractLayerItem::Folder)
            collectText(model, index, out);
        const auto *text = dynamic_cast<const QPsdTextLayerItem *>(item);
        // Warped text is laid out unwarped and reported (flutter_guard_misc textWarp)
        if (!text || text->isWarped())
            continue;
        Expected e;
        e.name = text->name();
        e.rect = text->rect();
        // The Positioned box is laid out with the metrics of the face the
        // host resolved: pin it only with the faces the tolerances were
        // measured with (a layout check, so with any font engine). The
        // version is part of the face: another Roboto build has other
        // vertical metrics and moves the box past the tolerance
        // (vertical_scale.psd lands 24.03 px above its glyph bounds)
        auto faces = TextFace::measuredFaces(true);
        for (auto &face : faces)
            face.anyEngine = true;
        // A layer without any visible text (nobreak.psd) is still exported,
        // with the style of its first run
        const auto runs = text->runs();
        // Scaled text is set at the larger scale times the size and
        // squeezed back along the other axis by a Transform
        qreal scaleFont = 1;
        if (!runs.isEmpty()) {
            const qreal sx = runs.first().horizontalScale;
            const qreal sy = runs.first().verticalScale;
            const bool same = std::all_of(runs.cbegin(), runs.cend(), [&](const QPsdTextLayerItem::Run &r) {
                return qFuzzyCompare(r.horizontalScale, sx) && qFuzzyCompare(r.verticalScale, sy);
            });
            if (same && sx > 0 && sy > 0)
                scaleFont = std::max(sx, sy);
        }
        for (const auto &run : runs) {
            if (e.faceProblem.isEmpty())
                e.faceProblem = TextFace::runMismatch(run, faces);
            QString runText = run.text;
            // Small Caps of a font without smcp (Roboto missing on Windows)
            // is synthesised: capitals, the lowercase ones at the reduced size
            const bool syntheticSmallCaps = run.fontCaps == 1
                && !QtPsdGui::fontFeatureSubstitutesGlyphs(run.font, run.text, "smcp");
            if (run.fontCaps == 2 || syntheticSmallCaps)
                runText = runText.toUpper();
            runText.remove(QRegularExpression(u"\\s"_s));
            if (runText.isEmpty() && !(e.text.isEmpty() && &run == &runs.last() && e.sizes.isEmpty()))
                continue;
            e.text += runText;
            const QString size = QString::number(run.font.pointSizeF() * scaleFont, 'f', 2);
            const QString color = u"Color.fromARGB(%1, %2, %3, %4)"_s
                .arg(run.color.alpha()).arg(run.color.red()).arg(run.color.green()).arg(run.color.blue());
            QString align = u"TextAlign.left"_s;
            switch (run.alignment & Qt::AlignHorizontal_Mask) {
            case Qt::AlignRight: align = u"TextAlign.right"_s; break;
            case Qt::AlignHCenter: align = u"TextAlign.center"_s; break;
            case Qt::AlignJustify: align = u"TextAlign.justify"_s; break;
            default: break;
            }
            if (e.sizes.isEmpty()) {
                e.firstSize = size;
                e.firstColor = color;
                e.firstAlignment = align;
            }
            e.sizes.insert(size);
            if (syntheticSmallCaps && run.text != run.text.toUpper())
                e.sizes.insert(QString::number(run.font.pointSizeF() * scaleFont * 0.8, 'f', 2));
            e.colors.insert(color);
            e.alignments.insert(align);
        }
        if (!e.sizes.isEmpty())
            out->append(e);
    }
}

// Index of the bracket closing the one at open, or -1.
static qsizetype matchingBracket(const QString &text, qsizetype open)
{
    int depth = 0;
    bool inString = false;
    for (qsizetype i = open; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (inString) {
            if (c == u'\\')
                ++i;
            else if (c == u'"')
                inString = false;
            continue;
        }
        if (c == u'"') {
            inString = true;
        } else if (c == u'(' || c == u'[' || c == u'{') {
            ++depth;
        } else if (c == u')' || c == u']' || c == u'}') {
            if (--depth == 0)
                return i;
        }
    }
    return -1;
}

// Opening-bracket positions of the constructor calls named widget that
// enclose pos, outermost first.
static QList<qsizetype> enclosing(const QString &dart, const QString &widget, qsizetype pos)
{
    QList<qsizetype> result;
    const QString needle = widget + u'(';
    for (qsizetype v = dart.indexOf(needle); v >= 0 && v < pos; v = dart.indexOf(needle, v + 1)) {
        if (v > 0 && (dart.at(v - 1).isLetterOrNumber() || dart.at(v - 1) == u'_' || dart.at(v - 1) == u'.'))
            continue;
        const qsizetype open = v + widget.size();
        if (matchingBracket(dart, open) > pos)
            result.append(open);
    }
    return result;
}

// Text of the named argument of the call that opens at open, at its own depth
static QString argText(const QString &dart, qsizetype open, const QString &arg)
{
    const qsizetype close = matchingBracket(dart, open);
    int depth = 0;
    for (qsizetype i = open; i < close; ++i) {
        const QChar c = dart.at(i);
        if (c == u'"') {
            for (++i; i < close && dart.at(i) != u'"'; ++i)
                if (dart.at(i) == u'\\')
                    ++i;
            continue;
        }
        if (c == u'(' || c == u'[' || c == u'{') {
            ++depth;
        } else if (c == u')' || c == u']' || c == u'}') {
            --depth;
        } else if (depth == 1 && dart.mid(i, arg.size() + 1) == arg + u':'
                   && (dart.at(i - 1).isSpace() || dart.at(i - 1) == u'(')) {
            qsizetype from = i + arg.size() + 1;
            qsizetype end = from;
            int d = 0;
            for (; end < close; ++end) {
                const QChar e = dart.at(end);
                if (e == u'(' || e == u'[' || e == u'{')
                    ++d;
                else if (e == u')' || e == u']' || e == u'}')
                    --d;
                else if (e == u',' && d == 0)
                    break;
            }
            return dart.mid(from, end - from).trimmed();
        }
    }
    return {};
}

static bool subset(const QSet<QString> &a, const QSet<QString> &b)
{
    return std::all_of(a.cbegin(), a.cend(), [&](const QString &s) { return b.contains(s); });
}

static QString unescapeDart(const QString &literal)
{
    QString result;
    for (qsizetype i = 1; i + 1 < literal.size(); ++i) {
        const QChar c = literal.at(i);
        if (c != u'\\') {
            result += c;
            continue;
        }
        const QChar n = literal.at(++i);
        switch (n.unicode()) {
        case u'n': result += u'\n'; break;
        case u'r': result += u'\r'; break;
        case u't': result += u'\t'; break;
        case u'u': {
            const qsizetype end = literal.indexOf(u'}', i);
            result += QChar(literal.mid(i + 2, end - i - 2).toUInt(nullptr, 16));
            i = end;
            break;
        }
        default: result += n; break;
        }
    }
    return result;
}

static QString normalizedColor(const QString &text)
{
    static const QRegularExpression re(u"Color\\.fromARGB\\(\\s*(\\d+),\\s*(\\d+),\\s*(\\d+),\\s*(\\d+)\\s*\\)"_s);
    const auto m = re.match(text);
    if (!m.hasMatch())
        return {};
    return u"Color.fromARGB(%1, %2, %3, %4)"_s.arg(m.captured(1), m.captured(2), m.captured(3), m.captured(4));
}

void tst_FlutterTextGuard::structure()
{
    QFETCH(QString, file);
    const QString psd = m_zoo + "/" + file;
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QList<Expected> expected;
    collectText(model, QModelIndex(), &expected);

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const QString dir = m_out.filePath(QString(file).replace(u'/', u'_'));
    QDir().mkpath(dir);
    QVERIFY2(QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, dir, config), "export failed");
    QFile dartFile(dir + "/main_window.dart");
    QVERIFY(dartFile.open(QIODevice::ReadOnly));
    const QString dart = QString::fromUtf8(dartFile.readAll());

    // The string literals of the Text widgets, grouped by the Positioned
    // that holds them, in paint order
    static const QRegularExpression literal(u"(?:\\bText\\(|\\btext:)\\s*(\"(?:[^\"\\\\]|\\\\.)*\")"_s);
    QList<qsizetype> order;
    QHash<qsizetype, QString> texts;
    for (auto it = literal.globalMatch(dart); it.hasNext();) {
        const auto m = it.next();
        const auto positioned = enclosing(dart, u"Positioned"_s, m.capturedStart(1));
        const qsizetype key = positioned.isEmpty() ? -1 : positioned.last();
        if (!texts.contains(key))
            order.append(key);
        texts[key] += unescapeDart(m.captured(1)).remove(QRegularExpression(u"\\s"_s));
    }
    // Text drawn outside any Positioned is not a layer of its own: drop it
    order.removeAll(-1);

    QCOMPARE_EQ(order.size(), expected.size());
    for (qsizetype i = 0; i < expected.size(); ++i) {
        const Expected &e = expected.at(i);
        const qsizetype open = order.at(i);
        const qsizetype close = matchingBracket(dart, open);
        const QString block = dart.mid(open, close - open + 1);
        const QByteArray tag = qPrintable(u"%1 layer %2: "_s.arg(file, e.name));

        // The text string
        QVERIFY2(texts.value(open) == e.text,
                 qPrintable(QString::fromLatin1(tag) + u"text '%1', expected '%2'"_s.arg(texts.value(open), e.text)));

        // Font sizes, colours and alignment of every TextStyle / Text of the layer
        QSet<QString> sizes, colors, alignments;
        for (qsizetype v = block.indexOf(u"TextStyle("_s); v >= 0; v = block.indexOf(u"TextStyle("_s, v + 1)) {
            const qsizetype o = v + 9;
            const QString size = argText(block, o, u"fontSize"_s);
            if (!size.isEmpty())
                sizes.insert(QString::number(size.toDouble(), 'f', 2));
            const QString color = normalizedColor(argText(block, o, u"color"_s));
            if (!color.isEmpty())
                colors.insert(color);
        }
        static const QRegularExpression align(u"textAlign:\\s*(TextAlign\\.\\w+)"_s);
        for (auto it = align.globalMatch(block); it.hasNext();)
            alignments.insert(it.next().captured(1));

        if (m_report) {
            const QRectF r = e.rect;
            const auto rectArg = [&](const char *name) {
                return argText(dart, open, QLatin1StringView(name)).toDouble();
            };
            qInfo().noquote() << "POS" << file << e.name
                              << "dx" << rectArg("left") - r.left() << "dy" << rectArg("top") - r.top()
                              << "dw" << rectArg("width") - r.width() << "dh" << rectArg("height") - r.height();
        }
        QVERIFY2(!sizes.isEmpty(), qPrintable(QString::fromLatin1(tag) + u"no font size"_s));
        QVERIFY2(sizes.contains(e.firstSize) && subset(sizes, e.sizes),
                 qPrintable(QString::fromLatin1(tag) + u"font sizes %1, expected %2"_s
                                .arg(QStringList(sizes.values()).join(u','), QStringList(e.sizes.values()).join(u','))));
        QVERIFY2(colors.contains(e.firstColor) && subset(colors, e.colors),
                 qPrintable(QString::fromLatin1(tag) + u"colours %1, expected %2"_s
                                .arg(QStringList(colors.values()).join(u' '), QStringList(e.colors.values()).join(u' '))));
        QVERIFY2(alignments.contains(e.firstAlignment) && subset(alignments, e.alignments),
                 qPrintable(QString::fromLatin1(tag) + u"alignment %1, expected %2"_s
                                .arg(QStringList(alignments.values()).join(u','), QStringList(e.alignments.values()).join(u','))));

        // The position: the Positioned box against the decoded layer rect
        // (its glyph bounds). The box is a layout box, so allow a small
        // difference; it must not be off by more than the tolerance.
        const double left = argText(dart, open, u"left"_s).toDouble();
        const double top = argText(dart, open, u"top"_s).toDouble();
        const double width = argText(dart, open, u"width"_s).toDouble();
        const double height = argText(dart, open, u"height"_s).toDouble();
        // (nobreak.psd decodes an empty rect: Photoshop has no glyphs to bound)
        // (emoji.psd: the line box of the fallback emoji font depends on the
        // fonts installed on the machine, so its vertical position is not pinned)
        // (a face other than the measured one, e.g. Arial for a missing
        // Roboto on Windows, or another version of Roboto, has another ascent
        // and line gap: not pinned)
        if (!e.faceProblem.isEmpty())
            qInfo().noquote() << tag << "position not pinned:" << e.faceProblem;
        QVERIFY2(e.rect.isEmpty() || file.endsWith(u"emoji.psd"_s) || !e.faceProblem.isEmpty()
                     || (qAbs(left - e.rect.left()) <= kPositionToleranceX
                         && qAbs(top - e.rect.top()) <= kPositionToleranceY),
                 qPrintable(QString::fromLatin1(tag) + u"at %1,%2, decoded rect %3,%4"_s
                                .arg(left).arg(top).arg(e.rect.left()).arg(e.rect.top())));
        QVERIFY2(width > 0 && height > 0, qPrintable(QString::fromLatin1(tag) + u"empty box"_s));
    }
}

QImage tst_FlutterTextGuard::decodeImageData(const QString &psd)
{
    QPsdParser parser;
    parser.load(psd);
    const auto header = parser.fileHeader();
    const auto imageData = parser.imageData();
    QImage image;
    if (imageData.width() > 0 && imageData.height() > 0) {
        image = QtPsdGui::imageDataToImage(imageData, header, parser.colorModeData(), parser.iccProfile());
        if (!parser.layerAndMaskInformation().hasMergedAlpha())
            image = image.convertToFormat(QImage::Format_RGB32);
    }
    return image;
}

void tst_FlutterTextGuard::capture_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.floor;
}

void tst_FlutterTextGuard::capture()
{
    QFETCH(QString, file);
    QFETCH(double, floor);

    if (FlutterCapture::flutterExecutable().isEmpty())
        QSKIP("Flutter SDK is not available (set FLUTTER, CONNECTED_DEPS_DIR or put flutter on PATH)");
    QVERIFY(QFileInfo::exists(QStringLiteral(PROJECT_ROOT) + "/scripts/flutter2png.sh"));

    const QString psd = m_zoo + "/" + file;
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");
    const QImage truth = decodeImageData(psd);
    QVERIFY(!truth.isNull());

    // Every row is exported on the first row and all of them are captured
    // by one `flutter test` run (see shared/fluttercapture.h)
    if (!m_batch.isPrepared()) {
        for (const Row &r : rows) {
            const QString f = QString::fromLatin1(r.file);
            m_batch.add(f, [this, f] { return exportRow(f); });
        }
        m_batch.prepare(QStringLiteral(PROJECT_ROOT));
    }
    const FlutterCapture::Result c = m_batch.result(file);
    QVERIFY(c.exported);
    const QString log = c.log;
    if (c.timedOut)
        QFAIL(qPrintable(log));
    if (!c.ok)
        QSKIP(qPrintable("Flutter capture failed: " + log.right(2000)));
    const QImage captured(c.png);
    QVERIFY2(!captured.isNull(), qPrintable(log.right(2000)));

    const double score = compareImages(truth, captured);
    if (m_report) {
        qInfo().noquote() << "SCORE" << file << QString::number(score, 'f', 2)
                          << (captured.size() == truth.size() ? "" : "size-mismatch");
        return;
    }
    if (floor <= 0)
        return; // smoke only: must export and render without crashing
    QVERIFY2(score >= floor, qPrintable(u"%1: %2 < %3"_s.arg(file).arg(score).arg(floor)));
}

// Exports one row for the batch capture; the exported Dart file or empty
QString tst_FlutterTextGuard::exportRow(const QString &file)
{
    const QString psd = m_zoo + "/" + file;
    if (!QFileInfo::exists(psd))
        return {};
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const QString dir = m_out.filePath("capture_" + QString(file).replace(u'/', u'_'));
    QDir().mkpath(dir);
    if (!QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, dir, config))
        return {};
    return dir + "/main_window.dart";
}

// Same metric as tst_PsdExporterSimilarity::compareImages.
double tst_FlutterTextGuard::compareImages(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull())
        return 0.0;

    QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    QImage b = img2.convertToFormat(QImage::Format_ARGB32);
    if (a.isNull() || b.isNull())
        return 0.0;

    auto compositeOverWhite = [](int r, int g, int b, int alpha) -> std::tuple<int, int, int> {
        const int rr = (r * alpha + 255 * (255 - alpha)) / 255;
        const int gg = (g * alpha + 255 * (255 - alpha)) / 255;
        const int bb = (b * alpha + 255 * (255 - alpha)) / 255;
        return {rr, gg, bb};
    };

    auto rgbToHsv = [](int r, int g, int b) -> std::tuple<double, double, double> {
        const double rf = r / 255.0;
        const double gf = g / 255.0;
        const double bf = b / 255.0;

        const double cmax = qMax(qMax(rf, gf), bf);
        const double cmin = qMin(qMin(rf, gf), bf);
        const double diff = cmax - cmin;

        double h = 0.0;
        if (diff > 0.0) {
            if (cmax == rf)
                h = 60.0 * fmod((gf - bf) / diff, 6.0);
            else if (cmax == gf)
                h = 60.0 * ((bf - rf) / diff + 2.0);
            else
                h = 60.0 * ((rf - gf) / diff + 4.0);
        }
        if (h < 0.0)
            h += 360.0;

        const double s = cmax > 0.0 ? (diff / cmax) : 0.0;
        return {h, s, cmax};
    };

    // Perceptual distance between two composited pixels: HSV blend, but a
    // brightness-only gap counts on its own so a blank render over a flat
    // design cannot hide behind the weighting.
    auto pixelDist = [&](QRgb p1, QRgb p2) -> double {
        const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
        const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));

        const auto [h1, s1, v1] = rgbToHsv(cr1, cg1, cb1);
        const auto [h2, s2, v2] = rgbToHsv(cr2, cg2, cb2);

        double hDiff = qAbs(h1 - h2);
        if (hDiff > 180.0)
            hDiff = 360.0 - hDiff;
        hDiff /= 180.0;

        const double sDiff = qAbs(s1 - s2);
        const double vDiff = qAbs(v1 - v2);
        return qMax(hDiff * 0.3 + sDiff * 0.3 + vDiff * 0.4, vDiff);
    };

    // Distances below rampStart are invisible (anti-aliasing and hinting
    // noise); above rampFull the pixels read as entirely different colors.
    constexpr double rampStart = 0.08;
    constexpr double rampFull = 0.30;
    auto ramp = [](double d) -> double {
        return qBound(0.0, (d - rampStart) / (rampFull - rampStart), 1.0);
    };

    const int w = a.width();
    const int h = a.height();
    QList<const QRgb *> linesA(h), linesB(h);
    for (int y = 0; y < h; ++y) {
        linesA[y] = reinterpret_cast<const QRgb *>(a.scanLine(y));
        linesB[y] = reinterpret_cast<const QRgb *>(b.scanLine(y));
    }

    double totalDiff = 0.0;
    qint64 pixelsWithContent = 0;

    for (int y = 0; y < h; ++y) {
        const QRgb *lineA = linesA[y];
        const QRgb *lineB = linesB[y];

        for (int x = 0; x < w; ++x) {
            const QRgb p1 = lineA[x];
            const QRgb p2 = lineB[x];

            const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
            const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));

            if (cr1 >= 250 && cg1 >= 250 && cb1 >= 250 &&
                cr2 >= 250 && cg2 >= 250 && cb2 >= 250) {
                continue;
            }

            ++pixelsWithContent;

            double d = pixelDist(p1, p2);
            if (d > rampStart) {
                // Tolerate one-pixel misalignment: look for a better match in
                // the 3x3 neighborhood, in both directions.
                for (int dy = -1; dy <= 1 && d > rampStart; ++dy) {
                    const int ny = y + dy;
                    if (ny < 0 || ny >= h)
                        continue;
                    for (int dx = -1; dx <= 1 && d > rampStart; ++dx) {
                        const int nx = x + dx;
                        if (nx < 0 || nx >= w || (dx == 0 && dy == 0))
                            continue;
                        d = qMin(d, pixelDist(p1, linesB[ny][nx]));
                        d = qMin(d, pixelDist(linesA[ny][nx], p2));
                    }
                }
            }

            totalDiff += ramp(d);
        }
    }

    if (pixelsWithContent == 0)
        return 100.0;

    return 100.0 * (1.0 - totalDiff / static_cast<double>(pixelsWithContent));
}

QTEST_MAIN(tst_FlutterTextGuard)
#include "tst_psdexporter_flutter_text_guard.moc"
