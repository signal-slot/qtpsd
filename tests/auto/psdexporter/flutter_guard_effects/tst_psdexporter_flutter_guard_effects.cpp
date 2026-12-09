// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <functional>

using namespace Qt::StringLiterals;

// Guards the Flutter export of the psd-zoo effect/*.psd files, without the
// Flutter SDK, by inspecting the emitted Dart:
//  - every file exports, and every visible layer is emitted;
//  - strokes (Border.all) and gradient fills that the exporter emits natively
//    carry the colour and size qtpsd decodes from the Photoshop-authored file.
// Expected values come only from qtpsd's decoding of those files.
class tst_FlutterGuardEffects : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void exportsAndEmitsVisibleLayers_data();
    void exportsAndEmitsVisibleLayers();
    void strokeBorder_data();
    void strokeBorder();
    void gradientFill_data();
    void gradientFill();

private:
    struct Result {
        bool ok = false;
        QString dart;
        QString dir;
        QList<const QPsdAbstractLayerItem *> leaves; // visible, non-folder, non-adjustment
        QList<const QPsdAbstractLayerItem *> images;
        QList<const QPsdShapeLayerItem *> shapes;
    };
    // The model must outlive the layer pointers, so it is owned here.
    struct Doc {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
    };
    Result exportPsd(Doc *doc, const QString &name);
    static QStringList effectFiles();

    QString m_zoo;
    QTemporaryDir m_out;
};

// imageFileName() is protected; expose it to name the layer assets.
struct FileNames : QPsdExporterPlugin
{
    using QPsdExporterPlugin::imageFileName;
};

QStringList tst_FlutterGuardEffects::effectFiles()
{
    return QDir(QStringLiteral(PSD_ZOO_DIR "/effect")).entryList({ u"*.psd"_s }, QDir::Files, QDir::Name);
}

void tst_FlutterGuardEffects::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR "/effect");
    if (!QFileInfo::exists(m_zoo + "/drop_shadow.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

tst_FlutterGuardEffects::Result tst_FlutterGuardEffects::exportPsd(Doc *doc, const QString &name)
{
    Result r;
    doc->model.setSourceModel(&doc->guiModel);
    doc->model.load(m_zoo + "/" + name + ".psd");

    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int row = 0; row < doc->model.rowCount(parent); ++row) {
            const QModelIndex index = doc->model.index(row, 0, parent);
            const auto *item = doc->model.layerItem(index);
            if (!item || !item->isVisible())
                continue; // a hidden layer hides its subtree
            switch (item->type()) {
            case QPsdAbstractLayerItem::Folder:
                walk(index);
                break;
            case QPsdAbstractLayerItem::Adjustment:
                break;
            case QPsdAbstractLayerItem::Image:
                r.images.append(item);
                r.leaves.append(item);
                break;
            case QPsdAbstractLayerItem::Shape:
                r.shapes.append(static_cast<const QPsdShapeLayerItem *>(item));
                r.leaves.append(item);
                break;
            case QPsdAbstractLayerItem::Text:
                r.leaves.append(item);
                break;
            }
        }
    };
    walk({});

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = doc->model.size();
    auto exporter = QPsdExporterPlugin::plugin("Flutter");
    r.dir = m_out.filePath(name);
    QDir().mkpath(r.dir);
    r.ok = exporter->exportTo(&doc->model, r.dir, config);
    QFile file(r.dir + "/main_window.dart");
    if (file.open(QIODevice::ReadOnly))
        r.dart = QString::fromUtf8(file.readAll());
    return r;
}

static QString color(const QColor &c)
{
    return u"Color.fromARGB(%1, %2, %3, %4)"_s.arg(c.alpha()).arg(c.red()).arg(c.green()).arg(c.blue());
}

void tst_FlutterGuardEffects::exportsAndEmitsVisibleLayers_data()
{
    QTest::addColumn<QString>("name");
    for (const QString &file : effectFiles())
        QTest::newRow(qPrintable(file)) << file.chopped(4);
}

