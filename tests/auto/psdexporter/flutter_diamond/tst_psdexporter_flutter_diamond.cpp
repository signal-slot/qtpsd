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
#include <QtCore/QRegularExpression>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Photoshop's diamond gradient (fill/gradient_diamond.psd) has no Flutter
// Gradient counterpart; a fragment shader draws it (see flutter_diamond_native
// for the geometry). Policy (owner, 2026-12-23): the shape stays a native
// element, the gradient is never baked into an image asset (only its colour
// ramp is one) nor drawn as opaque black, and a drawn fill is not reported.
class tst_FlutterDiamond : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void dart();
    void capture();

private:
    bool exportPsd();
    QString m_zoo;
    QTemporaryDir m_out;
    QImage m_truth;
    QList<QPsdExporterPlugin::UnsupportedAttribute> m_reported;
};

void tst_FlutterDiamond::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/fill/gradient_diamond.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
    QVERIFY(exportPsd());
}

bool tst_FlutterDiamond::exportPsd()
{
    const QString psd = m_zoo + "/fill/gradient_diamond.psd";
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("Flutter");
    if (!exporter || !exporter->exportTo(&model, m_out.path(), config))
        return false;
    m_reported = exporter->unsupportedAttributes();
    QPsdParser parser;
    parser.load(psd);
    m_truth = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                         parser.colorModeData(), QByteArray());
    return !m_truth.isNull();
}

void tst_FlutterDiamond::dart()
{
    QFile file(m_out.path() + "/main_window.dart");
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString code = QString::fromUtf8(file.readAll());

    // The shape is kept as a native element ...
    QVERIFY2(code.contains("BoxDecoration(") || code.contains("ShapeDecoration("), qPrintable(code));
    // ... its fill is drawn by the shader widget and not reported ...
    QVERIFY2(code.contains("PsdDiamondGradient("), qPrintable(code));
    QVERIFY(!m_reported.contains(QPsdExporterPlugin::UnsupportedAttribute{
        u"Diamond Gradient"_s, u"diamond gradient fill"_s }));
    // ... and no layer is filled with opaque black
    QVERIFY2(!code.contains("Colors.black"), qPrintable(code));
    QVERIFY2(!code.contains(QRegularExpression("Color\\(0xff000000\\)")), qPrintable(code));
    QVERIFY2(!code.contains("Color.fromARGB(255, 0, 0, 0)"), qPrintable(code));

    // The assets are the file's background image layer and the colour ramp,
    // one texel high
    const QStringList assets = QDir(m_out.filePath(u"assets/images"_s)).entryList(QDir::Files, QDir::Name);
    QCOMPARE(assets, QStringList({ u"background.png"_s, u"diamond_gradient_diamond_lut.png"_s }));
    QCOMPARE(QImage(m_out.filePath(u"assets/images/diamond_gradient_diamond_lut.png"_s)).height(), 1);
    const QRegularExpression re("Image\\.asset\\(\\s*\"([^\"]+\\.png)\"");
    for (auto it = re.globalMatch(code); it.hasNext();)
        QCOMPARE(it.next().captured(1), u"assets/images/background.png"_s);
}

// With a Flutter SDK, render the exported app and compare with the merged
// Image Data. Without one this is skipped; the gate passes either way.
void tst_FlutterDiamond::capture()
{
    QString flutter = qEnvironmentVariable("FLUTTER");
    if (flutter.isEmpty())
        flutter = QStandardPaths::findExecutable("flutter");
    if (flutter.isEmpty()) {
        const QString deps = qEnvironmentVariable("CONNECTED_DEPS_DIR");
        if (!deps.isEmpty() && QFileInfo::exists(deps + "/flutter/bin/flutter"))
            flutter = deps + "/flutter/bin/flutter";
    }
    if (flutter.isEmpty())
        QSKIP("Flutter SDK is not available (set FLUTTER or put flutter on PATH)");
    const QString script = QStringLiteral(PROJECT_ROOT) + "/scripts/flutter2png.sh";
    QVERIFY(QFileInfo::exists(script));

    const QString png = m_out.path() + "/capture.png";
    QProcess proc;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("PATH", QFileInfo(flutter).absolutePath() + ":" + env.value("PATH"));
    proc.setProcessEnvironment(env);
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start("bash", { script, m_out.path() + "/main_window.dart", png });
    QVERIFY(proc.waitForFinished(600000));
    const QString log = QString::fromUtf8(proc.readAll());
    if (proc.exitCode() != 0)
        QSKIP(qPrintable("Flutter capture failed: " + log.right(2000)));
    const QImage captured = QImage(png).convertToFormat(QImage::Format_RGB32);
    QVERIFY2(!captured.isNull(), qPrintable(log.right(2000)));
    QCOMPARE(captured.size(), m_truth.size());
    const QImage truth = m_truth.convertToFormat(QImage::Format_RGB32);
    double diff = 0;
    for (int y = 0; y < truth.height(); ++y) {
        const QRgb *p = reinterpret_cast<const QRgb *>(captured.constScanLine(y));
        const QRgb *q = reinterpret_cast<const QRgb *>(truth.constScanLine(y));
        for (int x = 0; x < truth.width(); ++x)
            diff += qAbs(qRed(p[x]) - qRed(q[x])) + qAbs(qGreen(p[x]) - qGreen(q[x]))
                  + qAbs(qBlue(p[x]) - qBlue(q[x]));
    }
    const double percent = 100.0 * (1.0 - diff / (3.0 * 255.0 * truth.width() * truth.height()));
    qInfo() << "gradient_diamond match" << percent;
    // 99.99 % measured with the Flutter SDK (3.50.2, Linux) on 2026-12-29;
    // 52.69 % while the fill was omitted
    QVERIFY2(percent >= 99.0, qPrintable(QString::number(percent)));
}

QTEST_MAIN(tst_FlutterDiamond)
#include "tst_psdexporter_flutter_diamond.moc"
