// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdFolderLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickView>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Children of an artboard that is not at the document origin must be placed
// relative to the artboard element, not at their document position inside
// it (which shifted them by the artboard's position a second time).
//
// The expected positions are the layer rects qtpsd decodes from the
// Photoshop-authored psd-zoo files, and the render is compared with the
// Photoshop-merged composite (Image Data) of the same file.
class tst_QtQuickArtboard : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void childPositions_data();
    void childPositions();
    void render_data();
    void render();

private:
    struct Expected {
        QString name;
        QRect rect; // in exported canvas coordinates
    };

    QString psdPath(const QString &name) const;
    QString exportPsd(const QString &name, const QPsdExporterPlugin::ExportConfig &config,
                      QTemporaryDir &out, QList<Expected> *expected = nullptr) const;
    static QImage grab(const QString &dir, const QSize &size);
    static double similarity(const QImage &a, const QImage &b);

    QString m_zoo;
};

void tst_QtQuickArtboard::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR "/document");
    if (!QFileInfo::exists(psdPath(u"artboards_two"_s)))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

QString tst_QtQuickArtboard::psdPath(const QString &name) const
{
    return m_zoo + "/"_L1 + name + ".psd"_L1;
}

QString tst_QtQuickArtboard::exportPsd(const QString &name,
                                       const QPsdExporterPlugin::ExportConfig &config,
                                       QTemporaryDir &out, QList<Expected> *expected) const
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psdPath(name));

    // Where each artboard lands in the exported canvas.
    QRect artboardUnion;
    for (int i = 0; i < model.rowCount(); ++i) {
        const auto *item = model.layerItem(model.index(i, 0));
        if (item && item->type() == QPsdAbstractLayerItem::Folder)
            artboardUnion |= static_cast<const QPsdFolderLayerItem *>(item)->artboardRect();
    }

    if (expected) {
        // Every visible shape or image layer inside an artboard must keep the
        // offset it has from its artboard in the Photoshop document.
        std::function<void(const QModelIndex &, const QRect &)> collect =
            [&](const QModelIndex &parent, const QRect &artboard) {
                for (int i = 0; i < model.rowCount(parent); ++i) {
                    const QModelIndex index = model.index(i, 0, parent);
                    const auto *item = model.layerItem(index);
                    if (!item || !item->isVisible())
                        continue;
                    if (item->type() == QPsdAbstractLayerItem::Folder) {
                        collect(index, artboard);
                        continue;
                    }
                    if (item->type() != QPsdAbstractLayerItem::Shape
                        && item->type() != QPsdAbstractLayerItem::Image)
                        continue;
                    if (item->rect().isEmpty())
                        continue;
                    const QPoint artboardPos = config.artboardToOrigin
                        ? QPoint(0, 0)
                        : artboard.topLeft() - artboardUnion.topLeft();
                    expected->append({ item->name(),
                                       item->rect().translated(artboardPos - artboard.topLeft()) });
                }
            };
        for (int i = 0; i < model.rowCount(); ++i) {
            const QModelIndex index = model.index(i, 0);
            const auto *item = model.layerItem(index);
            if (!item || item->type() != QPsdAbstractLayerItem::Folder)
                continue;
            const QRect artboard = static_cast<const QPsdFolderLayerItem *>(item)->artboardRect();
            if (artboard.isValid())
                collect(index, artboard);
        }
    }

    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    const QString to = out.filePath(name);
    QDir().mkpath(to);
    exporter->exportTo(&model, to, config);
    return to;
}

QImage tst_QtQuickArtboard::grab(const QString &dir, const QSize &size)
{
    QQuickView view;
    view.setSource(QUrl::fromLocalFile(dir + "/MainWindow.ui.qml"_L1));
    if (view.status() != QQuickView::Ready)
        return {};
    view.setColor(Qt::white);
    view.resize(size);
    view.show();
    if (!QTest::qWaitForWindowExposed(&view))
        return {};
    const QImage grabbed = view.grabWindow();
    if (grabbed.isNull())
        return {};
    QImage rendered(size, QImage::Format_ARGB32);
    rendered.fill(Qt::white);
    QPainter p(&rendered);
    p.drawImage(0, 0, grabbed);
    return rendered;
}

double tst_QtQuickArtboard::similarity(const QImage &a, const QImage &b)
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

