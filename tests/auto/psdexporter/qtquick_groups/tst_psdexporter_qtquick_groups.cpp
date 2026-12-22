// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdSectionDividerSetting>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtQuick/QQuickView>
#include <QtQuick/QSGRendererInterface>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Groups and masks in the QtQuick export, checked against the Photoshop
// merged composite (the Image Data stored in each psd-zoo file).
//
// - group/passthrough.psd: a Multiply layer inside a pass-through group must
//   multiply against the layers below the group, not against an empty
//   background inside the group.
// - mask/multiple_masks.psd: the raster layer mask has its own rect inside
//   the layer and hides everything outside it (default color 0). The mask
//   source handed to MultiEffect must carry that coverage in its alpha
//   channel, which is what MultiEffect masks with.
class tst_QtQuickGroups : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void passThrough();
    void multipleMasks();

private:
    QString exportPsd(const QString &name, QTemporaryDir &out);
    static QString readQml(const QString &dir);
    static QString block(const QString &qml, const QString &id);
    static QHash<QString, QString> properties(const QString &body);
    static QList<std::pair<QString, QString>> children(const QString &body);
    static QImage composeMaskSource(const QString &dir, const QString &body, const QSize &size);
    QImage imageData(const QString &name) const;
    static double similarity(const QImage &a, const QImage &b);
    void compareRender(const QString &dir, const QString &name, double minimum);

    QString m_zoo;
};

void tst_QtQuickGroups::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/group/passthrough.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

QString tst_QtQuickGroups::exportPsd(const QString &name, QTemporaryDir &out)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/" + name + ".psd");

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    const QString to = out.filePath(QString(name).replace('/'_L1, '_'_L1));
    QDir().mkpath(to);
    exporter->exportTo(&model, to, config);
    if (qEnvironmentVariableIsSet("QTPSD_TEST_KEEP")) {
        out.setAutoRemove(false);
        qInfo() << "exported to" << to;
    }
    return to;
}

QString tst_QtQuickGroups::readQml(const QString &dir)
{
    QFile file(dir + "/MainWindow.ui.qml");
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll());
}

// The body of the QML object whose id is \a id (between its braces)
QString tst_QtQuickGroups::block(const QString &qml, const QString &id)
{
    const qsizetype at = qml.indexOf("id: "_L1 + id + '\n'_L1);
    if (at < 0)
        return {};
    const qsizetype open = qml.lastIndexOf('{'_L1, at);
    int depth = 0;
    for (qsizetype i = open; i < qml.size(); ++i) {
        if (qml.at(i) == '{'_L1) {
            ++depth;
        } else if (qml.at(i) == '}'_L1 && --depth == 0) {
            return qml.mid(open + 1, i - open - 1);
        }
    }
    return {};
}

// The "name: value" lines directly inside a QML object body
QHash<QString, QString> tst_QtQuickGroups::properties(const QString &body)
{
    QHash<QString, QString> result;
    int depth = 0;
    const QStringList lines = body.split('\n'_L1);
    for (const QString &line : lines) {
        const QString trimmed = line.trimmed();
        if (depth == 0 && !trimmed.endsWith('{'_L1)) {
            const qsizetype colon = trimmed.indexOf(": "_L1);
            if (colon > 0)
                result.insert(trimmed.left(colon), trimmed.mid(colon + 2));
        }
        depth += line.count('{'_L1) - line.count('}'_L1);
    }
    return result;
}

// The objects directly inside a QML object body, as (type, body)
QList<std::pair<QString, QString>> tst_QtQuickGroups::children(const QString &body)
{
    QList<std::pair<QString, QString>> result;
    int depth = 0;
    qsizetype open = -1;
    for (qsizetype i = 0; i < body.size(); ++i) {
        if (body.at(i) == '{'_L1) {
            if (depth++ == 0)
                open = i;
        } else if (body.at(i) == '}'_L1 && --depth == 0) {
            const qsizetype lineStart = body.lastIndexOf('\n'_L1, open) + 1;
            const QString type = body.mid(lineStart, open - lineStart).trimmed();
            result.append({ type, body.mid(open + 1, i - open - 1) });
        }
    }
    return result;
}

