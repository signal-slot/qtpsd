// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtQuick/QQuickView>
#include <QtTest/QtTest>

// The QtQuick export of diamond gradient fills is rendered offscreen and
// sampled at the centre, on an axis and on a diagonal; the colours must match
// the Photoshop-merged Image Data (decoded by qtpsd) of the psd-zoo files.

class tst_QtQuickDiamond : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void diamond_data();
    void diamond();

private:
    QString m_zoo;
};

void tst_QtQuickDiamond::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR "/fill");
    if (!QFileInfo::exists(m_zoo + "/gradient_diamond.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

void tst_QtQuickDiamond::diamond_data()
{
    QTest::addColumn<QString>("name");
    QTest::newRow("gradient_diamond") << u"gradient_diamond"_s;
    QTest::newRow("gradient_interp_perceptual_diamond") << u"gradient_interp_perceptual_diamond"_s;
}

void tst_QtQuickDiamond::diamond()
{
    QFETCH(QString, name);
    const QString psdPath = m_zoo + "/" + name + ".psd";
    QVERIFY2(QFileInfo::exists(psdPath), qPrintable(psdPath));

    QImage truth;
    {
        QPsdParser parser;
        parser.load(psdPath);
        truth = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                           parser.colorModeData(), parser.iccProfile());
    }
    QVERIFY2(!truth.isNull(), "Image Data could not be decoded");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psdPath);
    QCOMPARE(model.size(), truth.size());

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    QVERIFY(exporter);
    const QString dir = out.filePath(name);
    QDir().mkpath(dir);
    QVERIFY(exporter->exportTo(&model, dir, config));

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(dir + "/MainWindow.ui.qml"));
    if (view.status() != QQuickView::Ready)
        QSKIP("QML cannot be loaded in this environment");
    view.setColor(Qt::white);
    view.resize(truth.size());
    view.show();
    QTRY_VERIFY(view.isExposed());
    const QImage grabbed = view.grabWindow();
    if (grabbed.isNull())
        QSKIP("Cannot grab the QML window in this environment");
    const QImage rendered = grabbed.convertToFormat(QImage::Format_ARGB32);
    const QImage ref = truth.convertToFormat(QImage::Format_ARGB32);

    const int cx = ref.width() / 2;
    const int cy = ref.height() / 2;
    const int dx = ref.width() / 4;
    const int dy = ref.height() / 4;
    const QList<QPoint> points = {
        {cx, cy},               // centre
        {cx + dx, cy},          // on the horizontal axis
        {cx, cy + dy},          // on the vertical axis
        {cx - dx, cy - dy},     // on a diagonal
        {cx + dx, cy + dy},
        {cx + 2 * dx - 4, cy},  // near the edge
    };
    constexpr int tolerance = 10;
    for (const QPoint &p : points) {
        const QColor t = ref.pixelColor(p);
        const QColor r = rendered.pixelColor(p);
        const int d = qMax(qMax(qAbs(t.red() - r.red()), qAbs(t.green() - r.green())),
                           qAbs(t.blue() - r.blue()));
        QVERIFY2(d <= tolerance,
                 qPrintable(QStringLiteral("at %1,%2: rendered %3, Photoshop %4")
                                .arg(p.x()).arg(p.y()).arg(r.name(), t.name())));
    }
}

QTEST_MAIN(tst_QtQuickDiamond)
#include "tst_psdexporter_qtquick_diamond.moc"
