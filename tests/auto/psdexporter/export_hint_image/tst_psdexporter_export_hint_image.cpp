// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Owner policy (2026-12-23): exporters no longer rasterize what a target
// cannot express. One exception stays: a layer a person marks for image export
// through the export hint is still exported as an image.
//
// The export hint that does this today is a Native Button whose imageSource
// names a sibling (or nephew) layer: QPsdExporterPlugin::generateMaps() records
// that layer as the button's merged source (indexMergeMap /
// isMergedSource()), the layer is not emitted on its own, and the button
// emits it through saveLayerImage() as its image. There is no hint type that
// exports a text layer as an image (a textSource text layer becomes the
// button's text), and a layer whose own hint type is Merged without a button
// pulling it is skipped by every exporter.
//
// For every exporter this test marks the shape layer "Gradient Fill 1" of the
// Photoshop-authored psd-zoo file adjustment/grain_hidden.psd as the image of
// a Native Button and checks that
//  - its PNG is written into the export,
//  - the generated code references that PNG as an image,
//  - the unmarked sibling shape layer "Ellipse 1" stays a native element and
//    gets no PNG.
// Nothing here compares pixels; no expectation comes from a third-party PSD
// reader. Exporters that do not honour the hint today are QEXPECT_FAIL rows;
// an XPASS tells that the exporter was fixed and the row has to be updated.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDirIterator>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

namespace {

const auto psdFile = u"adjustment/grain_hidden.psd"_s;
const auto buttonLayer = u"Background"_s;       // carries the Native Button hint
const auto markedLayer = u"Gradient Fill 1"_s;  // imageSource of the button
const auto nativeLayer = u"Ellipse 1"_s;        // unmarked sibling shape

// Every PNG file of the export whose name is the layer's name in any of the
// exporters' spellings (gradient_fill_1.png, Gradient Fill 1.png, ...)
QStringList pngsOf(const QString &dir, const QString &layerName)
{
    QString pattern = QRegularExpression::escape(layerName.toLower());
    pattern.replace(u"\\ "_s, u"[ _-]?"_s);
    const QRegularExpression re(u"(^|/)"_s + pattern + u"\\.png$"_s,
                                QRegularExpression::CaseInsensitiveOption);
    QStringList found;
    QDirIterator it(dir, { u"*.png"_s, u"*.PNG"_s }, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = QDir(dir).relativeFilePath(it.next());
        if (re.match(path).hasMatch())
            found.append(path);
    }
    return found;
}

// All generated source files of the export, concatenated
QString generatedCode(const QString &dir)
{
    static const QStringList sources = {
        u"*.qml"_s, u"*.slint"_s, u"*.c"_s, u"*.h"_s, u"*.dart"_s, u"*.tsx"_s, u"*.swift"_s,
    };
    QString code;
    QDirIterator it(dir, sources, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QFile f(it.next());
        if (f.open(QFile::ReadOnly))
            code += QString::fromUtf8(f.readAll()) + u'\n';
    }
    return code;
}

} // namespace

class tst_PsdExporterExportHintImage : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();

    void markedLayerPngWritten_data() { exporters(); }
    void markedLayerPngWritten();
    void markedLayerIsImage_data() { exporters(); }
    void markedLayerIsImage();
    void unmarkedSiblingStaysNative_data() { exporters(); }
    void unmarkedSiblingStaysNative();

private:
    void exporters();
    // Exports psdFile with the hint set; returns the export directory
    bool exportMarked(QTemporaryDir *out, QString *code);

    QString m_psd;
};

void tst_PsdExporterExportHintImage::initTestCase()
{
    m_psd = QStringLiteral(PSD_ZOO_DIR) + u'/' + psdFile;
    if (!QFileInfo::exists(m_psd))
        QSKIP("psd-zoo submodule is not checked out");

    // The file has the layers this test relies on, as siblings at the top
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_psd);
    QHash<QString, int> types;
    for (int i = 0; i < model.rowCount({}); ++i) {
        const auto *item = model.layerItem(model.index(i, 0, {}));
        QVERIFY(item);
        types.insert(item->name(), item->type());
    }
    QCOMPARE(types.value(markedLayer, -1), int(QPsdAbstractLayerItem::Shape));
    QCOMPARE(types.value(nativeLayer, -1), int(QPsdAbstractLayerItem::Shape));
    QCOMPARE(types.value(buttonLayer, -1), int(QPsdAbstractLayerItem::Image));
}

