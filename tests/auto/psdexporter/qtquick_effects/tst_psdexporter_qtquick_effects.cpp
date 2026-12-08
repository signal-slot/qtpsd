// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtQuick/QQuickWindow>
#include <QtQuick/QQuickView>
#include <QtTest/QtTest>

// Color overlay and combined effects on raster layers: the overlay is baked
// into the layer PNG, so the QML must not colorize it a second time, and a
// layer with a stroke must not apply its effects to both the wrapper and
// the image inside.
class tst_QtQuickEffects : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void colorOverlay();
    void multipleEffects();

private:
    QString exportPsd(const QString &name, QTemporaryDir &out);
    static QString readQml(const QString &dir);
    static double similarity(const QImage &a, const QImage &b);
    void compareRender(const QString &dir, const QString &name, double minimum);

    QString m_zoo;
};

void tst_QtQuickEffects::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR "/effect");
    if (!QFileInfo::exists(m_zoo + "/color_overlay.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

QString tst_QtQuickEffects::exportPsd(const QString &name, QTemporaryDir &out)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/" + name + ".psd");

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    const QString to = out.filePath(name);
    QDir().mkpath(to);
    exporter->exportTo(&model, to, config);
    return to;
}

QString tst_QtQuickEffects::readQml(const QString &dir)
{
    QFile file(dir + "/MainWindow.ui.qml");
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll());
}

double tst_QtQuickEffects::similarity(const QImage &a, const QImage &b)
{
    const QImage x = a.convertToFormat(QImage::Format_ARGB32);
    const QImage y = b.convertToFormat(QImage::Format_ARGB32);
    if (x.size() != y.size())
        return 0;
    double diff = 0;
    for (int j = 0; j < x.height(); ++j) {
        const QRgb *p = reinterpret_cast<const QRgb *>(x.constScanLine(j));
        const QRgb *q = reinterpret_cast<const QRgb *>(y.constScanLine(j));
        for (int i = 0; i < x.width(); ++i) {
            diff += qAbs(qRed(p[i]) - qRed(q[i])) + qAbs(qGreen(p[i]) - qGreen(q[i]))
                  + qAbs(qBlue(p[i]) - qBlue(q[i]));
        }
    }
    return 1.0 - diff / (3.0 * 255.0 * x.width() * x.height());
}

// Render the exported QML offscreen and compare it with the Photoshop
// merged image (the PNG next to each psd-zoo file).
void tst_QtQuickEffects::compareRender(const QString &dir, const QString &name, double minimum)
{
    // The software scene graph backend (the only one on a headless machine)
    // cannot run MultiEffect; it drops the layer it is attached to. Render
    // without the effects there: the fill and the stroke are still checked,
    // and the shadow is covered by the QML assertions.
    if (QQuickWindow::sceneGraphBackend() == "software"_L1
        || qEnvironmentVariable("QT_QUICK_BACKEND") == "software"_L1) {
        QFile file(dir + "/MainWindow.ui.qml");
        QVERIFY(file.open(QIODevice::ReadWrite));
        QString qml = QString::fromUtf8(file.readAll());
        qml.remove(QRegularExpression("layer\\.effect: MultiEffect \\{[^}]*\\}"));
        qml.remove(QRegularExpression("layer\\.enabled: true"));
        file.resize(0);
        file.seek(0);
        file.write(qml.toUtf8());
    }

    const QImage truth(m_zoo + "/" + name + ".png");
    QVERIFY(!truth.isNull());
    QQuickView view;
    view.setSource(QUrl::fromLocalFile(dir + "/MainWindow.ui.qml"));
    if (view.status() != QQuickView::Ready)
        QSKIP("QML cannot be loaded in this environment");
    view.setColor(Qt::white);
    view.resize(truth.size());
    view.show();
    QTRY_VERIFY(view.isExposed());
    QImage grabbed = view.grabWindow();
    if (grabbed.isNull())
        QSKIP("Cannot grab the QML window in this environment");
    QImage rendered(truth.size(), QImage::Format_ARGB32);
    rendered.fill(Qt::white);
    {
        QPainter p(&rendered);
        p.drawImage(0, 0, grabbed);
    }
    QImage flat(truth.size(), QImage::Format_ARGB32);
    flat.fill(Qt::white);
    {
        QPainter p(&flat);
        p.drawImage(0, 0, truth);
    }
    if (qEnvironmentVariableIsSet("QTPSD_TEST_DUMP"))
        rendered.save(qEnvironmentVariable("QTPSD_TEST_DUMP") + "/" + name + ".png");
    const double s = similarity(rendered, flat);
    qInfo() << name << "similarity" << s;
    QVERIFY2(s > minimum, qPrintable(QString::number(s)));
}

void tst_QtQuickEffects::colorOverlay()
{
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd("color_overlay", out);
    const QString qml = readQml(dir);
    QVERIFY(!qml.isEmpty());
    // The overlay is baked into the PNG; no colorization on top of it.
    QVERIFY(!qml.contains("colorization"));
    QVERIFY(qml.contains("images/color_overlay_layer.png"));

    // The baked pixels are the overlay color.
    const QImage layer(dir + "/images/color_overlay_layer.png");
    QVERIFY(!layer.isNull());
    QCOMPARE(layer.pixelColor(layer.width() / 2, layer.height() / 2).rgb(), QColor(0xff, 0x00, 0x80).rgb());

    compareRender(dir, "color_overlay", 0.99);
}

void tst_QtQuickEffects::multipleEffects()
{
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd("multiple_effects", out);
    const QString qml = readQml(dir);
    QVERIFY(!qml.isEmpty());
    QVERIFY(!qml.contains("colorization"));
    // The stroke wrapper carries the shadow exactly once.
    QCOMPARE(qml.count("shadowEnabled: true"), 1);
    QCOMPARE(qml.count("opacity:"), 0);
    QVERIFY(qml.contains("border.width: 2"));
    QVERIFY(qml.contains("border.color: \"#ffffff00\""));

    compareRender(dir, "multiple_effects", 0.95);
}

QTEST_MAIN(tst_QtQuickEffects)
#include "tst_psdexporter_qtquick_effects.moc"
