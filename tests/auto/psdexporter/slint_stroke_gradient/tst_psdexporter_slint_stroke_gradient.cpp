// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

#include <memory>

using namespace Qt::StringLiterals;

// A shape layer whose vector stroke is painted with a gradient is a native
// Rectangle with a gradient border-color. The stroke is not reported, no plain
// colour stands in for it and no image is drawn for the shape
// (psd-zoo shape/stroke_gradient*.psd). The picture is checked by
// tst_psdexporter_slint_gradient_stroke_score.

namespace {

struct Block {
    QString head;
    QString body;
};

QList<Block> blocks(const QString &slint)
{
    QList<Block> ret;
    const QStringList lines = slint.split(u'\n');
    for (int i = 0; i < lines.size(); ++i) {
        const QString line = lines.at(i).trimmed();
        if (!line.endsWith(u'{'))
            continue;
        int depth = 1;
        QString body;
        for (int j = i + 1; j < lines.size() && depth > 0; ++j) {
            const QString l = lines.at(j).trimmed();
            if (l.endsWith(u'{'))
                ++depth;
            else if (l == u"}"_s)
                --depth;
            if (depth > 0)
                body += l + u'\n';
        }
        ret.append({ line, body });
    }
    return ret;
}

QString slintProperty(const QString &body, const QString &key)
{
    const QRegularExpression re(u"(?:^|\\n)%1: ([^;]*);"_s.arg(key));
    const auto m = re.match(body);
    return m.hasMatch() ? m.captured(1) : QString();
}

const QPsdShapeLayerItem *findGradientStroke(const QPsdExporterTreeItemModel &model, const QModelIndex &parent = {})
{
    for (int i = 0; i < model.rowCount(parent); ++i) {
        const QModelIndex index = model.index(i, 0, parent);
        const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model.layerItem(index));
        if (shape && shape->pen().style() != Qt::NoPen
            && (shape->pen().brush().gradient() || shape->pen().brush().style() == Qt::TexturePattern))
            return shape;
        if (const auto *found = findGradientStroke(model, index))
            return found;
    }
    return nullptr;
}

} // namespace

class tst_PsdExporterSlintStrokeGradient : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void strokeGradient_data();
    void strokeGradient();
};

void tst_PsdExporterSlintStrokeGradient::initTestCase()
{
    QVERIFY(QPsdExporterPlugin::plugin("Slint"));
    if (!QFileInfo::exists(QFINDTESTDATA("../../3rdparty/psd-zoo/shape/stroke_gradient.psd")))
        QSKIP("psd-zoo submodule is not checked out");
}

void tst_PsdExporterSlintStrokeGradient::strokeGradient_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("stroke_gradient") << u"shape/stroke_gradient.psd"_s;
    QTest::newRow("stroke_gradient_perceptual") << u"shape/stroke_gradient_perceptual.psd"_s;
}

void tst_PsdExporterSlintStrokeGradient::strokeGradient()
{
    QFETCH(QString, file);
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(QFINDTESTDATA("../../3rdparty/psd-zoo/"_L1 + file));
    QVERIFY(model.rowCount() > 0);

    const auto *shape = findGradientStroke(model);
    QVERIFY2(shape, "no shape layer with a gradient stroke");
    const QRect rect = shape->rect();
    const QString layerName = shape->name();

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto *plugin = QPsdExporterPlugin::plugin("Slint");
    QVERIFY(plugin->exportTo(&model, dir.path(), config));

    QFile f(dir.filePath(u"MainWindow.slint"_s));
    QVERIFY(f.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString slint = QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));

    QVERIFY(!plugin->unsupportedAttributes().contains(
        QPsdExporterPlugin::UnsupportedAttribute { layerName, u"gradient stroke"_s }));
    // The shape is a native element at its place, whose Rectangle has the
    // gradient as its border, and no Image stands for it
    bool native = false;
    for (const Block &b : blocks(slint)) {
        const bool atShape = slintProperty(b.body, u"x"_s) == u"%1px"_s.arg(rect.x())
            && slintProperty(b.body, u"y"_s) == u"%1px"_s.arg(rect.y());
        if (!atShape)
            continue;
        QVERIFY2(!b.head.contains(u"Image"_s), "an Image is drawn for the gradient stroke layer");
        if (b.head.contains(u"Rectangle"_s)
            && slintProperty(b.body, u"border-color"_s).startsWith(u"@linear-gradient("_s)) {
            native = true;
        }
    }
    QVERIFY2(native, qPrintable(u"no native gradient border for the gradient stroke layer\n"_s + slint));
}

QTEST_MAIN(tst_PsdExporterSlintStrokeGradient)
#include "tst_psdexporter_slint_stroke_gradient.moc"
