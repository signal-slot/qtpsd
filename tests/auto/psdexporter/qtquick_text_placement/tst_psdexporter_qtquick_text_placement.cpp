// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtQuick/QQuickView>
#include <QtQuick/QQuickWindow>
#include <QtTest/QtTest>

#include <limits>

#include "../../shared/textface.h"
#include "../shared/renderdiff.h"

using namespace Qt::Literals::StringLiterals;

// Where the QtQuick exporter puts point text and the rows of point text lists,
// to the pixel.
//
// Each file is exported, the QML is rendered in-process and compared with the
// Photoshop-merged Image Data of the same PSD. The official similarity score
// accepts a pixel that matches any neighbour, so it does not see text that is
// one pixel off. Here every text line of the composite is matched against the
// render at each offset of up to two pixels: the line is in place when it
// matches best without an offset.
//
// QTPSD_TEXT_PLACEMENT_REPORT=1 prints the best offset of every line and the
// ink overlap instead of asserting.
class tst_QtQuickTextPlacement : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void lines_data();
    void lines();

private:
    QString m_zoo;
};

namespace {

constexpr int maxOffset = 2;

struct Pixels {
    QList<QRgb> data;
    int width = 0;
    int height = 0;
    int ink(int x, int y) const // 0 outside the image
    {
        if (x < 0 || y < 0 || x >= width || y >= height)
            return 0;
        return 255 - qGray(data.at(qsizetype(y) * width + x));
    }
};

Pixels pixels(const QImage &image)
{
    return { RenderDiff::Detail::overWhite(image), image.width(), image.height() };
}

// The text lines of the composite: runs of rows with ink. Rows less than
// three pixels apart (an i and its dot) belong to one line.
QList<std::pair<int, int>> textLines(const Pixels &truth)
{
    QList<std::pair<int, int>> lines;
    for (int y = 0; y < truth.height; ++y) {
        bool ink = false;
        for (int x = 0; x < truth.width && !ink; ++x)
            ink = truth.ink(x, y) > 64;
        if (!ink)
            continue;
        if (!lines.isEmpty() && y - lines.last().second <= 3)
            lines.last().second = y;
        else
            lines.append({ y, y });
    }
    return lines;
}

// The offset at which the render matches the line best
QPoint bestOffset(const Pixels &truth, const Pixels &render, std::pair<int, int> line)
{
    QPoint best;
    qint64 bestDifference = std::numeric_limits<qint64>::max();
    for (int dy = -maxOffset; dy <= maxOffset; ++dy) {
        for (int dx = -maxOffset; dx <= maxOffset; ++dx) {
            qint64 difference = 0;
            for (int y = line.first - 1; y <= line.second + 1; ++y) {
                for (int x = 0; x < truth.width; ++x)
                    difference += qAbs(truth.ink(x, y) - render.ink(x + dx, y + dy));
            }
            if (difference < bestDifference) {
                bestDifference = difference;
                best = QPoint(dx, dy);
            }
        }
    }
    return best;
}

QImage render(const QString &psd, QString *faceProblem)
{
    QTemporaryDir out;
    if (!out.isValid())
        return {};
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    if (!exporter || !exporter->exportTo(&model, out.path(), config))
        return {};
    *faceProblem = TextFace::qmlMismatch(out.path(), guiModel, TextFace::measuredFaces(true));

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(out.filePath("MainWindow.ui.qml")));
    if (view.status() != QQuickView::Ready)
        return {};
    view.setColor(Qt::white);
    view.resize(model.size());
    view.show();
    if (!QTest::qWaitFor([&] { return view.isExposed(); }, 5000))
        return {};
    return view.grabWindow();
}

} // namespace

void tst_QtQuickTextPlacement::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/text/single_text_layer.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

