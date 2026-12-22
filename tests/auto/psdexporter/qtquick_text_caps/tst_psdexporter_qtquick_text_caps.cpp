// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdCore/QPsdParser>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtQuick/QQuickView>
#include <QtTest/QtTest>

#include <algorithm>

#include "../../shared/textface.h"

using namespace Qt::Literals::StringLiterals;

// All Caps and Small Caps exported to Qt Quick: Photoshop draws All Caps with
// the font's 'cpsp' feature and Small Caps with 'smcp'. Expected values are
// the Photoshop merged composite (Image Data) of the psd-zoo files.
class tst_QtQuickTextCaps : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void allCapsQml();
    void smallCapsQml();
    void allCapsInk();
    void smallCapsInk();

private:
    QString exportPsd(const QString &name, QTemporaryDir &out) const;
    QImage imageData(const QString &name) const;
    void checkInk(const QString &name);
    static QRect inkRect(const QImage &image);

    QString m_zoo;
};

void tst_QtQuickTextCaps::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR "/text");
    if (!QFileInfo::exists(m_zoo + "/all_caps.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

QString tst_QtQuickTextCaps::exportPsd(const QString &name, QTemporaryDir &out) const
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
    if (!exporter->exportTo(&model, to, config))
        return {};
    return to;
}

QImage tst_QtQuickTextCaps::imageData(const QString &name) const
{
    QPsdParser parser;
    parser.load(m_zoo + "/" + name + ".psd");
    const QImage decoded = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                      parser.colorModeData(), parser.iccProfile());
    if (decoded.isNull())
        return {};
    QImage flat(decoded.size(), QImage::Format_ARGB32);
    flat.fill(Qt::white);
    QPainter p(&flat);
    p.drawImage(0, 0, decoded);
    return flat;
}

QRect tst_QtQuickTextCaps::inkRect(const QImage &image)
{
    const QImage img = image.convertToFormat(QImage::Format_ARGB32);
    int left = img.width(), top = img.height(), right = -1, bottom = -1;
    for (int y = 0; y < img.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            const QRgb c = line[x];
            if (255 * 3 - qRed(c) - qGreen(c) - qBlue(c) < 3 * 96)
                continue;
            left = std::min(left, x);
            right = std::max(right, x);
            top = std::min(top, y);
            bottom = std::max(bottom, y);
        }
    }
    if (right < 0)
        return {};
    return QRect(QPoint(left, top), QPoint(right, bottom));
}

void tst_QtQuickTextCaps::allCapsQml()
{
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd(u"all_caps"_s, out);
    QVERIFY(!dir.isEmpty());
    QFile file(dir + "/MainWindow.ui.qml");
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString qml = QString::fromUtf8(file.readAll());
    QVERIFY(qml.contains("font.capitalization: Font.AllUppercase"_L1));
    QVERIFY(qml.contains("font.features: ({ \"cpsp\": 1 })"_L1));
}

void tst_QtQuickTextCaps::smallCapsQml()
{
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd(u"small_caps"_s, out);
    QVERIFY(!dir.isEmpty());
    QFile file(dir + "/MainWindow.ui.qml");
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QString qml = QString::fromUtf8(file.readAll());
    // 'smcp' replaces Qt's synthesised small caps when the font has it; a
    // font without it keeps Font.SmallCaps
    const bool features = qml.contains("font.features: ({ \"smcp\": 1 })"_L1);
    const bool synthetic = qml.contains("font.capitalization: Font.SmallCaps"_L1);
    QVERIFY2(features != synthetic, "exactly one of smcp and Font.SmallCaps is expected");
    if (!features)
        QSKIP("The resolved font has no 'smcp' feature on this host");
}

void tst_QtQuickTextCaps::checkInk(const QString &name)
{
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd(name, out);
    QVERIFY(!dir.isEmpty());
    QPSD_REQUIRE_FACES(TextFace::qmlMismatch(dir, m_zoo + "/" + name + ".psd",
                                             TextFace::measuredFaces(false)));
    const QImage truth = imageData(name);
    QVERIFY(!truth.isNull());

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(dir + "/MainWindow.ui.qml"));
    if (view.status() != QQuickView::Ready)
        QSKIP("QML cannot be loaded in this environment");
    view.setColor(Qt::white);
    view.resize(truth.size());
    view.show();
    if (!QTest::qWaitForWindowExposed(&view))
        QSKIP("The QML window is not exposed in this environment");
    const QImage grabbed = view.grabWindow();
    if (grabbed.isNull())
        QSKIP("Cannot grab the QML window in this environment");
    QImage rendered(truth.size(), QImage::Format_ARGB32);
    rendered.fill(Qt::white);
    QPainter p(&rendered);
    p.drawImage(0, 0, grabbed);
    p.end();

    const QRect want = inkRect(truth);
    const QRect got = inkRect(rendered);
    QVERIFY(!want.isNull());
    QVERIFY(!got.isNull());
    qInfo() << name << "ink width Photoshop" << want.width() << "export" << got.width();
    QVERIFY2(qAbs(got.width() - want.width()) <= 3,
             qPrintable(u"ink width %1, Photoshop %2"_s.arg(got.width()).arg(want.width())));
}

void tst_QtQuickTextCaps::allCapsInk() { checkInk(u"all_caps"_s); }
void tst_QtQuickTextCaps::smallCapsInk() { checkInk(u"small_caps"_s); }

QTEST_MAIN(tst_QtQuickTextCaps)
#include "tst_psdexporter_qtquick_text_caps.moc"
