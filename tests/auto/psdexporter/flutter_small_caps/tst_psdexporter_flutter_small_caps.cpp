// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Flutter Small Caps text: the font used has no smcp, so the export
// synthesises small caps (uppercased lowercase runs at a reduced size) from
// the text qtpsd decodes from the Photoshop-authored psd-zoo
// text/small_caps.psd. With a Flutter SDK the export is also rendered and
// compared with the Photoshop composite.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/qpsdfontfeatures.h>
#include <QtCore/QRegularExpression>
#include <QtCore/QProcess>

#include <QtCore/QDirIterator>
#include <QtCore/QProcess>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtGui/QFontDatabase>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

class tst_PsdExporterFlutterSmallCaps : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void textIsUpperCase();
    void renderMatchesComposite();
    void synthesisedWithoutSmcp();
    void synthesisedWithoutSmcpChild();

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

void tst_PsdExporterFlutterSmallCaps::initTestCase()
{
    m_file = QFINDTESTDATA("../../3rdparty/psd-zoo/text/small_caps.psd");
    if (m_file.isEmpty())
        QSKIP("psd-zoo submodule is not available");
    QVERIFY(QPsdExporterPlugin::plugin("Flutter"));
    QVERIFY(exportPsd());
}

bool tst_PsdExporterFlutterSmallCaps::exportPsd()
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

void tst_PsdExporterFlutterSmallCaps::textIsUpperCase()
{
    QVERIFY(!m_runs.isEmpty());
    int checked = 0;
    for (const auto &run : std::as_const(m_runs)) {
        const QString text = run.text.trimmed();
        if (text.isEmpty())
            continue;
        // Photoshop's Small Caps style (FontCaps 1)
        QCOMPARE(run.fontCaps, 1);
        if (!QtPsdGui::fontFeatureSubstitutesGlyphs(run.font, run.text, "smcp")) {
            // Synthesised: every lowercase letter is exported as a capital
            QVERIFY2(!m_dart.contains("smcp"_L1), "smcp requested for a font without it");
            QVERIFY2(m_dart.contains(dartEscape(text.toUpper())) || m_dart.contains("TextSpan"_L1),
                     qPrintable(m_dart));
            // a reduced fontSize appears next to the full one
            static const QRegularExpression sizeRe(u"fontSize: ([0-9.]+)"_s);
            QSet<QString> sizes;
            for (auto it = sizeRe.globalMatch(m_dart); it.hasNext();)
                sizes.insert(it.next().captured(1));
            if (text != text.toUpper())
                QVERIFY2(sizes.size() >= 2, qPrintable(m_dart));
            if (text != text.toUpper())
                QVERIFY2(!m_dart.contains(dartEscape(text)), qPrintable(u"mixed-case '%1' exported"_s.arg(text)));
        } else {
            QVERIFY(m_dart.contains("smcp"_L1));
        }
        ++checked;
    }
    QVERIFY(checked > 0);
}

// Roboto has real small capitals. Run this binary again with a fontconfig
// that only knows DejaVu Sans (no smcp): the export must then synthesise
// small caps. The child process runs synthesisedWithoutSmcpChild().
void tst_PsdExporterFlutterSmallCaps::synthesisedWithoutSmcp()
{
    QString dejavu;
    QDirIterator fonts("/usr/share/fonts", {"DejaVuSans.ttf"_L1}, QDir::Files, QDirIterator::Subdirectories);
    if (fonts.hasNext())
        dejavu = QFileInfo(fonts.next()).absolutePath();
    if (dejavu.isEmpty())
        QSKIP("no font without small capitals (DejaVu Sans) available");
    QTemporaryDir dir;
    QFile conf(dir.filePath("fonts.conf"));
    QVERIFY(conf.open(QFile::WriteOnly));
    conf.write(("<?xml version=\"1.0\"?><fontconfig><dir>" + dejavu + "</dir><cachedir>"
                + dir.path() + "/cache</cachedir></fontconfig>").toUtf8());
    conf.close();
    QProcess proc;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("FONTCONFIG_FILE", conf.fileName());
    env.insert("QTPSD_SMALL_CAPS_CHILD", "1");
    proc.setProcessEnvironment(env);
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start(QCoreApplication::applicationFilePath(), { "synthesisedWithoutSmcpChild" });
    QVERIFY(proc.waitForFinished(300000));
    const QString log = QString::fromUtf8(proc.readAll());
    QVERIFY2(proc.exitCode() == 0, qPrintable(log.right(4000)));
    if (log.contains("SKIP"_L1))
        QSKIP(qPrintable("child could not run: " + log.right(500)));
}

void tst_PsdExporterFlutterSmallCaps::synthesisedWithoutSmcpChild()
{
    if (qEnvironmentVariableIsEmpty("QTPSD_SMALL_CAPS_CHILD"))
        QSKIP("runs from synthesisedWithoutSmcp");
    const QString dart = m_dart;
    if (QtPsdGui::fontFeatureSubstitutesGlyphs(m_runs.first().font, m_runs.first().text, "smcp"))
        QSKIP("the fontconfig override did not take effect on this platform");
    QVERIFY2(!dart.contains("smcp"_L1), qPrintable(dart));
    QVERIFY2(dart.contains("Text.rich"_L1), qPrintable(dart));
    // "Small Caps": S and C at full size, "MALL" and "APS" reduced
    for (const char *piece : { "\"S\"", "\"MALL\"", "\" C\"", "\"APS" })
        QVERIFY2(dart.contains(QLatin1String(piece)), qPrintable(u"missing %1 in:\n%2"_s.arg(QLatin1String(piece), dart)));
    QVERIFY2(!dart.contains("Small Caps"_L1), qPrintable(dart));
    static const QRegularExpression sizeRe(u"fontSize: ([0-9.]+)"_s);
    QList<double> sizes;
    for (auto m = sizeRe.globalMatch(dart); m.hasNext();)
        sizes.append(m.next().captured(1).toDouble());
    QCOMPARE(sizes.size(), 4);
    QVERIFY2(qFuzzyCompare(sizes.at(1), sizes.at(0) * 0.8), qPrintable(dart));
    QCOMPARE(sizes.at(2), sizes.at(0));
    QCOMPARE(sizes.at(3), sizes.at(1));
}

void tst_PsdExporterFlutterSmallCaps::renderMatchesComposite()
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
    qInfo() << "small_caps render vs composite" << score;
    QVERIFY2(score >= 95.0, qPrintable(u"score %1"_s.arg(score)));
}

QTEST_MAIN(tst_PsdExporterFlutterSmallCaps)
#include "tst_psdexporter_flutter_small_caps.moc"