void tst_QtQuickArtboard::childPositions_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<bool>("makeCompact");
    QTest::addColumn<bool>("artboardToOrigin");
    QTest::addColumn<int>("minimumChildren");

    for (const auto &file : { u"artboards_two"_s, u"artboards_grid_four"_s }) {
        const int children = file == "artboards_two"_L1 ? 2 : 4;
        QTest::addRow("%s", qPrintable(file)) << file << false << false << children;
        QTest::addRow("%s-compact", qPrintable(file)) << file << true << false << children;
        QTest::addRow("%s-origin", qPrintable(file)) << file << false << true << children;
    }
}

void tst_QtQuickArtboard::childPositions()
{
    QFETCH(QString, file);
    QFETCH(bool, makeCompact);
    QFETCH(bool, artboardToOrigin);
    QFETCH(int, minimumChildren);

    QPsdExporterPlugin::ExportConfig config;
    config.makeCompact = makeCompact;
    config.artboardToOrigin = artboardToOrigin;
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QList<Expected> expected;
    const QString dir = exportPsd(file, config, out, &expected);
    QVERIFY(expected.size() >= minimumChildren);

    QQuickView view;
    view.setSource(QUrl::fromLocalFile(dir + "/MainWindow.ui.qml"_L1));
    if (view.status() != QQuickView::Ready)
        QSKIP("QML cannot be loaded in this environment");
    QQuickItem *root = view.rootObject() ? qobject_cast<QQuickItem *>(view.rootObject()) : nullptr;
    QVERIFY(root);

    QList<QRectF> placed;
    std::function<void(QQuickItem *)> walk = [&](QQuickItem *item) {
        for (QQuickItem *child : item->childItems()) {
            placed.append(child->mapRectToItem(root, QRectF(0, 0, child->width(), child->height())));
            walk(child);
        }
    };
    walk(root);

    // Each emitted item accounts for one layer only: with artboardToOrigin
    // the artboards are stacked, and children of different artboards may
    // share the same expected rect.
    for (const auto &e : std::as_const(expected)) {
        bool found = false;
        for (qsizetype i = 0; i < placed.size(); ++i) {
            const QRectF &r = placed.at(i);
            if (qAbs(r.x() - e.rect.x()) <= 1 && qAbs(r.y() - e.rect.y()) <= 1
                && qAbs(r.width() - e.rect.width()) <= 1 && qAbs(r.height() - e.rect.height()) <= 1) {
                placed.removeAt(i);
                found = true;
                break;
            }
        }
        QVERIFY2(found, qPrintable(u"%1: no item at %2,%3 %4x%5"_s.arg(e.name)
                                       .arg(e.rect.x()).arg(e.rect.y())
                                       .arg(e.rect.width()).arg(e.rect.height())));
    }
}

void tst_QtQuickArtboard::render_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("minimum");

    QTest::newRow("artboards_two") << u"artboards_two"_s << 0.99;
    QTest::newRow("artboards_grid_four") << u"artboards_grid_four"_s << 0.99;
}

void tst_QtQuickArtboard::render()
{
    QFETCH(QString, file);
    QFETCH(double, minimum);

    QPsdParser parser;
    parser.load(psdPath(file));
    const QImage truth = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                    parser.colorModeData(), parser.iccProfile());
    QVERIFY(!truth.isNull());

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QPsdExporterPlugin::ExportConfig config;
    const QString dir = exportPsd(file, config, out);

    const QImage rendered = grab(dir, truth.size());
    if (rendered.isNull())
        QSKIP("Cannot render the exported QML in this environment");
    QImage flat(truth.size(), QImage::Format_ARGB32);
    flat.fill(Qt::white);
    {
        QPainter p(&flat);
        p.drawImage(0, 0, truth);
    }
    if (qEnvironmentVariableIsSet("QTPSD_TEST_DUMP"))
        rendered.save(qEnvironmentVariable("QTPSD_TEST_DUMP") + "/"_L1 + file + ".png"_L1);
    const double s = similarity(rendered, flat);
    qInfo() << file << "similarity" << s;
    QVERIFY2(s > minimum, qPrintable(QString::number(s)));
}

QTEST_MAIN(tst_QtQuickArtboard)
#include "tst_psdexporter_qtquick_artboard.moc"
