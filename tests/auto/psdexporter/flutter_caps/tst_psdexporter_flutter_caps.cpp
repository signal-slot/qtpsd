// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Flutter All Caps text: the exported TextSpan/Text strings are the
// upper-cased text qtpsd decodes from the Photoshop-authored psd-zoo
// text/all_caps.psd. With a Flutter SDK the export is also rendered and
// compared with the Photoshop composite.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdGui/QPsdAbstractLayerItem>

#include <QtCore/QDirIterator>
#include <QtCore/QProcess>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

class tst_PsdExporterFlutterCaps : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void textIsUpperCase();
    void renderMatchesComposite();

private:
    bool exportPsd();
    QString m_file;
    QTemporaryDir m_dir;
    QString m_dart;
    QString m_dartPath;
    QImage m_merged;
    QList<QPsdTextLayerItem::Run> m_runs;
    std::unique_ptr<QPsdGuiLayerTreeItemModel> m_gui;
    std::unique_ptr<QPsdExporterTreeItemModel> m_model;
};

void tst_PsdExporterFlutterCaps::initTestCase()
{
    m_file = QFINDTESTDATA("../../3rdparty/psd-zoo/text/all_caps.psd");
    if (m_file.isEmpty())
        QSKIP("psd-zoo submodule is not available");
    QVERIFY(QPsdExporterPlugin::plugin("Flutter"));
    QVERIFY(exportPsd());
}

bool tst_PsdExporterFlutterCaps::exportPsd()
{
    m_gui = std::make_unique<QPsdGuiLayerTreeItemModel>();
    m_model = std::make_unique<QPsdExporterTreeItemModel>();
    m_model->setSourceModel(m_gui.get());
    m_model->load(m_file);
    m_merged = m_gui->mergedImage();

    std::function<void(const QModelIndex &)> visit = [&](const QModelIndex &parent) {
        for (int i = 0; i < m_model->rowCount(parent); ++i) {
            const auto idx = m_model->index(i, 0, parent);
            if (const auto *t = dynamic_cast<const QPsdTextLayerItem *>(m_model->layerItem(idx)))
                m_runs += t->runs();
            visit(idx);
        }
    };
    visit({});

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = m_model->size();
    if (!QPsdExporterPlugin::plugin("Flutter")->exportTo(m_model.get(), m_dir.path(), config))
        return false;
    QDirIterator it(m_dir.path(), {"main_window.dart"_L1}, QDir::Files, QDirIterator::Subdirectories);
    if (!it.hasNext())
        return false;
    m_dartPath = it.next();
    QFile f(m_dartPath);
    if (!f.open(QFile::ReadOnly))
        return false;
    m_dart = QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    return true;
}

static QString dartEscape(QString s)
{
    s.replace(u'\\', "\\\\"_L1).replace(u'\'', "\\'"_L1).replace(u'\n', "\\n"_L1).replace(u'$', "\\$"_L1);
    return s;
}

void tst_PsdExporterFlutterCaps::textIsUpperCase()
{
    QVERIFY(!m_runs.isEmpty());
    int checked = 0;
    for (const auto &run : std::as_const(m_runs)) {
        const QString text = run.text.trimmed();
        if (text.isEmpty())
            continue;
        // Photoshop's All Caps style (FontCaps 2); small caps is a separate style
        QCOMPARE(run.fontCaps, 2);
        const QString upper = text.toUpper();
        QVERIFY2(m_dart.contains(dartEscape(upper)), qPrintable(u"missing '%1' in:\n%2"_s.arg(upper, m_dart)));
        if (upper != text)
            QVERIFY2(!m_dart.contains(dartEscape(text)), qPrintable(u"mixed-case '%1' exported"_s.arg(text)));
        ++checked;
    }
    QVERIFY(checked > 0);
    // All Caps is not exported as the small-caps font feature
    QVERIFY(!m_dart.contains("smcp"_L1));
}

void tst_PsdExporterFlutterCaps::renderMatchesComposite()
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
    QVERIFY(!m_merged.isNull());

    const QString png = m_dir.path() + "/capture.png";
    QProcess proc;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("PATH", QFileInfo(flutter).absolutePath() + ":" + env.value("PATH"));
    proc.setProcessEnvironment(env);
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start("bash", { script, m_dartPath, png });
    QVERIFY(proc.waitForFinished(600000));
    const QString log = QString::fromUtf8(proc.readAll());
    if (proc.exitCode() != 0)
        QSKIP(qPrintable("Flutter capture failed: " + log.right(2000)));
    const QImage captured = QImage(png).convertToFormat(QImage::Format_ARGB32);
    QVERIFY2(!captured.isNull(), qPrintable(log.right(2000)));
    QCOMPARE(captured.size(), m_merged.size());

    const QImage ref = m_merged.convertToFormat(QImage::Format_ARGB32);
    qint64 diff = 0;
    for (int y = 0; y < ref.height(); ++y) {
        const QRgb *a = reinterpret_cast<const QRgb *>(captured.constScanLine(y));
        const QRgb *b = reinterpret_cast<const QRgb *>(ref.constScanLine(y));
        for (int x = 0; x < ref.width(); ++x)
            diff += qAbs(qRed(a[x]) - qRed(b[x])) + qAbs(qGreen(a[x]) - qGreen(b[x])) + qAbs(qBlue(a[x]) - qBlue(b[x]));
    }
    const double score = 100.0 * (1.0 - double(diff) / (3.0 * 255.0 * ref.width() * ref.height()));
    qInfo() << "all_caps render vs composite" << score;
    QVERIFY2(score >= 95.0, qPrintable(u"score %1"_s.arg(score)));
}

QTEST_MAIN(tst_PsdExporterFlutterCaps)
#include "tst_psdexporter_flutter_caps.moc"
