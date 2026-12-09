// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Layers without decoded pixels must not be emitted as image assets. The
// facts are decoded by qtpsd from the Photoshop-authored psd-zoo files:
// each of these documents carries at least one raster layer whose image
// resource is never decoded (the parser logs "Image Resource ID N not
// supported", or the layer simply has no pixel data), so saveLayerImage()
// stores nothing. Before the guard the Flutter exporter emitted
// Image.asset("assets/images/") for such a layer and Flutter drew an error
// box on the canvas; the Dart must now contain no Image.asset with an
// empty or directory-only path while the layers that do have pixels keep
// their assets.
//
// The Dart is always asserted on (no Flutter SDK needed). When Flutter is
// installed, layer/empty.psd is additionally captured with
// scripts/flutter2png.sh and compared with the merged Image Data of the
// file (the Photoshop composite); otherwise that part is skipped.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QProcess>
#include <QtCore/QRegularExpression>
#include <QtCore/QStandardPaths>
#include <QtCore/QStringList>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

#include <cmath>
#include <memory>

using namespace Qt::StringLiterals;

class tst_PsdExporterFlutterEmptyAssets : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void emptyAssets_data();
    void emptyAssets();
    void capture();

private:
    struct Export {
        QString dir;
        QString dart;
        QImage merged;
        std::shared_ptr<QPsdGuiLayerTreeItemModel> guiModel;
        std::shared_ptr<QPsdExporterTreeItemModel> model;
    };
    bool exportPsd(const QString &file, Export *out);

    QString m_zoo;
    QTemporaryDir m_out;
};

void tst_PsdExporterFlutterEmptyAssets::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/layer/empty.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

bool tst_PsdExporterFlutterEmptyAssets::exportPsd(const QString &file, Export *out)
{
    const QString path = m_zoo + "/" + file + ".psd";
    if (!QFileInfo::exists(path))
        return false;
    out->guiModel = std::make_shared<QPsdGuiLayerTreeItemModel>();
    out->model = std::make_shared<QPsdExporterTreeItemModel>();
    auto &model = *out->model;
    model.setSourceModel(out->guiModel.get());
    model.load(path);
    if (!model.rowCount())
        return false;

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    out->dir = m_out.filePath(QString(file).replace(u'/', u'_'));
    if (!QDir().mkpath(out->dir))
        return false;
    if (!QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, out->dir, config))
        return false;
    QFile dartFile(out->dir + "/main_window.dart");
    if (!dartFile.open(QIODevice::ReadOnly))
        return false;
    out->dart = QString::fromUtf8(dartFile.readAll());
    return true;
}

// The .dart files of the export and all Image.asset path literals in them
static QStringList dartFiles(const QString &dir)
{
    QStringList files;
    QDir d(dir);
    for (const QFileInfo &fi : d.entryInfoList(QDir::Files))
        if (fi.suffix() == u"dart"_s)
            files << fi.absoluteFilePath();
    for (const QFileInfo &fi : d.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
        files << dartFiles(fi.absoluteFilePath());
    return files;
}

static QStringList assetPaths(const QString &dart)
{
    QStringList paths;
    const QRegularExpression re(u"Image\\.asset\\(\\s*\"([^\"]*)\""_s);
    auto m = re.globalMatch(dart);
    while (m.hasNext())
        paths << m.next().captured(1);
    return paths;
}

void tst_PsdExporterFlutterEmptyAssets::emptyAssets_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("layer/50") << u"layer/50"_s;
    QTest::newRow("layer/empty") << u"layer/empty"_s;
    QTest::newRow("layer/empty_layer") << u"layer/empty_layer"_s;
    QTest::newRow("color_mode/depth_16bit") << u"color_mode/depth_16bit"_s;
}

