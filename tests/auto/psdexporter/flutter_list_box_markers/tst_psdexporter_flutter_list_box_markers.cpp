// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

#include "fluttercapture.h"

using namespace Qt::StringLiterals;

// List markers of paragraph-box text in the Flutter export (psd-zoo
// text/list_*_paragraph_box.psd).
//
// structure(): no Flutter SDK needed. Every list item is a Row with the
// marker as live text and the item text beside it, nothing is reported as a
// missing list marker and no image is added for the text.
//
// position(): only with Flutter. The markers of the captured export are
// compared with those of the Photoshop-merged Image Data.
class tst_FlutterListBoxMarkers : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void structure_data();
    void structure();
    void position_data();
    void position();

private:
    // Exports `file`; returns the exported Dart file or an empty string
    QString exportFile(const QString &file, QList<QPsdExporterPlugin::UnsupportedAttribute> *reports = nullptr);

    QString m_zoo;
    QTemporaryDir m_out;
    FlutterCapture::Batch m_batch;
};

static const char *const bulletFile = "text/list_bullet_paragraph_box.psd";
static const char *const numberedFile = "text/list_numbered_paragraph_box.psd";

void tst_FlutterListBoxMarkers::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/"_L1 + QLatin1String(bulletFile)))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

QString tst_FlutterListBoxMarkers::exportFile(const QString &file,
                                              QList<QPsdExporterPlugin::UnsupportedAttribute> *reports)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/"_L1 + file);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const QString dir = m_out.filePath(QString(file).replace(u'/', u'_'));
    QDir().mkpath(dir);
    auto *exporter = QPsdExporterPlugin::plugin("Flutter");
    if (!exporter->exportTo(&model, dir, config))
        return {};
    if (reports)
        *reports = exporter->unsupportedAttributes();
    return dir + "/main_window.dart"_L1;
}

void tst_FlutterListBoxMarkers::structure_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QStringList>("markers"); // as emitted; empty: a drawn bullet

    QTest::newRow("bullet") << QString::fromLatin1(bulletFile) << QStringList { {}, {}, {} };
    QTest::newRow("numbered") << QString::fromLatin1(numberedFile)
                              << QStringList { u"'1.'"_s, u"'2.'"_s, u"'3.'"_s };
}

void tst_FlutterListBoxMarkers::structure()
{
    QFETCH(QString, file);
    QFETCH(QStringList, markers);

    QList<QPsdExporterPlugin::UnsupportedAttribute> reports;
    QFile dartFile(exportFile(file, &reports));
    QVERIFY(dartFile.open(QIODevice::ReadOnly));
    const QString dart = QString::fromUtf8(dartFile.readAll());

    for (const auto &report : reports)
        QCOMPARE_NE(report.attribute, u"list marker"_s);

    // A marker is a Text, or for a bullet Photoshop draws as a shape the
    // same Text.rich the point-text lists use
    static const QRegularExpression rowRe(
        u"Row\\(\\s*crossAxisAlignment: CrossAxisAlignment\\.baseline,\\s*textBaseline: TextBaseline\\.alphabetic,"
        u"\\s*children: \\[\\s*SizedBox\\(\\s*width: [0-9.]+,\\s*child: "
        u"(?:Padding\\(\\s*padding: [^\\n]*\\n\\s*child: Text\\(\\s*('[^']*')|Text\\.rich\\()"_s);
    QStringList found;
    for (auto it = rowRe.globalMatch(dart); it.hasNext();)
        found.append(it.next().captured(1));
    QCOMPARE(found, markers);
    QCOMPARE(dart.count("Expanded("_L1), markers.size());
    // The background is the only image
    QCOMPARE(dart.count("Image."_L1), 1);
}

