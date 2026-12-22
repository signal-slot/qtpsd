// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QProcess>
#include <QtCore/QRegularExpression>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Photoshop's Faux Bold thickens the regular face a little; it is not the
// Bold face. The Flutter export of text/faux_bold.psd therefore must not
// ask for FontWeight.w700 / FontVariation.weight(700).
//
// Always: the Dart of faux_bold.psd requests no w700 and the plain text/bold.psd
// (a real Bold face) is unaffected.
//
// With Flutter (QSKIP otherwise): the exports are captured with
// scripts/flutter2png.sh and the ink extent and similarity are compared with
// the Photoshop-merged Image Data. Set QTPSD_FLUTTER_FAUX_BOLD_REPORT=1 to
// print the numbers.
class tst_FlutterFauxBold : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void fauxBoldIsNotW700();
    void realBoldKeepsWeight();
    void fauxBoldInk_data();
    void fauxBoldInk();

private:
    struct Export {
        QString dir;
        QImage truth;
    };
    bool doExport(const QString &name, Export &out);
    static QRect inkBounds(const QImage &image);
    static double similarity(const QImage &a, const QImage &b);
    static QString readFile(const QString &path);

    QTemporaryDir m_out;
};

QString tst_FlutterFauxBold::readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    return QString::fromUtf8(file.readAll().replace("\r\n", "\n"));
}

// Bounding box of the pixels that differ from the top-left background pixel
QRect tst_FlutterFauxBold::inkBounds(const QImage &image)
{
    const QImage img = image.convertToFormat(QImage::Format_ARGB32);
    const QRgb bg = img.pixel(0, 0);
    QRect r;
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const QRgb p = img.pixel(x, y);
            const int d = qAbs(qRed(p) - qRed(bg)) + qAbs(qGreen(p) - qGreen(bg)) + qAbs(qBlue(p) - qBlue(bg));
            if (d > 192)
                r = r.isNull() ? QRect(x, y, 1, 1) : r.united(QRect(x, y, 1, 1));
        }
    }
    return r;
}

// 100 minus the mean absolute channel difference in percent
double tst_FlutterFauxBold::similarity(const QImage &a, const QImage &b)
{
    const QImage x = a.convertToFormat(QImage::Format_RGB32);
    const QImage y = b.convertToFormat(QImage::Format_RGB32);
    qint64 sum = 0;
    for (int j = 0; j < x.height(); ++j) {
        const QRgb *p = reinterpret_cast<const QRgb *>(x.constScanLine(j));
        const QRgb *q = reinterpret_cast<const QRgb *>(y.constScanLine(j));
        for (int i = 0; i < x.width(); ++i)
            sum += qAbs(qRed(p[i]) - qRed(q[i])) + qAbs(qGreen(p[i]) - qGreen(q[i])) + qAbs(qBlue(p[i]) - qBlue(q[i]));
    }
    return 100.0 - 100.0 * double(sum) / (255.0 * 3 * x.width() * x.height());
}

bool tst_FlutterFauxBold::doExport(const QString &name, Export &out)
{
    const QString psd = QStringLiteral(PSD_ZOO_DIR "/text/") + name + u".psd"_s;
    QPsdParser parser;
    parser.load(psd);
    out.truth = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                           parser.colorModeData(), parser.iccProfile());
    if (out.truth.isNull())
        return false;
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    out.dir = m_out.filePath(name);
    return QDir().mkpath(out.dir)
        && QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, out.dir, config);
}

void tst_FlutterFauxBold::initTestCase()
{
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR "/text/faux_bold.psd")))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

void tst_FlutterFauxBold::fauxBoldIsNotW700()
{
    Export e;
    QVERIFY(doExport(u"faux_bold"_s, e));
    const QString dart = readFile(e.dir + "/main_window.dart");
    QVERIFY(dart.contains("TextStyle("));
    QVERIFY2(!dart.contains("FontWeight.w700"), "faux bold must not request the Bold face");
    QVERIFY2(!dart.contains("FontVariation.weight(700)"), "faux bold must not request weight 700");
    // The thickening is a same-colour shadow copy of the glyphs
    QVERIFY2(dart.contains("Shadow("), "faux bold is drawn as a thickened regular face");
}

void tst_FlutterFauxBold::realBoldKeepsWeight()
{
    Export e;
    QVERIFY(doExport(u"bold"_s, e));
    const QString dart = readFile(e.dir + "/main_window.dart");
    QVERIFY2(dart.contains("FontWeight.w700"), "a real Bold face keeps w700");
}

void tst_FlutterFauxBold::fauxBoldInk_data()
{
    QTest::addColumn<QString>("name");
    QTest::newRow("faux_bold") << u"faux_bold"_s;
    QTest::newRow("bold") << u"bold"_s;
}

void tst_FlutterFauxBold::fauxBoldInk()
{
    QFETCH(QString, name);
    QString flutter = QStandardPaths::findExecutable(u"flutter"_s);
    const QString root = qEnvironmentVariable("FLUTTER_ROOT");
    if (flutter.isEmpty() && !root.isEmpty() && QFileInfo::exists(root + "/bin/flutter"))
        flutter = root + "/bin/flutter";
    if (flutter.isEmpty())
        QSKIP("Flutter is not installed (no flutter in PATH or FLUTTER_ROOT)");
    const QString bash = QStandardPaths::findExecutable(u"bash"_s);
    if (bash.isEmpty())
        QSKIP("bash is not available to run scripts/flutter2png.sh");

    Export e;
    QVERIFY(doExport(name, e));
    const QString png = e.dir + "/capture.png";
    QProcess process;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(u"PATH"_s, QFileInfo(flutter).absolutePath() + QDir::listSeparator() + env.value(u"PATH"_s));
    if (!env.contains(u"TMPDIR"_s))
        env.insert(u"TMPDIR"_s, m_out.path());
    process.setProcessEnvironment(env);
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(bash, { QStringLiteral(FLUTTER_CAPTURE_SCRIPT), e.dir + "/main_window.dart", png });
    QVERIFY(process.waitForStarted());
    QVERIFY2(process.waitForFinished(600000), "flutter2png.sh timed out");
    const QByteArray log = process.readAll();
    QVERIFY2(process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0, log.right(4000).constData());

    const QImage captured(png);
    QVERIFY2(!captured.isNull(), "no capture");
    QCOMPARE(captured.size(), e.truth.size());

    const QRect expected = inkBounds(e.truth);
    const QRect actual = inkBounds(captured);
    const double sim = similarity(captured, e.truth);
    if (qEnvironmentVariableIsSet("QTPSD_FLUTTER_FAUX_BOLD_REPORT"))
        qInfo("%s: Photoshop ink %d,%d-%d,%d Flutter ink %d,%d-%d,%d similarity %.2f", qPrintable(name),
              expected.left(), expected.top(), expected.right(), expected.bottom(),
              actual.left(), actual.top(), actual.right(), actual.bottom(), sim);
    QVERIFY(!expected.isNull());
    QVERIFY2(!actual.isNull(), "no ink in the capture");
    // The host's fonts differ from Photoshop's: the right edge of the
    // text may differ by a few percent of the width
    const int tol = qMax(6, expected.width() / 12);
    QVERIFY2(qAbs(actual.right() - expected.right()) <= tol,
             qPrintable(u"right edge %1, Photoshop %2"_s.arg(actual.right()).arg(expected.right())));
    QVERIFY2(sim > 90.0, qPrintable(QString::number(sim)));
}

QTEST_MAIN(tst_FlutterFauxBold)
#include "tst_psdexporter_flutter_faux_bold.moc"