void tst_QtQuickTextPlacement::lines_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("count"); // text lines in the composite
    QTest::addColumn<double>("minimumOverlap"); // RenderDiff::inkOverlap, percent

    // The minimum is the lower of the overlaps measured with the software
    // scene graph (offscreen) and OpenGL (xcb), minus one point. Not
    // listed, as they match best one pixel aside for reasons other than the
    // placement of the Text: text/bold and text/faux_bold (drawn with
    // Text.Outline), text/italic and text/list_bullet_bold_font (glyphs
    // snapped to whole pixels), and text/horizontal_scale (in place with the
    // software scene graph; on OpenGL the scaled glyphs match best a pixel up,
    // though moving the Text brings no closer match).
    QTest::newRow("canvas/portrait") << "canvas/portrait.psd" << 1 << 91.1;
    QTest::newRow("canvas/landscape") << "canvas/landscape.psd" << 1 << 90.4;
    QTest::newRow("document/dpi_300") << "document/dpi_300.psd" << 1 << 93.0;
    QTest::newRow("document/resolution_150dpi") << "document/resolution_150dpi.psd" << 1 << 92.3;
    QTest::newRow("text/single_text_layer") << "text/single_text_layer.psd" << 1 << 91.8;
    QTest::newRow("text/small_font") << "text/small_font.psd" << 1 << 71.0;
    QTest::newRow("text/large_font") << "text/large_font.psd" << 1 << 93.7;
    QTest::newRow("text/leading") << "text/leading.psd" << 3 << 89.6;
    QTest::newRow("text/multiline") << "text/multiline.psd" << 3 << 89.1;
    QTest::newRow("text/with_color") << "text/with_color.psd" << 1 << 89.8;
    QTest::newRow("text/align_left") << "text/align_left.psd" << 1 << 88.9;
    QTest::newRow("text/align_center") << "text/align_center.psd" << 1 << 87.8;
    QTest::newRow("text/align_right") << "text/align_right.psd" << 1 << 88.3;
    QTest::newRow("text/positioned") << "text/positioned.psd" << 1 << 88.6;
    QTest::newRow("text/multiple_text_layers") << "text/multiple_text_layers.psd" << 3 << 90.1;
    QTest::newRow("text/mixed_fonts") << "text/mixed_fonts.psd" << 1 << 91.5;
    QTest::newRow("text/mixed_styles") << "text/mixed_styles.psd" << 1 << 89.6;
    QTest::newRow("text/baseline_shift") << "text/baseline_shift.psd" << 1 << 88.5;
    QTest::newRow("text/vertical_scale") << "text/vertical_scale.psd" << 1 << 87.6;
    QTest::newRow("text/tracking") << "text/tracking.psd" << 1 << 87.6;
    QTest::newRow("text/all_caps") << "text/all_caps.psd" << 1 << 89.8;
    QTest::newRow("text/small_caps") << "text/small_caps.psd" << 1 << 90.8;
    QTest::newRow("text/anti_alias_crisp") << "text/anti_alias_crisp.psd" << 1 << 86.9;
    QTest::newRow("text/list_bullet") << "text/list_bullet.psd" << 3 << 85.3;
    QTest::newRow("text/list_bullet_centered") << "text/list_bullet_centered.psd" << 3 << 84.4;
    QTest::newRow("text/list_bullet_colored") << "text/list_bullet_colored.psd" << 3 << 86.8;
    QTest::newRow("text/list_bullet_three_tiers") << "text/list_bullet_three_tiers.psd" << 5 << 84.9;
    QTest::newRow("text/list_mixed_with_plain") << "text/list_mixed_with_plain.psd" << 4 << 81.0;
    QTest::newRow("text/list_nested") << "text/list_nested.psd" << 4 << 84.0;
    QTest::newRow("text/list_numbered") << "text/list_numbered.psd" << 3 << 89.6;
    QTest::newRow("text/list_numbered_long") << "text/list_numbered_long.psd" << 12 << 84.3;
    QTest::newRow("text/list_numbered_mixed_fonts") << "text/list_numbered_mixed_fonts.psd" << 3 << 91.1;
    QTest::newRow("text/list_numbered_nested_alpha") << "text/list_numbered_nested_alpha.psd" << 5 << 78.5;
    QTest::newRow("text/list_numbered_zero_prefix") << "text/list_numbered_zero_prefix.psd" << 3 << 82.5;
}

void tst_QtQuickTextPlacement::lines()
{
    QFETCH(QString, file);
    QFETCH(int, count);
    QFETCH(double, minimumOverlap);

    const QString psd = m_zoo + "/" + file;
    QVERIFY(QFileInfo::exists(psd));
    QPsdGuiLayerTreeItemModel model;
    model.load(psd);
    const QImage truth = model.mergedImage();
    QVERIFY(!truth.isNull());

    QString faceProblem;
    const QImage rendered = render(psd, &faceProblem);
    // The lines were matched with the faces of TextFace::measuredFaces
    QPSD_REQUIRE_FACES(faceProblem);
    QCOMPARE(rendered.size(), truth.size());

    const Pixels truthPixels = pixels(truth);
    const Pixels renderPixels = pixels(rendered);
    const auto lines = textLines(truthPixels);
    QStringList offsets;
    bool inPlace = true;
    for (const auto &line : lines) {
        const QPoint offset = bestOffset(truthPixels, renderPixels, line);
        offsets.append(u"(%1, %2)"_s.arg(offset.x()).arg(offset.y()));
        inPlace = inPlace && offset.isNull();
    }
    const double overlap = RenderDiff::inkOverlap(truth, rendered);
    const QString found = u"%1: line offsets %2, ink overlap %3"_s
                              .arg(file, offsets.join(' '_L1)).arg(overlap, 0, 'f', 2);
    if (qEnvironmentVariableIsSet("QTPSD_TEXT_PLACEMENT_REPORT")) {
        qInfo().noquote() << "PLACEMENT" << found;
        return;
    }
    QCOMPARE(lines.size(), count);
    QVERIFY2(inPlace, qPrintable(found));
    QVERIFY2(overlap >= minimumOverlap, qPrintable(found));
}

QTEST_MAIN(tst_QtQuickTextPlacement)
#include "tst_psdexporter_qtquick_text_placement.moc"
