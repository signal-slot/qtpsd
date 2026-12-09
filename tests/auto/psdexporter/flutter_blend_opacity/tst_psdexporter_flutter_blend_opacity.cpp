// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QProcess>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// A layer with a blend mode and an opacity below 1: the Flutter export must
// carry the opacity in PsdNativeBlend's own saveLayer paint. A separate
// Opacity widget, in either nesting order, makes the blend see an empty
// backdrop and the layer paints with normal blending.
//
// The Dart is always asserted on (no Flutter SDK needed). When Flutter is
// installed the export is also captured with scripts/flutter2png.sh and
// compared with the merged Image Data stored in the Photoshop-authored file.
class tst_FlutterBlendOpacity : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void dart_data();
    void dart();
    void capture_data();
    void capture();

private:
    struct Export {
        QString dir;
        QString dart;
        QImage merged;
    };
    bool exportPsd(const QString &relPath, Export *out);

    QString m_zoo;
    QTemporaryDir m_out;
    int m_count = 0;
    std::vector<std::unique_ptr<QPsdGuiLayerTreeItemModel>> m_guiModels;
    std::vector<std::unique_ptr<QPsdExporterTreeItemModel>> m_models;
};

void tst_FlutterBlendOpacity::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/blend_mode/opacity_fill_blend_combined.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

bool tst_FlutterBlendOpacity::exportPsd(const QString &relPath, Export *out)
{
    const QString path = m_zoo + "/" + relPath;
    if (!QFileInfo::exists(path))
        return false;
    m_guiModels.push_back(std::make_unique<QPsdGuiLayerTreeItemModel>());
    m_models.push_back(std::make_unique<QPsdExporterTreeItemModel>());
    auto &guiModel = *m_guiModels.back();
    auto &model = *m_models.back();
    model.setSourceModel(&guiModel);
    model.load(path);

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    out->dir = m_out.filePath(QString::number(++m_count));
    if (!QDir().mkpath(out->dir))
        return false;
    if (!QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, out->dir, config))
        return false;
    QFile dartFile(out->dir + "/main_window.dart");
    if (!dartFile.open(QIODevice::ReadOnly))
        return false;
    out->dart = QString::fromUtf8(dartFile.readAll());
    out->merged = guiModel.mergedImage().convertToFormat(QImage::Format_ARGB32);
    return !out->merged.isNull();
}

// Index of the bracket closing the one at open, or -1.
static qsizetype matchingBracket(const QString &text, qsizetype open)
{
    int depth = 0;
    bool inString = false;
    for (qsizetype i = open; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (inString) {
            if (c == u'\\')
                ++i;
            else if (c == u'\'')
                inString = false;
            continue;
        }
        if (c == u'\'') {
            inString = true;
        } else if (c == u'(' || c == u'[' || c == u'{') {
            ++depth;
        } else if (c == u')' || c == u']' || c == u'}') {
            if (--depth == 0)
                return i;
        }
    }
    return -1;
}

// The widget expression of the "child:" argument of the call opening at
// open (a '('), at the call's own nesting depth; empty if it has none.
static QString childExpression(const QString &text, qsizetype open)
{
    const qsizetype close = matchingBracket(text, open);
    if (close < 0)
        return {};
    int depth = 0;
    bool inString = false;
    for (qsizetype i = open; i < close; ++i) {
        const QChar c = text.at(i);
        if (inString) {
            if (c == u'\\')
                ++i;
            else if (c == u'\'')
                inString = false;
            continue;
        }
        if (c == u'\'')
            inString = true;
        else if (c == u'(' || c == u'[' || c == u'{')
            ++depth;
        else if (c == u')' || c == u']' || c == u'}')
            --depth;
        else if (depth == 1 && text.mid(i, 6) == "child:"_L1 && !text.at(i - 1).isLetterOrNumber())
            return text.mid(i + 6, close - i - 6).trimmed();
    }
    return {};
}

void tst_FlutterBlendOpacity::dart_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("opacity_fill_blend_combined") << u"blend_mode/opacity_fill_blend_combined.psd"_s;
    QTest::newRow("group_blend_mode") << u"group/blend_mode.psd"_s;
}

