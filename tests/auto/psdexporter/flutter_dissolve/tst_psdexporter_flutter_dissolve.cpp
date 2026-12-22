// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/qpsdblend.h>
#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QProcess>
#include <QtCore/QRegularExpression>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// The Flutter export of blend_mode/dissolve.psd must use the shader's
// dissolve mode (Flutter has no native BlendMode for it).
//
// Always: main_window.dart wraps the dissolve layer in PsdBlend with the id
// shaderBlendMode() emits for Dissolve, and that id is a case of
// psd_blend.frag's switch that is not the normal-blend fallback.
//
// With Flutter (QSKIP otherwise): the export is captured with
// scripts/flutter2png.sh and the coverage fraction of the dithered region
// (the share of its pixels that show the layer instead of the backdrop) is
// compared with the one of the Photoshop-merged Image Data. Photoshop's
// random pattern cannot be matched pixel for pixel, so only the fraction is
// compared. Set QTPSD_FLUTTER_DISSOLVE_REPORT=1 to print the numbers.
class tst_FlutterDissolve : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void dartUsesShaderDissolve();
    void capture();

private:
    static QString readFile(const QString &path);
    // Share of the pixels of rect that are closer to `fg` than to `bg`
    static double coverage(const QImage &image, const QRect &rect, QRgb fg, QRgb bg);

    QString m_psd;
    QTemporaryDir m_out;
    QString m_dir;
    QRect m_region;
    QRgb m_fg = 0;
    QRgb m_bg = 0;
    QImage m_truth;
};

QString tst_FlutterDissolve::readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    return QString::fromUtf8(file.readAll().replace("\r\n", "\n"));
}

static int distance(QRgb a, QRgb b)
{
    return qAbs(qRed(a) - qRed(b)) + qAbs(qGreen(a) - qGreen(b)) + qAbs(qBlue(a) - qBlue(b));
}

double tst_FlutterDissolve::coverage(const QImage &image, const QRect &rect, QRgb fg, QRgb bg)
{
    const QImage img = image.convertToFormat(QImage::Format_ARGB32);
    qint64 shown = 0;
    qint64 total = 0;
    for (int y = rect.top(); y <= rect.bottom(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = rect.left(); x <= rect.right(); ++x) {
            ++total;
            if (distance(line[x], fg) < distance(line[x], bg))
                ++shown;
        }
    }
    return total ? double(shown) / total : 0.0;
}

void tst_FlutterDissolve::initTestCase()
{
    m_psd = QStringLiteral(PSD_ZOO_DIR "/blend_mode/dissolve.psd");
    if (!QFileInfo::exists(m_psd))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());

    QPsdParser parser;
    parser.load(m_psd);
    m_truth = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                         parser.colorModeData(), parser.iccProfile());
    QVERIFY2(!m_truth.isNull(), "no Photoshop Image Data in the file");

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_psd);
    QCOMPARE(model.size(), m_truth.size());

    // Facts decoded from the Photoshop-authored file: the top layer is in
    // Dissolve mode at reduced opacity above the backdrop layer.
    const QPsdAbstractLayerItem *dissolve = nullptr;
    const QPsdAbstractLayerItem *backdrop = nullptr;
    for (int row = 0; row < model.rowCount(); ++row) {
        const auto *item = model.layerItem(model.index(row, 0));
        if (!item || !item->isVisible())
            continue;
        if (item->record().blendMode() == QPsdBlend::Dissolve)
            dissolve = item;
        else if (!backdrop)
            backdrop = item;
    }
    QVERIFY2(dissolve, "no visible Dissolve layer");
    QVERIFY2(backdrop, "no backdrop layer");
    const double alpha = dissolve->opacity() * dissolve->fillOpacity();
    QVERIFY2(alpha > 0.05 && alpha < 0.95, qPrintable(QString::number(alpha)));

    m_region = dissolve->rect().intersected(QRect(QPoint(), m_truth.size()));
    QVERIFY(!m_region.isEmpty());
    // Layer and backdrop colors at the middle of the region
    const QImage layerImage = dissolve->image().convertToFormat(QImage::Format_ARGB32);
    const QPoint mid = layerImage.rect().center();
    m_fg = layerImage.pixel(mid) | 0xff000000;
    const QImage backImage = backdrop->image().convertToFormat(QImage::Format_ARGB32);
    const QPoint backMid = m_region.center() - backdrop->rect().topLeft();
    QVERIFY(backImage.rect().contains(backMid));
    m_bg = backImage.pixel(backMid) | 0xff000000;
    QVERIFY2(distance(m_fg, m_bg) > 90, "layer and backdrop colors are too close to tell apart");

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    m_dir = m_out.filePath("dissolve");
    QVERIFY(QDir().mkpath(m_dir));
    QVERIFY(QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, m_dir, config));
}

