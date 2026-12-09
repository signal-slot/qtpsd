// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QProcess>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Layer visibility in the Flutter export: a layer whose eye is off in
// Photoshop must not paint. The expected visibility comes from the flags
// qtpsd decodes from the Photoshop-authored psd-zoo files.
class tst_FlutterLayers : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void hidden();
    void hiddenAnalyzes();

private:
    struct Layer {
        QString name;
        QString asset;
        bool visible;
    };
    QString exportPsd(const QString &name, QList<Layer> *layers);

    QString m_zoo;
    QTemporaryDir m_out;
};

// imageFileName() is protected; expose it to name the layer assets.
struct FileNames : QPsdExporterPlugin
{
    using QPsdExporterPlugin::imageFileName;
};

void tst_FlutterLayers::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR "/layer");
    if (!QFileInfo::exists(m_zoo + "/hidden.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

QString tst_FlutterLayers::exportPsd(const QString &name, QList<Layer> *layers)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/" + name + ".psd");

    // Raster layers of the document with their decoded visibility
    for (int row = 0; row < model.rowCount(); ++row) {
        const QModelIndex index = model.index(row, 0);
        const auto *item = model.layerItem(index);
        if (!item || item->type() != QPsdAbstractLayerItem::Image)
            continue;
        layers->append({ item->name(), FileNames::imageFileName(item->name(), "PNG"), item->isVisible() });
    }

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("Flutter");
    const QString to = m_out.filePath(name);
    QDir().mkpath(to);
    if (!exporter->exportTo(&model, to, config))
        return {};
    return to;
}

// Returns the index of the bracket closing the one at open, or -1.
static qsizetype matchingBracket(const QString &text, qsizetype open)
{
    int depth = 0;
    bool inString = false;
    for (qsizetype i = open; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (inString) {
            if (c == u'\\')
                ++i;
            else if (c == u'"')
                inString = false;
            continue;
        }
        if (c == u'"') {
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

static bool bracketsBalanced(const QString &text)
{
    QList<QChar> stack;
    bool inString = false;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (inString) {
            if (c == u'\\')
                ++i;
            else if (c == u'"')
                inString = false;
            continue;
        }
        if (c == u'"') {
            inString = true;
        } else if (c == u'(' || c == u'[' || c == u'{') {
            stack.append(c);
        } else if (c == u')' || c == u']' || c == u'}') {
            if (stack.isEmpty())
                return false;
            const QChar open = stack.takeLast();
            if ((c == u')' && open != u'(') || (c == u']' && open != u'[') || (c == u'}' && open != u'{'))
                return false;
        }
    }
    return stack.isEmpty() && !inString;
}

// True if position pos lies inside a Visibility(...) whose own visible
// argument is false.
static bool insideHiddenVisibility(const QString &dart, qsizetype pos)
{
    static const QRegularExpression visibleFalse(u"^\\s*visible:\\s*false\\s*,"_s);
    for (qsizetype v = dart.indexOf("Visibility("); v >= 0 && v < pos; v = dart.indexOf("Visibility(", v + 1)) {
        const qsizetype open = v + qsizetype(strlen("Visibility"));
        const qsizetype close = matchingBracket(dart, open);
        if (close < pos)
            continue;
        // Scan the arguments at depth 1 for "visible: false"
        int depth = 0;
        bool inString = false;
        for (qsizetype i = open; i < close; ++i) {
            const QChar c = dart.at(i);
            if (inString) {
                if (c == u'\\')
                    ++i;
                else if (c == u'"')
                    inString = false;
                continue;
            }
            if (c == u'"') {
                inString = true;
            } else if (c == u'(' || c == u'[' || c == u'{') {
                ++depth;
                if (depth == 1 && visibleFalse.match(dart.mid(i + 1, 40)).hasMatch())
                    return true;
            } else if (c == u')' || c == u']' || c == u'}') {
                --depth;
            } else if (c == u',' && depth == 1
                       && visibleFalse.match(dart.mid(i + 1, 40)).hasMatch()) {
                return true;
            }
        }
    }
    return false;
}

void tst_FlutterLayers::hidden()
{
    QList<Layer> layers;
    const QString dir = exportPsd("hidden", &layers);
    QVERIFY(!dir.isEmpty());

    // Decoded from the Photoshop file: one visible and one hidden raster layer
    QCOMPARE(layers.size(), 2);
    int hiddenCount = 0;
    for (const auto &layer : layers)
        hiddenCount += layer.visible ? 0 : 1;
    QCOMPARE(hiddenCount, 1);

    QFile file(dir + "/main_window.dart");
    QVERIFY2(file.open(QIODevice::ReadOnly), "entry file main_window.dart is missing");
    const QString dart = QString::fromUtf8(file.readAll());
    QVERIFY(dart.contains("class MainWindow extends StatelessWidget"));
    QVERIFY2(bracketsBalanced(dart), "unbalanced brackets in main_window.dart");

    for (const auto &layer : layers) {
        const QString ref = u"\"assets/images/%1\""_s.arg(layer.asset);
        const qsizetype pos = dart.indexOf(ref);
        if (layer.visible) {
            QVERIFY2(pos >= 0, qPrintable(u"visible layer %1 is not drawn"_s.arg(layer.name)));
            QVERIFY2(QFileInfo::exists(dir + "/assets/images/" + layer.asset), qPrintable(layer.asset));
            QVERIFY2(!insideHiddenVisibility(dart, pos),
                     qPrintable(u"visible layer %1 is hidden"_s.arg(layer.name)));
        } else if (pos >= 0) {
            QVERIFY2(insideHiddenVisibility(dart, pos),
                     qPrintable(u"hidden layer %1 is drawn"_s.arg(layer.name)));
        }
    }
}

void tst_FlutterLayers::hiddenAnalyzes()
{
    QString flutter = qEnvironmentVariable("FLUTTER");
    if (flutter.isEmpty())
        flutter = QStandardPaths::findExecutable("flutter");
    if (flutter.isEmpty())
        QSKIP("Flutter SDK is not available (set FLUTTER or put flutter on PATH)");

    QList<Layer> layers;
    const QString dir = exportPsd("hidden", &layers);
    QVERIFY(!dir.isEmpty());

    // Minimal Flutter project around the export
    QTemporaryDir project;
    QVERIFY(project.isValid());
    QVERIFY(QDir().mkpath(project.filePath("lib")));
    QVERIFY(QFile::copy(dir + "/main_window.dart", project.filePath("lib/main_window.dart")));
    QFile pubspec(project.filePath("pubspec.yaml"));
    QVERIFY(pubspec.open(QIODevice::WriteOnly));
    pubspec.write("name: qtpsd_flutter_layers\n"
                  "publish_to: \"none\"\n"
                  "environment:\n"
                  "  sdk: \">=3.3.0 <4.0.0\"\n"
                  "dependencies:\n"
                  "  flutter:\n"
                  "    sdk: flutter\n");
    pubspec.close();

    QProcess pub;
    pub.setWorkingDirectory(project.path());
    pub.setProcessChannelMode(QProcess::MergedChannels);
    pub.start(flutter, { "pub", "get", "--offline" });
    if (!pub.waitForFinished(300000) || pub.exitStatus() != QProcess::NormalExit || pub.exitCode() != 0)
        QSKIP(qPrintable("flutter pub get failed: " + QString::fromUtf8(pub.readAll())));

    QProcess analyze;
    analyze.setWorkingDirectory(project.path());
    analyze.setProcessChannelMode(QProcess::MergedChannels);
    analyze.start(flutter, { "analyze", "--no-pub", "--no-fatal-infos", "--no-fatal-warnings", "lib" });
    QVERIFY(analyze.waitForFinished(300000));
    const QString log = QString::fromUtf8(analyze.readAll());
    QVERIFY2(analyze.exitStatus() == QProcess::NormalExit && analyze.exitCode() == 0, qPrintable(log));
}

QTEST_MAIN(tst_FlutterLayers)
#include "tst_psdexporter_flutter_layers.moc"