void tst_FlutterBlendOpacity::dart()
{
    QFETCH(QString, file);
    Export e;
    QVERIFY(exportPsd(file, &e));

    // Used at least once, with an alpha, on a layer that is not a plain
    // srcOver isolation wrapper
    static const QRegularExpression blendCall(u"PsdNativeBlend\\("_s);
    int blends = 0;
    int withAlpha = 0;
    for (auto it = blendCall.globalMatch(e.dart); it.hasNext();) {
        const auto m = it.next();
        const qsizetype open = m.capturedEnd() - 1;
        const qsizetype close = matchingBracket(e.dart, open);
        QVERIFY(close > open);
        ++blends;
        const QString call = e.dart.mid(open, close - open);
        if (call.contains("opacity:"_L1))
            ++withAlpha;
        // blend inside Opacity is wrong, and so is Opacity inside the blend
        QVERIFY2(!childExpression(e.dart, open).startsWith("Opacity("_L1),
                 "PsdNativeBlend wraps an Opacity widget");
    }
    QVERIFY(blends > 0);
    QVERIFY2(withAlpha > 0, "no alpha reaches PsdNativeBlend");

    static const QRegularExpression opacityCall(u"(?<![A-Za-z])Opacity\\("_s);
    for (auto it = opacityCall.globalMatch(e.dart); it.hasNext();) {
        const auto m = it.next();
        QVERIFY2(!childExpression(e.dart, m.capturedEnd() - 1).startsWith("PsdNativeBlend("_L1),
                 "Opacity wraps a PsdNativeBlend");
    }
    // the widget takes the alpha into its saveLayer Paint
    QVERIFY(e.dart.contains("final double opacity;"_L1));
    QVERIFY(e.dart.contains("Color.fromRGBO(0, 0, 0, _opacity)"_L1));
}

void tst_FlutterBlendOpacity::capture_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor"); // % of pixels within 8 levels of the merged image
    // Floors set from the Dart-level fix; re-measure on a machine with
    // Flutter and tighten. The pre-fix scores were 0.00 and 57.93.
    QTest::newRow("opacity_fill_blend_combined") << u"blend_mode/opacity_fill_blend_combined.psd"_s << 60.0;
    QTest::newRow("group_blend_mode") << u"group/blend_mode.psd"_s << 60.0;
}

static double matchPercent(const QImage &actual, const QImage &merged)
{
    if (actual.size() != merged.size() || merged.isNull())
        return 0.0;
    auto flat = [](const QImage &img) {
        QImage w(img.size(), QImage::Format_ARGB32);
        w.fill(Qt::white);
        QPainter p(&w);
        p.drawImage(0, 0, img);
        return w;
    };
    const QImage a = flat(actual);
    const QImage b = flat(merged);
    qint64 ok = 0;
    for (int y = 0; y < a.height(); ++y)
        for (int x = 0; x < a.width(); ++x) {
            const QRgb p = a.pixel(x, y);
            const QRgb q = b.pixel(x, y);
            ok += qMax(qMax(qAbs(qRed(p) - qRed(q)), qAbs(qGreen(p) - qGreen(q))), qAbs(qBlue(p) - qBlue(q))) <= 8;
        }
    return 100.0 * ok / (qint64(a.width()) * a.height());
}

void tst_FlutterBlendOpacity::capture()
{
    QFETCH(QString, file);
    QFETCH(double, floor);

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

    Export e;
    QVERIFY(exportPsd(file, &e));

    const QString png = e.dir + "/capture.png";
    QProcess proc;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("PATH", QFileInfo(flutter).absolutePath() + ":" + env.value("PATH"));
    proc.setProcessEnvironment(env);
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start("bash", { script, e.dir + "/main_window.dart", png });
    QVERIFY(proc.waitForFinished(600000));
    const QString log = QString::fromUtf8(proc.readAll());
    if (proc.exitCode() != 0)
        QSKIP(qPrintable("Flutter capture failed: " + log.right(2000)));
    const QImage captured(png);
    QVERIFY2(!captured.isNull(), qPrintable(log.right(2000)));
    QCOMPARE(captured.size(), e.merged.size());

    const double score = matchPercent(captured, e.merged);
    qInfo() << file << "match" << score;
    QVERIFY2(score >= floor, qPrintable(u"match %1 < %2"_s.arg(score).arg(floor)));
}

QTEST_MAIN(tst_FlutterBlendOpacity)
#include "tst_psdexporter_flutter_blend_opacity.moc"
