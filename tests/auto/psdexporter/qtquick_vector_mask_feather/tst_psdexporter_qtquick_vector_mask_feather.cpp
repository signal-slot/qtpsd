// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtQuick/QQuickView>
#include <QtQuick/QQuickWindow>

#include <QtCore/QFile>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

class tst_QtQuickVectorMaskFeather : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void featherIsBlurred();
    void noFeatherNoBlur();
    void edgeProfile();

private:
    QString exportQml(const QString &file, double *feather, const QString &keepDir = {});
    QString m_zoo;
};

void tst_QtQuickVectorMaskFeather::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/mask/vector_mask_feather.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

// Exports a psd-zoo file and returns the QML; *feather gets the largest
// vector mask feather qtpsd decodes from it
QString tst_QtQuickVectorMaskFeather::exportQml(const QString &file, double *feather, const QString &keepDir)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + file);
    *feather = 0;
    for (int i = 0; i < model.rowCount(); ++i) {
        const auto *item = model.layerItem(model.index(i, 0));
        if (item && item->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None)
            *feather = qMax(*feather, item->vectorMaskFeather());
    }
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QPsdExporterPlugin::plugin("QtQuick")->exportTo(&model, keepDir, config);
    QFile f(keepDir + "/MainWindow.ui.qml");
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(f.readAll());
}

void tst_QtQuickVectorMaskFeather::featherIsBlurred()
{
    double feather = 0;
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString qml = exportQml("/mask/vector_mask_feather.psd", &feather, out.path());
    QVERIFY(feather > 0);
    QVERIFY2(qml.contains("blurEnabled: true"), qPrintable(qml));
}

void tst_QtQuickVectorMaskFeather::noFeatherNoBlur()
{
    double feather = 0;
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString qml = exportQml("/mask/vector_mask_density.psd", &feather, out.path());
    QCOMPARE(feather, 0.0);
    QVERIFY(!qml.contains("blurEnabled"));
}

// Position (in px, linear interpolation) where the row crosses `level`
// between `from` and `to`, scanning from `from` towards `to`
static double crossing(const QList<double> &v, int from, int to, double level)
{
    const int step = from < to ? 1 : -1;
    for (int x = from; x != to; x += step) {
        const double a = v[x], b = v[x + step];
        if ((a - level) * (b - level) <= 0 && a != b)
            return x + step * (level - a) / (b - a) * 1.0;
    }
    return -1;
}

void tst_QtQuickVectorMaskFeather::edgeProfile()
{
    QPsdParser parser;
    parser.load(m_zoo + "/mask/vector_mask_feather.psd");
    const QImage truth = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                    parser.colorModeData(), parser.iccProfile())
                             .convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!truth.isNull());

    double feather = 0;
    QTemporaryDir out;
    QVERIFY(out.isValid());
    exportQml("/mask/vector_mask_feather.psd", &feather, out.path());

    { QQuickWindow probe; }
    if (QQuickWindow::sceneGraphBackend() == "software"_L1)
        QSKIP("The software scene graph ignores MultiEffect blur");
    QQuickView view;
    view.setSource(QUrl::fromLocalFile(out.filePath("MainWindow.ui.qml")));
    QVERIFY(view.status() == QQuickView::Ready);
    view.resize(truth.size());
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    QTest::qWait(300);
    const QImage got = view.grabWindow().convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(got.size(), truth.size());

    // Distance from the page background along the middle row
    auto profile = [](const QImage &img, int y) {
        QList<double> v;
        const QColor bg = img.pixelColor(2, y);
        for (int x = 0; x < img.width(); ++x) {
            const QColor c = img.pixelColor(x, y);
            v << (qAbs(c.red() - bg.red()) + qAbs(c.green() - bg.green()) + qAbs(c.blue() - bg.blue()));
        }
        return v;
    };
    const int y = truth.height() / 2;
    const auto tp = profile(truth, y);
    const auto gp = profile(got, y);
    const double top = *std::max_element(tp.cbegin(), tp.cend());
    QVERIFY(top > 0);
    const double tc = crossing(tp, 2, truth.width() / 2, top / 2);
    const double gc = crossing(gp, 2, truth.width() / 2, top / 2);
    QVERIFY(tc > 0 && gc > 0);
    QVERIFY2(qAbs(tc - gc) <= 2, qPrintable(u"truth %1 got %2"_s.arg(tc).arg(gc)));
    // Graded edge: more than a few distinct levels between 10 % and 90 %
    int graded = 0;
    for (double v : gp)
        graded += v > top * 0.1 && v < top * 0.9;
    QVERIFY2(graded >= 6, qPrintable(QString::number(graded)));
}

QTEST_MAIN(tst_QtQuickVectorMaskFeather)
#include "tst_psdexporter_qtquick_vector_mask_feather.moc"
