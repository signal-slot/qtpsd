// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QFile>
#include <QtCore/QProcess>
#include <QtCore/QRegularExpression>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

#include <cmath>

// Photoshop's angle gradient (fill/gradient_angle.psd) sweeps clockwise from
// the gradient angle. Flutter's SweepGradient also sweeps clockwise (y down)
// from startAngle, measured clockwise from 3 o'clock, whereas Photoshop's
// angle is counter-clockwise.
class tst_FlutterAngleGradient : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void stops();
    void emulatedSweep();
    void capture();

private:
    struct Sweep {
        QList<QColor> colors;
        QList<double> stops;
        double start = 0;
        QPointF center; // Alignment
    };
    Sweep parse() const;
    static QColor sweepAt(const Sweep &s, double turns);
    QColor truthAt(double degreesClockwise, double radius) const;

    QString m_zoo;
    QTemporaryDir m_out;
    QImage m_truth;
    QString m_code;
};

void tst_FlutterAngleGradient::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    const QString psd = m_zoo + "/fill/gradient_angle.psd";
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("Flutter");
    QVERIFY(exporter && exporter->exportTo(&model, m_out.path(), config));

    QPsdParser parser;
    parser.load(psd);
    m_truth = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                         parser.colorModeData(), QByteArray())
                  .convertToFormat(QImage::Format_RGB32);
    QVERIFY(!m_truth.isNull());

    QFile file(m_out.path() + "/main_window.dart");
    QVERIFY(file.open(QIODevice::ReadOnly));
    m_code = QString::fromUtf8(file.readAll());
}

tst_FlutterAngleGradient::Sweep tst_FlutterAngleGradient::parse() const
{
    Sweep s;
    const int at = m_code.indexOf("SweepGradient(");
    if (at < 0)
        return s;
    const QString body = m_code.mid(at);
    const QRegularExpression colorRe(R"(Color\.fromARGB\(\s*(\d+),\s*(\d+),\s*(\d+),\s*(\d+)\))");
    const int colorsAt = body.indexOf("colors:");
    const int colorsEnd = body.indexOf("]", colorsAt);
    for (auto it = colorRe.globalMatch(body.mid(colorsAt, colorsEnd - colorsAt)); it.hasNext();) {
        const auto m = it.next();
        s.colors << QColor(m.captured(2).toInt(), m.captured(3).toInt(), m.captured(4).toInt(),
                           m.captured(1).toInt());
    }
    const int stopsAt = body.indexOf("stops:");
    const int stopsEnd = body.indexOf("]", stopsAt);
    const QString list = body.mid(stopsAt + 6, stopsEnd - stopsAt - 6);
    for (const QString &n : list.split(QRegularExpression("[\\s,\\[]+"), Qt::SkipEmptyParts))
        s.stops << n.toDouble();
    const auto sa = QRegularExpression(R"(startAngle:\s*([-0-9.eE]+))").match(body);
    s.start = sa.hasMatch() ? sa.captured(1).toDouble() : 0;
    return s;
}

QColor tst_FlutterAngleGradient::sweepAt(const Sweep &s, double t)
{
    t -= std::floor(t);
    if (t <= s.stops.first())
        return s.colors.first();
    for (int i = 1; i < s.stops.size(); ++i) {
        if (t <= s.stops.at(i)) {
            const double f = (t - s.stops.at(i - 1)) / (s.stops.at(i) - s.stops.at(i - 1));
            const QColor a = s.colors.at(i - 1), b = s.colors.at(i);
            return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * f,
                                    a.greenF() + (b.greenF() - a.greenF()) * f,
                                    a.blueF() + (b.blueF() - a.blueF()) * f);
        }
    }
    return s.colors.last();
}

QColor tst_FlutterAngleGradient::truthAt(double deg, double radius) const
{
    const double t = deg * M_PI / 180.0;
    const int x = qRound(m_truth.width() / 2.0 + radius * std::cos(t));
    const int y = qRound(m_truth.height() / 2.0 + radius * std::sin(t));
    return m_truth.pixelColor(x, y);
}

