// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <functional>

using namespace Qt::StringLiterals;

// Pattern fills, sampled brushes (the diamond gradient) and shapes without a
// fill cannot be expressed as a Flutter BoxDecoration colour or gradient.
// Policy (owner, 2026-12-23): the shape stays a native element, only the
// fill is left out and reported as layer name + attribute, and nothing is
// drawn from the layer raster or baked into a generated image. A shape
// without a fill has nothing to omit: its stroke is drawn natively.
class tst_FlutterFills : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void nativeFill_data();
    void nativeFill();

private:
    QString m_zoo;
};

struct FileNames : QPsdExporterPlugin
{
    using QPsdExporterPlugin::imageFileName;
};

static void collectShapes(const QAbstractItemModel *model, const QModelIndex &parent,
                          QPsdGuiLayerTreeItemModel *gui, QList<const QPsdShapeLayerItem *> *out)
{
    for (int r = 0; r < model->rowCount(parent); ++r) {
        const QModelIndex index = model->index(r, 0, parent);
        if (const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(gui->layerItem(index)))
            out->append(shape);
        collectShapes(model, index, gui, out);
    }
}

void tst_FlutterFills::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/fill/pattern.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
}

void tst_FlutterFills::nativeFill_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("attribute"); // empty: nothing to report
    // fill/pattern is drawn natively from its tile: flutter_pattern_native
    QTest::newRow("no_fill") << "shape/no_fill" << QString();
    QTest::newRow("gradient_diamond") << "fill/gradient_diamond" << "diamond gradient fill";
}

void tst_FlutterFills::nativeFill()
{
    QFETCH(QString, file);
    QFETCH(QString, attribute);
    const QString psd = m_zoo + "/" + file + ".psd";
    if (!QFileInfo::exists(psd))
        QSKIP("psd file missing");

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QList<const QPsdShapeLayerItem *> shapes;
    collectShapes(&guiModel, {}, &guiModel, &shapes);
    QVERIFY(!shapes.isEmpty());
    const QPsdShapeLayerItem *shape = shapes.last();
    const QString name = shape->name();

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("Flutter");
    QVERIFY(exporter);
    if (!attribute.isEmpty()) {
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(
            u"Flutter exporter: layer '%1': %2 is not supported and was omitted"_s
                .arg(QRegularExpression::escape(name), QRegularExpression::escape(attribute))));
    }
    QVERIFY(exporter->exportTo(&model, out.path(), config));

    // Reported (or, without an omission, nothing reported for the shape)
    const auto reported = exporter->unsupportedAttributes();
    if (attribute.isEmpty()) {
        for (const auto &r : reported)
            QVERIFY2(r.layerName != name, qPrintable(r.attribute));
    } else {
        QVERIFY(reported.contains(QPsdExporterPlugin::UnsupportedAttribute{ name, attribute }));
        QFile report(out.filePath(QPsdExporterPlugin::unsupportedReportFileName()));
        QVERIFY(report.open(QIODevice::ReadOnly));
        QVERIFY(QString::fromUtf8(report.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n")).split(u'\n').contains(name + u'\t' + attribute));
    }

    QFile dart(out.path() + "/main_window.dart");
    QVERIFY(dart.open(QIODevice::ReadOnly));
    const QString code = QString::fromUtf8(dart.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));

    // Kept: the shape is a native decorated Container ...
    QVERIFY2(code.contains("BoxDecoration(") || code.contains("ShapeDecoration("), qPrintable(code));
    // ... never filled with opaque black for the fill it cannot express
    QVERIFY2(!code.contains("color: Color.fromARGB(255, 0, 0, 0)"), qPrintable(code));
    if (attribute.isEmpty()) {
        // The stroke of the stroke-only shape is drawn natively
        QVERIFY2(code.contains("Border.all(") || code.contains("QtPsdPathBorder("), qPrintable(code));
    }

    // No generated image: the only assets are the file's image layers
    QStringList imageLayers;
    std::function<void(const QModelIndex &)> collectImages = [&](const QModelIndex &parent) {
        for (int r = 0; r < guiModel.rowCount(parent); ++r) {
            const QModelIndex index = guiModel.index(r, 0, parent);
            const auto *item = guiModel.layerItem(index);
            if (item && item->type() == QPsdAbstractLayerItem::Image)
                imageLayers << FileNames::imageFileName(item->name(), u"PNG"_s);
            collectImages(index);
        }
    };
    collectImages({});
    const QStringList assets = QDir(out.filePath(u"assets/images"_s)).entryList(QDir::Files);
    for (const QString &asset : assets) {
        QVERIFY2(imageLayers.contains(asset), qPrintable(u"generated image "_s + asset));
    }
    static const QRegularExpression re(u"Image\\.asset\\(\\s*\"assets/images/([^\"]+)\""_s);
    for (auto it = re.globalMatch(code); it.hasNext();)
        QVERIFY(assets.contains(it.next().captured(1)));
}

QTEST_MAIN(tst_FlutterFills)
#include "tst_psdexporter_flutter_fills.moc"
