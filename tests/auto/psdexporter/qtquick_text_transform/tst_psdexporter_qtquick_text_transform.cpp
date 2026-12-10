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

// Rotated and tracked point text exported to Qt Quick. Expected values are
// facts decoded by qtpsd from the Photoshop-authored psd-zoo files (the text
// transform, the tracking) and Photoshop's merged composite (Image Data)
// stored in the same files.
class tst_QtQuickTextTransform : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void rotatedQml();
    void rotatedRender();
    void rotatedBaselineOrigin();
    void trackingQml();
    void trackingRender();
    void letterSpacingOnlyFromTracking_data();
    void letterSpacingOnlyFromTracking();

private:
    QString exportPsd(const QString &name, QTemporaryDir &out) const;
    QImage imageData(const QString &name) const;
    static QString readQml(const QString &dir);
    static QImage render(const QString &dir, const QSize &size, QString *skipReason);
    static QRect inkRect(const QImage &image);
    static QList<double> numbers(const QString &qml, const QString &property);
    static QList<QPsdTextLayerItem::Run> textRuns(const QString &path);

    QString m_zoo;
};

void tst_QtQuickTextTransform::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR "/text");
    if (!QFileInfo::exists(m_zoo + "/rotated.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

QString tst_QtQuickTextTransform::exportPsd(const QString &name, QTemporaryDir &out) const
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
QImage tst_QtQuickTextTransform::imageData(const QString &name) const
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

QString tst_QtQuickTextTransform::readQml(const QString &dir)
{
    QFile file(dir + "/MainWindow.ui.qml");
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll());
}

// Render the exported QML in process over white at `size`. Null (with
// `skipReason` set) when this environment cannot load or grab QML.
QImage tst_QtQuickTextTransform::render(const QString &dir, const QSize &size, QString *skipReason)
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
QRect tst_QtQuickTextTransform::inkRect(const QImage &image)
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
QList<double> tst_QtQuickTextTransform::numbers(const QString &qml, const QString &property)
{
    QList<double> ret;
    const QRegularExpression re(u"^\\s*%1:\\s*(-?[0-9.eE+-]+)\\s*$"_s.arg(QRegularExpression::escape(property)),
                                QRegularExpression::MultilineOption);
    auto it = re.globalMatch(qml);
    while (it.hasNext())
        ret.append(it.next().captured(1).toDouble());
    return ret;
}

// The runs of every text layer of a file, as qtpsd decodes them
QList<QPsdTextLayerItem::Run> tst_QtQuickTextTransform::textRuns(const QString &path)
{
    QPsdGuiLayerTreeItemModel model;
    model.load(path);
    QList<QPsdTextLayerItem::Run> ret;
    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int row = 0; row < model.rowCount(parent); ++row) {
            const QModelIndex index = model.index(row, 0, parent);
            if (const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(index)))
                ret.append(text->runs());
            walk(index);
        }
    };
    walk({});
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

// text/rotated.psd: point text rotated by 45 degrees. The Text carries the
// rotation about its top left corner, not a smaller unrotated text in the
// rotated layer box.
void tst_QtQuickTextTransform::rotatedQml()
{
    QPsdGuiLayerTreeItemModel model;
    model.load(m_zoo + "/rotated.psd");
    const QPsdTextLayerItem *text = firstText(model);
    QVERIFY(text);
    const qreal angle = text->rotationAngle();
    QVERIFY2(qAbs(angle - 45.0) < 0.5, qPrintable(QString::number(angle)));

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd(u"rotated"_s, out);
    QVERIFY(!dir.isEmpty());
    const QString qml = readQml(dir);
    QVERIFY(!qml.isEmpty());
    const QList<double> rotations = numbers(qml, u"rotation"_s);
    QCOMPARE(rotations.size(), 1);
    QVERIFY2(qAbs(rotations.first() - angle) < 0.01, qPrintable(QString::number(rotations.first())));
    QVERIFY(qml.contains("transformOrigin: Item.TopLeft"_L1));
    // The glyphs are drawn at the rotation-free size of the text
    const QList<double> sizes = numbers(qml, u"font.pixelSize"_s);
    QCOMPARE(sizes.size(), 1);
    QCOMPARE(sizes.first(), std::round(text->runs().first().font.pointSizeF()));
}