// One row per exporter.
//  key / effectMode: the plugin and, for QtQuick, its effect mode
//  imageRef:         how the generated code refers to the marked layer's PNG
//  nativeRef:        how the generated code draws "Ellipse 1" (#c83c28, radius 40)
//  pngFail / imageFail: why the exporter does not honour the hint today (empty: it does)
void tst_PsdExporterExportHintImage::exporters()
{
    QTest::addColumn<QByteArray>("key");
    QTest::addColumn<QByteArray>("effectMode");
    QTest::addColumn<QString>("imageRef");
    QTest::addColumn<QString>("nativeRef");
    QTest::addColumn<QString>("pngFail");
    QTest::addColumn<QString>("imageFail");

    // QPsdQmlExporterPlugin::traverseTree(), Native Button: the source layer
    // becomes the button's icon.source (saveLayerImage)
    QTest::newRow("QtQuick")
        << "QtQuick"_ba << "EffectMaker"_ba
        << uR"(Button\s*\{[^}]*icon\.source:\s*"images/gradient_fill_1\.png")"_s
        << uR"(Rectangle\s*\{\s*color:\s*"#ffc83c28"[^}]*radius:\s*40)"_s
        << QString() << QString();
    QTest::newRow("QtQuick NoGPU")
        << "QtQuick"_ba << "NoGPU"_ba
        << uR"(Button\s*\{[^}]*icon\.source:\s*"images/gradient_fill_1\.png")"_s
        << uR"(Rectangle\s*\{\s*color:\s*"#ffc83c28"[^}]*radius:\s*40)"_s
        << QString() << QString();
    QTest::newRow("Qt for MCUs")
        << "QtForMCU"_ba << QByteArray()
        << uR"(Button\s*\{[^}]*icon\.source:\s*"images/gradient_fill_1\.png")"_s
        << uR"(Rectangle\s*\{\s*color:\s*"#ffc83c28"[^}]*radius:\s*40)"_s
        << QString() << QString();
    // slint.cpp traverseTree(), Native Button: an Image child with the source
    // layer's PNG. The code is right, but that branch calls saveLayerImage()
    // without pointing imageStore at the export directory first (every other
    // caller in slint.cpp does), so the PNG is never written.
    QTest::newRow("Slint")
        << "Slint"_ba << QByteArray()
        << uR"(Button\s*\{[^}]*Image\s*\{[^}]*@image-url\("images/gradient_fill_1\.png"\))"_s
        << uR"(Rectangle\s*\{\s*background:\s*#c83c28;\s*border-radius:\s*40px)"_s
        << u"Slint: the Native Button branch saves the imageSource PNG through an imageStore "
           "that has no directory yet, so the referenced PNG is not written"_s
        << QString();
    // lvgl.cpp traverseTree() handles Native like Component (the button layer
    // is emitted as its own type) and never reads indexMergeMap: the
    // imageSource layer is skipped as a merged source and lost.
    QTest::newRow("LVGL")
        << "LVGL"_ba << QByteArray()
        << uR"(lv_image_set_src\(\w+, "A:images/gradient_fill_1\.png"\))"_s
        << uR"(lv_obj_set_style_bg_color\(\w+, lv_color_hex\(0xc83c28\), 0\);[^}]*lv_obj_set_style_radius\(\w+, 40, 0\))"_s
        << u"LVGL: Native Button does not read imageSource; the marked layer is dropped"_s
        << u"LVGL: Native Button does not read imageSource; the marked layer is dropped"_s;
    // flutter.cpp traverseTree(), Native Button: child Image.asset of the
    // source layer's PNG (saveLayerImage)
    QTest::newRow("Flutter")
        << "Flutter"_ba << QByteArray()
        << uR"(Button\([^;]*child:\s*Image\.asset\(\s*"assets/images/gradient_fill_1\.png")"_s
        << uR"(Container\(\s*decoration:\s*BoxDecoration\(\s*borderRadius:\s*BorderRadius\.circular\(40\),\s*color:\s*Color\.fromARGB\(255, 200, 60, 40\))"_s
        << QString() << QString();
    // reactnative.cpp traverseTree(), Native Button: a Shape source is drawn
    // with outputShape() inside the TouchableOpacity (only an Image layer
    // goes through outputImage()), so the marked shape stays native.
    QTest::newRow("React Native")
        << "ReactNative"_ba << QByteArray()
        << uR"(<TouchableOpacity[^>]*>\s*<Image[^>]*require\('\.\./assets/images/gradient_fill_1\.png'\))"_s
        << uR"(backgroundColor:\s*'#C83C28',\s*borderRadius:\s*40)"_s
        << u"React Native: Native Button draws a Shape imageSource with outputShape(), no PNG"_s
        << u"React Native: Native Button draws a Shape imageSource with outputShape(), no image"_s;
    // swiftui.cpp traverseTree(), Native Button: an empty Button, indexMergeMap
    // is never read; the imageSource layer is skipped as a merged source.
    QTest::newRow("SwiftUI")
        << "SwiftUI"_ba << QByteArray()
        << uR"(Image\("Gradient[ _]?Fill[ _]?1"\))"_s
        << uR"(RoundedRectangle\(cornerRadius:\s*40\.0\)\s*\.fill\(Color\(red:\s*0\.784,\s*green:\s*0\.235,\s*blue:\s*0\.157\)\))"_s
        << u"SwiftUI: Native Button does not read imageSource; the marked layer is dropped"_s
        << u"SwiftUI: Native Button does not read imageSource; the marked layer is dropped"_s;
}

