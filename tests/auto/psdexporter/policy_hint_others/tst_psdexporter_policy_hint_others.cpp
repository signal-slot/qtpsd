// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Policy (owner, 2026-12-23): exporters never rasterize a layer. The one
// exception is a layer that a person marked for image export with an export
// hint: it is still exported as an image.
//
// The hint that does this is a Native Button whose imageSource names a layer
// (QPsdExporterTreeItemModel::ExportHint::imageSource); the exporter writes
// that layer through saveLayerImage() and the button shows the file.
//
// This test covers QtQuick, QtQuick NoGPU, Qt for MCUs and Flutter (Slint,
// LVGL and React Native: export_hint_image). A generated PSD (QPsdWriter, no
// ground truth, see policyfixtures.h) has a shape layer and a text layer that
// are marked this way, and an unmarked shape layer. Per target:
//  - the marked layers are image files and the generated code refers to them,
//  - the unmarked shape stays a native element and gets no image,
//  - nothing is reported for the marked layers.

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtGui/QImage>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;

namespace {

const auto markedShape = u"Hint Shape"_s;
const auto markedText = u"Hint Text"_s;
const auto plainShape = u"Plain Shape"_s;
const auto buttonShape = u"Button Of Shape"_s;
const auto buttonText = u"Button Of Text"_s;

const QRect markedShapeRect(QPoint(20, 20), QPoint(79, 79));
const QRect plainShapeRect(QPoint(100, 100), QPoint(179, 179));

QString writeFixture(const QString &dir, QString *error)
{
    using namespace PF::detail;
    const auto shape = [](const QByteArray &name, const QRect &rect, const QColor &color, quint32 id) {
        const QVariant soco = var(descriptor("null", { { "Clr ", rgb(color) } }));
        return makeLayer(name, rect, QColor(), {
            { "lyid", layerId(id) },
            { "SoCo", soco },
            { "vmsk", rectangleVectorMask(rect) },
        });
    };
    const QPointF origin(20, 150);
    const QRectF bounds(QPointF(0, -24), QPointF(120, 6));
    const Layer text = makeLayer(markedText.toLatin1(), bounds.translated(origin).toAlignedRect(), QColor(), {
        { "lyid", layerId(12) },
        { "TySh", typeTool(QString::fromLatin1(PF::TextContent), origin, bounds) },
    });
    const auto button = [](const QByteArray &name, int x, quint32 id) {
        return makeLayer(name, QRect(x, 85, 10, 10), QColor(255, 255, 255),
                         { { "lyid", layerId(id) } });
    };
    return write(dir, u"policy_hint_others.psd"_s, {
        pixelLayer(),
        shape(markedShape.toLatin1(), markedShapeRect, QColor(200, 60, 40), 10),
        shape(plainShape.toLatin1(), plainShapeRect, QColor(40, 80, 200), 11),
        text,
        button(buttonShape.toLatin1(), 90, 13),
        button(buttonText.toLatin1(), 105, 14),
    }, mergedImage(), error);
}

// Marks the button layers: Native / Button / imageSource = marked layer
void setHints(QPsdExporterTreeItemModel *model)
{
    for (int i = 0; i < model->rowCount({}); ++i) {
        const QModelIndex index = model->index(i, 0, {});
        const QString name = model->layerName(index);
        if (name != buttonShape && name != buttonText)
            continue;
        auto hint = model->layerHint(index);
        hint.type = QPsdExporterTreeItemModel::ExportHint::Native;
        hint.baseElement = QPsdExporterTreeItemModel::ExportHint::Button;
        hint.id = name == buttonShape ? u"shapeButton"_s : u"textButton"_s;
        hint.imageSource = name == buttonShape ? markedShape : markedText;
        model->setLayerHint(index, hint);
    }
}

PA::ExportResult exportHinted(PA::Exporter which, const QString &psd, QTemporaryDir *out)
{
    PA::ExportResult r;
    r.dir = out->path();
    if (qEnvironmentVariableIsSet("QTPSD_KEEP_EXPORTS"))
        out->setAutoRemove(false);
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    setHints(&model);

    auto *exporter = QPsdExporterPlugin::plugin(PA::pluginKey(which));
    if (!exporter) {
        r.error = u"exporter is not available"_s;
        return r;
    }
    const bool setsMode = which == PA::QtQuick || which == PA::QtQuickNoGPU;
    const QVariant previous = setsMode ? exporter->property("effectMode") : QVariant();
    if (setsMode)
        exporter->setProperty("effectMode", which == PA::QtQuickNoGPU ? "NoGPU" : "EffectMaker");
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    r.ok = exporter->exportTo(&model, r.dir, config);
    if (setsMode)
        exporter->setProperty("effectMode", previous);
    if (!r.ok)
        r.error = u"exportTo() failed"_s;
    r.images = PA::listImageFiles(r.dir);
    r.unsupported = PA::readUnsupportedReport(r.dir);
    r.code = PA::readGeneratedCode(r.dir);
    return r;
}

// Image files whose base name is the layer's name in snake case
QStringList imagesOf(const PA::ExportResult &r, const QString &layer)
{
    const QString base = layer.toLower().replace(u' ', u'_') + u".png"_s;
    QStringList found;
    for (const QString &f : r.images) {
        if (f == base || f.endsWith(u'/' + base))
            found.append(f);
    }
    return found;
}

} // namespace

