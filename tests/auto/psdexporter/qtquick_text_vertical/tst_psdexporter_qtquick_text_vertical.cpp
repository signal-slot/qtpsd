// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdCore/QPsdParser>

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickView>
#include <QtTest/QtTest>

#include <algorithm>
#include <cmath>
#include <functional>

#include "../../shared/textface.h"

using namespace Qt::Literals::StringLiterals;

// Vertical text exported to Qt Quick. Expected values are facts decoded by
// qtpsd from the Photoshop-authored psd-zoo file (the orientation) and Photoshop's merged composite (Image Data)
// stored in the same files.
class tst_QtQuickTextVertical : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void verticalQml();
    void verticalRender();

private:
    QString exportPsd(const QString &name, QTemporaryDir &out) const;
    QImage imageData(const QString &name) const;
    static QString readQml(const QString &dir);
    static QImage render(const QString &dir, const QSize &size, QString *skipReason);
    static QRect inkRect(const QImage &image);
    static QList<double> numbers(const QString &qml, const QString &property);

    QString m_zoo;
};

void tst_QtQuickTextVertical::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR "/text");
    if (!QFileInfo::exists(m_zoo + "/vertical.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

QString tst_QtQuickTextVertical::exportPsd(const QString &name, QTemporaryDir &out) const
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

// Photoshop's merged composite (the Image Data) of a psd-zoo file, over white
QImage tst_QtQuickTextVertical::imageData(const QString &name) const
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

QString tst_QtQuickTextVertical::readQml(const QString &dir)
{
    QFile file(dir + "/MainWindow.ui.qml");
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll());
}

// Render the exported QML in process over white at `size`. Null (with
// `skipReason` set) when this environment cannot load or grab QML.
QImage tst_QtQuickTextVertical::render(const QString &dir, const QSize &size, QString *skipReason)
{
    QQuickView view;
    view.setSource(QUrl::fromLocalFile(dir + "/MainWindow.ui.qml"));
    if (view.status() != QQuickView::Ready) {
        *skipReason = u"QML cannot be loaded in this environment"_s;
        return {};
    }
    view.setColor(Qt::white);
    view.resize(size);
    view.show();
    if (!QTest::qWaitForWindowExposed(&view)) {
        *skipReason = u"The QML window is not exposed in this environment"_s;
        return {};
    }
    const QImage grabbed = view.grabWindow();
    if (grabbed.isNull()) {
        *skipReason = u"Cannot grab the QML window in this environment"_s;
        return {};
    }
    QImage rendered(size, QImage::Format_ARGB32);
    rendered.fill(Qt::white);
    QPainter p(&rendered);
    p.drawImage(0, 0, grabbed);
    return rendered;
}

// Bounding box of the ink (pixels clearly darker than the white background)
QRect tst_QtQuickTextVertical::inkRect(const QImage &image)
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

// Values of every `property: <number>` line of the QML
QList<double> tst_QtQuickTextVertical::numbers(const QString &qml, const QString &property)
{
    QList<double> ret;
    const QRegularExpression re(u"^\\s*%1:\\s*(-?[0-9.eE+-]+)\\s*$"_s.arg(QRegularExpression::escape(property)),
                                QRegularExpression::MultilineOption);
    auto it = re.globalMatch(qml);
    while (it.hasNext())
        ret.append(it.next().captured(1).toDouble());
    return ret;
}

static const QPsdTextLayerItem *firstText(const QPsdGuiLayerTreeItemModel &model, const QModelIndex &parent = {})
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        if (const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(index)))
            return text;
        if (const auto *text = firstText(model, index))
            return text;
    }
    return nullptr;
}

// text/vertical.psd: the Text is turned 90 degrees clockwise
void tst_QtQuickTextVertical::verticalQml()
{
    QPsdGuiLayerTreeItemModel model;
    model.load(m_zoo + "/vertical.psd");
    const QPsdTextLayerItem *text = firstText(model);
    QVERIFY(text);
    QCOMPARE(text->orientation(), Qt::Vertical);

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd(u"vertical"_s, out);
    QVERIFY(!dir.isEmpty());
    const QString qml = readQml(dir);
    QVERIFY(!qml.isEmpty());
    const QList<double> rotations = numbers(qml, u"rotation"_s);
    QCOMPARE(rotations.size(), 1);
    QVERIFY2(qAbs(rotations.first() - 90.0) < 0.01, qPrintable(QString::number(rotations.first())));
    QVERIFY(qml.contains("transformOrigin: Item.TopLeft"_L1));
}

// The vertical text is taller than wide and lands where Photoshop drew it
void tst_QtQuickTextVertical::verticalRender()
{
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd(u"vertical"_s, out);
    QVERIFY(!dir.isEmpty());
    // The ink tolerances were measured with the faces of
    // TextFace::measuredFaces
    QPSD_REQUIRE_FACES(TextFace::qmlMismatch(dir, m_zoo + "/vertical.psd"_L1,
                                             TextFace::measuredFaces(false)));
    const QImage truth = imageData(u"vertical"_s);
    QVERIFY(!truth.isNull());
    QString skipReason;
    const QImage rendered = render(dir, truth.size(), &skipReason);
    if (rendered.isNull())
        QSKIP(qPrintable(skipReason));

    const QRect expected = inkRect(truth);
    const QRect actual = inkRect(rendered);
    qInfo() << "vertical ink: Photoshop" << expected << "QtQuick" << actual;
    QVERIFY(expected.isValid());
    QVERIFY(actual.isValid());
    QVERIFY2(actual.height() > actual.width(), qPrintable(u"ink %1x%2"_s.arg(actual.width()).arg(actual.height())));
    QVERIFY2(qAbs(actual.left() - expected.left()) <= 3 && qAbs(actual.right() - expected.right()) <= 3
                 && qAbs(actual.top() - expected.top()) <= 3 && qAbs(actual.bottom() - expected.bottom()) <= 3,
             qPrintable(u"ink box off"_s));
}

QTEST_MAIN(tst_QtQuickTextVertical)
#include "tst_psdexporter_qtquick_text_vertical.moc"