void tst_FlutterGuardEffects::exportsAndEmitsVisibleLayers()
{
    QFETCH(QString, name);
    Doc doc;
    const Result r = exportPsd(&doc, name);
    QVERIFY2(r.ok, "Flutter export failed");
    QVERIFY2(r.dart.contains("class MainWindow extends StatelessWidget"), "main_window.dart is missing or empty");
    QVERIFY(!r.leaves.isEmpty());

    // Raster layers are drawn from their asset
    for (const auto *item : r.images) {
        const QString asset = FileNames::imageFileName(item->name(), "PNG");
        QVERIFY2(r.dart.contains(u"\"assets/images/%1\""_s.arg(asset)),
                 qPrintable(u"visible layer %1 is not drawn"_s.arg(item->name())));
        QVERIFY2(QFileInfo::exists(r.dir + "/assets/images/" + asset), qPrintable(asset));
    }
    // Every visible layer occupies its own Positioned in the Stack
    QVERIFY2(r.dart.count("Positioned(") >= r.leaves.size(),
             qPrintable(u"%1 visible layers but only %2 Positioned"_s.arg(r.leaves.size()).arg(r.dart.count("Positioned("))));
}

void tst_FlutterGuardEffects::strokeBorder_data()
{
    QTest::addColumn<QString>("name");
    for (const char *n : { "stroke_center", "stroke_effect", "stroke_inside", "stroke_outside" })
        QTest::newRow(n) << QString::fromLatin1(n);
}

// Stroke effects on raster layers become Border.all with the stroke colour
// and size decoded from Photoshop's effect data.
void tst_FlutterGuardEffects::strokeBorder()
{
    QFETCH(QString, name);
    Doc doc;
    const Result r = exportPsd(&doc, name);
    QVERIFY(r.ok);

    int checked = 0;
    for (const auto *item : r.images) {
        const QPsdBorder *border = item->border();
        if (!border || !border->isEnable())
            continue;
        ++checked;
        QVERIFY2(r.dart.contains("Border.all("), "stroke is not emitted");
        const QString block = r.dart.mid(r.dart.indexOf("Border.all("), 160);
        QVERIFY2(block.contains(color(border->color())),
                 qPrintable(u"stroke colour %1 not found in: %2"_s.arg(color(border->color()), block)));
        QVERIFY2(block.contains(u"width: %1,"_s.arg(border->size())),
                 qPrintable(u"stroke width %1 not found in: %2"_s.arg(border->size()).arg(block)));
        QVERIFY2(border->size() > 0, "Photoshop stroke has no size");
    }
    QVERIFY2(checked > 0, "no enabled stroke decoded from the Photoshop file");
}

void tst_FlutterGuardEffects::gradientFill_data()
{
    QTest::addColumn<QString>("name");
    for (const char *n : { "gradient_overlay_classic", "gradient_overlay_linear",
                           "gradient_overlay_smooth", "gradient_overlay_stripes",
                           "gradient_overlay_perceptual", "gradient_overlay_perceptual_radial" })
        QTest::newRow(n) << QString::fromLatin1(n);
}

// A shape whose fill is a gradient is emitted as a Container with a Flutter
// gradient whose colour stops are the ones qtpsd decodes.
void tst_FlutterGuardEffects::gradientFill()
{
    QFETCH(QString, name);
    Doc doc;
    const Result r = exportPsd(&doc, name);
    QVERIFY(r.ok);

    int checked = 0;
    for (const auto *shape : r.shapes) {
        const QGradient *g = shape->gradient() ? shape->gradient() : shape->brush().gradient();
        if (!g)
            continue;
        ++checked;
        const QString kind = g->type() == QGradient::RadialGradient ? u"RadialGradient("_s : u"LinearGradient("_s;
        QVERIFY2(r.dart.contains(u"gradient: "_s + kind), qPrintable(u"%1 not emitted"_s.arg(kind)));
        const QString block = r.dart.mid(r.dart.indexOf(u"gradient: "_s + kind));
        for (const auto &stop : g->stops())
            QVERIFY2(block.contains(color(stop.second)),
                     qPrintable(u"gradient stop colour %1 missing"_s.arg(color(stop.second))));
    }
    QVERIFY2(checked > 0, "no gradient decoded from the Photoshop file");
}

QTEST_MAIN(tst_FlutterGuardEffects)
#include "tst_psdexporter_flutter_guard_effects.moc"
