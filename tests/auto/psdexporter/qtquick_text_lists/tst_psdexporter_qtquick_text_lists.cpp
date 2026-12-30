// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <functional>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtQuick/QQuickWindow>
#include <QtQuick/QQuickView>
#include <QtTest/QtTest>

// List markers and hanging indents of QtQuick paragraph (box) text.
//
// psd-zoo text/list_bullet_paragraph_box.psd and
// text/list_numbered_paragraph_box.psd hold paragraph text whose paragraphs
// are bulleted or numbered list items. Photoshop's merged composite (the
// file's Image Data) draws the marker of each item and indents every line of
// the item, wrapped lines included, to the text after the marker.
//
// markers() checks that the exported QML carries the markers decoded by
// qtpsd from the Photoshop-authored files. score() exports each file,
// renders the QML offscreen in-process and compares it with the Photoshop
// Image Data using the metric of tst_psdexporter_qtquick_text_guard (and
// scripts/measure_exporter_similarity.sh). Each minimum is one point above the
// file's floor in tst_psdexporter_qtquick_text_guard. Set
// QTPSD_TEXT_LISTS_DUMP=<dir> to write the QML, the render and the Image Data
// of each file there.
class tst_QtQuickTextLists : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void markers_data();
    void markers();
    void pointMarkers_data();
    void pointMarkers();
    void alignedPointMarkers_data();
    void alignedPointMarkers();
    void score_data();
    void score();

private:
    static double compareImages(const QImage &img1, const QImage &img2);
    static QImage decodeImageData(const QString &psd);
    QImage render(const QString &psd, const QSize &size, QString *qmlText);

    QString m_zoo;
};

void tst_QtQuickTextLists::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/text/list_bullet_paragraph_box.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

void tst_QtQuickTextLists::markers_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("bullet") << QStringLiteral("text/list_bullet_paragraph_box.psd");
    QTest::newRow("numbered") << QStringLiteral("text/list_numbered_paragraph_box.psd");
}

void tst_QtQuickTextLists::markers()
{
    QFETCH(QString, file);

    const QString psd = m_zoo + "/" + file;
    const QImage truth = decodeImageData(psd);
    QVERIFY(!truth.isNull());
    QString qml;
    render(psd, truth.size(), &qml);
    QVERIFY(!qml.isEmpty());

    // The list items qtpsd decodes from the Photoshop-authored file: paragraph
    // text, one marker per item
    QPsdGuiLayerTreeItemModel model;
    model.load(psd);
    QList<QPsdTextLayerItem::Run> runs;
    bool paragraph = false;
    std::function<void(const QModelIndex &)> collect = [&](const QModelIndex &parent) {
        for (int row = 0; row < model.rowCount(parent); ++row) {
            const QModelIndex index = model.index(row, 0, parent);
            if (const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(index))) {
                runs.append(text->runs());
                paragraph = paragraph || text->textType() == QPsdTextLayerItem::TextType::ParagraphText;
            }
            collect(index);
        }
    };
    collect({});
    QVERIFY(paragraph);
    int bullets = 0;
    QStringList texts;
    for (const auto &run : std::as_const(runs)) {
        if (run.listMarker.isEmpty())
            continue;
        if (run.listBullet)
            ++bullets;
        else
            texts.append(run.listMarker);
    }
    QCOMPARE(bullets + texts.size(), 3);

    // Text markers are drawn as Texts, Photoshop's bullets as round shapes
    for (const QString &marker : std::as_const(texts))
        QVERIFY2(qml.contains(QStringLiteral("text: \"%1\"").arg(marker)), qPrintable(marker));
    const QRegularExpression dot(QStringLiteral("Rectangle \\{[^}]*radius:"));
    QCOMPARE(qml.count(dot), bullets);

    // Every list line is indented to the text after the marker
    static const QRegularExpression margin(QStringLiteral("Layout\\.leftMargin: ([0-9.]+)"));
    int indented = 0;
    for (auto it = margin.globalMatch(qml); it.hasNext();) {
        QVERIFY(it.next().captured(1).toDouble() > 10);
        ++indented;
    }
    QCOMPARE(indented, 3);
}

