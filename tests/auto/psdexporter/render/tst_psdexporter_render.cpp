// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtCore/QProcess>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

#include <cmath>
#include <tuple>

#include "../../shared/textface.h"

using namespace Qt::StringLiterals;

// Copied from tst_psdexporter_similarity.cpp so both tests score alike.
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

// Renders the Slint and LVGL exports of psd-zoo files and scores them against
// the Photoshop-merged Image Data stored in the same file. Tools:
//   Slint: QTPSD_SLINT_VIEWER (path to slint-viewer, else PATH), plus DISPLAY,
//          xdotool and ImageMagick import (see scripts/slint2png.sh).
//   LVGL:  QTPSD_LVGL_CAPTURE (path to the capture_env.sh of a tools/lvgl_capture
//          build, else LVGL_CAPTURE_ENV / the in-tree build) and a C compiler.
// Rows of an exporter whose tools are missing are skipped.
class tst_PsdExporterRender : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void slint_data();
    void slint();
    void lvgl_data();
    void lvgl();

private:
    void addRows() const;
    QString slintSkipReason() const;
    QString lvglSkipReason() const;
    QImage imageData(const QString &psd) const;
    bool run(const QString &program, const QStringList &args, const QProcessEnvironment &env, QString *error) const;
    void check(const char *plugin, const QString &mainFile, const QString &script,
               const QProcessEnvironment &env);

    QString m_root;
    QString m_zoo;
};

void tst_PsdExporterRender::initTestCase()
{
    m_zoo = QFINDTESTDATA("../../3rdparty/psd-zoo/");
    if (m_zoo.isEmpty() || !QFileInfo::exists(m_zoo + u"/mask/mask.psd"_s))
        QSKIP("psd-zoo submodule is not checked out");
    const QString slintScript = QFINDTESTDATA("../../../../scripts/slint2png.sh");
    if (!slintScript.isEmpty())
        m_root = QFileInfo(slintScript).absolutePath() + u"/.."_s;
    m_root = QDir::cleanPath(m_root);
}

// Floors are percentages against the Photoshop-merged Image Data. The baseline
// rows sit about 3 points below their measured scores; the baked c3 files
// (blend modes, adjustments, masks, effects, hidden) measure 97-100 on Slint
// (slint-viewer) and were floored at 90. Neither Slint (slint-viewer) nor
// LVGL (tools/lvgl_capture, plan #584) bakes them any more (no-rasterization
// policy of 2026-12-23, docs/export_policy.md): what an exporter draws
// natively still measures 97-100 and keeps the floor of 90; the rest leave
// the blend, adjustment or effect out and report it, so their floors are the
// measured score (in the comment) minus about 3 points, 0 where the omission
// leaves no pixel close enough.
void tst_PsdExporterRender::addRows() const
{
    QTest::addColumn<QString>("psd");
    QTest::addColumn<double>("floor");
    const bool isSlint = QString::fromLatin1(QTest::currentTestFunction()) == u"slint"_s;
    auto row = [&](const char *psd, double slintFloor, double lvglFloor) {
        QTest::newRow(psd) << QString::fromLatin1(psd) << (isSlint ? slintFloor : lvglFloor);
    };
    row("blend_mode/multiply.psd", 97, 97);
    row("shape/rect_full.psd", 97, 97);
    row("mask/mask.psd", 90, 90);
    row("text/align_left.psd", 92, 85);
    row("blend_mode/overlay.psd", 0, 0); // Slint 0.0, LVGL 0.0
    row("blend_mode/screen.psd", 0, 0); // Slint 0.0, LVGL 0.0
    row("blend_mode/hue.psd", 0, 0); // Slint 0.0, LVGL 0.0
    row("blend_mode/lighten.psd", 0, 0); // Slint 0.0, LVGL 0.0
    row("adjustment/invert.psd", 0, 90); // Slint 0.0
    row("adjustment/threshold.psd", 0, 0); // Slint 0.0, LVGL 0.0
    row("adjustment/exposure.psd", 0, 90); // Slint 0.0
    row("adjustment/black_white.psd", 7, 7); // Slint 9.8, LVGL 9.8
    row("adjustment/brightness_legacy.psd", 0, 90); // Slint 0.0
    row("adjustment/posterize.psd", 35, 35); // Slint 38.3, LVGL 38.3
    row("adjustment/levels_perchannel.psd", 35, 90); // Slint 38.3
    row("mask/clipping_mask.psd", 23, 90); // Slint 26.0
    row("mask/clipping_chain.psd", 34, 90); // Slint 37.2
    row("mask/mask_inverted.psd", 90, 90);
    row("mask/multiple_layer_masks.psd", 90, 90);
    row("mask/feather.psd", 90, 90);
    row("effect/satin.psd", 10, 10); // Slint 12.9, LVGL 12.9
    row("effect/inner_glow_center.psd", 12, 12); // Slint 15.3, LVGL 15.3
    row("effect/color_overlay_blendmode.psd", 52, 52); // Slint 55.4, LVGL 55.4
    row("effect/multiple_effects.psd", 18, 90); // Slint 21.6
    row("layer/hidden.psd", 90, 90);
}

