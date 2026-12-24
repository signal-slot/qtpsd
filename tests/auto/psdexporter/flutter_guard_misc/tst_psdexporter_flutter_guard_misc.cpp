// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guards the Flutter export of the psd-zoo bevel/, channel/, color_mode/, filter/, layer/, layer_comp/, misc/,
// smart/ and text_warp/ files.
// The expectations (opacity, visibility, raster layers, canvas size) are facts
// qtpsd decodes from the Photoshop-authored files; the emitted Dart is parsed
// as text, so no Flutter SDK is needed.
class tst_FlutterGuardMisc : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void exports_data() { addFiles(); }
    void exports();
    void canvas_data() { addFiles(); }
    void canvas();
    void opacity_data() { addFiles(); }
    void opacity();
    void visibility_data() { addFiles(); }
    void visibility();
    void images_data() { addFiles(); }
    void images();
    void danglingAssets_data() { addFiles(); }
    void danglingAssets();
    void textWarp_data();
    void textWarp();

private:
    struct Node {
        QString name;
        QString asset; // empty for folders and non-image layers
        bool folder = false;
        bool shown = true; // own eye and all ancestors
        bool empty = false; // decoded bounds are empty
        std::optional<qreal> opacity;
        bool warped = false; // warped text layer
        QString text;        // its text, whitespace removed
    };
    struct Export {
        bool ok = false;
        QString dir;
        QString dart;
        QSize size;
        QList<Node> nodes;
        QList<QPsdExporterPlugin::UnsupportedAttribute> reported;
    };
    void addFiles();
    Export exportPsd(const QString &category, const QString &name);
    void collect(const QPsdExporterTreeItemModel &model, const QModelIndex &parent, bool shown,
                 QList<Node> *nodes);

    QString m_zoo;
    QTemporaryDir m_out;
};

struct FileNames : QPsdExporterPlugin
{
    using QPsdExporterPlugin::imageFileName;
    using QPsdExporterPlugin::displayOpacity;
};

void tst_FlutterGuardMisc::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/layer/hidden.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

void tst_FlutterGuardMisc::addFiles()
{
    QTest::addColumn<QString>("category");
    QTest::addColumn<QString>("name");
    for (const char *category : { "bevel", "channel", "color_mode", "filter", "layer", "layer_comp", "misc", "smart", "text_warp" }) {
        const QDir dir(QStringLiteral(PSD_ZOO_DIR "/") + QLatin1String(category));
        for (const QString &file : dir.entryList({ "*.psd" }, QDir::Files, QDir::Name)) {
            const QString name = file.chopped(4);
            QTest::newRow(qPrintable(QLatin1String(category) + "/" + name))
                    << QString::fromLatin1(category) << name;
        }
    }
}

void tst_FlutterGuardMisc::collect(const QPsdExporterTreeItemModel &model, const QModelIndex &parent,
                                          bool shown, QList<Node> *nodes)
{
    for (int row = model.rowCount(parent) - 1; row >= 0; --row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (!item)
            continue;
        Node node;
        node.name = item->name();
        node.folder = item->type() == QPsdAbstractLayerItem::Folder;
        node.shown = shown && item->isVisible();
        node.empty = item->rect().isEmpty();
        node.opacity = FileNames::displayOpacity(item);
        if (item->type() == QPsdAbstractLayerItem::Image)
            node.asset = FileNames::imageFileName(item->name(), "PNG");
        if (const auto *text = dynamic_cast<const QPsdTextLayerItem *>(item); text && text->isWarped()) {
            node.warped = true;
            for (const auto &run : text->runs())
                node.text += run.text;
            node.text.remove(QRegularExpression(u"\\s"_s));
        }
        nodes->append(node);
        if (node.folder)
            collect(model, index, node.shown, nodes);
    }
}