// What the scene graph draws into the mask source's layer, composed with
// QPainter: its Images and Rectangles, painted in order, over transparency.
QImage tst_QtQuickGroups::composeMaskSource(const QString &dir, const QString &body, const QSize &size)
{
    QImage result(size, QImage::Format_ARGB32_Premultiplied);
    result.fill(Qt::transparent);
    QPainter painter(&result);
    const auto unquote = [](QString value) {
        return value.remove('"'_L1);
    };
    const auto paint = [&](const QString &type, const QHash<QString, QString> &p) {
        const QRectF rect(p.value("x"_L1).toDouble(), p.value("y"_L1).toDouble(),
                          p.value("width"_L1).toDouble(), p.value("height"_L1).toDouble());
        if (type == "Image"_L1) {
            const QImage image(dir + '/'_L1 + unquote(p.value("source"_L1)));
            if (image.isNull())
                return false;
            painter.drawImage(rect, image);
        } else if (type == "Rectangle"_L1) {
            painter.fillRect(rect, QColor(unquote(p.value("color"_L1))));
        }
        return true;
    };
    const auto own = properties(body);
    // The mask source may itself be the Image
    if (own.contains("source"_L1)) {
        auto p = own;
        p.remove("x"_L1);
        p.remove("y"_L1);
        if (!paint("Image"_L1, p))
            return {};
    }
    for (const auto &[type, childBody] : children(body)) {
        if (!paint(type, properties(childBody)))
            return {};
    }
    painter.end();
    return result.convertToFormat(QImage::Format_ARGB32);
}

// Photoshop's merged composite, decoded by qtpsd
QImage tst_QtQuickGroups::imageData(const QString &name) const
{
    QPsdParser parser;
    parser.load(m_zoo + "/" + name + ".psd");
    return QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                      parser.colorModeData(), parser.iccProfile());
}

double tst_QtQuickGroups::similarity(const QImage &a, const QImage &b)
{
    const QImage x = a.convertToFormat(QImage::Format_ARGB32);
    const QImage y = b.convertToFormat(QImage::Format_ARGB32);
    if (x.size() != y.size())
        return 0;
    double diff = 0;
    for (int j = 0; j < x.height(); ++j) {
        const QRgb *p = reinterpret_cast<const QRgb *>(x.constScanLine(j));
        const QRgb *q = reinterpret_cast<const QRgb *>(y.constScanLine(j));
        for (int i = 0; i < x.width(); ++i) {
            diff += qAbs(qRed(p[i]) - qRed(q[i])) + qAbs(qGreen(p[i]) - qGreen(q[i]))
                  + qAbs(qBlue(p[i]) - qBlue(q[i]));
        }
    }
    return 1.0 - diff / (3.0 * 255.0 * x.width() * x.height());
}

// Render the exported QML in-process and compare it with the Image Data.
// Blend modes (ShaderEffect) and masks (MultiEffect) need a hardware scene
// graph backend; the software backend drops them, so the render check is
// skipped there and the QML/mask assertions above it carry the test.
void tst_QtQuickGroups::compareRender(const QString &dir, const QString &name, double minimum)
{
    const QImage truth = imageData(name);
    QVERIFY(!truth.isNull());
    if (qEnvironmentVariable("QT_QUICK_BACKEND") == "software"_L1)
        QSKIP("The software scene graph backend cannot render blend modes and masks");
    QQuickView view;
    view.setSource(QUrl::fromLocalFile(dir + "/MainWindow.ui.qml"));
    if (view.status() != QQuickView::Ready)
        QSKIP("QML cannot be loaded in this environment");
    view.setColor(Qt::white);
    view.resize(truth.size());
    view.show();
    if (!QTest::qWaitForWindowExposed(&view))
        QSKIP("The QML window is not exposed in this environment");
    if (!view.rendererInterface()
        || view.rendererInterface()->graphicsApi() == QSGRendererInterface::Software)
        QSKIP("The software scene graph backend cannot render blend modes and masks");
    const QImage grabbed = view.grabWindow();
    if (grabbed.isNull())
        QSKIP("Cannot grab the QML window in this environment");
    QImage rendered(truth.size(), QImage::Format_ARGB32);
    rendered.fill(Qt::white);
    {
        QPainter p(&rendered);
        p.drawImage(0, 0, grabbed);
    }
    QImage flat(truth.size(), QImage::Format_ARGB32);
    flat.fill(Qt::white);
    {
        QPainter p(&flat);
        p.drawImage(0, 0, truth);
    }
    if (qEnvironmentVariableIsSet("QTPSD_TEST_DUMP"))
        rendered.save(qEnvironmentVariable("QTPSD_TEST_DUMP") + "/"_L1
                      + QString(name).replace('/'_L1, '_'_L1) + ".png"_L1);
    const double s = similarity(rendered, flat);
    qInfo() << name << "similarity" << s;
    QVERIFY2(s > minimum, qPrintable(QString::number(s)));
}

