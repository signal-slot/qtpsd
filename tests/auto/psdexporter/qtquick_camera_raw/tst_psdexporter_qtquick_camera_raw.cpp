// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdDescriptor>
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
#include <QtQuick/QQuickView>
#include <QtQuick/QQuickWindow>
#include <QtTest/QtTest>

#include <cmath>
#include <tuple>

using namespace Qt::Literals::StringLiterals;

// The QtQuick export of the Camera Raw filter adjustment (clrd: Clarity and
// Dehaze). It is a chain of ShaderEffect passes of cameraraw.frag.qsb (no
// baked image, no pre-rendered LUT): the tests check the passes and the
// decoded amounts in the QML, and score the render against the Photoshop
// merged composite (Image Data) decoded by qtpsd, with the metric of
// scripts/measure_exporter_similarity.sh (compareImages is the one of
// tst_psdexporter_similarity).
//
// The software scene graph (the offscreen platform) ignores ShaderEffect; the
// export keeps the layers below visible there, so the software floors guard
// that fallback (the unadjusted render, as before the shader). The GL floors
// need a real scene graph, e.g.
//   QT_QPA_PLATFORM=xcb xvfb-run -a tst_psdexporter_qtquick_camera_raw
// with Mesa OpenGL, and are skipped on the software backend. Floors are the
// scores measured under xvfb-run with Mesa llvmpipe (software: offscreen)
// minus 1 point, rounded down to one decimal. Before the shader, QtQuick
// left the adjustment out: clarity_dehaze_max 40.47, dehaze_positive 90.94,
// clarity_dehaze_both 97.79, dehaze_negative 99.46
// (scripts/measure_exporter_similarity.sh --exporters qtquick).
struct Row {
    const char *name;
    double softwareMinimum;
    double glMinimum;
};

static const Row rows[] = {
    {"clarity_dehaze_max", 39.3, 98.9},
    {"dehaze_positive", 89.6, 99.0},
    {"clarity_dehaze_both", 96.5, 99.0},
    {"dehaze_negative", 98.5, 99.0},
    {"clarity_positive", 99.0, 99.0},
    {"clarity_dehaze", 99.0, 99.0},
    {"clarity_clipped", 99.0, 99.0},
};

static double compareImages(const QImage &img1, const QImage &img2)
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
        for (int x = 0; x < w; ++x) {
            const QRgb p1 = linesA[y][x];
            const QRgb p2 = linesB[y][x];
            const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
            const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));
            if (cr1 >= 250 && cg1 >= 250 && cb1 >= 250 && cr2 >= 250 && cg2 >= 250 && cb2 >= 250)
                continue;
            ++pixelsWithContent;
            double d = pixelDist(p1, p2);
            if (d > rampStart) {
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

namespace {

// Clarity and Dehaze of a Camera Raw adjustment layer, as qtpsd decodes them
// from the Photoshop-authored file
struct CameraRaw {
    QString layerName;
    double clarity = 0.0;
    double dehaze = 0.0;
};

QList<CameraRaw> decodeCameraRaw(const QString &psd)
{
    QList<CameraRaw> result;
    QPsdParser parser;
    parser.load(psd);
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    for (const auto &record : records) {
        const auto ali = record.additionalLayerInformation();
        if (!ali.contains("clrd"))
            continue;
        QVariantMap data = ali.value("clrd").toMap();
        if (data.isEmpty() && ali.value("clrd").canConvert<QPsdDescriptor>()) {
            const auto hash = ali.value("clrd").value<QPsdDescriptor>().data();
            for (auto it = hash.cbegin(); it != hash.cend(); ++it)
                data.insert(QString::fromLatin1(it.key()), it.value());
        }
        result.append({ QString::fromUtf8(record.name()),
                        qBound(-100.0, data.value(u"clarity"_s).toDouble(), 100.0),
                        qBound(-100.0, data.value(u"dehaze"_s).toDouble(), 100.0) });
    }
    return result;
}

// Exports the psd-zoo file with the QtQuick exporter into dir
bool exportQtQuick(const QString &psd, const QString &dir, QList<QPsdExporterPlugin::UnsupportedAttribute> *unsupported = nullptr)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    if (!exporter)
        return false;
    QDir().mkpath(dir);
    const bool ok = exporter->exportTo(&model, dir, config);
    if (unsupported)
        *unsupported = exporter->unsupportedAttributes();
    return ok;
}

QString readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
}