class tst_PsdExporterPolicyHintOthers : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void markedShapeIsImage_data() { targets(); }
    void markedShapeIsImage();
    void markedTextIsImage_data() { targets(); }
    void markedTextIsImage();
    void unmarkedShapeStaysNative_data() { targets(); }
    void unmarkedShapeStaysNative();
    void nothingReportedForMarkedLayers_data() { targets(); }
    void nothingReportedForMarkedLayers();

private:
    void targets();
    QTemporaryDir m_dir;
    QString m_psd;
};

void tst_PsdExporterPolicyHintOthers::initTestCase()
{
    QVERIFY(m_dir.isValid());
    QString error;
    m_psd = writeFixture(m_dir.path(), &error);
    QVERIFY2(!m_psd.isEmpty(), qPrintable(error));
}

// shapeRef / textRef: how the generated code refers to the PNG of the marked layer
// nativeRef: how the code draws the unmarked shape (#2850c8, 80 x 80 at 100,100)
void tst_PsdExporterPolicyHintOthers::targets()
{
    QTest::addColumn<int>("exporter");
    QTest::addColumn<QString>("shapeRef");
    QTest::addColumn<QString>("textRef");
    QTest::addColumn<QString>("nativeRef");
    QTest::addColumn<QString>("fail");

    const QString qmlShape = uR"(icon\.source:\s*"images/hint_shape\.png")"_s;
    const QString qmlText = uR"(icon\.source:\s*"images/hint_text\.png")"_s;
    const QString qmlNative = uR"(Rectangle\s*\{[^}]*color:\s*"#ff2850c8")"_s;
    // QPsdQmlExporterPlugin::traverseTree(), Native Button: a text layer named
    // by imageSource is merged into the button as its text, by layer type
    const QString qmlTextFail = u"QML: a text layer named by the Native Button imageSource becomes "
                                "the button text, not an image (no hint exports text as an image)"_s;
    for (const auto e : { PA::QtQuick, PA::QtQuickNoGPU, PA::QtForMCU }) {
        QTest::newRow(PA::label(e)) << int(e) << qmlShape << qmlText << qmlNative << qmlTextFail;
    }
    QTest::newRow(PA::label(PA::Flutter)) << int(PA::Flutter)
        << uR"(Image\.asset\(\s*"assets/images/hint_shape\.png")"_s
        << uR"(Image\.asset\(\s*"assets/images/hint_text\.png")"_s
        << uR"(Color\.fromARGB\(255, 40, 80, 200\))"_s << u"Flutter: a text layer named by the Native Button imageSource becomes the "
                        "button's native Text child, not an image (no hint exports text as an image)"_s;
}

void tst_PsdExporterPolicyHintOthers::markedShapeIsImage()
{
    QFETCH(int, exporter);
    QFETCH(QString, shapeRef);
    QTemporaryDir out;
    const PA::ExportResult r = exportHinted(PA::Exporter(exporter), m_psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));

    const QStringList pngs = imagesOf(r, markedShape);
    QVERIFY2(!pngs.isEmpty(), qPrintable(markedShape + u": no image file in "_s + r.images.join(u", "_s)));
    const QImage image(QDir(out.path()).filePath(pngs.first()));
    QVERIFY2(!image.isNull() && !image.size().isEmpty(), qPrintable(pngs.first()));
    QVERIFY2(QRegularExpression(shapeRef).match(r.code).hasMatch(), qPrintable(r.code));
}

void tst_PsdExporterPolicyHintOthers::markedTextIsImage()
{
    QFETCH(int, exporter);
    QFETCH(QString, textRef);
    QFETCH(QString, fail);
    QTemporaryDir out;
    const PA::ExportResult r = exportHinted(PA::Exporter(exporter), m_psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));

    const QStringList pngs = imagesOf(r, markedText);
    if (!fail.isEmpty())
        QEXPECT_FAIL("", qPrintable(fail), Abort);
    QVERIFY2(!pngs.isEmpty(), qPrintable(markedText + u": no image file in "_s + r.images.join(u", "_s)));
    const QImage image(QDir(out.path()).filePath(pngs.first()));
    QVERIFY2(!image.isNull() && !image.size().isEmpty(), qPrintable(pngs.first()));
    QVERIFY2(QRegularExpression(textRef).match(r.code).hasMatch(), qPrintable(r.code));
}

void tst_PsdExporterPolicyHintOthers::unmarkedShapeStaysNative()
{
    QFETCH(int, exporter);
    QFETCH(QString, nativeRef);
    QTemporaryDir out;
    const PA::ExportResult r = exportHinted(PA::Exporter(exporter), m_psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(imagesOf(r, plainShape).isEmpty(), qPrintable(r.images.join(u", "_s)));
    QVERIFY2(QRegularExpression(nativeRef).match(r.code).hasMatch(), qPrintable(r.code));
}

void tst_PsdExporterPolicyHintOthers::nothingReportedForMarkedLayers()
{
    QFETCH(int, exporter);
    QTemporaryDir out;
    const PA::ExportResult r = exportHinted(PA::Exporter(exporter), m_psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    for (const QString &layer : { markedShape, markedText, plainShape }) {
        QVERIFY2(!PA::isReported(r.unsupported, layer),
                 qPrintable(layer + u" is reported as unsupported"_s));
    }
}

QTEST_MAIN(tst_PsdExporterPolicyHintOthers)
#include "tst_psdexporter_policy_hint_others.moc"