void tst_QtQuickGroups::passThrough()
{
    // Photoshop facts: the group is pass-through and holds a Multiply layer
    {
        QPsdGuiLayerTreeItemModel model;
        model.load(m_zoo + "/group/passthrough.psd");
        bool passThroughGroup = false;
        bool multiplyChild = false;
        for (int r = 0; r < model.rowCount(); ++r) {
            const QModelIndex group = model.index(r, 0);
            const auto *item = model.layerItem(group);
            if (!item || item->type() != QPsdAbstractLayerItem::Folder)
                continue;
            // Photoshop keeps the group's blend mode in its section divider
            const auto lsct = item->record().additionalLayerInformation().value("lsct")
                                  .value<QPsdSectionDividerSetting>();
            if (lsct.key() != QPsdBlend::PassThrough)
                continue;
            passThroughGroup = true;
            for (int c = 0; c < model.rowCount(group); ++c) {
                const auto *child = model.layerItem(model.index(c, 0, group));
                if (child && child->record().blendMode() == QPsdBlend::Multiply)
                    multiplyChild = true;
            }
        }
        QVERIFY(passThroughGroup);
        QVERIFY(multiplyChild);
    }

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd("group/passthrough", out);
    const QString qml = readQml(dir);
    QVERIFY(!qml.isEmpty());

    // Every blend gets the layers below it as its background. An empty
    // background makes the shader draw the layer as Normal.
    static const QRegularExpression blendBg("id: (_blend_bg_\\d+)\n");
    int blends = 0;
    for (const auto &match : blendBg.globalMatch(qml)) {
        ++blends;
        const QString body = block(qml, match.captured(1));
        QVERIFY2(body.contains("source:"_L1) || body.contains("color:"_L1),
                 qPrintable(match.captured(1) + " has nothing to blend with"_L1));
    }
    QCOMPARE(blends, 1);

    compareRender(dir, "group/passthrough", 0.95);
}

void tst_QtQuickGroups::multipleMasks()
{
    const QString name = "mask/multiple_masks"_L1;
    const QImage truth = imageData(name).convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!truth.isNull());

    // The masked layer, as decoded by qtpsd
    QPsdGuiLayerTreeItemModel model;
    model.load(m_zoo + "/" + name + ".psd");
    const QPsdAbstractLayerItem *layer = nullptr;
    for (int r = 0; r < model.rowCount(); ++r) {
        const auto *item = model.layerItem(model.index(r, 0));
        if (item && !item->layerMask().isNull())
            layer = item;
    }
    QVERIFY(layer);
    const QRect layerRect = layer->rect();
    // The mask has its own rect, smaller than the layer
    QVERIFY(layerRect.contains(layer->layerMaskRect()));
    QVERIFY(layerRect != layer->layerMaskRect());
    QCOMPARE(layer->layerMaskDefaultColor(), 0);

    QTemporaryDir out;
    QVERIFY(out.isValid());
    const QString dir = exportPsd(name, out);
    const QString qml = readQml(dir);
    QVERIFY(!qml.isEmpty());

    const QString maskBody = block(qml, "_rmask_0"_L1);
    QVERIFY(!maskBody.isEmpty());
    // MultiEffect stretches its mask source over the masked item, which
    // covers the layer rect, and masks with the source's alpha channel
    const QHash<QString, QString> maskProperties = properties(maskBody);
    QCOMPARE(maskProperties.value("width"_L1).toDouble(), double(layerRect.width()));
    QCOMPARE(maskProperties.value("height"_L1).toDouble(), double(layerRect.height()));
    const QImage mask = composeMaskSource(dir, maskBody, layerRect.size());
    QVERIFY(!mask.isNull());

    // Where Photoshop shows the layer's red the mask must be opaque; where
    // it shows the white background the mask must hide the layer.
    int checked = 0;
    int wrong = 0;
    for (int y = 0; y < layerRect.height(); ++y) {
        for (int x = 0; x < layerRect.width(); ++x) {
            const QRgb t = truth.pixel(layerRect.x() + x, layerRect.y() + y);
            const bool red = qRed(t) > 200 && qGreen(t) < 50 && qBlue(t) < 50;
            const bool white = qRed(t) > 200 && qGreen(t) > 200 && qBlue(t) > 200;
            if (!red && !white)
                continue;
            ++checked;
            const int alpha = qAlpha(mask.pixel(x, y));
            if (red ? alpha < 128 : alpha >= 128)
                ++wrong;
        }
    }
    QVERIFY(checked > layerRect.width() * layerRect.height() / 2);
    QVERIFY2(wrong == 0, qPrintable(u"%1 of %2 mask pixels disagree with the Image Data"_s.arg(wrong).arg(checked)));

    compareRender(dir, name, 0.95);
}

QTEST_MAIN(tst_QtQuickGroups)
#include "tst_psdexporter_qtquick_groups.moc"