void tst_PsdExporterRender::slint_data() { addRows(); }
void tst_PsdExporterRender::lvgl_data() { addRows(); }

static QString findTool(const QString &envName, const QString &fallbackName)
{
    const QString fromEnv = qEnvironmentVariable(envName.toUtf8().constData());
    if (!fromEnv.isEmpty())
        return QFileInfo::exists(fromEnv) ? fromEnv : QString();
    return QStandardPaths::findExecutable(fallbackName);
}

QString tst_PsdExporterRender::slintSkipReason() const
{
    if (m_zoo.isEmpty())
        return u"psd-zoo submodule is not checked out"_s;
    if (m_root.isEmpty() || !QFileInfo::exists(m_root + u"/scripts/slint2png.sh"_s))
        return u"scripts/slint2png.sh not found"_s;
    if (findTool(u"QTPSD_SLINT_VIEWER"_s, u"slint-viewer"_s).isEmpty())
        return u"slint-viewer not found (set QTPSD_SLINT_VIEWER)"_s;
    if (qEnvironmentVariableIsEmpty("DISPLAY"))
        return u"DISPLAY is not set (run under Xvfb)"_s;
    if (QStandardPaths::findExecutable(u"xdotool"_s).isEmpty()
        || QStandardPaths::findExecutable(u"import"_s).isEmpty())
        return u"xdotool or ImageMagick import not found"_s;
    return {};
}

QString tst_PsdExporterRender::lvglSkipReason() const
{
    if (m_zoo.isEmpty())
        return u"psd-zoo submodule is not checked out"_s;
    if (m_root.isEmpty() || !QFileInfo::exists(m_root + u"/scripts/lvgl2png.sh"_s))
        return u"scripts/lvgl2png.sh not found"_s;
    QString env = qEnvironmentVariable("QTPSD_LVGL_CAPTURE");
    if (env.isEmpty())
        env = qEnvironmentVariable("LVGL_CAPTURE_ENV");
    if (env.isEmpty())
        env = m_root + u"/tools/lvgl_capture/build/capture_env.sh"_s;
    if (!QFileInfo::exists(env))
        return u"lvgl_capture build not found (set QTPSD_LVGL_CAPTURE to its capture_env.sh)"_s;
    if (QStandardPaths::findExecutable(u"cc"_s).isEmpty())
        return u"C compiler 'cc' not found"_s;
    return {};
}

QImage tst_PsdExporterRender::imageData(const QString &psd) const
{
    QPsdParser parser;
    parser.load(psd);
    const auto header = parser.fileHeader();
    return QtPsdGui::imageDataToImage(parser.imageData(), header, parser.colorModeData(), parser.iccProfile());
}