void tst_FlutterDissolve::dartUsesShaderDissolve()
{
    // The id the exporter emits for Dissolve, read from the exporter source
    QFile srcFile(QStringLiteral(FLUTTER_PLUGIN_SOURCE));
    QVERIFY(srcFile.open(QIODevice::ReadOnly));
    const QString cpp = QString::fromUtf8(srcFile.readAll());
    const auto idMatch = QRegularExpression(u"case QPsdBlend::Mode::Dissolve: return (\\d+);"_s).match(cpp);
    QVERIFY2(idMatch.hasMatch(), "shaderBlendMode() does not map Dissolve");
    const int id = idMatch.captured(1).toInt();

    const QString dart = readFile(m_dir + "/main_window.dart");
    QVERIFY(dart.contains("import './psd_blend.dart';"));
    const auto m = QRegularExpression(u"PsdBlend\\(\\s*mode: (\\d+),"_s).match(dart);
    QVERIFY2(m.hasMatch(), "no PsdBlend in main_window.dart");
    QCOMPARE(m.captured(1).toInt(), id);

    // The shader has a dissolve case that computes something
    static const QRegularExpression block(u"/\\*.*?\\*/"_s, QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression line(u"//[^\\n]*"_s);
    QString frag = readFile(m_dir + "/shaders/psd_blend.frag");
    QVERIFY2(!frag.isEmpty(), "shaders/psd_blend.frag is not exported");
    frag.replace(block, u" "_s).replace(line, QString());
    const auto c = QRegularExpression(u"const\\s+int\\s+DISSOLVE\\s*=\\s*(\\d+)\\s*;"_s).match(frag);
    QVERIFY2(c.hasMatch(), "no DISSOLVE constant in psd_blend.frag");
    QCOMPARE(c.captured(1).toInt(), id);
    const auto cs = QRegularExpression(u"case\\s+DISSOLVE\\s*:\\s*([^;]*);"_s).match(frag);
    QVERIFY2(cs.hasMatch(), "no DISSOLVE case in psd_blend.frag");
    QVERIFY(!cs.captured(1).trimmed().startsWith(u"break"_s));
    QVERIFY(!QRegularExpression(u"^B\\s*=\\s*Cs$"_s).match(cs.captured(1).trimmed()).hasMatch());
}

void tst_FlutterDissolve::capture()
{
    QString flutter = QStandardPaths::findExecutable(u"flutter"_s);
    const QString root = qEnvironmentVariable("FLUTTER_ROOT");
    if (flutter.isEmpty() && !root.isEmpty() && QFileInfo::exists(root + "/bin/flutter"))
        flutter = root + "/bin/flutter";
    if (flutter.isEmpty())
        QSKIP("Flutter is not installed (no flutter in PATH or FLUTTER_ROOT)");
    const QString bash = QStandardPaths::findExecutable(u"bash"_s);
    if (bash.isEmpty())
        QSKIP("bash is not available to run scripts/flutter2png.sh");

    const QString png = m_dir + "/capture.png";
    QProcess process;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(u"PATH"_s, QFileInfo(flutter).absolutePath() + QDir::listSeparator() + env.value(u"PATH"_s));
    if (!env.contains(u"TMPDIR"_s))
        env.insert(u"TMPDIR"_s, m_out.path());
    process.setProcessEnvironment(env);
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(bash, { QStringLiteral(FLUTTER_CAPTURE_SCRIPT), m_dir + "/main_window.dart", png });
    QVERIFY(process.waitForStarted());
    QVERIFY2(process.waitForFinished(600000), "flutter2png.sh timed out");
    const QByteArray log = process.readAll();
    QVERIFY2(process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0, log.right(4000).constData());

    const QImage captured(png);
    QVERIFY2(!captured.isNull(), "no capture");
    QCOMPARE(captured.size(), m_truth.size());

    const double expected = coverage(m_truth, m_region, m_fg, m_bg);
    const double actual = coverage(captured, m_region, m_fg, m_bg);
    if (qEnvironmentVariableIsSet("QTPSD_FLUTTER_DISSOLVE_REPORT"))
        qInfo("coverage: Photoshop %.4f, Flutter %.4f", expected, actual);
    // Dithered, so neither all backdrop nor all layer
    QVERIFY2(expected > 0.05 && expected < 0.95, qPrintable(QString::number(expected)));
    QVERIFY2(qAbs(actual - expected) < 0.05,
             qPrintable(u"coverage %1, Photoshop %2"_s.arg(actual).arg(expected)));
}

QTEST_MAIN(tst_FlutterDissolve)
#include "tst_psdexporter_flutter_dissolve.moc"