void tst_QtQuickTextLists::pointMarkers_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("bullets");
    QTest::addColumn<QStringList>("texts");
    QTest::newRow("bullet_bold_font") << QStringLiteral("text/list_bullet_bold_font.psd") << 3 << QStringList();
    QTest::newRow("bullet_with_effect") << QStringLiteral("text/list_bullet_with_effect.psd") << 3 << QStringList();
    QTest::newRow("numbered_mixed_fonts") << QStringLiteral("text/list_numbered_mixed_fonts.psd") << 0
                                          << QStringList { QStringLiteral("1."), QStringLiteral("2."), QStringLiteral("3.") };
}

// Point text (several runs, one list item each): the markers decoded by qtpsd
// are drawn and every item is indented to the text after its marker. The
// Photoshop composite shows them: the items start at the marker column and
// the text sits one marker width further right.
void tst_QtQuickTextLists::pointMarkers()
{
    QFETCH(QString, file);
    QFETCH(int, bullets);
    QFETCH(QStringList, texts);

    const QString psd = m_zoo + "/" + file;
    const QImage truth = decodeImageData(psd);
    QVERIFY(!truth.isNull());
    QString qml;
    render(psd, truth.size(), &qml);
    QVERIFY(!qml.isEmpty());

    for (const QString &marker : std::as_const(texts))
        QVERIFY2(qml.contains(QStringLiteral("text: \"%1\"").arg(marker)), qPrintable(marker));
    const QRegularExpression dot(QStringLiteral("Rectangle \\{[^}]*radius:"));
    QCOMPARE(qml.count(dot), bullets);

    // Each of the three item rows is moved right of the layer's left edge
    static const QRegularExpression rowX(QStringLiteral("Row \\{\\s*x: ([0-9.]+)"));
    int indented = 0;
    for (auto it = rowX.globalMatch(qml); it.hasNext();) {
        QVERIFY(it.next().captured(1).toDouble() > 10);
        ++indented;
    }
    QCOMPARE(indented, 3);
}

void tst_QtQuickTextLists::alignedPointMarkers_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("alignment");
    QTest::addColumn<int>("bullets");
    // psd-zoo has no right-aligned list file; text/list_bullet_centered is
    // the only point list not aligned left
    QTest::newRow("bullet_centered") << QStringLiteral("text/list_bullet_centered.psd")
                                     << int(Qt::AlignHCenter) << 3;
}

// Centred (or right-aligned) point text lists. In the composite of
// text/list_bullet_centered the bullets sit left of each centred line and the
// text is centred on the text origin moved right by the text column, so each
// centred Row is anchored by its centre, at that distance from the left edge
// of the Item, and carries its marker left of its first Text.
void tst_QtQuickTextLists::alignedPointMarkers()
{
    QFETCH(QString, file);
    QFETCH(int, alignment);
    QFETCH(int, bullets);

    const QString psd = m_zoo + "/" + file;

    // The facts qtpsd decodes from the Photoshop-authored file: point text
    // whose list items all have the alignment and a marker
    QPsdGuiLayerTreeItemModel model;
    model.load(psd);
    QList<QPsdTextLayerItem::Run> runs;
    std::function<void(const QModelIndex &)> collect = [&](const QModelIndex &parent) {
        for (int row = 0; row < model.rowCount(parent); ++row) {
            const QModelIndex index = model.index(row, 0, parent);
            if (const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(index))) {
                QCOMPARE(text->textType(), QPsdTextLayerItem::TextType::PointText);
                runs.append(text->runs());
            }
            collect(index);
        }
    };
    collect({});
    int markers = 0;
    for (const auto &run : std::as_const(runs)) {
        if (run.listMarker.isEmpty())
            continue;
        ++markers;
        QCOMPARE(int(run.alignment & Qt::AlignHorizontal_Mask), alignment);
    }
    QCOMPARE(markers, bullets);

    const QImage truth = decodeImageData(psd);
    QVERIFY(!truth.isNull());
    QString qml;
    render(psd, truth.size(), &qml);
    QVERIFY(!qml.isEmpty());

    const QRegularExpression dot(QStringLiteral("Rectangle \\{[^}]*radius:"));
    QCOMPARE(qml.count(dot), bullets);

    // Each item Row keeps its alignment anchor and is not moved by x
    const QString anchor = alignment == Qt::AlignHCenter
        ? QStringLiteral("anchors\\.alignWhenCentered: false\\s*anchors\\.horizontalCenter: parent\\.left")
        : QStringLiteral("anchors\\.right: parent\\.right");
    const QRegularExpression row(QStringLiteral("Row \\{\\s*%1\\s*(anchors\\.horizontalCenterOffset: ([0-9.]+)\\s*)?(x: )?")
                                     .arg(anchor));
    int rows = 0;
    for (auto it = row.globalMatch(qml); it.hasNext();) {
        const auto match = it.next();
        QVERIFY2(match.captured(3).isEmpty(), "an aligned Row must not set x");
        if (alignment == Qt::AlignHCenter)
            QVERIFY(match.captured(2).toDouble() > 10);
        else
            QVERIFY(match.captured(1).isEmpty());
        ++rows;
    }
    QCOMPARE(rows, bullets);

    // The markers sit left of the text (a negative x in the first Text)
    static const QRegularExpression markerX(QStringLiteral("Rectangle \\{[^}]*\\bx: (-?[0-9.]+)"));
    int left = 0;
    for (auto it = markerX.globalMatch(qml); it.hasNext();) {
        QVERIFY(it.next().captured(1).toDouble() < -10);
        ++left;
    }
    QCOMPARE(left, bullets);
}

