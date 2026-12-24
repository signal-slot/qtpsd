// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Self-test of ../shared/policyassert.h: parser, image listing, layer-name
// check, and one real export of a PolicyFixtures file (QtQuick, whose
// behaviour for it is stable). No per-exporter policy result is asserted here.

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;

class tst_PsdExporterPolicyAssert : public QObject
{
    Q_OBJECT
private slots:
    void parseUnsupportedText();
    void listImageFiles();
    void codeMentionsLayer();
    void exportQtQuick();
};

void tst_PsdExporterPolicyAssert::parseUnsupportedText()
{
    const auto e = PA::parseUnsupportedText("Layer A\tstroke\nLayer B\tdrop shadow: blur\n\nnotab\n");
    QCOMPARE(e.size(), 2);
    QCOMPARE(e.at(0), PA::UnsupportedEntry(u"Layer A"_s, u"stroke"_s));
    QCOMPARE(e.at(1), PA::UnsupportedEntry(u"Layer B"_s, u"drop shadow: blur"_s));
    QVERIFY(PA::isReported(e, u"Layer A"_s));
    QVERIFY(PA::isReported(e, u"Layer B"_s, u"drop shadow: blur"_s));
    QVERIFY(!PA::isReported(e, u"Layer B"_s, u"stroke"_s));
}

void tst_PsdExporterPolicyAssert::listImageFiles()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QVERIFY(QDir(dir.path()).mkpath(u"images"_s));
    QImage img(2, 2, QImage::Format_ARGB32);
    img.fill(Qt::red);
    QVERIFY(img.save(dir.filePath(u"images/b.png"_s)));
    QVERIFY(img.save(dir.filePath(u"a.png"_s)));
    QFile f(dir.filePath(u"x.qml"_s));
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("Item {}");
    f.close();
    QCOMPARE(PA::listImageFiles(dir.path()), (QStringList{ u"a.png"_s, u"images/b.png"_s }));
}

void tst_PsdExporterPolicyAssert::codeMentionsLayer()
{
    QVERIFY(PA::codeMentionsLayer(u"Rectangle { id: policyPixel }"_s, u"Policy Pixel"_s));
    QVERIFY(PA::codeMentionsLayer(u"source: \"images/policy_pixel.png\""_s, u"Policy Pixel"_s));
    QVERIFY(!PA::codeMentionsLayer(u"Rectangle { id: other }"_s, u"Policy Pixel"_s));
}

void tst_PsdExporterPolicyAssert::exportQtQuick()
{
    QTemporaryDir psdDir;
    QVERIFY(psdDir.isValid());
    QString error;
    const QString psd = PF::writeEffectsShape(psdDir.path(), &error);
    QVERIFY2(!psd.isEmpty(), qPrintable(error));

    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::QtQuick, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(!r.code.isEmpty(), "no generated source");
    QVERIFY2(PA::codeMentionsLayer(r.code, QString::fromLatin1(PF::PixelLayerName)),
             qPrintable(r.code));
    // The ordinary pixel layer is an image layer: its PNG is part of the export
    QVERIFY2(!r.images.isEmpty(), "no image written");
    QCOMPARE(r.images, PA::listImageFiles(out.path()));
}

QTEST_MAIN(tst_PsdExporterPolicyAssert)
#include "tst_psdexporter_policy_assert.moc"
