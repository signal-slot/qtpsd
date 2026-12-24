// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// A Native Button export hint with imageSource / textSource: the SwiftUI
// exporter emits the text layer as Text(...) and the image layer as
// Image("<asset>") inside the Button's label, and not a second time at the
// layer's own position. The PSD is written with QPsdWriter
// (../shared/policyfixtures.h); it is no Photoshop rendering. Only the
// generated Swift source is checked: SwiftUI cannot be built here.

#include "policyfixtures.h"

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

namespace {
const QRect ButtonRect(20, 60, 160, 80);
const QRect IconRect(30, 70, 40, 40);
const QRect BadgeRect(120, 70, 40, 40);
const QColor IconColor(220, 30, 30);
const QByteArray ButtonName = "Button Base";
const QByteArray IconName = "Icon";
const QByteArray LabelName = "Label";
const QByteArray BadgeName = "Badge";
const QString LabelText = u"Tap me"_s;
}

class tst_PsdExporterSwiftUIExportHint : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void buttonTextAndImage();
    void buttonShapeSource();
    void withoutHintNothingChanges();

private:
    QString writePsd(bool withShape);
    QString exportSwift(const QString &psd, const QString &imageSource, const QString &textSource,
                        QTemporaryDir *out);
    QTemporaryDir m_fixtures;
};

void tst_PsdExporterSwiftUIExportHint::initTestCase()
{
    QVERIFY(m_fixtures.isValid());
    QVERIFY(QPsdExporterPlugin::keys().contains("SwiftUI"));
}

QString tst_PsdExporterSwiftUIExportHint::writePsd(bool withShape)
{
    using namespace PolicyFixtures::detail;
    QList<Layer> layers;
    layers << makeLayer(ButtonName, ButtonRect, QColor(40, 40, 40), { { "lyid", layerId(2) } });
    layers << makeLayer(IconName, IconRect, IconColor, { { "lyid", layerId(3) } });
    const QRectF bounds(QPointF(0, -24), QPointF(60, 6));
    const QPointF origin(80, 110);
    layers << makeLayer(LabelName, bounds.translated(origin).toAlignedRect(), QColor(), {
        { "lyid", layerId(4) }, { "TySh", typeTool(LabelText, origin, bounds) },
    });
    if (withShape) {
        layers << makeLayer(BadgeName, BadgeRect, QColor(), {
            { "lyid", layerId(5) }, { "SoCo", var(descriptor("null", { { "Clr ", rgb(QColor(0, 120, 0)) } })) },
            { "vmsk", rectangleVectorMask(BadgeRect) },
        });
    }
    QString error;
    const QString path = write(m_fixtures.path(), withShape ? u"button_shape.psd"_s : u"button.psd"_s,
                               layers, mergedImage(), &error);
    if (path.isEmpty())
        qWarning() << error;
    return path;
}

QString tst_PsdExporterSwiftUIExportHint::exportSwift(const QString &psd, const QString &imageSource,
                                                       const QString &textSource, QTemporaryDir *out)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    for (int i = 0; i < model.rowCount({}); ++i) {
        const QModelIndex index = model.index(i, 0, {});
        if (model.layerName(index) != QString::fromLatin1(ButtonName))
            continue;
        auto hint = model.layerHint(index);
        if (!imageSource.isEmpty() || !textSource.isEmpty()) {
            hint.type = QPsdExporterTreeItemModel::ExportHint::Native;
            hint.baseElement = QPsdExporterTreeItemModel::ExportHint::Button;
            hint.id = u"pressButton"_s;
            hint.imageSource = imageSource;
            hint.textSource = textSource;
            model.setLayerHint(index, hint);
        }
    }
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    if (!QPsdExporterPlugin::plugin("SwiftUI")->exportTo(&model, out->path(), config))
        return {};
    QFile file(out->filePath("Views/MainView.swift"));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll()).replace(u"\r\n"_s, u"\n"_s);
}

