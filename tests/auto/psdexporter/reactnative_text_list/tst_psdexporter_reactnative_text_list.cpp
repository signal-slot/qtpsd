// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "reactnativereport.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QFontDatabase>
#include <QtTest/QtTest>

#include <cmath>

using namespace Qt::StringLiterals;

// Guard of the list markers and indents of the React Native exporter,
// outputListItems() and listGeometries() in
// src/plugins/psdexporter/reactnative/reactnative.cpp:
//  - a bullet shape (dot, square, ring) is a View laid out on the item's
//    baseline and moved to Photoshop's place by its transform, as layout
//    rounds to whole pixels;
//  - a bullet's column is as wide as the glyph Photoshop takes it from: the
//    text's own font's, else Times New Roman's;
//  - numbers, letters and roman numerals are <Text>s at the list's start,
//    the item texts start behind the widest one.
//
// render() compares the ink centres of each marker and of each item text with
// the file's Photoshop Image Data, the only ground truth. The project score
// alone does not show such offsets: its one-pixel search accepts a shape half
// a pixel away (list_bullet scored 95.45 with its dots 0.47 px off and 94.77
// with them in place). It QSKIPs without the capture toolchain
// (tools/reactnative_capture) or Roboto, the psd-zoo text font.
// QTPSD_REACTNATIVE_REPORT=1 prints the numbers instead of asserting.
class tst_ReactNativeTextList : public QObject
{
    Q_OBJECT
private slots:
    void structure_data() { addRows(); }
    void structure();
    void render_data() { addRows(); }
    void render();

private:
    static void addRows();
};

namespace {

struct ListRow {
    const char *file;
    int shapes;      // bullets drawn as Views
    double floor;    // measured project score minus 1.5
    double mae;      // measured mean absolute error plus a tenth
    double markerDx; // largest horizontal offset of a marker's centre (px)
};

const ListRow listRows[] = {
    { "text/list_roman_upper.psd", 0, 90.9, 0.0041, 0.45 },          // 92.44, 0.00369, 0.30
    { "text/list_roman_lower.psd", 0, 91.8, 0.0047, 0.45 },          // 93.39, 0.00420, 0.26
    { "text/list_numbered.psd", 0, 92.3, 0.0046, 0.25 },             // 93.85, 0.00410, 0.09
    { "text/list_alpha_lower.psd", 0, 92.4, 0.0046, 0.30 },          // 93.91, 0.00415, 0.16
    { "text/list_numbered_zero_prefix.psd", 0, 93.2, 0.0053, 0.30 }, // 94.78, 0.00474, 0.14
    { "psb/text_list.psb", 0, 92.3, 0.0046, 0.25 },                  // 93.85, 0.00410, 0.09
    // The three below and list_nested, before the shapes were placed by
    // their transform: 0.31, 0.47, 0.39 (and 0.76 down) and 0.31 px off
    { "text/list_bullet_three_tiers.psd", 5, 93.8, 0.0045, 0.27 },   // 95.32, 0.00409, 0.19
    { "text/list_bullet.psd", 3, 93.2, 0.0042, 0.25 },               // 94.77, 0.00375, 0.01
    { "text/list_bullet_bold_font.psd", 3, 95.0, 0.0040, 0.25 },     // 96.53, 0.00357, 0.10
    { "text/list_nested.psd", 4, 94.5, 0.0040, 0.25 },               // 96.00, 0.00357, 0.09
    { "text/list_bullet_paragraph_box.psd", 3, 95.4, 0.0154, 0.25 }, // 96.99, 0.01396, 0.02
};

// Largest offsets of a marker's centre down and of an item text's centre
// across (px). The capture sets hinted glyphs on whole pixels, Photoshop does
// not: measured 0.48 (a bullet) and 0.79
constexpr double markerDyLimit = 0.55;
constexpr double textDxLimit = 0.95;

using Span = std::pair<int, int>; // first and last, inclusive

// The ink (black on white: 255 - grey) of the image
struct Ink {
    int w = 0, h = 0;
    QList<int> v;
    explicit Ink(const QImage &image)
        : w(image.width()), h(image.height())
    {
        v.reserve(qsizetype(w) * h);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x)
                v.append(255 - qGray(image.pixel(x, y)));
        }
    }
    int at(int x, int y) const { return v.at(qsizetype(y) * w + x); }
};

// Stretches of `sums` with ink, joined over blanks of up to `gap`
QList<Span> stretches(const QList<int> &sums, int gap)
{
    QList<Span> ret;
    for (int i = 0; i < sums.size(); ++i) {
        if (sums.at(i) <= 40)
            continue;
        if (!ret.isEmpty() && i - ret.last().second <= gap + 1)
            ret.last().second = i;
        else
            ret.append({ i, i });
    }
    return ret;
}

QList<Span> inkLines(const Ink &ink)
{
    QList<int> sums(ink.h);
    for (int y = 0; y < ink.h; ++y) {
        for (int x = 0; x < ink.w; ++x)
            sums[y] += ink.at(x, y);
    }
    return stretches(sums, 0);
}

// The marker and the text of a line: the list gap (18 px) is wider than any
// space within them
QList<Span> lineParts(const Ink &ink, const Span &line)
{
    QList<int> sums(ink.w);
    for (int x = 0; x < ink.w; ++x) {
        for (int y = line.first; y <= line.second; ++y)
            sums[x] += ink.at(x, y);
    }
    return stretches(sums, 9);
}