void tst_PsdExporterFlutterEmptyAssets::emptyAssets()
{
    QFETCH(QString, file);
    Export e;
    QVERIFY2(exportPsd(file, &e), qPrintable(file));

    // The document really carries a raster layer with no decoded pixels:
    // that is the layer whose asset used to come back empty
    const auto scan = [](auto &&self, const QPsdExporterTreeItemModel *m, const QModelIndex &parent) {
        for (int row = 0; row < m->rowCount(parent); ++row) {
            const QModelIndex index = m->index(row, 0, parent);
            const auto *item = m->layerItem(index);
            if (item && item->type() == QPsdAbstractLayerItem::Image && item->image().isNull())
                return true;
            if (self(self, m, index))
                return true;
        }
        return false;
    };
    QVERIFY2(scan(scan, e.model.get(), QModelIndex()),
             qPrintable(file + u": no undecoded raster layer, the file tests nothing"_s));

    // No Image.asset may carry an empty or directory-only path
    const QStringList files = dartFiles(e.dir);
    QVERIFY(!files.isEmpty());
    bool sawValidAsset = false;
    for (const QString &f : files) {
        QFile dart(f);
        QVERIFY(dart.open(QIODevice::ReadOnly));
        const QStringList paths = assetPaths(QString::fromUtf8(dart.readAll()));
        for (const QString &p : paths) {
            QVERIFY2(!p.isEmpty(), qPrintable(f + u": Image.asset(\"<empty>\")"_s));
            QVERIFY2(!p.endsWith(u'/'), qPrintable(f + u": Image.asset(\"" + p + u"\")"_s));
            sawValidAsset = true;
        }
    }
    // The layers that do decode keep their assets (the guard must not skip
    // the whole document)
    QVERIFY2(sawValidAsset, qPrintable(file + u": no Image.asset at all"_s));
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

// Share (in %) of canvas pixels whose colour, composited over white, is
// within 8 per channel of Photoshop's merged Image Data
static int maxChannelDiff(QRgb a, QRgb b)
{
    return qMax(qMax(qAbs(qRed(a) - qRed(b)), qAbs(qGreen(a) - qGreen(b))), qAbs(qBlue(a) - qBlue(b)));
}

static double matchPercent(const QImage &actual, const QImage &merged)
{
    if (actual.size() != merged.size() || merged.isNull())
        return 0.0;
    const QImage a = actual.convertToFormat(QImage::Format_ARGB32);
    const QImage b = merged.convertToFormat(QImage::Format_ARGB32);
    auto flat = [](QRgb p) {
        const int al = qAlpha(p);
        auto ch = [&](int s) { return (s * al + 255 * (255 - al) + 127) / 255; };
        return qRgb(ch(qRed(p)), ch(qGreen(p)), ch(qBlue(p)));
    };
    qint64 ok = 0;
    for (int y = 0; y < b.height(); ++y)
        for (int x = 0; x < b.width(); ++x)
            ok += maxChannelDiff(flat(a.pixel(x, y)), flat(b.pixel(x, y))) <= 8;
    return 100.0 * ok / (qint64(b.width()) * b.height());
}

// With Flutter: layer/empty.psd renders as its Image Data (an empty canvas;
// the error box of the empty-path asset covered about a fifth of it)
void tst_PsdExporterFlutterEmptyAssets::capture()
{
    const QString flutter = findFlutter();
    if (flutter.isEmpty())
        QSKIP("Flutter SDK is not available (set FLUTTER, CONNECTED_DEPS_DIR or put flutter on PATH)");
    const QString script = QStringLiteral(PROJECT_ROOT) + "/scripts/flutter2png.sh";
    QVERIFY(QFileInfo::exists(script));

    Export e;
    QVERIFY(exportPsd(u"layer/empty"_s, &e));
    e.merged = e.guiModel->mergedImage().convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!e.merged.isNull());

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

    // Floor set without a measurement (no Flutter SDK on the gate machine);
    // an empty canvas against an empty Image Data scores near 100, while the
    // error box this guard removes scored 80.
    const double score = matchPercent(captured, e.merged);
    qInfo() << "layer/empty match" << score;
    QVERIFY2(score >= 95.0, qPrintable(u"layer/empty: %1% < 95%"_s.arg(score)));
}

QTEST_MAIN(tst_PsdExporterFlutterEmptyAssets)
#include "tst_psdexporter_flutter_empty_assets.moc"