// The rotated text lands where Photoshop drew it, at Photoshop's size
void tst_QtQuickTextTransform::rotatedRender()
{
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd(u"rotated"_s, out);
    QVERIFY(!dir.isEmpty());
    // The ink tolerances were measured with the faces of
    // TextFace::measuredFaces
    QPSD_REQUIRE_FACES(TextFace::qmlMismatch(dir, m_zoo + "/rotated.psd"_L1,
                                             TextFace::measuredFaces(false)));
    const QImage truth = imageData(u"rotated"_s);
    QVERIFY(!truth.isNull());
    QString skipReason;
    const QImage rendered = render(dir, truth.size(), &skipReason);
    if (rendered.isNull())
        QSKIP(qPrintable(skipReason));

    const QRect expected = inkRect(truth);
    const QRect actual = inkRect(rendered);
    qInfo() << "rotated ink: Photoshop" << expected << "QtQuick" << actual;
    QVERIFY(expected.isValid());
    QVERIFY(actual.isValid());
    const QPointF d = QRectF(actual).center() - QRectF(expected).center();
    QVERIFY2(qAbs(d.x()) <= 4 && qAbs(d.y()) <= 4,
             qPrintable(u"ink centre off by (%1, %2)"_s.arg(d.x()).arg(d.y())));
    // A 45 degree line of text: its ink box is as large as Photoshop's
    QVERIFY2(qAbs(actual.width() - expected.width()) <= 0.1 * expected.width(),
             qPrintable(u"ink width %1 vs %2"_s.arg(actual.width()).arg(expected.width())));
    QVERIFY2(qAbs(actual.height() - expected.height()) <= 0.1 * expected.height(),
             qPrintable(u"ink height %1 vs %2"_s.arg(actual.height()).arg(expected.height())));
}

// The start of the rotated baseline lies on the text origin decoded from
// the file, to a fraction of a pixel (not rounded to the whole pixel the
// Text is placed at)
void tst_QtQuickTextTransform::rotatedBaselineOrigin()
{
    QPsdGuiLayerTreeItemModel model;
    model.load(m_zoo + "/rotated.psd");
    const QPsdTextLayerItem *text = firstText(model);
    QVERIFY(text);
    QCOMPARE(text->runs().first().alignment & Qt::AlignHorizontal_Mask, Qt::AlignLeft);
    const QPointF origin = text->textOrigin();

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd(u"rotated"_s, out);
    QVERIFY(!dir.isEmpty());
    QQuickView view;
    view.setSource(QUrl::fromLocalFile(dir + "/MainWindow.ui.qml"));
    if (view.status() != QQuickView::Ready)
        QSKIP("QML cannot be loaded in this environment");
    QVERIFY(view.rootObject());
    QQuickItem *textItem = nullptr;
    for (QQuickItem *item : view.rootObject()->findChildren<QQuickItem *>()) {
        if (item->property("text").toString() == "Rotated"_L1)
            textItem = item;
    }
    QVERIFY(textItem);
    // The exporter takes the ascent rounded up to whole pixels, as hinted
    // font engines (FreeType with fontconfig) report it; an unhinted engine
    // puts the baseline up to a pixel higher in the Text
    const qreal ascent = textItem->baselineOffset();
    const QPointF baselineStart = textItem->mapToScene(QPointF(0, std::ceil(ascent - 1.0 / 64)));
    qInfo() << "rotated baseline start" << baselineStart << "text origin" << origin
            << "ascent" << ascent;
    QVERIFY2(QLineF(baselineStart, origin).length() < 0.05,
             qPrintable(u"(%1, %2)"_s.arg(baselineStart.x()).arg(baselineStart.y())));
}

// text/tracking.psd: Photoshop's tracking, decoded as absolute letter
// spacing (tracking / 1000 x font size), is the letter spacing of the Text
void tst_QtQuickTextTransform::trackingQml()
{
    const QList<QPsdTextLayerItem::Run> runs = textRuns(m_zoo + "/tracking.psd");
    QVERIFY(!runs.isEmpty());
    for (const auto &run : runs) {
        QCOMPARE(run.font.letterSpacingType(), QFont::AbsoluteSpacing);
        // QFont keeps the spacing in 1/64 pixels
        QVERIFY2(qAbs(run.font.letterSpacing() - 7.2) <= 1.0 / 64, qPrintable(QString::number(run.font.letterSpacing())));
    }

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd(u"tracking"_s, out);
    QVERIFY(!dir.isEmpty());
    const QString qml = readQml(dir);
    QVERIFY(!qml.isEmpty());
    const QList<double> spacings = numbers(qml, u"font.letterSpacing"_s);
    QVERIFY(!spacings.isEmpty());
    QCOMPARE(spacings.size(), numbers(qml, u"font.pixelSize"_s).size());
    for (double spacing : spacings)
        QVERIFY2(qAbs(spacing - 7.2) < 0.01, qPrintable(QString::number(spacing)));
}

