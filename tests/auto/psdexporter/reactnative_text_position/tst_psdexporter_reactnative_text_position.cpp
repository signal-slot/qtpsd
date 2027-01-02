// Copyright (C) 2027 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"

#include <QtPsdGui/QPsdTextLayerItem>

#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QFontDatabase>
#include <QtTest/QtTest>

#include <cmath>

using namespace Qt::StringLiterals;

// Guard of the horizontal position of centred point text in the React Native
// exporter, outputText() in
// src/plugins/psdexporter/reactnative/reactnative.cpp: layout is on whole
// pixels, so a box of odd width put the text half a pixel right of the text
// origin. The box has an even width and is centred on the origin.
//
// render() compares the capture with the file's Photoshop Image Data, the only
// ground truth, by the strict score (the project metric without its one-pixel
// neighbour search) and the mean absolute error. The project score cannot
// guard this: its neighbour search rewarded the misplaced text. It QSKIPs
// without the capture toolchain (tools/reactnative_capture) or Roboto, the
// psd-zoo text font. QTPSD_REACTNATIVE_REPORT=1 prints the numbers instead of
// asserting.
class tst_ReactNativeTextPosition : public QObject
{
    Q_OBJECT
private slots:
    void centred_data() { addRows(); }
    void centred();
    void render_data() { addRows(); }
    void render();

private:
    static void addRows();
};

namespace {

struct Row {
    const char *file;
    double strict; // measured strict score minus 1.5
    double mae;    // measured mean absolute error (RGB, %) plus a tenth
};

const Row rows[] = {
    // Before the box was centred: strict 46.97, MAE 0.433 %
    { "text/align_center.psd", 70.2, 0.238 },          // 71.73, 0.216
    // Before: strict 48.08, MAE 0.482 %
    { "text/list_bullet_centered.psd", 69.9, 0.294 },  // 71.43, 0.267
};

// The project score of tst_psdexporter_similarity without its 3x3 search (its
// strict score). Both images are opaque.
double strictScore(const QImage &a, const QImage &b)
{
    auto hsv = [](QRgb p) {
        const QColor c = QColor::fromRgb(p);
        return std::tuple<double, double, double>(std::max(0.0, double(c.hsvHueF())), c.hsvSaturationF(), c.valueF());
    };
    double total = 0;
    qint64 content = 0;
    for (int y = 0; y < a.height(); ++y) {
        for (int x = 0; x < a.width(); ++x) {
            const QRgb p = a.pixel(x, y);
            const QRgb q = b.pixel(x, y);
            if (qRed(p) >= 250 && qGreen(p) >= 250 && qBlue(p) >= 250
                && qRed(q) >= 250 && qGreen(q) >= 250 && qBlue(q) >= 250)
                continue;
            ++content;
            const auto [h1, s1, v1] = hsv(p);
            const auto [h2, s2, v2] = hsv(q);
            double h = std::abs(h1 - h2); // turns
            h = std::min(h, 1 - h) * 2;
            const double v = std::abs(v1 - v2);
            const double d = std::max(h * 0.3 + std::abs(s1 - s2) * 0.3 + v * 0.4, v);
            total += qBound(0.0, (d - 0.08) / (0.30 - 0.08), 1.0);
        }
    }
    return content ? 100.0 * (1.0 - total / content) : 100.0;
}

// Mean absolute error of the colour channels, in percent
double meanAbsoluteError(const QImage &a, const QImage &b)
{
    double sum = 0;
    for (int y = 0; y < a.height(); ++y) {
        for (int x = 0; x < a.width(); ++x) {
            const QRgb p = a.pixel(x, y);
            const QRgb q = b.pixel(x, y);
            sum += std::abs(qRed(p) - qRed(q)) + std::abs(qGreen(p) - qGreen(q))
                + std::abs(qBlue(p) - qBlue(q));
        }
    }
    return 100.0 * sum / (3.0 * 255 * a.width() * a.height());
}

} // namespace

void tst_ReactNativeTextPosition::addRows()
{
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR "/text")))
        QSKIP("psd-zoo submodule is not checked out");
    QTest::addColumn<int>("row");
    for (int i = 0; i < int(std::size(rows)); ++i)
        QTest::newRow(rows[i].file) << i;
}

// The exported box of the (one) text layer is centred on its text origin
void tst_ReactNativeTextPosition::centred()
{
    QFETCH(int, row);
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(QStringLiteral(PSD_ZOO_DIR "/") + QLatin1StringView(rows[row].file));

    QList<double> origins; // of the text layers, relative to their parent
    std::function<void(const QModelIndex &)> visit = [&](const QModelIndex &parent) {
        for (int i = 0; i < model.rowCount(parent); ++i) {
            const QModelIndex index = model.index(i, 0, parent);
            if (const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(index))) {
                const auto *group = parent.isValid() ? model.layerItem(parent) : nullptr;
                origins.append(text->textOrigin().x() - (group ? group->rect().x() : 0));
            }
            visit(index);
        }
    };
    visit({});
    QCOMPARE(origins.size(), 1);

    QPsdExporterPlugin *plugin = QPsdExporterPlugin::plugin("ReactNative");
    QVERIFY(plugin);
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QVERIFY(plugin->exportTo(&model, out.path(), config));
    QFile tsx(out.filePath(u"components/MainScreen.tsx"_s));
    QVERIFY(tsx.open(QIODevice::ReadOnly | QIODevice::Text));

    // The text box (a <Text>, or the column of a list) is the absolute style
    // with a width and no height
    static const QRegularExpression box(
        u"position: 'absolute',\\s+left: (-?\\d+),\\s+top: -?\\d+,\\s+width: (\\d+),(?!\\s+height:)"_s);
    auto matches = box.globalMatch(QString::fromUtf8(tsx.readAll()));
    QVERIFY(matches.hasNext());
    const auto match = matches.next();
    QVERIFY(!matches.hasNext());
    const int left = match.captured(1).toInt();
    const int width = match.captured(2).toInt();
    QCOMPARE(width % 2, 0);
    QCOMPARE(left + width / 2, qRound(origins.first()));
}

void tst_ReactNativeTextPosition::render()
{
    QFETCH(int, row);
    const Row &r = rows[row];
    QString reason;
    if (!ReactNativeCapture::toolchainAvailable(&reason))
        QSKIP(qPrintable(reason));
    if (!QFontDatabase::hasFamily(u"Roboto"_s))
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

    const QImage a = truth.convertToFormat(QImage::Format_RGB32);
    const QImage b = captured.convertToFormat(QImage::Format_RGB32);
    const double strict = strictScore(a, b);
    const double mae = meanAbsoluteError(a, b);
    const QString numbers = u"%1 strict %2 mae %3"_s.arg(file).arg(strict, 0, 'f', 2).arg(mae, 0, 'f', 4);
    if (ReactNativeCapture::reportOnly()) {
        qInfo("ROW %s", qPrintable(numbers));
        return;
    }
    QVERIFY2(strict >= r.strict, qPrintable(numbers));
    QVERIFY2(mae <= r.mae, qPrintable(numbers));
}

QTEST_MAIN(tst_ReactNativeTextPosition)

#include "tst_psdexporter_reactnative_text_position.moc"
