// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "figmasynthetic.h"

#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Exports the synthetic Figma document with the Slint exporter. Later items add
// assertions on the generated files.
class tst_PsdExporterFigmaSlint : public QObject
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

void tst_PsdExporterFigmaSlint::initTestCase()
{
    m_json = QFINDTESTDATA("../../shared/figma_synthetic/document.json");
    QVERIFY2(!m_json.isEmpty(), "document.json not found");
    QVERIFY(m_images.isValid());
    QVERIFY(FigmaSynthetic::writeImages(m_images.path()));
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
}

void tst_PsdExporterFigmaSlint::exportWithoutHints()
{
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_json, m_images.path()));
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("Slint", &model, out.path()));
    QVERIFY(!QDir(out.path()).entryList(QDir::Files | QDir::NoDotAndDotDot).isEmpty());
}

void tst_PsdExporterFigmaSlint::exportWithFolderIds()
{
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_json, m_images.path()));
    FigmaSynthetic::addFolderIds(&model);
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("Slint", &model, out.path()));
    QVERIFY(!QDir(out.path()).entryList(QDir::Files | QDir::NoDotAndDotDot).isEmpty());
}

QTEST_MAIN(tst_PsdExporterFigmaSlint)
#include "tst_psdexporter_figma_slint.moc"