void tst_QtQuickTextLists::score_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("minimum");
    // The software scene graph (QT_QPA_PLATFORM=offscreen) cannot draw
    // the MultiEffect of the drop shadow of bullet_with_effect
    QTest::addColumn<double>("softwareMinimum");
    // Floors of tst_psdexporter_qtquick_text_guard plus one point; the
    // software floors are 1 point below the offscreen scores measured at
    // commit 026b083b: bullet 97.31, numbered 96.11
    // The xcb floors are 1 point below the scores measured under xvfb-run:
    // bullet 96.62 (floor kept at 95.9), numbered 96.51
    QTest::newRow("bullet") << QStringLiteral("text/list_bullet_paragraph_box.psd") << 94.9 + 1 << 96.3;
    QTest::newRow("numbered") << QStringLiteral("text/list_numbered_paragraph_box.psd") << 95.5 << 95.1;
    // Point text lists, measured with scripts/measure_exporter_similarity.sh
    // (QtQuick, xcb): bold_font 98.44, with_effect 99.08, mixed_fonts 98.75;
    // 80.02, 81.74 and 86.25 without markers and indents.
    // mixed_fonts and numbered_long: 95.27 and 91.50 (floors 97.7 before) since
    // the text column is rounded, not floored, and the rows sit on whole
    // pixels. The score without its one-pixel tolerance (strict) rose from
    // 41.79 to 75.57 and from 38.21 to 61.92.
    QTest::newRow("bullet_bold_font") << QStringLiteral("text/list_bullet_bold_font.psd") << 97.4 << 97.4;
    QTest::newRow("bullet_with_effect") << QStringLiteral("text/list_bullet_with_effect.psd") << 98.1 << 86.5;
    QTest::newRow("numbered_mixed_fonts") << QStringLiteral("text/list_numbered_mixed_fonts.psd") << 94.7 << 94.7;
    // 93.42 before the list items were indented
    QTest::newRow("numbered_long") << QStringLiteral("text/list_numbered_long.psd") << 90.9 << 90.9;
    // 92.15 without markers and with the text centred alone; 96.82 (xcb) with
    // the text centred on the text origin plus the text column; 95.72 with
    // the software scene graph (QT_QPA_PLATFORM=offscreen, as under ctest)
    QTest::newRow("bullet_centered") << QStringLiteral("text/list_bullet_centered.psd") << 96.4 << 94.5;
}

void tst_QtQuickTextLists::score()
{
    QFETCH(QString, file);
    QFETCH(double, minimum);
    QFETCH(double, softwareMinimum);
    if (QQuickWindow::sceneGraphBackend() == "software"_L1
        || qEnvironmentVariable("QT_QUICK_BACKEND") == "software"_L1)
        minimum = softwareMinimum;

    const QString psd = m_zoo + "/" + file;
    const QImage truth = decodeImageData(psd);
    QVERIFY(!truth.isNull());

    QString qml;
    const QImage rendered = render(psd, truth.size(), &qml);
    QVERIFY(!rendered.isNull());
    const double s = compareImages(truth, rendered);
    qInfo().noquote() << "SCORE" << file << QString::number(s, 'f', 2);

    const QString dump = qEnvironmentVariable("QTPSD_TEXT_LISTS_DUMP");
    if (!dump.isEmpty()) {
        QDir().mkpath(dump);
        const QString base = dump + "/" + QFileInfo(file).completeBaseName();
        truth.save(base + "_truth.png");
        rendered.save(base + "_render.png");
        QFile out(base + ".qml");
        if (out.open(QIODevice::WriteOnly))
            out.write(qml.toUtf8());
    }
    QVERIFY2(s >= minimum, qPrintable(QStringLiteral("%1: %2 < %3").arg(file).arg(s).arg(minimum)));
}