// The darkness-weighted centre of the ink in the columns [from, to), one per
// run of rows with ink
static QList<QPointF> inkCentres(const QImage &image, int from, int to)
{
    const QImage gray = image.convertToFormat(QImage::Format_Grayscale8);
    QList<QPointF> centres;
    qreal sum = 0, sx = 0, sy = 0;
    for (int y = 0; y <= gray.height(); ++y) {
        bool ink = false;
        if (y < gray.height()) {
            const uchar *line = gray.constScanLine(y);
            for (int x = from; x < to; ++x)
                ink = ink || line[x] < 200;
            if (ink) {
                for (int x = from; x < to; ++x) {
                    const qreal w = 255 - line[x];
                    sum += w;
                    sx += w * (x + 0.5);
                    sy += w * (y + 0.5);
                }
            }
        }
        if (!ink && sum > 0) {
            centres.append(QPointF(sx / sum, sy / sum));
            sum = sx = sy = 0;
        }
    }
    return centres;
}

void tst_FlutterListBoxMarkers::position_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("split"); // between the marker and the text column

    QTest::newRow("bullet") << QString::fromLatin1(bulletFile) << 40;
    QTest::newRow("numbered") << QString::fromLatin1(numberedFile) << 50;
}

void tst_FlutterListBoxMarkers::position()
{
    QFETCH(QString, file);
    QFETCH(int, split);

    if (FlutterCapture::flutterExecutable().isEmpty())
        QSKIP("Flutter SDK is not available (set FLUTTER, CONNECTED_DEPS_DIR or put flutter on PATH)");

    QPsdParser parser;
    parser.load(m_zoo + "/"_L1 + file);
    const QImage truth = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                    parser.colorModeData(), parser.iccProfile())
                             .convertToFormat(QImage::Format_RGB32);
    QVERIFY(!truth.isNull());

    if (!m_batch.isPrepared()) {
        for (const char *f : { bulletFile, numberedFile }) {
            const QString name = QString::fromLatin1(f);
            m_batch.add(name, [this, name] { return exportFile(name); });
        }
        m_batch.prepare(QStringLiteral(PROJECT_ROOT));
    }
    const FlutterCapture::Result c = m_batch.result(file);
    QVERIFY(c.exported);
    if (c.timedOut)
        QFAIL(qPrintable(c.log));
    if (!c.ok)
        QSKIP(qPrintable("Flutter capture failed: " + c.log.right(2000)));
    const QImage captured(c.png);
    QCOMPARE(captured.size(), truth.size());

    // One marker per item. The text lines: the items' first lines are the
    // lines 0, 2 and 4 (the first two items wrap).
    const QList<QPointF> expected = inkCentres(truth, 0, split);
    const QList<QPointF> actual = inkCentres(captured, 0, split);
    const QList<QPointF> expectedText = inkCentres(truth, split, truth.width());
    const QList<QPointF> actualText = inkCentres(captured, split, captured.width());
    QCOMPARE(expected.size(), 3);
    QCOMPARE(actual.size(), 3);
    QCOMPARE(expectedText.size(), 5);
    QCOMPARE(actualText.size(), 5);
    for (int i = 0; i < 3; ++i) {
        const QPointF d = actual.at(i) - expected.at(i);
        // Against its own line, as Photoshop places the marker on the line's
        // baseline; the whole paragraph box sits up to 2.3 px higher in Flutter
        const qreal onLine = (actual.at(i).y() - actualText.at(2 * i).y())
            - (expected.at(i).y() - expectedText.at(2 * i).y());
        const QString at = u"item %1: dx %2, dy %3, dy against its line %4"_s
            .arg(i).arg(d.x()).arg(d.y()).arg(onLine);
        qInfo().noquote() << at;
        QVERIFY2(qAbs(d.x()) <= 0.75, qPrintable(at));
        QVERIFY2(qAbs(d.y()) <= 2.5, qPrintable(at));
        QVERIFY2(qAbs(onLine) <= 1.0, qPrintable(at));
    }
}

QTEST_MAIN(tst_FlutterListBoxMarkers)
#include "tst_psdexporter_flutter_list_box_markers.moc"
