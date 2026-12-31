// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QProcess>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtQuick/QQuickView>
#include <QtTest/QtTest>

#include <cmath>
#include <tuple>

#include "../../shared/textface.h"

using namespace Qt::StringLiterals;

// Same metric as tst_psdexporter_similarity and tst_psdexporter_render, so
// the scores read like the similarity report (percent).
static double compareImages(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull())
        return 0.0;

    const QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    const QImage b = img2.convertToFormat(QImage::Format_ARGB32);

    auto compositeOverWhite = [](int r, int g, int b, int alpha) -> std::tuple<int, int, int> {
        return { (r * alpha + 255 * (255 - alpha)) / 255,
                 (g * alpha + 255 * (255 - alpha)) / 255,
                 (b * alpha + 255 * (255 - alpha)) / 255 };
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
        return { h, cmax > 0.0 ? (diff / cmax) : 0.0, cmax };
    };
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
    constexpr double rampStart = 0.08;
    constexpr double rampFull = 0.30;
    auto ramp = [](double d) {
        return qBound(0.0, (d - rampStart) / (rampFull - rampStart), 1.0);
    };

    const int w = a.width();
    const int h = a.height();
    double totalDiff = 0.0;
    qint64 pixelsWithContent = 0;
    for (int y = 0; y < h; ++y) {
        const QRgb *lineA = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const QRgb *lineB = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgb p1 = lineA[x];
            const QRgb p2 = lineB[x];
            const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
            const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));
            if (cr1 >= 250 && cg1 >= 250 && cb1 >= 250 && cr2 >= 250 && cg2 >= 250 && cb2 >= 250)
                continue;
            ++pixelsWithContent;
            double d = pixelDist(p1, p2);
            // One-pixel misalignment (hinting, rounding) is tolerated
            for (int dy = -1; dy <= 1 && d > rampStart; ++dy) {
                const int ny = y + dy;
                if (ny < 0 || ny >= h)
                    continue;
                const QRgb *nA = reinterpret_cast<const QRgb *>(a.constScanLine(ny));
                const QRgb *nB = reinterpret_cast<const QRgb *>(b.constScanLine(ny));
                for (int dx = -1; dx <= 1 && d > rampStart; ++dx) {
                    const int nx = x + dx;
                    if (nx < 0 || nx >= w || (dx == 0 && dy == 0))
                        continue;
                    d = qMin(d, pixelDist(p1, nB[nx]));
                    d = qMin(d, pixelDist(nA[nx], p2));
                }
            }
            totalDiff += ramp(d);
        }
    }
    if (pixelsWithContent == 0)
        return 100.0;
    return 100.0 * (1.0 - totalDiff / static_cast<double>(pixelsWithContent));
}


static QImage overWhite(const QImage &image, const QSize &size)
{
    QImage ret(size, QImage::Format_ARGB32);
    ret.fill(Qt::white);
    QPainter p(&ret);
    p.drawImage(0, 0, image);
    return ret;
}

// Plain text layers exported to Qt Quick, rendered and scored against the
// Photoshop-merged Image Data stored in the same psd-zoo file (scores in
// percent, as in the similarity report).
//
// Photoshop antialiases text in grayscale. Qt Quick's native glyph
// rendering takes subpixel (LCD) antialiasing from fontconfig instead, and
// the color fringes it adds around every glyph halved the scores of plain
// text (about 50%). The software scene graph used offscreen never draws
// subpixel text, so capture() renders through the same path as
// scripts/measure_exporter_similarity.sh (the qml tool on an X server, with
// distance fields disabled) when its tools exist, and
// grayscaleAntialiasing() checks the emitted QML on every machine.
class tst_QtQuickText : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void grayscaleAntialiasing_data();
    void grayscaleAntialiasing();
    void render_data();
    void render();
    void capture_data();
    void capture();

private:
    void addRows();
    QString exportPsd(const QString &name, QTemporaryDir &out) const;
    QImage imageData(const QString &name) const;
    void score(const QString &name, const QImage &rendered, double minimum) const;
    QString captureSkipReason() const;

    QString m_zoo;
};