// The tracked text is as wide as Photoshop drew it
void tst_QtQuickTextTransform::trackingRender()
{
    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd(u"tracking"_s, out);
    QVERIFY(!dir.isEmpty());
    // The ink tolerances were measured with the faces of
    // TextFace::measuredFaces
    QPSD_REQUIRE_FACES(TextFace::qmlMismatch(dir, m_zoo + "/tracking.psd"_L1,
                                             TextFace::measuredFaces(false)));
    const QImage truth = imageData(u"tracking"_s);
    QVERIFY(!truth.isNull());
    QString skipReason;
    const QImage rendered = render(dir, truth.size(), &skipReason);
    if (rendered.isNull())
        QSKIP(qPrintable(skipReason));

    const QRect expected = inkRect(truth);
    const QRect actual = inkRect(rendered);
    qInfo() << "tracking ink: Photoshop" << expected << "QtQuick" << actual;
    QVERIFY(expected.isValid());
    QVERIFY(actual.isValid());
    QVERIFY2(qAbs(actual.width() - expected.width()) <= 0.05 * expected.width(),
             qPrintable(u"ink width %1 vs %2"_s.arg(actual.width()).arg(expected.width())));
    QVERIFY2(qAbs(actual.left() - expected.left()) <= 4,
             qPrintable(u"ink left %1 vs %2"_s.arg(actual.left()).arg(expected.left())));
}

void tst_QtQuickTextTransform::letterSpacingOnlyFromTracking_data()
{
    QTest::addColumn<QString>("name");
    QDirIterator it(m_zoo, { u"*.psd"_s }, QDir::Files);
    QStringList names;
    while (it.hasNext())
        names.append(QFileInfo(it.next()).completeBaseName());
    names.sort();
    for (const QString &name : std::as_const(names))
        QTest::newRow(qPrintable(name)) << name;
}

// Every text file of psd-zoo: a font.letterSpacing is emitted only for runs
// with tracking (or faux bold, which widens the advance), and the tracking
// of each run reaches the QML. No percentage spacing turns into pixels.
void tst_QtQuickTextTransform::letterSpacingOnlyFromTracking()
{
    QFETCH(QString, name);
    const QList<QPsdTextLayerItem::Run> runs = textRuns(m_zoo + "/" + name + ".psd");
    bool fauxBold = false;
    QList<double> trackings;
    for (const auto &run : runs) {
        fauxBold = fauxBold || run.fauxBold;
        if (run.font.letterSpacingType() == QFont::AbsoluteSpacing && qAbs(run.font.letterSpacing()) > 0.01
            && !run.text.trimmed().isEmpty())
            trackings.append(run.font.letterSpacing());
    }

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd(name, out);
    QVERIFY(!dir.isEmpty());
    const QString qml = readQml(dir);
    QVERIFY(!qml.isEmpty());
    const QList<double> spacings = numbers(qml, u"font.letterSpacing"_s);
    // Texts with faux bold add the stroke advance; tracked runs drawn at a
    // vertically scaled size scale their tracking with it
    if (fauxBold || std::any_of(runs.cbegin(), runs.cend(), [](const auto &run) {
            return run.verticalScale > 0 && !qFuzzyCompare(run.verticalScale, 1.0);
        })) {
        return;
    }
    if (trackings.isEmpty()) {
        QVERIFY2(spacings.isEmpty(), qPrintable(QString::number(spacings.value(0))));
        return;
    }
    // Texts drawn from the layer raster (warped text, emoji) have no Text
    if (qml.contains("Text {"_L1)) {
        for (double tracking : std::as_const(trackings)) {
            QVERIFY2(std::any_of(spacings.cbegin(), spacings.cend(), [tracking](double s) {
                         return qAbs(s - tracking) <= 1.0 / 64;
                     }),
                     qPrintable(u"tracking %1 not exported"_s.arg(tracking)));
        }
    }
}

QTEST_MAIN(tst_QtQuickTextTransform)
#include "tst_psdexporter_qtquick_text_transform.moc"
