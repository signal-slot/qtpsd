// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "reactnativereport.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QFontDatabase>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtTest/QtTest>

#include <functional>

using namespace Qt::StringLiterals;

// Guard of the React Native exporter's text transform (reactNativeTextTransform
// and outputText in src/plugins/psdexporter/reactnative/reactnative.cpp):
// the rotation of a text layer's transform, Photoshop's Horizontal and
// Vertical Scale of the glyphs and faux italic (a 10 degree shear of the
// regular face) are the <Text>'s `transform` style (rotate, skewX, scaleX,
// scaleY) about `transformOrigin`, the point of the first baseline that
// Photoshop puts on the text origin. What is drawn this way is not reported;
// the text stays a native <Text>, never an image.
//  - structure() checks the styles and that nothing is reported;
//  - omitted() changes a loaded psd-zoo text layer into a case the
//    transform cannot draw (paragraph text, glyph scales differing between
//    runs, vertical glyph scale or faux italic on more than one line) and
//    checks that the attribute is still reported and no transform written;
//  - render() scores each file against its Photoshop Image Data (the only
//    ground truth) with the metric of tst_psdexporter_similarity.
// render() QSKIPs without the capture toolchain (tools/reactnative_capture,
// found via $CONNECTED_DEPS_DIR/reactnative_capture) or without Roboto.
// QTPSD_REACTNATIVE_REPORT=1 prints the scores instead of asserting floors.
class tst_ReactNativeTextTransform : public QObject
{
    Q_OBJECT
private slots:
    void structure_data() { addRows(); }
    void structure();
    void omitted_data();
    void omitted();
    void render_data() { addRows(); }
    void render();

private:
    static void addRows();
};

void tst_ReactNativeTextTransform::addRows()
{
    QTest::addColumn<QString>("file");
    // Fragments the export must contain
    QTest::addColumn<QStringList>("expects");
    // Fragments it must not contain
    QTest::addColumn<QStringList>("rejects");
    QTest::addColumn<double>("floorScore");

    // Floors: the scores measured with this exporter (Chromium through
    // react-native-web, fonts-roboto) minus 1.5. Before the transform style
    // these were 63.50, 75.02, 76.92, 78.54 and 86.40
    // (tools/reactnative_capture/final_psd-zoo.tsv).
    // Turned 45 degrees clockwise about the origin of the left aligned line
    QTest::newRow("rotated") << u"text/rotated.psd"_s
        << QStringList { u"transform: [{ rotate: '45deg' }],"_s }
        << QStringList() << 96.0;   // 97.58
    // Horizontal Scale 150 %; the box is laid out unscaled
    QTest::newRow("horizontal_scale") << u"text/horizontal_scale.psd"_s
        << QStringList { u"transform: [{ scaleX: 1.5 }],"_s }
        << QStringList() << 95.0;   // 96.69
    // Vertical Scale 200 % about the baseline
    QTest::newRow("vertical_scale") << u"text/vertical_scale.psd"_s
        << QStringList { u"transform: [{ scaleY: 2 }],"_s }
        << QStringList() << 95.5;   // 97.29
    // Faux italic: the regular face sheared, not the family's italic face
    QTest::newRow("italic") << u"text/italic.psd"_s
        << QStringList { u"transform: [{ skewX: '-10deg' }],"_s }
        << QStringList { u"fontStyle"_s } << 96.0;   // 97.76
    QTest::newRow("faux_italic") << u"text/faux_italic.psd"_s
        << QStringList { u"transform: [{ skewX: '-10deg' }],"_s }
        << QStringList { u"fontStyle"_s } << 95.5;   // 97.30
}

static QString readComponents(const QString &exportDir)
{
    QString all;
    QDirIterator it(exportDir + u"/components"_s, { u"*.tsx"_s }, QDir::Files);
    while (it.hasNext()) {
        QFile f(it.next());
        if (f.open(QIODevice::ReadOnly | QIODevice::Text))
            all += QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    }
    return all;
}

// The first text layer of a model
static QPsdTextLayerItem *firstTextLayer(const QPsdGuiLayerTreeItemModel &model)
{
    QPsdTextLayerItem *found = nullptr;
    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int row = 0; row < model.rowCount(parent) && !found; ++row) {
            const QModelIndex index = model.index(row, 0, parent);
            // The test changes the loaded layer to build a case psd-zoo has no file for
            if (const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(index)))
                found = const_cast<QPsdTextLayerItem *>(text);
            else
                walk(index);
        }
    };
    walk({});
    return found;
}