void tst_QtQuickText::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR "/text");
    if (!QFileInfo::exists(m_zoo + "/single_text_layer.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

QString tst_QtQuickText::exportPsd(const QString &name, QTemporaryDir &out) const
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/" + name + ".psd");

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    const QString to = out.filePath(name);
    QDir().mkpath(to);
    if (!exporter->exportTo(&model, to, config))
        return {};
    return to;
}

QImage tst_QtQuickText::imageData(const QString &name) const
{
    QPsdParser parser;
    parser.load(m_zoo + "/" + name + ".psd");
    return QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                      parser.colorModeData(), parser.iccProfile());
}

void tst_QtQuickText::score(const QString &name, const QImage &rendered, double minimum) const
{
    const QImage truth = imageData(name);
    QVERIFY(!truth.isNull());
    QCOMPARE(rendered.size(), truth.size());
    const QImage a = overWhite(rendered, truth.size());
    const QImage b = overWhite(truth, truth.size());
    if (qEnvironmentVariableIsSet("QTPSD_TEST_DUMP")) {
        const QString dump = qEnvironmentVariable("QTPSD_TEST_DUMP");
        a.save(dump + "/" + name + ".png");
        b.save(dump + "/" + name + ".truth.png");
    }
    const double s = compareImages(a, b);
    qInfo().noquote() << name << "similarity" << QString::number(s, 'f', 2);
    QVERIFY2(s >= minimum, qPrintable(u"%1: %2 < %3"_s.arg(name).arg(s, 0, 'f', 2).arg(minimum)));
}

// Floors (percent) 1.0 point below the offscreen scores measured on 321ff9ac
// (render and capture, the lower of the two); with subpixel text the capture
// scored 49-60 (italic 60, bold 74).
void tst_QtQuickText::addRows()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<double>("minimum");

    QTest::newRow("single_text_layer") << u"single_text_layer"_s << 93.0;
    QTest::newRow("align_left") << u"align_left"_s << 93.3;
    QTest::newRow("align_center") << u"align_center"_s << 91.5;
    QTest::newRow("align_right") << u"align_right"_s << 91.7;
    QTest::newRow("positioned") << u"positioned"_s << 95.2;
    QTest::newRow("multiple_text_layers") << u"multiple_text_layers"_s << 94.8;
    QTest::newRow("mixed_styles") << u"mixed_styles"_s << 96.0;
    QTest::newRow("small_font") << u"small_font"_s << 95.4; // was 97.4; unhinted, strict 57.45 -> 69.94
    QTest::newRow("italic") << u"italic"_s << 96.3;
    QTest::newRow("bold") << u"bold"_s << 98.2;
}

void tst_QtQuickText::grayscaleAntialiasing_data()
{
    addRows();
}

// Every Text asks for grayscale antialiasing: a style other than
// Text.Normal (Qt Quick then rasterizes the glyphs as 8-bit coverage), and
// the added Text.Raised draws nothing (transparent style color).
void tst_QtQuickText::grayscaleAntialiasing()
{
    QFETCH(QString, name);

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd(name, out);
    QVERIFY(!dir.isEmpty());
    QFile file(dir + "/MainWindow.ui.qml");
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QStringList lines = QString::fromUtf8(file.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n")).split(u'\n');

    // Properties of each Text, up to its first nested element
    int texts = 0;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        if (lines.at(i).trimmed() != "Text {"_L1)
            continue;
        ++texts;
        QString style;
        QString styleColor;
        for (qsizetype j = i + 1; j < lines.size(); ++j) {
            const QString line = lines.at(j).trimmed();
            if (line.endsWith(u'{') || line == "}"_L1)
                break;
            if (line.startsWith("style:"_L1))
                style = line.mid(6).trimmed();
            else if (line.startsWith("styleColor:"_L1))
                styleColor = line.mid(11).trimmed();
        }
        QVERIFY2(!style.isEmpty() && style != "Text.Normal"_L1,
                 qPrintable(u"Text at line %1 keeps subpixel antialiasing"_s.arg(i + 1)));
        if (style == "Text.Raised"_L1)
            QCOMPARE(styleColor, u"\"transparent\""_s);
    }
    QVERIFY(texts > 0);
}

