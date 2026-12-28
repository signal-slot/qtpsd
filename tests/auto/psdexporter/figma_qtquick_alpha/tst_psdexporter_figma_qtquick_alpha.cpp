// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdImporter/QPsdImporterPlugin>

using namespace Qt::StringLiterals;

// Exports a synthetic Figma document (written inline, no customer data) with
// the QtQuick exporter and checks that translucent fill and stroke colours
// keep their alpha channel (QML #AARRGGBB). 0.5 paint opacity of a colour
// with alpha 1 is 0x80 (127.5 rounded).
class tst_PsdExporterFigmaQtQuickAlpha : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void rectangle();
    void rounded();
    void border();
    void frame();
    void opaqueStaysOpaque();

private:
    static QJsonObject box(qreal x, qreal y, qreal w, qreal h)
    {
        return { { u"x"_s, x }, { u"y"_s, y }, { u"width"_s, w }, { u"height"_s, h } };
    }
    static QJsonObject solid(qreal r, qreal g, qreal b, qreal opacity)
    {
        return { { u"blendMode"_s, u"NORMAL"_s }, { u"type"_s, u"SOLID"_s }, { u"opacity"_s, opacity },
                 { u"color"_s, QJsonObject{ { u"r"_s, r }, { u"g"_s, g }, { u"b"_s, b }, { u"a"_s, 1 } } } };
    }
    static QJsonObject node(const QString &id, const QString &name, const QString &type,
                            qreal x, qreal y, qreal w, qreal h, const QJsonArray &fills)
    {
        return { { u"id"_s, id }, { u"name"_s, name }, { u"type"_s, type }, { u"visible"_s, true },
                 { u"absoluteBoundingBox"_s, box(x, y, w, h) },
                 { u"absoluteRenderBounds"_s, box(x, y, w, h) },
                 { u"size"_s, QJsonObject{ { u"x"_s, w }, { u"y"_s, h } } },
                 { u"relativeTransform"_s, QJsonArray{ QJsonArray{ 1, 0, x }, QJsonArray{ 0, 1, y } } },
                 { u"fills"_s, fills }, { u"strokes"_s, QJsonArray() }, { u"strokeWeight"_s, 1 },
                 { u"strokeAlign"_s, u"INSIDE"_s }, { u"blendMode"_s, u"PASS_THROUGH"_s },
                 { u"effects"_s, QJsonArray() } };
    }

    QTemporaryDir m_dir;
    QPsdExporterTreeItemModel m_model;
    QString m_qml;
};

void tst_PsdExporterFigmaQtQuickAlpha::initTestCase()
{
    QVERIFY(m_dir.isValid());
    QVERIFY(QPsdImporterPlugin::plugin("figma"));
    QVERIFY(QPsdExporterPlugin::plugin("QtQuick"));

    QJsonObject rect = node(u"1:2"_s, u"Alpha Rect"_s, u"RECTANGLE"_s, 20, 20, 100, 60,
                            { solid(1, 0, 0, 0.5) });
    QJsonObject rounded = node(u"1:3"_s, u"Alpha Rounded"_s, u"RECTANGLE"_s, 20, 100, 100, 60,
                               { solid(0, 1, 0, 0.5) });
    rounded[u"cornerRadius"_s] = 12;
    QJsonObject border = node(u"1:4"_s, u"Alpha Border"_s, u"RECTANGLE"_s, 20, 180, 100, 60, {});
    border[u"strokes"_s] = QJsonArray{ solid(0, 0, 1, 0.5) };
    border[u"strokeWeight"_s] = 4;
    QJsonObject frame = node(u"1:1"_s, u"Alpha Frame"_s, u"FRAME"_s, 0, 0, 300, 300,
                             { solid(1, 1, 0, 0.5) });
    frame[u"clipsContent"_s] = false;
    frame[u"children"_s] = QJsonArray{ rect, rounded, border };

    const QJsonObject doc{
        { u"name"_s, u"SyntheticAlpha"_s }, { u"version"_s, u"1"_s }, { u"role"_s, u"owner"_s },
        { u"document"_s, QJsonObject{
            { u"id"_s, u"0:0"_s }, { u"name"_s, u"Document"_s }, { u"type"_s, u"DOCUMENT"_s },
            { u"children"_s, QJsonArray{ QJsonObject{
                { u"id"_s, u"0:1"_s }, { u"name"_s, u"Page 1"_s }, { u"type"_s, u"CANVAS"_s },
                { u"backgroundColor"_s, QJsonObject{ { u"r"_s, 1 }, { u"g"_s, 1 }, { u"b"_s, 1 }, { u"a"_s, 1 } } },
                { u"children"_s, QJsonArray{ frame } } } } } } } };

    const QString json = m_dir.filePath(u"alpha.json"_s);
    QFile f(json);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(QJsonDocument(doc).toJson());
    f.close();

    auto *importer = QPsdImporterPlugin::plugin("figma");
    QVariantMap options;
    options[u"source"_s] = json;
    options[u"imagesDir"_s] = m_dir.filePath(u"images"_s);
    options[u"pageIndex"_s] = 0;
    QVERIFY(importer->importFrom(&m_model, options));

    const QString out = m_dir.filePath(u"out"_s);
    QDir().mkpath(out);
    QVERIFY(QPsdExporterPlugin::plugin("QtQuick")->exportTo(&m_model, out, {}));
    QFile qml(out + u"/MainWindow.ui.qml"_s);
    QVERIFY(qml.open(QIODevice::ReadOnly));
    m_qml = QString::fromUtf8(qml.readAll());
}

void tst_PsdExporterFigmaQtQuickAlpha::rectangle()
{
    QVERIFY2(m_qml.contains(u"\"#80ff0000\""_s), qPrintable(m_qml));
}

void tst_PsdExporterFigmaQtQuickAlpha::rounded()
{
    QVERIFY2(m_qml.contains(u"\"#8000ff00\""_s), qPrintable(m_qml));
}

void tst_PsdExporterFigmaQtQuickAlpha::border()
{
    QVERIFY2(m_qml.contains(u"\"#800000ff\""_s), qPrintable(m_qml));
}

void tst_PsdExporterFigmaQtQuickAlpha::frame()
{
    QVERIFY2(m_qml.contains(u"\"#80ffff00\""_s), qPrintable(m_qml));
}

void tst_PsdExporterFigmaQtQuickAlpha::opaqueStaysOpaque()
{
    // no colour of this document is written without its alpha byte
    QVERIFY(!m_qml.contains(QRegularExpression(u"\"#[0-9a-fA-F]{6}\""_s)));
}

QTEST_MAIN(tst_PsdExporterFigmaQtQuickAlpha)
#include "tst_psdexporter_figma_qtquick_alpha.moc"
