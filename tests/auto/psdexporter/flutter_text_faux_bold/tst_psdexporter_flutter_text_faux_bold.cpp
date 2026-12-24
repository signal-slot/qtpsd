// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Flutter faux bold stem width. Photoshop's Faux Bold grows the stems by
// about 0.017 of the font size (fitted to the Image Data of the
// Photoshop-authored text/faux_bold.psd); the export draws it as same-colour
// shadow copies of the glyphs offset by half of that.
//
// Always: the exported shadow offsets are 0.017 * the font size decoded by qtpsd / 2.
// With Flutter (QSKIP otherwise): the capture's similarity to the Photoshop
// Image Data does not fall below a floor.

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QProcess>
#include <QtCore/QRegularExpression>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

static constexpr qreal expectedRatio = 0.017;

class tst_FlutterTextFauxBold : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void shadowOffsets();
    void similarityFloor();

private:
    bool doExport(const QPsdTextLayerItem **text);
    QTemporaryDir m_out;
    QString m_dir;
    QImage m_truth;
    std::unique_ptr<QPsdGuiLayerTreeItemModel> m_gui;
    std::unique_ptr<QPsdExporterTreeItemModel> m_model;
};

void tst_FlutterTextFauxBold::initTestCase()
{
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR "/text/faux_bold.psd")))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

bool tst_FlutterTextFauxBold::doExport(const QPsdTextLayerItem **text)
{
    const QString psd = QStringLiteral(PSD_ZOO_DIR "/text/faux_bold.psd");
    QPsdParser parser;
    parser.load(psd);
    m_truth = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                         parser.colorModeData(), parser.iccProfile());
    m_gui = std::make_unique<QPsdGuiLayerTreeItemModel>();
    m_model = std::make_unique<QPsdExporterTreeItemModel>();
    m_model->setSourceModel(m_gui.get());
    m_model->load(psd);
    *text = nullptr;
    std::function<void(const QModelIndex &)> visit = [&](const QModelIndex &parent) {
        for (int i = 0; i < m_model->rowCount(parent); ++i) {
            const auto idx = m_model->index(i, 0, parent);
            if (const auto *t = dynamic_cast<const QPsdTextLayerItem *>(m_model->layerItem(idx)))
                *text = t;
            visit(idx);
        }
    };
    visit({});
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = m_model->size();
    m_dir = m_out.filePath(u"faux_bold"_s);
    return QDir().mkpath(m_dir)
        && QPsdExporterPlugin::plugin("Flutter")->exportTo(m_model.get(), m_dir, config);
}

void tst_FlutterTextFauxBold::shadowOffsets()
{
    const QPsdTextLayerItem *text = nullptr;
    QVERIFY(doExport(&text));
    QVERIFY(text);
    const auto runs = text->runs();
    QVERIFY(!runs.isEmpty());
    QVERIFY(runs.first().fauxBold);
    const qreal fontSize = runs.first().font.pointSizeF();
    QCOMPARE(fontSize, 30.0);

    QFile f(m_dir + "/main_window.dart");
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QString dart = QString::fromUtf8(f.readAll());
    QVERIFY2(dart.contains(u"fontSize: %1,"_s.arg(fontSize)), qPrintable(dart));

    static const QRegularExpression re(u"offset: Offset\\((-?[0-9.e+-]+), (-?[0-9.e+-]+)\\)"_s);
    const qreal d = fontSize * expectedRatio / 2;
    int count = 0;
    qreal maxOffset = 0;
    for (auto it = re.globalMatch(dart); it.hasNext();) {
        const auto m = it.next();
        const qreal x = m.captured(1).toDouble(), y = m.captured(2).toDouble();
        // Each copy is shifted by 0 or +-d on each axis
        for (const qreal v : { x, y })
            QVERIFY2(qFuzzyIsNull(v) || qAbs(qAbs(v) - d) < 1e-3, qPrintable(m.captured(0)));
        maxOffset = qMax(maxOffset, qMax(qAbs(x), qAbs(y)));
        ++count;
    }
    QCOMPARE(count, 8);
    // Stem growth = two copies apart = 2 * d = ratio * font size
    QVERIFY2(qAbs(2 * maxOffset - expectedRatio * fontSize) < 2e-3, qPrintable(QString::number(maxOffset)));
}

void tst_FlutterTextFauxBold::similarityFloor()
{
    QString flutter = QStandardPaths::findExecutable(u"flutter"_s);
    const QString root = qEnvironmentVariable("FLUTTER_ROOT");
    if (flutter.isEmpty() && !root.isEmpty() && QFileInfo::exists(root + "/bin/flutter"))
        flutter = root + "/bin/flutter";
    if (flutter.isEmpty())
        QSKIP("Flutter is not installed (no flutter in PATH or FLUTTER_ROOT)");
    const QString bash = QStandardPaths::findExecutable(u"bash"_s);
    if (bash.isEmpty())
        QSKIP("bash is not available to run scripts/flutter2png.sh");

    const QPsdTextLayerItem *text = nullptr;
    QVERIFY(doExport(&text));
    QVERIFY(!m_truth.isNull());
    const QString png = m_dir + "/capture.png";
    QProcess process;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(u"PATH"_s, QFileInfo(flutter).absolutePath() + QDir::listSeparator() + env.value(u"PATH"_s));
    if (!env.contains(u"TMPDIR"_s))
        env.insert(u"TMPDIR"_s, m_out.path());
    process.setProcessEnvironment(env);
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(bash, { QStringLiteral(FLUTTER_CAPTURE_SCRIPT), m_dir + "/main_window.dart", png });
    QVERIFY(process.waitForStarted());
    QVERIFY2(process.waitForFinished(600000), "flutter2png.sh timed out");
    const QByteArray log = process.readAll();
    QVERIFY2(process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0, log.right(4000).constData());

    const QImage x = QImage(png).convertToFormat(QImage::Format_RGB32);
    const QImage y = m_truth.convertToFormat(QImage::Format_RGB32);
    QVERIFY(!x.isNull());
    QCOMPARE(x.size(), y.size());
    qint64 sum = 0;
    for (int j = 0; j < x.height(); ++j) {
        const QRgb *p = reinterpret_cast<const QRgb *>(x.constScanLine(j));
        const QRgb *q = reinterpret_cast<const QRgb *>(y.constScanLine(j));
        for (int i = 0; i < x.width(); ++i)
            sum += qAbs(qRed(p[i]) - qRed(q[i])) + qAbs(qGreen(p[i]) - qGreen(q[i])) + qAbs(qBlue(p[i]) - qBlue(q[i]));
    }
    const double sim = 100.0 - 100.0 * double(sum) / (255.0 * 3 * x.width() * x.height());
    if (qEnvironmentVariableIsSet("QTPSD_FLUTTER_FAUX_BOLD_REPORT"))
        qInfo("faux_bold similarity %.2f", sim);
    QVERIFY2(sim > 97.8, qPrintable(QString::number(sim)));
}

QTEST_MAIN(tst_FlutterTextFauxBold)
#include "tst_psdexporter_flutter_text_faux_bold.moc"