tst_FlutterGuardMisc::Export tst_FlutterGuardMisc::exportPsd(const QString &category,
                                                                           const QString &name)
{
    Export result;
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/" + category + "/" + name + ".psd");
    result.size = model.size();
    collect(model, QModelIndex(), true, &result.nodes);

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("Flutter");
    result.dir = m_out.filePath(category + "_" + name);
    QDir().mkpath(result.dir);
    result.ok = exporter->exportTo(&model, result.dir, config);
    result.reported = exporter->unsupportedAttributes();
    QFile file(result.dir + "/main_window.dart");
    if (file.open(QIODevice::ReadOnly))
        result.dart = QString::fromUtf8(file.readAll());
    return result;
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

void tst_FlutterGuardMisc::exports()
{
    QFETCH(QString, category);
    QFETCH(QString, name);
    const Export e = exportPsd(category, name);
    QVERIFY2(e.ok, "export failed");
    QVERIFY2(!e.dart.isEmpty(), "main_window.dart is missing or empty");
    QVERIFY(e.dart.contains("class MainWindow extends StatelessWidget"));
    QVERIFY2(bracketsBalanced(e.dart), "unbalanced brackets in main_window.dart");
}

void tst_FlutterGuardMisc::canvas()
{
    QFETCH(QString, category);
    QFETCH(QString, name);
    const Export e = exportPsd(category, name);
    QVERIFY(e.ok);
    QVERIFY(e.size.isValid());

    // The root SizedBox is the document canvas
    const qsizetype box = e.dart.indexOf(u"return SizedBox("_s);
    QVERIFY2(box >= 0, "no canvas SizedBox in main_window.dart");
    const QString head = e.dart.mid(box, e.dart.indexOf(u"child:"_s, box) - box);
    static const QRegularExpression wRe(u"width:\\s*([0-9.]+),"_s);
    static const QRegularExpression hRe(u"height:\\s*([0-9.]+),"_s);
    const auto w = wRe.match(head);
    const auto h = hRe.match(head);
    QVERIFY2(w.hasMatch() && h.hasMatch(), qPrintable(head));
    QCOMPARE_EQ(qRound(w.captured(1).toDouble()), e.size.width());
    QCOMPARE_EQ(qRound(h.captured(1).toDouble()), e.size.height());
}

void tst_FlutterGuardMisc::opacity()
{
    QFETCH(QString, category);
    QFETCH(QString, name);
    const Export e = exportPsd(category, name);
    QVERIFY(e.ok);

    // a raster layer with empty bounds paints nothing and is not exported
    auto painted = [](const Node &node) {
        return node.shown && !(!node.asset.isEmpty() && node.empty);
    };
    bool any = false;
    for (const Node &node : e.nodes)
        any |= painted(node) && node.opacity.has_value();
    if (any) {
        QVERIFY2(e.dart.contains(u"Opacity("_s) || e.dart.contains(u"opacity: "_s),
                 "layer opacity is not emitted");
    } else {
        QVERIFY2(!e.dart.contains(u"Opacity("_s) && !e.dart.contains(u"opacity: "_s),
                 "opacity emitted for fully opaque layers");
    }
    static const QRegularExpression re(u"opacity:\\s*([0-9.]+)"_s);
    for (const Node &node : e.nodes) {
        if (!painted(node) || !node.opacity)
            continue;
        bool found = false;
        auto it = re.globalMatch(e.dart);
        while (it.hasNext())
            found |= qAbs(it.next().captured(1).toDouble() - *node.opacity) < 0.01;
        QVERIFY2(found, qPrintable(u"layer %1: opacity %2 is not emitted"_s.arg(node.name).arg(*node.opacity)));
    }
}

void tst_FlutterGuardMisc::visibility()
{
    QFETCH(QString, category);
    QFETCH(QString, name);
    const Export e = exportPsd(category, name);
    QVERIFY(e.ok);

    // The wrapper is "Visibility(visible: false, child: ...)": the first
    // argument decides, and a hidden layer must sit inside one.
    for (const Node &node : e.nodes) {
        if (node.asset.isEmpty() || node.shown)
            continue;
        const QString ref = u"\"assets/images/%1\""_s.arg(node.asset);
        const qsizetype pos = e.dart.indexOf(ref);
        if (pos < 0)
            continue; // not drawn at all is fine
        const qsizetype v = e.dart.lastIndexOf(u"Visibility("_s, pos);
        QVERIFY2(v >= 0, qPrintable(u"hidden layer %1 is drawn"_s.arg(node.name)));
        QVERIFY2(e.dart.indexOf(u"visible: false"_s, v) >= 0 && e.dart.indexOf(u"visible: false"_s, v) < pos,
                 qPrintable(u"hidden layer %1 is drawn"_s.arg(node.name)));
    }
}

void tst_FlutterGuardMisc::images()
{
    QFETCH(QString, category);
    QFETCH(QString, name);
    const Export e = exportPsd(category, name);
    QVERIFY(e.ok);

    for (const Node &node : e.nodes) {
        if (node.asset.isEmpty() || !node.shown || node.empty)
            continue;
        QVERIFY2(e.dart.contains(u"\"assets/images/%1\""_s.arg(node.asset)),
                 qPrintable(u"visible raster layer %1 is not drawn"_s.arg(node.name)));
        QVERIFY2(QFileInfo(e.dir + "/assets/images/" + node.asset).size() > 0, qPrintable(node.asset));
    }
}

// A layer with empty bounds has nothing to paint; the exporter must not
// reference a non-existent asset for it.
void tst_FlutterGuardMisc::danglingAssets()
{
    QFETCH(QString, category);
    QFETCH(QString, name);
    const Export e = exportPsd(category, name);
    QVERIFY(e.ok);

    QVERIFY2(!e.dart.contains(u"\"assets/images/\""_s), "empty asset path emitted");
}

void tst_FlutterGuardMisc::textWarp_data()
{
    QTest::addColumn<QString>("category");
    QTest::addColumn<QString>("name");
    const QDir dir(QStringLiteral(PSD_ZOO_DIR "/text_warp"));
    for (const QString &file : dir.entryList({ "*.psd" }, QDir::Files, QDir::Name))
        QTest::newRow(qPrintable(u"text_warp/"_s + file.chopped(4))) << u"text_warp"_s << file.chopped(4);
}

// Warped text (no-rasterization policy, owner 2026-12-23): Flutter's Text
// cannot bend the baseline. The layer stays a native Text with its
// characters, the warp is reported as 'text warp', and the layer is never
// drawn from its Photoshop raster.
void tst_FlutterGuardMisc::textWarp()
{
    QFETCH(QString, category);
    QFETCH(QString, name);
    const Export e = exportPsd(category, name);
    QVERIFY(e.ok);

    QStringList imageAssets;
    int warped = 0;
    for (const Node &node : e.nodes) {
        if (!node.asset.isEmpty())
            imageAssets << node.asset;
        if (!node.warped)
            continue;
        ++warped;
        QVERIFY2(e.reported.contains(QPsdExporterPlugin::UnsupportedAttribute{ node.name, u"text warp"_s }),
                 qPrintable(u"text warp of %1 is not reported"_s.arg(node.name)));
        QVERIFY2(!QFileInfo::exists(e.dir + "/assets/images/"_L1 + FileNames::imageFileName(node.name, "PNG")),
                 qPrintable(u"warped text %1 is drawn from an image"_s.arg(node.name)));
        if (!node.text.isEmpty()) {
            // The characters are in the Dart string literals (runs may be
            // split over several TextSpans)
            QVERIFY2(e.dart.contains("Text("_L1), qPrintable(e.dart));
            static const QRegularExpression literal(u"\"((?:[^\"\\\\]|\\\\.)*)\""_s);
            QString literals;
            for (auto it = literal.globalMatch(e.dart); it.hasNext();)
                literals += it.next().captured(1);
            literals.remove(QRegularExpression(u"\\s"_s));
            QVERIFY2(literals.contains(node.text), qPrintable(node.text));
        }
    }
    QVERIFY2(warped > 0, "no warped text layer decoded");
    // No generated image: the only assets are the file's image layers
    for (const QString &asset : QDir(e.dir + "/assets/images"_L1).entryList(QDir::Files))
        QVERIFY2(imageAssets.contains(asset), qPrintable(u"generated image "_s + asset));
}

QTEST_MAIN(tst_FlutterGuardMisc)
#include "tst_psdexporter_flutter_guard_misc.moc"
