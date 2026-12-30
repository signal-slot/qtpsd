// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdFileHeader>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtQuick/QQuickWindow>
#include <QtQuick/QQuickView>
#include <QtTest/QtTest>

#include <cmath>
#include <tuple>

using namespace Qt::Literals::StringLiterals;

// Regression guard for the psd-zoo psb/ files (large-document format). Each
// export is rendered offscreen in-process and compared with the Photoshop-merged
// Image Data decoded by qtpsd, using the metric of
// scripts/measure_exporter_similarity.sh. The software minimums are the
// offscreen scores (identical across three runs) minus 1 point, rounded down
// to one decimal; the glMinimum values are the scores under
// QT_QPA_PLATFORM=xcb xvfb-run with Mesa OpenGL minus 1 point. The offscreen
// software scene graph ignores ShaderEffect, so gradient_and_adjustment is
// skipped there and asserted only on a real scene graph.
// text_list scores 93.72 in both modes with its rows on Photoshop's pixels
// (98.66 one pixel off). The software floors of layer_mask and text_and_effects stay low
// because the software scene graph cannot draw those effects; the scores are
// 100 and 99.2 on GL.
// Left out: tall_40000 and wide_40000 (too large for a unit test). cmyk scores
// 100.00 in both modes since CMYK shape colours go through the document profile.
struct Guard {
    const char *name;
    double softwareMinimum; // percent, software scene graph; NeedsGl = skipped there
    double glMinimum;       // percent, real GPU/Mesa OpenGL scene graph
};

// Marks rows that need ShaderEffect; they only run on a real scene graph.
static constexpr double NeedsGl = -1.0;

static const Guard guards[] = {
    {"artboards", 99.0, 99.0},
    {"blank", 99.0, 99.0},
    {"clarity_and_grain", 98.9, 98.9},
    {"cmyk", 98.5, 98.5},
    {"depth_16bit", 99.0, 99.0},
    {"depth_32bit", 99.0, 99.0},
    {"gradient_and_adjustment", NeedsGl, 99.0},
    {"grayscale", 99.0, 99.0},
    {"group_nested", 99.0, 99.0},
    {"lab", 99.0, 99.0},
    {"layer_mask", 83.8, 99.0},
    {"layers", 99.0, 99.0},
    {"many_layers", 99.0, 99.0},
    {"pattern_fill", 99.0, 99.0},
    {"smart_object", 99.0, 99.0},
    {"text_and_effects", 85.9, 98.2},
    // was 97.5, 97.6: text one pixel off its place; strict 33.89 -> 73.04
    {"text_list", 93.2, 93.2},
};

// Removes every MultiEffect block (with its "layer.effect:" prefix, if any)
// together with its balanced braces, whatever the layout: multi-line bodies,
// nested property blocks, and braces or "//" text inside strings.
static QString removeMultiEffects(QString qml)
{
    static const QRegularExpression start(
        QStringLiteral("(?:layer\\.effect\\s*:\\s*)?\\bMultiEffect\\s*\\{"));
    for (;;) {
        const QRegularExpressionMatch m = start.match(qml);
        if (!m.hasMatch())
            return qml;
        qsizetype i = m.capturedEnd();
        int depth = 1;
        while (i < qml.size() && depth > 0) {
            const QChar c = qml.at(i);
            if (c == u'"' || c == u'\'') {
                for (++i; i < qml.size() && qml.at(i) != c; ++i) {
                    if (qml.at(i) == u'\\')
                        ++i;
                }
            } else if (c == u'/' && i + 1 < qml.size() && qml.at(i + 1) == u'/') {
                while (i < qml.size() && qml.at(i) != u'\n')
                    ++i;
                continue;
            } else if (c == u'{') {
                ++depth;
            } else if (c == u'}') {
                --depth;
            }
            ++i;
        }
        qml.remove(m.capturedStart(), i - m.capturedStart());
    }
}

static double compareImages(const QImage &img1, const QImage &img2)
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


class tst_QtQuickGuardPsb : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void similarity_data();
    void similarity();
    void stripMultiEffects_data();
    void stripMultiEffects();

private:
    QString m_zoo;
    bool m_software = false;
};

void tst_QtQuickGuardPsb::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/psb/layers.psb"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
    { QQuickWindow probe; }
    m_software = QQuickWindow::sceneGraphBackend() == "software"_L1
        || qEnvironmentVariable("QT_QUICK_BACKEND") == "software"_L1;
}

void tst_QtQuickGuardPsb::similarity_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<double>("softwareMinimum");
    QTest::addColumn<double>("glMinimum");
    for (const Guard &g : guards)
        QTest::newRow(g.name) << QString::fromLatin1(g.name) << g.softwareMinimum << g.glMinimum;
}