void tst_PsdExporterSwiftUIExportHint::buttonTextAndImage()
{
    const QString psd = writePsd(false);
    QVERIFY(!psd.isEmpty());
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString swift = exportSwift(psd, QString::fromLatin1(IconName), QString::fromLatin1(LabelName), &out);
    QVERIFY(!swift.isEmpty());

    // Button { ... } contains the Image and the Text, and nothing else
    const int button = swift.indexOf(u"Button(action: {}) {"_s);
    QVERIFY2(button >= 0, qPrintable(swift));
    const QRegularExpression imageRe(uR"x(Image\("([^"]+)"\))x"_s);
    const QRegularExpression textRe(uR"x(Text\("Tap me"\))x"_s);
    QCOMPARE(swift.count(imageRe), 1);
    QCOMPARE(swift.count(textRe), 1);
    const auto image = imageRe.match(swift);
    QVERIFY(image.capturedStart() > button);
    QVERIFY(swift.indexOf(textRe) > button);
    // Both are inside the Button: the Button's own frame modifier follows them
    const int buttonEnd = swift.indexOf(u".frame(width: 160.0, height: 80.0)"_s);
    QVERIFY(buttonEnd > image.capturedEnd());
    QVERIFY(buttonEnd > swift.indexOf(textRe));
    // The label is positioned relative to the Button frame (Icon at 30,70 in a button at 20,60)
    QVERIFY2(swift.contains(u".position(x: 30.0, y: 30.0)"_s), qPrintable(swift));

    // The asset carries the Icon layer's pixels, and it is the only asset
    const QDir assets(out.filePath("Assets.xcassets/Images"));
    QStringList files;
    const auto sets = assets.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const auto &set : sets) {
        QVERIFY(set.startsWith(image.captured(1)));
        const QDir setDir(assets.filePath(set));
        for (const auto &f : setDir.entryList({ u"*.png"_s }, QDir::Files))
            files << setDir.filePath(f);
    }
    if (files.isEmpty()) {
        const auto direct = assets.entryList({ u"*.png"_s }, QDir::Files);
        for (const auto &f : direct)
            files << assets.filePath(f);
    }
    QCOMPARE(files.size(), 1);
    QVERIFY2(files.first().contains(image.captured(1)), qPrintable(files.first()));
    const QImage asset = QImage(files.first()).convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(asset.size(), IconRect.size());
    QCOMPARE(asset.pixelColor(0, 0), IconColor);
    QCOMPARE(asset.pixelColor(39, 39), IconColor);
}

void tst_PsdExporterSwiftUIExportHint::buttonShapeSource()
{
    const QString psd = writePsd(true);
    QVERIFY(!psd.isEmpty());
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString swift = exportSwift(psd, QString::fromLatin1(BadgeName), {}, &out);
    QVERIFY(!swift.isEmpty());
    const int button = swift.indexOf(u"Button(action: {}) {"_s);
    QVERIFY2(button >= 0, qPrintable(swift));
    // The shape is the label as a native Rectangle, written once, with no image
    const QRegularExpression rectRe(u"^\\s*Rectangle$"_s, QRegularExpression::MultilineOption);
    QCOMPARE(swift.count(rectRe), 1);
    QVERIFY(swift.indexOf(rectRe) > button);
    // Badge is at 120,70 in a button at 20,60; centre 20,20 within the 40x40 shape
    QVERIFY2(swift.contains(u".position(x: 120.0, y: 30.0)"_s), qPrintable(swift));
    QVERIFY2(swift.contains(u"Color(red: 0.000, green: 0.471, blue: 0.000)"_s), qPrintable(swift));
    QVERIFY(QDir(out.filePath("Assets.xcassets/Images")).entryList(QDir::NoDotAndDotDot | QDir::AllEntries)
                .filter(u"Badge"_s).isEmpty());
}

void tst_PsdExporterSwiftUIExportHint::withoutHintNothingChanges()
{
    const QString psd = writePsd(false);
    QVERIFY(!psd.isEmpty());
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString swift = exportSwift(psd, {}, {}, &out);
    QVERIFY(!swift.isEmpty());
    QVERIFY(!swift.contains(u"Button"_s));
    // Without the hint every layer is emitted at its own position
    QVERIFY(swift.contains(u"Text(\"Tap me\")"_s));
    QVERIFY(swift.contains(u"Image(\""_s));
}

QTEST_MAIN(tst_PsdExporterSwiftUIExportHint)
#include "tst_psdexporter_swiftui_export_hint.moc"
