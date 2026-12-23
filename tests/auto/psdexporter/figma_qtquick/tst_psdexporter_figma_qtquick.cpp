// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "figmasynthetic.h"

#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Exports the synthetic Figma document with the QtQuick exporter. Later items add
// assertions on the generated files.
class tst_PsdExporterFigmaQtQuick : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void exportWithoutHints();
    void exportWithFolderIds();

private:
    QString m_json;
    QTemporaryDir m_images;
};

void tst_PsdExporterFigmaQtQuick::initTestCase()
{
    m_json = QFINDTESTDATA("../../shared/figma_synthetic/document.json");
    QVERIFY2(!m_json.isEmpty(), "document.json not found");
    QVERIFY(m_images.isValid());
    QVERIFY(FigmaSynthetic::writeImages(m_images.path()));
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

void tst_PsdExporterFigmaQtQuick::exportWithoutHints()
{
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_json, m_images.path()));
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("QtQuick", &model, out.path()));
    QVERIFY(!QDir(out.path()).entryList(QDir::Files | QDir::NoDotAndDotDot).isEmpty());
}

void tst_PsdExporterFigmaQtQuick::exportWithFolderIds()
{
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_json, m_images.path()));
    FigmaSynthetic::addFolderIds(&model);
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("QtQuick", &model, out.path()));
    QVERIFY(!QDir(out.path()).entryList(QDir::Files | QDir::NoDotAndDotDot).isEmpty());
}

QTEST_MAIN(tst_PsdExporterFigmaQtQuick)
#include "tst_psdexporter_figma_qtquick.moc"