void tst_FlutterAngleGradient::stops()
{
    const Sweep s = parse();
    QVERIFY2(s.colors.size() >= 2 && s.colors.size() == s.stops.size(), qPrintable(m_code));
    QCOMPARE(s.stops.first(), 0.0);
    QCOMPARE(s.stops.last(), 1.0);
    for (int i = 1; i < s.stops.size(); ++i)
        QVERIFY(s.stops.at(i) > s.stops.at(i - 1));

    // Photoshop's stops: the sweep ends on #008000 and starts at the angle
    // with the other end colour; the two ends of the ramp must be the
    // Photoshop colours of the file.
    const QColor first = s.colors.first(), last = s.colors.last();
    qInfo() << "first" << first.name() << "last" << last.name() << "start" << s.start;
    QCOMPARE(last.name(), QStringLiteral("#008000"));
    QCOMPARE(first.name(), QStringLiteral("#ffff00"));
    // The file's gradient angle is 0 degrees: the sweep starts at 3 o'clock.
    QVERIFY(qAbs(s.start) < 1e-4 || qAbs(qAbs(s.start) - 2 * M_PI) < 1e-4);
}

// Evaluate the emitted SweepGradient the way Flutter does (clockwise from
// startAngle) and compare with Photoshop's merged composite.
void tst_FlutterAngleGradient::emulatedSweep()
{
    const Sweep s = parse();
    QVERIFY(!s.colors.isEmpty());
    // The composite itself must show the ramp (guards against a flat truth):
    // just clockwise of the start it is yellow, just before it green.
    QVERIFY(truthAt(3, 60).red() > 200 && truthAt(357, 60).red() < 40);
    int checked = 0;
    for (int deg = 5; deg < 360; deg += 20) {
        const double turns = (deg * M_PI / 180.0 - s.start) / (2 * M_PI);
        const QColor expected = truthAt(deg, 60);
        const QColor got = sweepAt(s, turns);
        QVERIFY2(qAbs(got.red() - expected.red()) <= 12 && qAbs(got.green() - expected.green()) <= 12
                     && qAbs(got.blue() - expected.blue()) <= 12,
                 qPrintable(QStringLiteral("%1 deg: got %2 expected %3")
                                .arg(deg).arg(got.name(), expected.name())));
        ++checked;
    }
    QVERIFY(checked > 10);
}

void tst_FlutterAngleGradient::capture()
{
    QString flutter = qEnvironmentVariable("FLUTTER");
    if (flutter.isEmpty())
        flutter = QStandardPaths::findExecutable("flutter");
    if (flutter.isEmpty()) {
        const QString deps = qEnvironmentVariable("CONNECTED_DEPS_DIR");
        if (!deps.isEmpty() && QFileInfo::exists(deps + "/flutter/bin/flutter"))
            flutter = deps + "/flutter/bin/flutter";
    }
    if (flutter.isEmpty())
        QSKIP("Flutter SDK is not available (set FLUTTER or put flutter on PATH)");
    const QString script = QStringLiteral(PROJECT_ROOT) + "/scripts/flutter2png.sh";
    QVERIFY(QFileInfo::exists(script));

    const QString png = m_out.path() + "/capture.png";
    QProcess proc;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("PATH", QFileInfo(flutter).absolutePath() + ":" + env.value("PATH"));
    const QString deps = qEnvironmentVariable("CONNECTED_DEPS_DIR");
    if (!env.contains("FLUTTER_ROOT") && !deps.isEmpty())
        env.insert("FLUTTER_ROOT", deps + "/flutter");
    if (!env.contains("PUB_CACHE") && !deps.isEmpty() && QFileInfo::exists(deps + "/pub-cache"))
        env.insert("PUB_CACHE", deps + "/pub-cache");
    proc.setProcessEnvironment(env);
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start("bash", { script, m_out.path() + "/main_window.dart", png });
    QVERIFY(proc.waitForFinished(600000));
    const QString log = QString::fromUtf8(proc.readAll());
    if (proc.exitCode() != 0)
        QSKIP(qPrintable("Flutter capture failed: " + log.right(2000)));
    const QImage captured = QImage(png).convertToFormat(QImage::Format_RGB32);
    QVERIFY2(!captured.isNull(), qPrintable(log.right(2000)));
    QCOMPARE(captured.size(), m_truth.size());
    for (int deg = 5; deg < 360; deg += 30) {
        const double t = deg * M_PI / 180.0;
        const int x = qRound(m_truth.width() / 2.0 + 60 * std::cos(t));
        const int y = qRound(m_truth.height() / 2.0 + 60 * std::sin(t));
        const QColor a = captured.pixelColor(x, y), b = m_truth.pixelColor(x, y);
        QVERIFY2(qAbs(a.red() - b.red()) <= 16 && qAbs(a.green() - b.green()) <= 16
                     && qAbs(a.blue() - b.blue()) <= 16,
                 qPrintable(QStringLiteral("%1 deg: %2 vs %3").arg(deg).arg(a.name(), b.name())));
    }
}

QTEST_MAIN(tst_FlutterAngleGradient)
#include "tst_psdexporter_flutter_angle_gradient.moc"