QPointF inkCentre(const Ink &ink, const Span &xs, const Span &ys)
{
    double sum = 0, sx = 0, sy = 0;
    for (int y = ys.first; y <= ys.second; ++y) {
        for (int x = xs.first; x <= xs.second; ++x) {
            const double a = ink.at(x, y);
            sum += a;
            sx += a * x;
            sy += a * y;
        }
    }
    return sum > 0 ? QPointF(sx / sum, sy / sum) : QPointF();
}

QString readComponents(const QString &exportDir)
{
    QString all;
    QDirIterator it(exportDir + u"/components"_s, { u"*.tsx"_s }, QDir::Files);
    while (it.hasNext()) {
        QFile f(it.next());
        if (f.open(QIODevice::ReadOnly | QIODevice::Text))
            all += QString::fromUtf8(f.readAll());
    }
    return all;
}

} // namespace

void tst_ReactNativeTextList::addRows()
{
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR "/text")))
        QSKIP("psd-zoo submodule is not checked out");
    QTest::addColumn<int>("row");
    for (int i = 0; i < int(std::size(listRows)); ++i)
        QTest::newRow(listRows[i].file) << i;
}

// Every bullet shape is a View with whole-pixel layout and a transform, and
// nothing is rasterized
void tst_ReactNativeTextList::structure()
{
    QFETCH(int, row);
    const ListRow &r = listRows[row];
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(QStringLiteral(PSD_ZOO_DIR "/") + QLatin1StringView(r.file));
    QVERIFY(model.rowCount() > 0);
    QPsdExporterPlugin *plugin = QPsdExporterPlugin::plugin("ReactNative");
    QVERIFY(plugin);
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(plugin->exportTo(&model, out.path(), config));
    QCOMPARE(ReactNativeReport::compositeRasters(out.path()), QStringList());

    static const QRegularExpression shapeRe(
        u"left: -?\\d+,\\s+top: -?\\d+,\\s+width: [\\d.]+,\\s+height: [\\d.]+,\\s+"
        "transform: \\[\\{ translateX: -?[\\d.]+ \\}, \\{ translateY: -[\\d.]+ \\}\\],"_s);
    int shapes = 0;
    const QString tsx = readComponents(out.path());
    for (auto it = shapeRe.globalMatch(tsx); it.hasNext(); it.next())
        ++shapes;
    QCOMPARE(shapes, r.shapes);
}

void tst_ReactNativeTextList::render()
{
    QFETCH(int, row);
    const ListRow &r = listRows[row];
    QString reason;
    if (!ReactNativeCapture::toolchainAvailable(&reason))
        QSKIP(qPrintable(reason));
    if (!QFontDatabase::families().contains(u"Roboto"_s))
        QSKIP("Roboto, the psd-zoo text font, is not installed");

    const QString file = QString::fromLatin1(r.file);
    const QImage truth = ReactNativeCapture::decodeImageData(QStringLiteral(PSD_ZOO_DIR "/") + file);
    QVERIFY(!truth.isNull());
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString error;
    const QImage captured = ReactNativeCapture::exportAndCapture(file, out.path(), &error);
    QVERIFY2(!captured.isNull(), qPrintable(error));
    QCOMPARE(captured.size(), truth.size());

    const Ink a(truth.convertToFormat(QImage::Format_RGB32));
    const Ink b(captured.convertToFormat(QImage::Format_RGB32));
    double mae = 0;
    for (qsizetype i = 0; i < a.v.size(); ++i)
        mae += std::abs(a.v.at(i) - b.v.at(i)) / 255.0;
    mae /= a.v.size();
    const double score = ReactNativeCapture::compareImages(truth, captured);

    const auto linesA = inkLines(a);
    const auto linesB = inkLines(b);
    QCOMPARE(linesB.size(), linesA.size());
    double markerDx = 0, markerDy = 0, textDx = 0;
    int markers = 0;
    for (qsizetype i = 0; i < linesA.size(); ++i) {
        const auto partsA = lineParts(a, linesA.at(i));
        const auto partsB = lineParts(b, linesB.at(i));
        QCOMPARE(partsB.size(), partsA.size());
        if (partsA.size() != 2)
            continue; // a wrapped line has no marker
        ++markers;
        const QPointF marker = inkCentre(b, partsB.at(0), linesB.at(i)) - inkCentre(a, partsA.at(0), linesA.at(i));
        const QPointF text = inkCentre(b, partsB.at(1), linesB.at(i)) - inkCentre(a, partsA.at(1), linesA.at(i));
        markerDx = std::max(markerDx, std::abs(marker.x()));
        markerDy = std::max(markerDy, std::abs(marker.y()));
        textDx = std::max(textDx, std::abs(text.x()));
    }
    const QString numbers = u"%1 score %2 mae %3 markerDx %4 markerDy %5 textDx %6"_s
                                .arg(file).arg(score, 0, 'f', 2).arg(mae, 0, 'f', 5)
                                .arg(markerDx, 0, 'f', 2).arg(markerDy, 0, 'f', 2).arg(textDx, 0, 'f', 2);
    if (ReactNativeCapture::reportOnly()) {
        qInfo("ROW %s", qPrintable(numbers));
        return;
    }
    QVERIFY(markers >= 3);
    QVERIFY2(markerDx <= r.markerDx, qPrintable(numbers));
    QVERIFY2(markerDy <= markerDyLimit, qPrintable(numbers));
    QVERIFY2(textDx <= textDxLimit, qPrintable(numbers));
    QVERIFY2(mae <= r.mae, qPrintable(numbers));
    QVERIFY2(score >= r.floor, qPrintable(numbers));
}

QTEST_MAIN(tst_ReactNativeTextList)

#include "tst_psdexporter_reactnative_text_list.moc"