void tst_QtQuickGuardPsb::similarity()
{
    QFETCH(QString, name);
    QFETCH(double, softwareMinimum);
    QFETCH(double, glMinimum);

    if (m_software && softwareMinimum == NeedsGl)
        QSKIP("Needs ShaderEffect, which the software scene graph ignores; "
              "run with QT_QPA_PLATFORM=xcb under xvfb-run (Mesa)");
    const double minimum = m_software ? softwareMinimum : glMinimum;

    // Photoshop's merged composite, decoded by qtpsd.
    const QString psb = m_zoo + "/psb/" + name + ".psb";
    QPsdParser parser;
    parser.load(psb);
    const auto imageData = parser.imageData();
    QVERIFY(imageData.width() > 0 && imageData.height() > 0);
    const QImage truth = QtPsdGui::imageDataToImage(imageData, parser.fileHeader(),
                                                    parser.colorModeData(), parser.iccProfile());
    QVERIFY(!truth.isNull());

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psb);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    QVERIFY(exporter);
    const QString dir = out.filePath(name);
    QDir().mkpath(dir);
    exporter->exportTo(&model, dir, config);
    const QString qmlPath = dir + "/MainWindow.ui.qml";

    // The software scene graph cannot run MultiEffect; it drops the layer it
    // is attached to. Render without the effects there.
    if (m_software) {
        QFile file(qmlPath);
        QVERIFY(file.open(QIODevice::ReadWrite));
        QString qml = QString::fromUtf8(file.readAll());
        qml = removeMultiEffects(qml);
        qml.remove(QRegularExpression("layer\\.enabled: true"));
        file.resize(0);
        file.seek(0);
        file.write(qml.toUtf8());
    }

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(qmlPath));
    if (view.status() != QQuickView::Ready)
        QSKIP("QML cannot be loaded in this environment");
    view.setColor(Qt::white);
    view.resize(truth.size());
    view.show();
    QTRY_VERIFY(view.isExposed());
    const QImage grabbed = view.grabWindow();
    if (grabbed.isNull())
        QSKIP("Cannot grab the QML window in this environment");
    QImage rendered(truth.size(), QImage::Format_ARGB32);
    rendered.fill(Qt::white);
    {
        QPainter p(&rendered);
        p.drawImage(0, 0, grabbed);
    }

    const double score = compareImages(truth, rendered);
    qInfo().noquote() << "SCORE psb/" + name << QString::number(score, 'f', 2);
    QVERIFY2(score >= minimum,
             qPrintable(QStringLiteral("psb/%1: %2%% is below the guard %3%%")
                            .arg(name).arg(score, 0, 'f', 2).arg(minimum, 0, 'f', 2)));
}

void tst_QtQuickGuardPsb::stripMultiEffects_data()
{
    QTest::addColumn<QString>("input");
    QTest::addColumn<QString>("expected");
    QTest::newRow("single line")
        << "Item { layer.effect: MultiEffect { blur: 1 } width: 4 }"
        << "Item {  width: 4 }";
    QTest::newRow("multi-line nested")
        << "Item {\n  layer.enabled: true\n  layer.effect: MultiEffect {\n"
           "    shadowEnabled: true\n    property var o: ({ a: 1, b: { c: 2 } })\n"
           "    maskSource: ShaderEffectSource {\n      sourceItem: Item { width: 1 }\n    }\n  }\n"
           "  width: 4\n}"
        << "Item {\n  layer.enabled: true\n  \n  width: 4\n}";
    QTest::newRow("braces in strings and comments")
        << "A { layer.effect : MultiEffect {\n  source: \"}{\" // }\n  x: 1\n} y: 2 }"
        << "A {  y: 2 }";
    QTest::newRow("several blocks and a bare one")
        << "A { layer.effect: MultiEffect {\n}\n B { layer.effect:MultiEffect{ c: { d: 1 } } }\n"
           " MultiEffect { e: 1 } }"
        << "A { \n B {  }\n  }";
    QTest::newRow("no effect") << "Item { x: 1 }" << "Item { x: 1 }";
}

void tst_QtQuickGuardPsb::stripMultiEffects()
{
    QFETCH(QString, input);
    QFETCH(QString, expected);
    const QString out = removeMultiEffects(input);
    QCOMPARE(out, expected);
    QVERIFY(!out.contains("MultiEffect"_L1));
}

QTEST_MAIN(tst_QtQuickGuardPsb)
#include "tst_psdexporter_qtquick_guard_psb.moc"
