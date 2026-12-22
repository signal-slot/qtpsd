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

#include <cmath>
#include <tuple>

using namespace Qt::StringLiterals;

// Non-square ellipse shapes must be exported as true ellipses. The QtQuick
// export is rendered offscreen and compared with the Photoshop-merged Image
// Data stored in the same file (decoded by qtpsd): the bounding box of the
// non-white pixels and the covered area must match.
class tst_QtQuickEllipse : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void geometry_data();
    void geometry();

private:
    QString m_zoo;
};

struct Coverage {
    QRect bounds;
    qint64 area = 0;
};

static Coverage coverage(const QImage &img)
{
    Coverage c;
    const QImage a = img.convertToFormat(QImage::Format_ARGB32);
    int x0 = a.width(), y0 = a.height(), x1 = -1, y1 = -1;
    for (int y = 0; y < a.height(); ++y) {
        const QRgb *l = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        for (int x = 0; x < a.width(); ++x) {
            const int al = qAlpha(l[x]);
            const int r = (qRed(l[x]) * al + 255 * (255 - al)) / 255;
            const int g = (qGreen(l[x]) * al + 255 * (255 - al)) / 255;
            const int b = (qBlue(l[x]) * al + 255 * (255 - al)) / 255;
            const int dark = 255 - qMin(r, qMin(g, b));
            if (dark < 8)
                continue;
            c.area += dark;
            x0 = qMin(x0, x); x1 = qMax(x1, x);
            y0 = qMin(y0, y); y1 = qMax(y1, y);
        }
    }
    if (x1 >= 0)
        c.bounds = QRect(QPoint(x0, y0), QPoint(x1, y1));
    return c;
}

void tst_QtQuickEllipse::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR "/shape");
    if (!QFileInfo::exists(m_zoo + "/ellipse_wide.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

void tst_QtQuickEllipse::geometry_data()
{
    QTest::addColumn<QString>("psd");
    QTest::newRow("ellipse_tall") << u"ellipse_tall"_s;
    QTest::newRow("ellipse_wide") << u"ellipse_wide"_s;
}

void tst_QtQuickEllipse::geometry()
{
    QFETCH(QString, psd);
    const QString psdPath = m_zoo + "/" + psd + ".psd";
    QVERIFY2(QFileInfo::exists(psdPath), qPrintable(psdPath));

    QImage expected;
    {
        QPsdParser parser;
        parser.load(psdPath);
        expected = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                              parser.colorModeData(), parser.iccProfile());
    }
    QVERIFY2(!expected.isNull(), "Image Data could not be decoded");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&guiModel);
        model.load(psdPath);
        QPsdExporterPlugin::ExportConfig config;
        config.targetSize = model.size();
        auto exporter = QPsdExporterPlugin::plugin("QtQuick");
        QVERIFY(exporter);
        QVERIFY(exporter->exportTo(&model, out.path(), config));
    }

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(out.filePath("MainWindow.ui.qml")));
    if (view.status() != QQuickView::Ready)
        QSKIP("QML cannot be loaded in this environment");
    view.setColor(Qt::white);
    view.resize(expected.size());
    view.show();
    QTRY_VERIFY(view.isExposed());
    const QImage grabbed = view.grabWindow();
    if (grabbed.isNull())
        QSKIP("Cannot grab the QML window in this environment");
    QImage rendered(expected.size(), QImage::Format_ARGB32);
    rendered.fill(Qt::white);
    {
        QPainter p(&rendered);
        p.drawImage(0, 0, grabbed);
    }

    const Coverage e = coverage(expected);
    const Coverage r = coverage(rendered);
    QVERIFY2(!e.bounds.isEmpty(), "Photoshop composite has no shape");
    QVERIFY2(e.bounds.width() != e.bounds.height(), "not a non-square ellipse");
    qInfo().noquote() << psd << "expected" << e.bounds << e.area << "rendered" << r.bounds << r.area;
    QVERIFY2(!r.bounds.isEmpty(), "render is empty");

    constexpr int tol = 2;
    QVERIFY2(qAbs(r.bounds.left() - e.bounds.left()) <= tol
             && qAbs(r.bounds.top() - e.bounds.top()) <= tol
             && qAbs(r.bounds.width() - e.bounds.width()) <= tol
             && qAbs(r.bounds.height() - e.bounds.height()) <= tol,
             "bounding box differs from the Photoshop composite");
    // A stadium (radius rectangle) covers visibly more area than an ellipse.
    const double ratio = double(r.area) / double(e.area);
    QVERIFY2(ratio > 0.97 && ratio < 1.03, qPrintable(u"coverage ratio %1"_s.arg(ratio)));
}

QTEST_MAIN(tst_QtQuickEllipse)
#include "tst_psdexporter_qtquick_ellipse.moc"