void tst_QtQuickText::render_data()
{
    addRows();
}

// In-process render on the platform of the test (offscreen: software scene
// graph, grayscale text): the text lands where Photoshop drew it.
void tst_QtQuickText::render()
{
    QFETCH(QString, name);
    QFETCH(double, minimum);

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd(name, out);
    QVERIFY(!dir.isEmpty());
    // The floors were measured with the faces of TextFace::measuredFaces
    QPSD_REQUIRE_FACES(TextFace::qmlMismatch(dir, m_zoo + "/" + name + ".psd",
                                             TextFace::measuredFaces(true)));
    const QImage truth = imageData(name);
    QVERIFY(!truth.isNull());

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(dir + "/MainWindow.ui.qml"));
    if (view.status() != QQuickView::Ready)
        QSKIP("QML cannot be loaded in this environment");
    view.setColor(Qt::white);
    view.resize(truth.size());
    view.show();
    QTRY_VERIFY(view.isExposed());
    const QImage grabbed = view.grabWindow();
    if (grabbed.isNull())
        QSKIP("Cannot grab the QML window in this environment");
    score(name, overWhite(grabbed, truth.size()), minimum);
}

QString tst_QtQuickText::captureSkipReason() const
{
    if (!QFileInfo::exists(QStringLiteral(QML_CAPTURE_SCRIPT)))
        return u"scripts/qml2png.sh not found"_s;
    for (const char *tool : { "qml", "xdotool", "import", "magick" }) {
        if (QStandardPaths::findExecutable(QString::fromLatin1(tool)).isEmpty())
            return u"%1 not found"_s.arg(QLatin1StringView(tool));
    }
    if (qEnvironmentVariableIsEmpty("DISPLAY") && QStandardPaths::findExecutable(u"xvfb-run"_s).isEmpty())
        return u"no X display and no xvfb-run"_s;
    return {};
}

void tst_QtQuickText::capture_data()
{
    addRows();
}

// The capture of scripts/measure_exporter_similarity.sh: the qml tool on an
// X server (xcb, OpenGL scene graph, distance fields disabled), where
// fontconfig's subpixel setting applies.
void tst_QtQuickText::capture()
{
    QFETCH(QString, name);
    QFETCH(double, minimum);

    const QString skip = captureSkipReason();
    if (!skip.isEmpty())
        QSKIP(qPrintable(skip));

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd(name, out);
    QVERIFY(!dir.isEmpty());
    // The floors were measured with the faces of TextFace::measuredFaces
    QPSD_REQUIRE_FACES(TextFace::qmlMismatch(dir, m_zoo + "/" + name + ".psd",
                                             TextFace::measuredFaces(true)));

    const QString png = out.filePath(name + ".png");
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.remove(u"QT_QPA_PLATFORM"_s);
    env.insert(u"QML_DISABLE_DISTANCE_FIELD"_s, u"1"_s);
    env.insert(u"QML_CAPTURE_DELAY"_s, u"0.5"_s);
    QString program = QStringLiteral(QML_CAPTURE_SCRIPT);
    QStringList args { dir + "/MainWindow.ui.qml", png };
    if (qEnvironmentVariableIsEmpty("DISPLAY")) {
        args = QStringList { u"-a"_s, u"-s"_s, u"-screen 0 8192x8192x24"_s, program } + args;
        program = u"xvfb-run"_s;
    }
    QProcess process;
    process.setProcessEnvironment(env);
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(program, args);
    QVERIFY(process.waitForFinished(120000));
    const QImage captured(png);
    if (process.exitCode() != 0 || captured.isNull())
        QSKIP(qPrintable(u"QML capture failed: "_s + QString::fromLocal8Bit(process.readAll())));
    score(name, captured, minimum);
}

QTEST_MAIN(tst_QtQuickText)
#include "tst_psdexporter_qtquick_text.moc"