bool tst_PsdExporterExportHintImage::exportMarked(QTemporaryDir *out, QString *code)
{
    QFETCH(QByteArray, key);
    QFETCH(QByteArray, effectMode);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_psd);
    for (int i = 0; i < model.rowCount({}); ++i) {
        const QModelIndex index = model.index(i, 0, {});
        const auto *item = model.layerItem(index);
        auto hint = model.layerHint(index);
        if (item->type() == QPsdAbstractLayerItem::Adjustment) {
            // The (hidden) Grain adjustment is not what this test is about
            hint.type = QPsdExporterTreeItemModel::ExportHint::Skip;
            model.setLayerHint(index, hint);
        } else if (item->name() == buttonLayer) {
            // What a person sets in the exporter UI: Native, Button, Image = "Gradient Fill 1"
            hint.type = QPsdExporterTreeItemModel::ExportHint::Native;
            hint.baseElement = QPsdExporterTreeItemModel::ExportHint::Button;
            hint.id = u"iconButton"_s;
            hint.imageSource = markedLayer;
            model.setLayerHint(index, hint);
        }
    }

    auto *exporter = QPsdExporterPlugin::plugin(key);
    if (!exporter) {
        qWarning() << key << "exporter is not available";
        return false;
    }
    // Plugins are shared instances: put the effect mode back afterwards
    const QVariant previousMode = exporter->property("effectMode");
    if (!effectMode.isEmpty() && !exporter->setProperty("effectMode", effectMode.constData())) {
        qWarning() << "cannot set effectMode" << effectMode;
        return false;
    }
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const bool ok = exporter->exportTo(&model, out->path(), config);
    if (!effectMode.isEmpty())
        exporter->setProperty("effectMode", previousMode);
    if (!ok)
        return false;
    *code = generatedCode(out->path());
    return !code->isEmpty();
}

void tst_PsdExporterExportHintImage::markedLayerPngWritten()
{
    QFETCH(QString, pngFail);
    QTemporaryDir out;
    out.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    QString code;
    QVERIFY(exportMarked(&out, &code));

    const QStringList pngs = pngsOf(out.path(), markedLayer);
    if (!pngFail.isEmpty())
        QEXPECT_FAIL("", qPrintable(pngFail), Abort);
    QVERIFY2(!pngs.isEmpty(), qPrintable(markedLayer + u": no PNG written"_s));
    for (const QString &png : pngs) {
        const QImage image(QDir(out.path()).filePath(png));
        QVERIFY2(!image.isNull(), qPrintable(png));
        QVERIFY2(!image.size().isEmpty(), qPrintable(png));
    }
}

void tst_PsdExporterExportHintImage::markedLayerIsImage()
{
    QFETCH(QString, imageRef);
    QFETCH(QString, imageFail);
    QTemporaryDir out;
    out.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    QString code;
    QVERIFY(exportMarked(&out, &code));

    const QRegularExpression re(imageRef);
    QVERIFY2(re.isValid(), qPrintable(re.errorString()));
    if (!imageFail.isEmpty())
        QEXPECT_FAIL("", qPrintable(imageFail), Abort);
    QVERIFY2(re.match(code).hasMatch(),
             qPrintable(markedLayer + u" is not an image element in:\n"_s + code));
}

void tst_PsdExporterExportHintImage::unmarkedSiblingStaysNative()
{
    QFETCH(QString, nativeRef);
    QTemporaryDir out;
    out.setAutoRemove(!qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"));
    QString code;
    QVERIFY(exportMarked(&out, &code));

    const QStringList pngs = pngsOf(out.path(), nativeLayer);
    QVERIFY2(pngs.isEmpty(), qPrintable(nativeLayer + u" was rasterized: "_s + pngs.join(u", "_s)));
    const QRegularExpression re(nativeRef);
    QVERIFY2(re.isValid(), qPrintable(re.errorString()));
    QVERIFY2(re.match(code).hasMatch(),
             qPrintable(nativeLayer + u" is not a native element in:\n"_s + code));
}

QTEST_MAIN(tst_PsdExporterExportHintImage)
#include "tst_psdexporter_export_hint_image.moc"
