// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtTest/QtTest>

#include <algorithm>

// Pattern fills, sampled brushes (diamond gradient) and shapes without a fill
// cannot be expressed as a Flutter BoxDecoration. The exporter draws the
// layer raster instead, which must match Photoshop's merged Image Data.
class tst_FlutterFills : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void rasterFill_data();
    void rasterFill();

private:
    QString m_zoo;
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

void tst_FlutterFills::rasterFill_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("minimum");
    QTest::newRow("pattern") << "fill/pattern" << 0.97;
    QTest::newRow("no_fill") << "shape/no_fill" << 0.97;
    QTest::newRow("gradient_diamond") << "fill/gradient_diamond" << 0.97;
}

void tst_FlutterFills::rasterFill()
{
    QFETCH(QString, file);
    QFETCH(double, minimum);
    const QString psd = m_zoo + "/" + file + ".psd";
    if (!QFileInfo::exists(psd))
        QSKIP("psd file missing");

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("Flutter");
    QVERIFY(exporter);
    QVERIFY(exporter->exportTo(&model, out.path(), config));

    QFile dart(out.path() + "/main_window.dart");
    QVERIFY(dart.open(QIODevice::ReadOnly));
    const QString code = QString::fromUtf8(dart.readAll());
    QVERIFY2(code.contains("Image.asset"), qPrintable(code));

    // The layer PNG referenced by the Dart code
    QRegularExpression re("Image\\.asset\\(\\s*\"([^\"]+\\.png)\"");
    const auto matches = re.globalMatch(code);
    QStringList pngs;
    for (auto it = matches; it.hasNext();)
        pngs << it.next().captured(1);
    QVERIFY2(!pngs.isEmpty(), qPrintable(code));

    QList<const QPsdShapeLayerItem *> shapes;
    collectShapes(&guiModel, {}, &guiModel, &shapes);
    QVERIFY(!shapes.isEmpty());
    const QRect rect = shapes.last()->rect();

    QPsdParser parser;
    parser.load(psd);
    const QImage truth = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                    parser.colorModeData(), QByteArray());
    QVERIFY(!truth.isNull());

    bool found = false;
    std::reverse(pngs.begin(), pngs.end());
    for (const QString &name : std::as_const(pngs)) { // last reference first: the shape, not the background
        QImage layer(out.path() + "/" + name);
        if (layer.isNull() || layer.size() != rect.size())
            continue;
        found = true;
        // Composite on the white canvas the zoo documents use.
        QImage x(layer.size(), QImage::Format_ARGB32_Premultiplied);
        x.fill(Qt::white);
        {
            QPainter painter(&x);
            painter.drawImage(0, 0, layer);
        }
        const QImage y = truth.copy(rect).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        double diff = 0;
        for (int j = 0; j < x.height(); ++j) {
            const QRgb *p = reinterpret_cast<const QRgb *>(x.constScanLine(j));
            const QRgb *q = reinterpret_cast<const QRgb *>(y.constScanLine(j));
            for (int i = 0; i < x.width(); ++i)
                diff += qAbs(qRed(p[i]) - qRed(q[i])) + qAbs(qGreen(p[i]) - qGreen(q[i]))
                      + qAbs(qBlue(p[i]) - qBlue(q[i]));
        }
        const double similarity = 1.0 - diff / (3.0 * 255.0 * x.width() * x.height());
        QVERIFY2(similarity >= minimum, qPrintable(QString::number(similarity)));
        break;
    }
    QVERIFY2(found, qPrintable(pngs.join(",") + " rect " + QString::number(rect.width()) + "x" + QString::number(rect.height()) + " " + QDir(out.path()).entryList(QDir::AllEntries).join(",")));
}

QTEST_MAIN(tst_FlutterFills)
#include "tst_psdexporter_flutter_fills.moc"