bool tst_PsdExporterRender::run(const QString &program, const QStringList &args,
                                const QProcessEnvironment &env, QString *error) const
{
    QProcess p;
    p.setProcessEnvironment(env);
    p.start(program, args);
    if (!p.waitForFinished(180000)) {
        p.kill();
        p.waitForFinished();
        *error = u"timeout: "_s + program;
        return false;
    }
    if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0) {
        *error = u"%1 failed (%2)\n%3"_s.arg(program).arg(p.exitCode())
                     .arg(QString::fromUtf8(p.readAllStandardError()));
        return false;
    }
    return true;
}

void tst_PsdExporterRender::check(const char *plugin, const QString &mainFile,
                                  const QString &script, const QProcessEnvironment &env)
{
    QFETCH(QString, psd);
    QFETCH(double, floor);

    const QString psdPath = m_zoo + u"/"_s + psd;
    QVERIFY2(QFileInfo::exists(psdPath), qPrintable(psdPath));

    const QImage expected = imageData(psdPath);
    QVERIFY2(!expected.isNull(), "Image Data could not be decoded");

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString outDir = tmp.filePath(u"export"_s);
    QVERIFY(QDir().mkpath(outDir));

    {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&guiModel);
        model.load(psdPath);
        QPsdExporterPlugin::ExportConfig config;
        config.targetSize = model.size();
        auto exporter = QPsdExporterPlugin::plugin(plugin);
        QVERIFY2(exporter, plugin);
        QVERIFY(exporter->exportTo(&model, outDir, config));
    }
    // Slint draws text with the families the exporter wrote, resolved by the
    // host's fontconfig like Qt: its floors need the faces they were measured
    // with. LVGL draws text with the Montserrat built into lvgl_capture.
    if (qstrcmp(plugin, "Slint") == 0)
        QPSD_REQUIRE_FACES(TextFace::documentMismatch(psdPath, TextFace::measuredFaces(true)));

    const QString main = outDir + u"/"_s + mainFile;
    QVERIFY2(QFileInfo::exists(main), qPrintable(main));
    const QString png = tmp.filePath(u"render.png"_s);
    QString error;
    QVERIFY2(run(script, {main, png}, env, &error), qPrintable(error));

    const QImage rendered(png);
    QVERIFY2(!rendered.isNull(), "capture produced no image");
    QCOMPARE(rendered.size(), expected.size());

    const double score = compareImages(expected, rendered);
    qInfo().noquote() << plugin << psd << "score" << QString::number(score, 'f', 1)
                      << "floor" << floor;
    QVERIFY2(score >= floor, qPrintable(u"%1 %2: score %3 < floor %4"_s
                                            .arg(QLatin1String(plugin), psd)
                                            .arg(score, 0, 'f', 1).arg(floor, 0, 'f', 1)));
}

void tst_PsdExporterRender::slint()
{
    const QString reason = slintSkipReason();
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert(u"SLINT_VIEWER_BIN"_s, findTool(u"QTPSD_SLINT_VIEWER"_s, u"slint-viewer"_s));
    check("Slint", u"MainWindow.slint"_s, m_root + u"/scripts/slint2png.sh"_s, env);
}

void tst_PsdExporterRender::lvgl()
{
    const QString reason = lvglSkipReason();
    if (!reason.isEmpty())
        QSKIP(qPrintable(reason));
    auto env = QProcessEnvironment::systemEnvironment();
    const QString captureEnv = qEnvironmentVariable("QTPSD_LVGL_CAPTURE");
    if (!captureEnv.isEmpty())
        env.insert(u"LVGL_CAPTURE_ENV"_s, captureEnv);
    check("LVGL", u"main_screen.c"_s, m_root + u"/scripts/lvgl2png.sh"_s, env);
}

QTEST_MAIN(tst_PsdExporterRender)
#include "tst_psdexporter_render.moc"