void tst_ReactNativeTextTransform::structure()
{
    QFETCH(QString, file);
    QFETCH(QStringList, expects);
    QFETCH(QStringList, rejects);
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR) + u'/' + file))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(QStringLiteral(PSD_ZOO_DIR) + u'/' + file);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QTemporaryDir out;
    QVERIFY(out.isValid());
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    QVERIFY(plugin->exportTo(&model, out.path(), config));

    // Everything of these layers is drawn: nothing reported, no report file
    const QString reported = ReactNativeReport::reported(plugin);
    QVERIFY2(reported.isEmpty(), qPrintable(u"unexpected omission: "_s + reported));
    QVERIFY(ReactNativeReport::reportFile(out.path()).isNull());
    // Nothing is rasterized
    QCOMPARE(ReactNativeReport::compositeRasters(out.path()), QStringList());
    // The only image is the Background layer's (an image layer)
    QDirIterator images(out.filePath(u"assets/images"_s), QDir::Files);
    while (images.hasNext()) {
        const QString name = QFileInfo(images.next()).fileName();
        QVERIFY2(name == u"background.png"_s, qPrintable(u"image written for a text layer: "_s + name));
    }

    const QString tsx = readComponents(out.path());
    QVERIFY2(tsx.contains(u"<Text"_s), "no <Text> in the export");
    for (const QString &expect : expects)
        QVERIFY2(tsx.contains(expect), qPrintable(u"missing in the export: "_s + expect + u"\n"_s + tsx));
    for (const QString &reject : rejects)
        QVERIFY2(!tsx.contains(reject), qPrintable(u"unexpected in the export: "_s + reject));

    // The transform turns about Photoshop's text origin: the <Text>'s
    // left/top plus its transformOrigin is that point of the document. The
    // origin's place inside the box depends on the font's ascent, which
    // differs on hosts without Roboto, so only the sum is compared.
    const QPsdTextLayerItem *text = firstTextLayer(guiModel);
    QVERIFY(text);
    const qsizetype at = tsx.indexOf(u"transformOrigin: '"_s);
    QVERIFY2(at >= 0, qPrintable(u"no transformOrigin in the export\n"_s + tsx));
    static const QRegularExpression pivotRe(u"^transformOrigin: '(-?[0-9.]+)px (-?[0-9.]+)px',"_s);
    const auto pivot = pivotRe.match(QStringView(tsx).mid(at));
    QVERIFY2(pivot.hasMatch(), qPrintable(tsx.mid(at, 60)));
    const qsizetype block = tsx.lastIndexOf(u"position: 'absolute',"_s, at);
    QVERIFY(block >= 0);
    const QString style = tsx.mid(block, at - block);
    static const QRegularExpression leftRe(u"\\bleft: (-?[0-9]+),"_s);
    static const QRegularExpression topRe(u"\\btop: (-?[0-9]+),"_s);
    const auto leftMatch = leftRe.match(style);
    const auto topMatch = topRe.match(style);
    QVERIFY2(leftMatch.hasMatch() && topMatch.hasMatch(), qPrintable(style));
    const QPointF origin = text->textOrigin();
    const qreal pivotX = leftMatch.captured(1).toDouble() + pivot.captured(1).toDouble();
    const qreal pivotY = topMatch.captured(1).toDouble() + pivot.captured(2).toDouble();
    QVERIFY2(qAbs(pivotX - origin.x()) < 0.01 && qAbs(pivotY - origin.y()) < 0.01,
             qPrintable(u"transform origin (%1, %2) is not the text origin (%3, %4)\n%5"_s
                            .arg(pivotX).arg(pivotY).arg(origin.x()).arg(origin.y()).arg(style)));
}

