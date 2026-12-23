// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The QtQuick exporter writes the layer that a Native Button export hint names
// as imageSource as an image and uses it as the Button's icon.source
// (QPsdQmlExporterPlugin::traverseTree(), Native Button branch). This is one of
// the allowed image exports: a person marked the layer as an image.
//
// The Photoshop-authored psd-zoo file adjustment/grain_hidden.psd is loaded, its
// layer "Background" gets the hint Native / Button with imageSource
// "Gradient Fill 1", and the file is exported with the QtQuick plugin. The
// expectations are facts decoded from the Photoshop-authored file by qtpsd (the
// layer's own pixels and rectangle); no third-party PSD reader is involved.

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
const auto otherLayer = u"Ellipse 1"_s;         // unmarked sibling shape

QStringList allPngs(const QString &dir)
{
    QStringList found;
    QDirIterator it(dir, { u"*.png"_s }, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        found.append(QDir(dir).relativeFilePath(it.next()));
    found.sort();
    return found;
}

QString readFile(const QString &path)
{
    QFile f(path);
    return f.open(QFile::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

} // namespace

class tst_PsdExporterQtQuickExportHint : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();

    void buttonIconSourcePointsToPng_data() { modes(); }
    void buttonIconSourcePointsToPng();
    void pngEqualsLayerPixels_data() { modes(); }
    void pngEqualsLayerPixels();
    void unhintedLayersWriteNoImages_data() { modes(); }
    void unhintedLayersWriteNoImages();
    void withoutHintNoButtonIcon();

private:
    static void modes()
    {
        QTest::addColumn<QByteArray>("effectMode");
        QTest::newRow("EffectMaker") << "EffectMaker"_ba;
        QTest::newRow("NoGPU") << "NoGPU"_ba;
    }
    bool exportFile(const QByteArray &effectMode, bool withHint, QTemporaryDir *out, QString *qml);

    QString m_psd;
    QImage m_expected;
    QSize m_rectSize;
};

void tst_PsdExporterQtQuickExportHint::initTestCase()
{
    m_psd = QStringLiteral(PSD_ZOO_DIR) + u'/' + psdFile;
    if (!QFileInfo::exists(m_psd))
        QSKIP("psd-zoo submodule is not checked out");

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_psd);
    bool found = false;
    for (int i = 0; i < model.rowCount({}); ++i) {
        const auto *item = model.layerItem(model.index(i, 0, {}));
        QVERIFY(item);
        if (item->name() != markedLayer)
            continue;
        found = true;
        QCOMPARE(item->type(), QPsdAbstractLayerItem::Shape);
        m_expected = item->image();
        m_rectSize = item->rect().size();
    }
    QVERIFY(found);
    QVERIFY(!m_expected.isNull());
    QCOMPARE(m_expected.size(), m_rectSize);
}

bool tst_PsdExporterQtQuickExportHint::exportFile(const QByteArray &effectMode, bool withHint,
                                                  QTemporaryDir *out, QString *qml)
{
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
        } else if (withHint && item->name() == buttonLayer) {
            hint.type = QPsdExporterTreeItemModel::ExportHint::Native;
            hint.baseElement = QPsdExporterTreeItemModel::ExportHint::Button;
            hint.id = u"iconButton"_s;
            hint.imageSource = markedLayer;
            model.setLayerHint(index, hint);
        }
    }

    auto *exporter = QPsdExporterPlugin::plugin("QtQuick");
    if (!exporter)
        return false;
    // Plugins are shared instances: put the effect mode back afterwards
    const QVariant previousMode = exporter->property("effectMode");
    if (!exporter->setProperty("effectMode", effectMode.constData()))
        return false;
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const bool ok = exporter->exportTo(&model, out->path(), config);
    exporter->setProperty("effectMode", previousMode);
    if (!ok)
        return false;
    *qml = readFile(out->filePath(u"MainWindow.ui.qml"_s));
    if (qml->isEmpty()) {
        QDirIterator it(out->path(), { u"*.qml"_s }, QDir::Files);
        while (it.hasNext())
            *qml += readFile(it.next()) + u'\n';
    }
    return !qml->isEmpty();
}

void tst_PsdExporterQtQuickExportHint::buttonIconSourcePointsToPng()
{
    QFETCH(QByteArray, effectMode);
    QTemporaryDir out;
    QString qml;
    QVERIFY(exportFile(effectMode, true, &out, &qml));

    static const QRegularExpression re(uR"x(Button\s*\{[^}]*icon\.source:\s*"(images/[^"]+\.png)")x"_s);
    const auto m = re.match(qml);
    QVERIFY2(m.hasMatch(), qPrintable(u"no Button with icon.source in:\n"_s + qml));
    QCOMPARE(m.captured(1), u"images/gradient_fill_1.png"_s);
    QVERIFY(QFileInfo(out.filePath(m.captured(1))).isFile());
}

void tst_PsdExporterQtQuickExportHint::pngEqualsLayerPixels()
{
    QFETCH(QByteArray, effectMode);
    QTemporaryDir out;
    QString qml;
    QVERIFY(exportFile(effectMode, true, &out, &qml));

    const QImage png(out.filePath(u"images/gradient_fill_1.png"_s));
    QVERIFY(!png.isNull());
    QCOMPARE(png.size(), m_rectSize);
    const QImage a = png.convertToFormat(QImage::Format_ARGB32);
    const QImage b = m_expected.convertToFormat(QImage::Format_ARGB32);
    // Pixel samples: the corners, the centre and the quarter points
    const int w = a.width(), h = a.height();
    const QList<QPoint> samples = {
        { 0, 0 }, { w - 1, 0 }, { 0, h - 1 }, { w - 1, h - 1 }, { w / 2, h / 2 },
        { w / 4, h / 4 }, { 3 * w / 4, h / 4 }, { w / 4, 3 * h / 4 }, { 3 * w / 4, 3 * h / 4 },
    };
    for (const QPoint &p : samples)
        QCOMPARE(a.pixel(p), b.pixel(p));
    QCOMPARE(a, b);
}

void tst_PsdExporterQtQuickExportHint::unhintedLayersWriteNoImages()
{
    QFETCH(QByteArray, effectMode);
    QTemporaryDir out;
    QString qml;
    QVERIFY(exportFile(effectMode, true, &out, &qml));

    // Only the hinted layer's PNG is written; the unhinted sibling shape
    // stays a native element
    QCOMPARE(allPngs(out.path()), QStringList { u"images/gradient_fill_1.png"_s });
    QVERIFY(!qml.contains(otherLayer.toLower().replace(u' ', u'_') + u".png"));
    static const QRegularExpression nativeRe(uR"x(Rectangle\s*\{\s*color:\s*"#ffc83c28"[^}]*radius:\s*40)x"_s);
    QVERIFY2(nativeRe.match(qml).hasMatch(), qPrintable(u"Ellipse 1 is not native in:\n"_s + qml));
}

void tst_PsdExporterQtQuickExportHint::withoutHintNoButtonIcon()
{
    QTemporaryDir out;
    QString qml;
    QVERIFY(exportFile("EffectMaker"_ba, false, &out, &qml));
    QVERIFY(!qml.contains(u"icon.source"_s));
    QVERIFY(!qml.contains(u"Button {"_s));
}

QTEST_MAIN(tst_PsdExporterQtQuickExportHint)
#include "tst_psdexporter_qtquick_export_hint.moc"