int countPass(const QString &qml, int pass)
{
    return int(qml.count(QRegularExpression(u"property int crPass: %1\\n"_s.arg(pass))));
}

} // namespace

class tst_QtQuickCameraRaw : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void shaderExport_data();
    void shaderExport();
    void negativeClarityReported();
    void similarity_data();
    void similarity();

private:
    QString m_zoo;
    bool m_software = false;
};

void tst_QtQuickCameraRaw::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/adjustment/clarity_dehaze_max.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));

    // The platform plugin picks the software backend when it has no GL, but
    // only once a window exists, so create one before asking.
    { QQuickWindow probe; }
    m_software = QQuickWindow::sceneGraphBackend() == "software"_L1
        || qEnvironmentVariable("QT_QUICK_BACKEND") == "software"_L1;
}

void tst_QtQuickCameraRaw::shaderExport_data()
{
    QTest::addColumn<QString>("name");
    for (const Row &row : rows)
        QTest::newRow(row.name) << QString::fromLatin1(row.name);
}

// The QML runs the Camera Raw passes with the amounts decoded from the file,
// and nothing is baked into an image
void tst_QtQuickCameraRaw::shaderExport()
{
    QFETCH(QString, name);
    const QString psd = m_zoo + "/adjustment/" + name + ".psd";
    const QList<CameraRaw> layers = decodeCameraRaw(psd);
    QVERIFY(!layers.isEmpty());

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = out.filePath(name);
    QVERIFY(exportQtQuick(psd, dir));
    const QString qml = readFile(dir + "/MainWindow.ui.qml");
    QVERIFY(!qml.isEmpty());

    // One final pass per Camera Raw layer, carrying the decoded amounts
    const QRegularExpression finalRe(
        uR"(ShaderEffect \{\n\s*id: (_cr_\d+_final)\n(?:\s*[^\n]*\n)*?\s*property real clarity: ([-\d.e]+)\n(?:\s*[^\n]*\n)*?\s*property real dehaze: ([-\d.e]+)\n)"_s);
    QList<std::pair<double, double>> exported;
    for (auto it = finalRe.globalMatch(qml); it.hasNext();) {
        const auto m = it.next();
        exported.append({ m.captured(2).toDouble(), m.captured(3).toDouble() });
    }
    int active = 0;
    bool anyClarity = false;
    bool anyDehaze = false;
    bool anyPositiveDehaze = false;
    for (const CameraRaw &layer : layers) {
        if (layer.clarity <= 0.0 && layer.dehaze == 0.0)
            continue;
        ++active;
        anyClarity |= layer.clarity > 0.0;
        anyDehaze |= layer.dehaze != 0.0;
        anyPositiveDehaze |= layer.dehaze > 0.0;
        bool found = false;
        for (const auto &[clarity, dehaze] : std::as_const(exported))
            found |= qFuzzyCompare(1.0 + clarity, 1.0 + layer.clarity) && qFuzzyCompare(1.0 + dehaze, 1.0 + layer.dehaze);
        QVERIFY2(found, qPrintable(u"%1: no final pass with clarity %2 and dehaze %3"_s
                                       .arg(layer.layerName).arg(layer.clarity).arg(layer.dehaze)));
    }
    QCOMPARE(exported.size(), active);
    QCOMPARE(countPass(qml, 9), active);
    // Identity settings (clarity_dehaze has neither amount) need no shader
    QCOMPARE(QFileInfo::exists(dir + "/cameraraw.frag.qsb"), active > 0);
    QCOMPARE(qml.contains(u"fragmentShader: \"cameraraw.frag.qsb\""_s), active > 0);
    if (active == 0)
        return;

    // The passes the amounts need (pass numbers of cameraraw.frag)
    QCOMPARE(countPass(qml, 2) > 0, anyClarity);      // clarity
    QCOMPARE(countPass(qml, 3) > 0, anyDehaze);       // dark channel
    QCOMPARE(countPass(qml, 4) > 0, anyDehaze);       // atmospheric light
    QCOMPARE(countPass(qml, 6) > 0, anyPositiveDehaze); // transmission
    QCOMPARE(countPass(qml, 8) > 0, anyPositiveDehaze); // guided filter

    // The layers below stay visible where ShaderEffect cannot run
    QVERIFY(qml.contains(u"hideSource: GraphicsInfo.api !== GraphicsInfo.Software"_s));

    // No image of the adjusted result: the images are the layers' own and
    // the adjustment's weight mask
    for (const CameraRaw &layer : layers) {
        const QStringList images = QDir(dir + "/images").entryList(QDir::Files);
        for (const QString &image : images) {
            if (!image.contains(layer.layerName, Qt::CaseInsensitive))
                continue;
            QVERIFY2(image.contains("_weight"_L1), qPrintable(u"unexpected image %1"_s.arg(image)));
        }
    }
    QVERIFY(!QFileInfo::exists(dir + "/images/merged.png"));
}

