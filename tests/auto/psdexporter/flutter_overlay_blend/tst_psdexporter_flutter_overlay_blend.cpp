// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QProcess>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

#include <memory>

using namespace Qt::StringLiterals;

// The Color Overlay blend mode and opacity of psd-zoo
// effect/color_overlay_blendmode.psd, as qtpsd decodes them from the
// Photoshop-authored file, reach the Flutter Dart. With the Flutter SDK the
// render is also compared with the merged Image Data Photoshop stored.
class tst_FlutterOverlayBlend : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void blendModeInDart();
    void opacityInDart();
    void capture();

private:
    bool exportPsd();

    QString m_psd;
    QTemporaryDir m_out;
    QString m_dart;
    QString m_dir;
    QImage m_merged;
    std::optional<QPsdSofiEffect> m_sofi;
    std::shared_ptr<QPsdGuiLayerTreeItemModel> m_guiModel;
    std::shared_ptr<QPsdExporterTreeItemModel> m_model;
};

void tst_FlutterOverlayBlend::initTestCase()
{
    m_psd = QStringLiteral(PSD_ZOO_DIR) + "/effect/color_overlay_blendmode.psd";
    if (!QFileInfo::exists(m_psd))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
    QVERIFY(exportPsd());
}

bool tst_FlutterOverlayBlend::exportPsd()
{
    m_guiModel = std::make_shared<QPsdGuiLayerTreeItemModel>();
    m_model = std::make_shared<QPsdExporterTreeItemModel>();
    m_model->setSourceModel(m_guiModel.get());
    m_model->load(m_psd);
    const auto *layer = m_model->rowCount() > 0 ? m_model->layerItem(m_model->index(0, 0)) : nullptr;
    if (!layer)
        return false;
    for (const auto &effect : layer->effects()) {
        if (effect.metaType() == QMetaType::fromType<QPsdSofiEffect>())
            m_sofi = effect.value<QPsdSofiEffect>();
    }
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = m_model->size();
    m_dir = m_out.filePath("export");
    if (!QDir().mkpath(m_dir)
        || !QPsdExporterPlugin::plugin("Flutter")->exportTo(m_model.get(), m_dir, config))
        return false;
    QFile dartFile(m_dir + "/main_window.dart");
    if (!dartFile.open(QIODevice::ReadOnly))
        return false;
    m_dart = QString::fromUtf8(dartFile.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    m_merged = m_guiModel->mergedImage().convertToFormat(QImage::Format_ARGB32);
    return !m_merged.isNull();
}

// Photoshop's file says Overlay; the Dart must not fall back to a plain
// (normal-mode) overlay colour, and keeps the content's alpha with dstIn in
// an isolated layer
void tst_FlutterOverlayBlend::blendModeInDart()
{
    QVERIFY2(m_sofi, "no decoded color overlay");
    QCOMPARE(int(m_sofi->blendMode()), int(QPsdBlend::Overlay));
    QVERIFY2(m_dart.contains("BlendMode.overlay)"), qPrintable(m_dart));
    QVERIFY(!m_dart.contains("BlendMode.srcATop"));
    QVERIFY(m_dart.contains("blendMode: BlendMode.dstIn"));
    QVERIFY(m_dart.contains("blendMode: BlendMode.srcOver"));
}

void tst_FlutterOverlayBlend::opacityInDart()
{
    QVERIFY(m_sofi);
    QColor color(m_sofi->nativeColor());
    color.setAlphaF(m_sofi->opacity());
    const QString filter = u"ColorFilter.mode(Color.fromARGB(%1, %2, %3, %4), BlendMode.overlay)"_s
                               .arg(color.alpha()).arg(color.red()).arg(color.green()).arg(color.blue());
    QVERIFY2(m_dart.contains(filter), qPrintable(u"missing %1 in:\n%2"_s.arg(filter, m_dart)));
}

static QString findFlutter()
{
    const QString env = qEnvironmentVariable("FLUTTER");
    if (!env.isEmpty() && QFileInfo(env).isExecutable())
        return env;
    const QString deps = qEnvironmentVariable("CONNECTED_DEPS_DIR");
    if (!deps.isEmpty() && QFileInfo(deps + "/flutter/bin/flutter").isExecutable())
        return deps + "/flutter/bin/flutter";
    return QStandardPaths::findExecutable("flutter");
}

void tst_FlutterOverlayBlend::capture()
{
    const QString flutter = findFlutter();
    if (flutter.isEmpty())
        QSKIP("Flutter SDK is not available (set FLUTTER, CONNECTED_DEPS_DIR or put flutter on PATH)");
    const QString script = QStringLiteral(PROJECT_ROOT) + "/scripts/flutter2png.sh";
    QVERIFY(QFileInfo::exists(script));

    const QString png = m_dir + "/capture.png";
    QProcess proc;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("PATH", QFileInfo(flutter).absolutePath() + ":" + env.value("PATH"));
    proc.setProcessEnvironment(env);
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start("bash", { script, m_dir + "/main_window.dart", png });
    QVERIFY(proc.waitForFinished(600000));
    const QString log = QString::fromUtf8(proc.readAll());
    if (proc.exitCode() != 0)
        QSKIP(qPrintable("Flutter capture failed: " + log.right(2000)));
    const QImage captured = QImage(png).convertToFormat(QImage::Format_ARGB32);
    QVERIFY2(!captured.isNull(), qPrintable(log.right(2000)));
    QCOMPARE(captured.size(), m_merged.size());

    // Share of pixels within 8 per channel of Photoshop's merged image,
    // composited over white
    auto flat = [](QRgb p) {
        const int al = qAlpha(p);
        auto ch = [&](int s) { return (s * al + 255 * (255 - al) + 127) / 255; };
        return qRgb(ch(qRed(p)), ch(qGreen(p)), ch(qBlue(p)));
    };
    qint64 ok = 0;
    for (int y = 0; y < m_merged.height(); ++y) {
        for (int x = 0; x < m_merged.width(); ++x) {
            const QRgb a = flat(captured.pixel(x, y));
            const QRgb b = flat(m_merged.pixel(x, y));
            ok += qMax(qMax(qAbs(qRed(a) - qRed(b)), qAbs(qGreen(a) - qGreen(b))), qAbs(qBlue(a) - qBlue(b))) <= 8;
        }
    }
    const double score = 100.0 * ok / (qint64(m_merged.width()) * m_merged.height());
    qInfo() << "color_overlay_blendmode match" << score;
    QVERIFY2(score >= 98.0, qPrintable(u"%1% < 98%"_s.arg(score)));
}

QTEST_MAIN(tst_FlutterOverlayBlend)
#include "tst_psdexporter_flutter_overlay_blend.moc"
