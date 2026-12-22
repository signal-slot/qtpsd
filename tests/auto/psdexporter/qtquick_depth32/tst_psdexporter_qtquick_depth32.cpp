// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QFileInfo>
#include <QtCore/QTemporaryDir>
#include <QtCore/QtEndian>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtQuick/QQuickView>
#include <QtTest/QtTest>

#include <cstring>

using namespace Qt::StringLiterals;

// color_mode/depth_32bit.psd is a 32-bit RGB document with no layer records:
// the merged Image Data that Photoshop stored is the whole document, and it is
// opaque white (every raw float is 1.0). The measurement used to mistake that
// white composite for a blank 32-bit placeholder and wrote no reference for it
// (tst_image_data_to_image, <name>.noref), so the file dropped out of the
// QtQuick column although its export is right.
//
// Ground truth here is only that composite, decoded by qtpsd. The QtQuick
// export is rendered over magenta, so an empty or transparent export (a blank
// capture) cannot pass as white.
class tst_QtQuickDepth32 : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void composite();
    void exportMatchesComposite();

private:
    QString m_psd;
};

void tst_QtQuickDepth32::initTestCase()
{
    m_psd = QStringLiteral(PSD_ZOO_DIR "/color_mode/depth_32bit.psd");
    if (!QFileInfo::exists(m_psd))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

// Facts of the file that make its composite a real Photoshop reference.
void tst_QtQuickDepth32::composite()
{
    QPsdParser parser;
    parser.load(m_psd);
    const auto header = parser.fileHeader();
    QCOMPARE(header.depth(), 32);
    QCOMPARE(header.colorMode(), QPsdFileHeader::RGB);
    QCOMPARE(header.width(), 200u);
    QCOMPARE(header.height(), 200u);
    // No layer records: nothing but the merged image carries the picture, so a
    // white merged image is the document, not a placeholder.
    QVERIFY(parser.layerAndMaskInformation().layerInfo().records().isEmpty());

    const QByteArray raw = parser.imageData().imageData();
    QCOMPARE(raw.size(), qsizetype(200 * 200 * 3 * 4));
    for (qsizetype i = 0; i < raw.size(); i += 4) {
        const quint32 bits = qFromBigEndian<quint32>(raw.constData() + i);
        float value;
        std::memcpy(&value, &bits, sizeof value);
        if (value != 1.0f)
            QFAIL(qPrintable(u"raw sample %1 is %2, not 1.0"_s.arg(i / 4).arg(value)));
    }

    const QImage image = QtPsdGui::imageDataToImage(parser.imageData(), header,
                                                    parser.colorModeData(), parser.iccProfile());
    QVERIFY(!image.isNull());
    QCOMPARE(image.size(), QSize(200, 200));
    const QImage argb = image.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < argb.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
        for (int x = 0; x < argb.width(); ++x) {
            if (line[x] != 0xffffffffu)
                QFAIL(qPrintable(u"composite pixel (%1,%2) is #%3, not opaque white"_s
                                     .arg(x).arg(y).arg(line[x], 8, 16, QChar(u'0'))));
        }
    }
}

void tst_QtQuickDepth32::exportMatchesComposite()
{
    QPsdParser parser;
    parser.load(m_psd);
    const QImage truth = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                    parser.colorModeData(), parser.iccProfile())
                             .convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!truth.isNull());

    QTemporaryDir out;
    QVERIFY(out.isValid());
    {
        QPsdGuiLayerTreeItemModel guiModel;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&guiModel);
        model.load(m_psd);
        QCOMPARE(model.size(), truth.size());
        QPsdExporterPlugin::ExportConfig config;
        config.targetSize = model.size();
        auto exporter = QPsdExporterPlugin::plugin("QtQuick");
        QVERIFY(exporter);
        QVERIFY(exporter->exportTo(&model, out.path(), config));
    }
    const QString qmlPath = out.filePath("MainWindow.ui.qml");
    QVERIFY(QFileInfo::exists(qmlPath));

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(qmlPath));
    QCOMPARE(view.status(), QQuickView::Ready);
    view.setColor(Qt::magenta);
    view.resize(truth.size());
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    const QImage grabbed = view.grabWindow().convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!grabbed.isNull());
    QVERIFY2(grabbed.size() == truth.size(),
             qPrintable(u"grabbed %1x%2"_s.arg(grabbed.width()).arg(grabbed.height())));

    // Every pixel shows the composite (opaque white), none the magenta behind it.
    qint64 off = 0;
    QPoint first(-1, -1);
    for (int y = 0; y < truth.height(); ++y) {
        const auto *a = reinterpret_cast<const QRgb *>(truth.constScanLine(y));
        const auto *b = reinterpret_cast<const QRgb *>(grabbed.constScanLine(y));
        for (int x = 0; x < truth.width(); ++x) {
            const bool same = qAbs(qRed(a[x]) - qRed(b[x])) <= 1
                && qAbs(qGreen(a[x]) - qGreen(b[x])) <= 1
                && qAbs(qBlue(a[x]) - qBlue(b[x])) <= 1;
            if (!same) {
                if (off++ == 0)
                    first = QPoint(x, y);
            }
        }
    }
    QVERIFY2(off == 0, qPrintable(u"%1 pixels differ from the Photoshop composite, first at (%2,%3): #%4"_s
                                      .arg(off).arg(first.x()).arg(first.y())
                                      .arg(off ? grabbed.pixel(first) : 0u, 8, 16, QChar(u'0'))));
}

QTEST_MAIN(tst_QtQuickDepth32)

#include "tst_psdexporter_qtquick_depth32.moc"