QImage tst_QtQuickTextLists::decodeImageData(const QString &psd)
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
    if (image.isNull() && header.width() > 0 && header.height() > 0) {
        image = QImage(QSize(header.width(), header.height()), QImage::Format_ARGB32);
        image.fill(Qt::transparent);
    }
    return image;
}

QImage tst_QtQuickTextLists::render(const QString &psd, const QSize &size, QString *qmlText)
{
    QTemporaryDir out;
    if (!out.isValid())
        return {};
    {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&guiModel);
        model.load(psd);
        QPsdExporterPlugin::ExportConfig config;
        config.targetSize = model.size();
        auto exporter = QPsdExporterPlugin::plugin("QtQuick");
        if (!exporter)
            return {};
        exporter->exportTo(&model, out.path(), config);
    }
    const QString qmlPath = out.filePath("MainWindow.ui.qml");
    if (!QFileInfo::exists(qmlPath))
        return {};

    {
        QFile file(qmlPath);
        if (file.open(QIODevice::ReadOnly))
            *qmlText = QString::fromUtf8(file.readAll());
    }

    if (QQuickWindow::sceneGraphBackend() == "software"_L1
        || qEnvironmentVariable("QT_QUICK_BACKEND") == "software"_L1) {
        QFile file(qmlPath);
        if (!file.open(QIODevice::ReadWrite))
            return {};
        QString qml = QString::fromUtf8(file.readAll());
        qml.remove(QRegularExpression("layer\\.effect: MultiEffect \\{[^}]*\\}"));
        qml.remove(QRegularExpression("layer\\.enabled: true"));
        file.resize(0);
        file.seek(0);
        file.write(qml.toUtf8());
    }

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(qmlPath));
    if (view.status() != QQuickView::Ready)
        return {};
    view.setColor(Qt::white);
    view.resize(size);
    view.show();
    if (!QTest::qWaitFor([&] { return view.isExposed(); }, 5000))
        return {};
    QImage grabbed = view.grabWindow();
    if (grabbed.isNull())
        return {};
    QImage rendered(size, QImage::Format_ARGB32);
    rendered.fill(Qt::transparent);
    QPainter p(&rendered);
    p.drawImage(0, 0, grabbed);
    return rendered;
}


// Same metric as tst_PsdExporterSimilarity::compareImages.
double tst_QtQuickTextLists::compareImages(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull()) {
        return 0.0;
    }

    QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    QImage b = img2.convertToFormat(QImage::Format_ARGB32);
    if (a.isNull() || b.isNull()) {
        return 0.0;
    }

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
            if (cmax == rf) {
                h = 60.0 * fmod((gf - bf) / diff, 6.0);
            } else if (cmax == gf) {
                h = 60.0 * ((bf - rf) / diff + 2.0);
            } else {
                h = 60.0 * ((rf - gf) / diff + 4.0);
            }
        }
        if (h < 0.0) {
            h += 360.0;
        }

        const double s = cmax > 0.0 ? (diff / cmax) : 0.0;
        const double v = cmax;
        return {h, s, v};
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
        if (hDiff > 180.0) {
            hDiff = 360.0 - hDiff;
        }
        hDiff /= 180.0;

        const double sDiff = qAbs(s1 - s2);
        const double vDiff = qAbs(v1 - v2);
        return qMax(hDiff * 0.3 + sDiff * 0.3 + vDiff * 0.4, vDiff);
    };

    // Distances below rampStart are invisible (anti-aliasing and hinting
    // noise); above rampFull the pixels read as entirely different colors.
    // In between, similarity degrades linearly instead of falling off a
    // hard threshold cliff, so slight tone shifts lose points gradually.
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
                // Tolerate one-pixel misalignment (font hinting, rounding):
                // look for a better match in the 3x3 neighborhood, in both
                // directions so missing and extra content still count.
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

    if (pixelsWithContent == 0) {
        return 100.0;
    }

    return 100.0 * (1.0 - totalDiff / static_cast<double>(pixelsWithContent));
}

QTEST_MAIN(tst_QtQuickTextLists)
#include "tst_psdexporter_qtquick_text_lists.moc"