// Negative clarity has no fitted model: it is left out and reported
void tst_QtQuickCameraRaw::negativeClarityReported()
{
    const QString psd = m_zoo + "/adjustment/clarity_negative.psd";
    const QList<CameraRaw> layers = decodeCameraRaw(psd);
    QCOMPARE(layers.size(), 1);
    QVERIFY(layers.first().clarity < 0.0);
    QCOMPARE(layers.first().dehaze, 0.0);

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = out.filePath(u"clarity_negative"_s);
    QList<QPsdExporterPlugin::UnsupportedAttribute> unsupported;
    QVERIFY(exportQtQuick(psd, dir, &unsupported));
    const QString qml = readFile(dir + "/MainWindow.ui.qml");
    QVERIFY(!qml.contains(u"cameraraw.frag.qsb"_s));
    const QPsdExporterPlugin::UnsupportedAttribute expected { layers.first().layerName, u"Camera Raw negative clarity"_s };
    QVERIFY2(unsupported.contains(expected), qPrintable(u"%1 attribute(s) reported"_s.arg(unsupported.size())));
}

void tst_QtQuickCameraRaw::similarity_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<double>("softwareMinimum");
    QTest::addColumn<double>("glMinimum");
    for (const Row &row : rows)
        QTest::newRow(row.name) << QString::fromLatin1(row.name) << row.softwareMinimum << row.glMinimum;
}

void tst_QtQuickCameraRaw::similarity()
{
    QFETCH(QString, name);
    QFETCH(double, softwareMinimum);
    QFETCH(double, glMinimum);
    const double minimum = m_software ? softwareMinimum : glMinimum;

    // Photoshop's merged composite, decoded by qtpsd
    const QString psd = m_zoo + "/adjustment/" + name + ".psd";
    QPsdParser parser;
    parser.load(psd);
    const auto imageData = parser.imageData();
    QVERIFY(imageData.width() > 0 && imageData.height() > 0);
    const QImage truth = QtPsdGui::imageDataToImage(imageData, parser.fileHeader(),
                                                    parser.colorModeData(), parser.iccProfile());
    QVERIFY(!truth.isNull());

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = out.filePath(name);
    QVERIFY(exportQtQuick(psd, dir));
    const QString qmlPath = dir + "/MainWindow.ui.qml";

    // The software scene graph cannot run MultiEffect; it drops the layer it
    // is attached to. Render without the effects there, as the other QtQuick
    // score suites do.
    if (m_software) {
        QFile file(qmlPath);
        QVERIFY(file.open(QIODevice::ReadWrite));
        QString qml = QString::fromUtf8(file.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
        qml.remove(QRegularExpression("layer\\.effect: MultiEffect \\{[^}]*\\}"));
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
    if (qEnvironmentVariableIsSet("QTPSD_TEST_DUMP"))
        rendered.save(qEnvironmentVariable("QTPSD_TEST_DUMP") + "/" + name + ".png");

    const double score = compareImages(truth, rendered);
    qInfo().noquote() << "SCORE" << (m_software ? "software" : "gl") << name << QString::number(score, 'f', 2);
    QVERIFY2(score >= minimum,
             qPrintable(u"%1: %2%% is below the floor %3%%"_s.arg(name).arg(score, 0, 'f', 2).arg(minimum, 0, 'f', 2)));
}

QTEST_MAIN(tst_QtQuickCameraRaw)
#include "tst_psdexporter_qtquick_camera_raw.moc"
