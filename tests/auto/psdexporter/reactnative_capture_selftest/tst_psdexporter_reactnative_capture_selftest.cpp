// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"

#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Self-test of reactnative_common/reactnativecapture.h on psd-zoo
// fill/solid_color_fill: the capture of the React Native export is
// document-sized and scores above a floor against the Photoshop-merged Image
// Data. QSKIPs without the capture toolchain. QTPSD_REACTNATIVE_REPORT=1
// prints the score instead of asserting it.
class tst_ReactNativeCaptureSelftest : public QObject
{
    Q_OBJECT
private slots:
    void metricIdentity();
    void capture();
};

// The metric needs no toolchain: identical images score 100, a blank
// capture of a coloured image scores well below.
void tst_ReactNativeCaptureSelftest::metricIdentity()
{
    QImage a(8, 8, QImage::Format_RGB32);
    a.fill(QColor(200, 30, 30));
    QCOMPARE(ReactNativeCapture::compareImages(a, a), 100.0);
    QImage blank(8, 8, QImage::Format_ARGB32);
    blank.fill(Qt::transparent);
    QVERIFY(ReactNativeCapture::compareImages(a, blank) < 10.0);
    QCOMPARE(ReactNativeCapture::compareImages(a, QImage(4, 4, QImage::Format_RGB32)), 0.0);
}

void tst_ReactNativeCaptureSelftest::capture()
{
    QString reason;
    if (!ReactNativeCapture::toolchainAvailable(&reason))
        QSKIP(qPrintable(reason));

    const QString file = u"fill/solid_color_fill.psd"_s;
    const QImage imageData = ReactNativeCapture::decodeImageData(QStringLiteral(PSD_ZOO_DIR) + u'/' + file);
    QVERIFY2(!imageData.isNull(), "no Photoshop Image Data in the file");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString error;
    const QImage captured = ReactNativeCapture::exportAndCapture(file, out.path(), &error);
    QVERIFY2(!captured.isNull(), qPrintable(error));
    QCOMPARE(captured.size(), imageData.size());

    const double score = ReactNativeCapture::compareImages(imageData, captured);
    if (ReactNativeCapture::reportOnly()) {
        qInfo("%s: %.2f", qPrintable(file), score);
        return;
    }
    constexpr double floorScore = 98.0; // measured 100.00 minus two points
    QVERIFY2(score >= floorScore, qPrintable(u"%1: %2% < floor %3%"_s.arg(file).arg(score, 0, 'f', 2).arg(floorScore)));
}

QTEST_MAIN(tst_ReactNativeCaptureSelftest)
#include "tst_psdexporter_reactnative_capture_selftest.moc"
