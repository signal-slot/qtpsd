// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "figmasynthetic.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Exports the synthetic pill document (pills.json) with the QtQuick exporter
// and no export hints. A pill (non-square rounded rectangle whose radius
// reaches half its shorter side) is a native Rectangle with radius = half the
// shorter side (a stadium), never an elliptic Shape; the ELLIPSE control
// stays an elliptic Shape path. No image is written.
class tst_PsdExporterFigmaQtQuickPill : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void pill_data();
    void pill();
    void ellipseControl();
    void noImages();

private:
    // The element (balanced braces) whose body holds the given colour
    QString elementWithColor(const QString &color, const QString &type) const
    {
        const int at = m_qml.indexOf(u"\"%1\""_s.arg(color));
        if (at < 0)
            return {};
        const int begin = m_qml.lastIndexOf(type + u" {"_s, at);
        if (begin < 0)
            return {};
        int depth = 0, i = m_qml.indexOf(u'{', begin);
        const int start = i;
        for (; i < m_qml.size(); ++i) {
            depth += m_qml[i] == u'{' ? 1 : m_qml[i] == u'}' ? -1 : 0;
            if (depth == 0)
                break;
        }
        return m_qml.mid(start, i - start + 1);
    }

    QTemporaryDir m_images;
    QTemporaryDir m_out;
    QPsdExporterTreeItemModel m_model;
    QString m_qml;
    QString m_json;
};

void tst_PsdExporterFigmaQtQuickPill::initTestCase()
{
    m_json = QFINDTESTDATA("../../shared/figma_synthetic/pills.json");
    QVERIFY2(!m_json.isEmpty(), "pills.json not found");
    QVERIFY(m_images.isValid());
    QVERIFY(m_out.isValid());
    QVERIFY(QPsdImporterPlugin::plugin("figma"));
    QVERIFY(QPsdExporterPlugin::plugin("QtQuick"));
    QVERIFY(FigmaSynthetic::importDocument(&m_model, m_json, m_images.path()));
    // no export hints: no folder gets an id
    QVERIFY(FigmaSynthetic::exportWith("QtQuick", &m_model, m_out.path()));
    QFile qml(m_out.filePath(u"MainWindow.ui.qml"_s));
    QVERIFY(qml.open(QIODevice::ReadOnly));
    m_qml = QString::fromUtf8(qml.readAll());
    m_qml.replace(u"\r\n"_s, u"\n"_s);
}

void tst_PsdExporterFigmaQtQuickPill::pill_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<QString>("color");
    QTest::addColumn<qreal>("width");
    QTest::addColumn<qreal>("height");
    QTest::newRow("wide") << u"Pill Wide"_s << u"#ffcc3333"_s << 186. << 31.;
    QTest::newRow("wide over") << u"Pill Wide Over"_s << u"#ff339933"_s << 160. << 40.;
    QTest::newRow("tall") << u"Pill Tall"_s << u"#ff3366cc"_s << 30. << 120.;
}

void tst_PsdExporterFigmaQtQuickPill::pill()
{
    QFETCH(QString, name);
    QFETCH(QString, color);
    QFETCH(qreal, width);
    QFETCH(qreal, height);
    const qreal half = qMin(width, height) / 2;

    const auto index = FigmaSynthetic::findLayer(&m_model, name);
    QVERIFY(index.isValid());
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(m_model.layerItem(index));
    QVERIFY(shape);
    QCOMPARE(shape->pathInfo().type, QPsdAbstractLayerItem::PathInfo::RoundedRectangle);
    QCOMPARE(shape->pathInfo().radius, half);

    const QString rect = elementWithColor(color, u"Rectangle"_s);
    QVERIFY2(!rect.isEmpty(), qPrintable(name + u" is not a Rectangle"_s));
    QVERIFY2(rect.contains(u"radius: %1\n"_s.arg(half)), qPrintable(rect));
    QVERIFY(rect.contains(u"width: %1\n"_s.arg(width)));
    QVERIFY(rect.contains(u"height: %1\n"_s.arg(height)));
    // not an elliptic arc
    QVERIFY(!rect.contains(u"PathAngleArc"_s));
}

void tst_PsdExporterFigmaQtQuickPill::ellipseControl()
{
    // The non-square ELLIPSE stays an elliptic Shape path with its fill
    QVERIFY(m_qml.contains(u"#ffff9900"_s));
    const QString shape = elementWithColor(u"#ffff9900"_s, u"Shape"_s);
    QVERIFY2(!shape.isEmpty(), "ellipse control is not a Shape");
    QVERIFY(shape.contains(u"ShapePath {"_s));
    QVERIFY(!shape.contains(u"Rectangle"_s));
}

void tst_PsdExporterFigmaQtQuickPill::noImages()
{
    QStringList images;
    QDirIterator it(m_out.path(), QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QString rel = QDir(m_out.path()).relativeFilePath(it.filePath());
        if (!rel.endsWith(u".qml"_s) && rel != u"unsupported_attributes.txt"_s)
            images << rel;
    }
    QVERIFY2(images.isEmpty(), qPrintable(images.join(u','))); 
}

QTEST_MAIN(tst_PsdExporterFigmaQtQuickPill)
#include "tst_psdexporter_figma_qtquick_pill.moc"