void tst_ReactNativeTextTransform::omitted_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("change");
    QTest::addColumn<QString>("omission");
    // Fragments the export must still contain
    QTest::addColumn<QStringList>("expects");

    // A paragraph box is stored as the document box of its transformed
    // frame, which has no untransformed size
    QTest::newRow("paragraph rotated") << u"text/rotated.psd"_s << u"paragraph"_s
        << u"layer 'Rotated': text transform"_s << QStringList();
    // Nested <Text> spans take no transform
    QTest::newRow("mixed glyph scale") << u"text/horizontal_scale.psd"_s << u"split runs"_s
        << u"layer 'HScale': glyph scale"_s << QStringList();
    // scaleY would scale the line advance, a shear would move the lines
    // below the first one sideways
    QTest::newRow("vertical scale two lines") << u"text/vertical_scale.psd"_s << u"two lines"_s
        << u"layer 'VScale': glyph scale"_s << QStringList();
    QTest::newRow("faux italic two lines") << u"text/faux_italic.psd"_s << u"two lines"_s
        << u"layer 'Faux Italic': faux italic"_s << QStringList { u"fontStyle: 'italic',"_s };
}

void tst_ReactNativeTextTransform::omitted()
{
    QFETCH(QString, file);
    QFETCH(QString, change);
    QFETCH(QString, omission);
    QFETCH(QStringList, expects);
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR) + u'/' + file))
        QSKIP("psd-zoo submodule is not checked out");
    if (!QPsdExporterPlugin::keys().contains("ReactNative"))
        QSKIP("ReactNative exporter plugin is not available");

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(QStringLiteral(PSD_ZOO_DIR) + u'/' + file);
    QPsdTextLayerItem *text = firstTextLayer(guiModel);
    QVERIFY(text);
    auto runs = text->runs();
    QVERIFY(!runs.isEmpty());
    if (change == u"paragraph"_s) {
        text->setTextType(QPsdTextLayerItem::TextType::ParagraphText);
        text->setTextFrame(text->bounds());
    } else if (change == u"split runs"_s) {
        auto second = runs.first();
        QVERIFY(runs.first().text.size() > 4);
        second.text = runs.first().text.mid(4);
        second.horizontalScale = 1.0;
        runs.first().text.truncate(4);
        runs.insert(1, second);
        text->setRuns(runs);
    } else if (change == u"two lines"_s) {
        runs.first().text = runs.first().text.trimmed() + u'\n' + runs.first().text.trimmed() + u'\n';
        text->setRuns(runs);
    }

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QTemporaryDir out;
    QVERIFY(out.isValid());
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    QVERIFY(plugin->exportTo(&model, out.path(), config));

    const QString reported = ReactNativeReport::reported(plugin);
    QVERIFY2(reported.split(u'\n').contains(omission),
             qPrintable(u"not reported: "_s + omission + u"\nreported:\n"_s + reported));
    QCOMPARE(ReactNativeReport::reportFile(out.path()), reported);
    QCOMPARE(ReactNativeReport::compositeRasters(out.path()), QStringList());
    const QString tsx = readComponents(out.path());
    QVERIFY2(tsx.contains(u"<Text"_s), "no <Text> in the export");
    QVERIFY2(!tsx.contains(u"transform: ["_s), "a transform was written for what is reported as left out");
    for (const QString &expect : expects)
        QVERIFY2(tsx.contains(expect), qPrintable(u"missing in the export: "_s + expect));
}

void tst_ReactNativeTextTransform::render()
{
    QFETCH(QString, file);
    QFETCH(double, floorScore);
    QString reason;
    if (!ReactNativeCapture::toolchainAvailable(&reason))
        QSKIP(qPrintable(reason));
    if (!QFontDatabase::hasFamily(u"Roboto"_s))
        QSKIP("Roboto is not installed; the renderer would substitute another face");

    const QImage imageData = ReactNativeCapture::decodeImageData(QStringLiteral(PSD_ZOO_DIR) + u'/' + file);
    QVERIFY2(!imageData.isNull(), "no Photoshop Image Data in the file");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString error;
    const QImage captured = ReactNativeCapture::exportAndCapture(file, out.path(), &error);
    QVERIFY2(!captured.isNull(), qPrintable(error));
    QCOMPARE(captured.size(), imageData.size());

    const double score = ReactNativeCapture::compareImages(imageData, captured);
    if (ReactNativeCapture::reportOnly()) {
        qInfo("%s: %.2f", qPrintable(file), score);
        return;
    }
    QVERIFY2(score >= floorScore, qPrintable(u"%1: %2% < floor %3%"_s.arg(file).arg(score, 0, 'f', 2).arg(floorScore)));
}

QTEST_MAIN(tst_ReactNativeTextTransform)
#include "tst_psdexporter_reactnative_text_transform.moc"
