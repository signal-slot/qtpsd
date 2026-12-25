// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// No-rasterization policy (owner, 2026-12-23): Qt Quick NoGPU and Qt for MCUs
// no longer turn the whole screen into merged.png when a blend mode or an
// adjustment layer appears. The layers stay and the attributes are reported.
// The fixture is written here with PsdWriter; it is not Photoshop-authored and
// no expectation is taken from a third-party PSD reader.

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtPsdCore/QPsdSectionDividerSetting>

#include <QtCore/QDirIterator>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;

namespace {
constexpr char GroupName[] = "Policy Group";
constexpr char ChildName[] = "Policy Child";

// pixel, Multiply layer, Levels adjustment layer, and a group in Multiply
// holding one pixel layer
QString writeBlendFixture(const QString &dir, QString *error)
{
    using namespace PF;
    using namespace PF::detail;
    Layer multiply = makeLayer(MultiplyLayerName, FeatureRect, MultiplyColor,
                               { { "lyid", layerId(10) } }, QPsdBlend::Multiply);

    const auto levels = [](int in, int hi) {
        return QVariantMap { { u"shadowInput"_s, in }, { u"highlightInput"_s, hi },
                             { u"shadowOutput"_s, 0 }, { u"highlightOutput"_s, 255 },
                             { u"midtoneInput"_s, 100 } };
    };
    const QVariantMap levl { { u"rgb"_s, levels(20, 235) }, { u"red"_s, levels(0, 255) },
                             { u"green"_s, levels(0, 255) }, { u"blue"_s, levels(0, 255) } };
    Layer adjustment = makeLayer(LevelsLayerName, QRect(), QColor(),
                                 { { "lyid", layerId(11) }, { "levl", levl } });
    adjustment.record.setFlags(0x18);

    const auto divider = [](QPsdSectionDividerSetting::Type type, QPsdBlend::Mode key) {
        QPsdSectionDividerSetting s;
        s.setType(type);
        s.setKey(key);
        return QVariant::fromValue(s);
    };
    Layer close = makeLayer("</Layer group>", QRect(), QColor(),
                            { { "lyid", layerId(12) },
                              { "lsct", divider(QPsdSectionDividerSetting::BoundingSectionDivider, QPsdBlend::Normal) } });
    Layer child = makeLayer(ChildName, QRect(60, 60, 60, 60), QColor(200, 30, 30),
                            { { "lyid", layerId(13) } });
    Layer group = makeLayer(GroupName, QRect(), QColor(),
                            { { "lyid", layerId(14) },
                              { "lsct", divider(QPsdSectionDividerSetting::OpenFolder, QPsdBlend::Multiply) } },
                            QPsdBlend::Multiply);
    return write(dir, u"policy_blend_group_adjust.psd"_s,
                 { pixelLayer(), multiply, adjustment, close, child, group }, mergedImage(), error);
}

bool hasMergedImage(const QStringList &images)
{
    for (const QString &i : images) {
        if (QFileInfo(i).fileName().contains(u"merged"_s, Qt::CaseInsensitive))
            return true;
    }
    return false;
}
}

class tst_PsdExporterPolicyMergedFallback : public QObject
{
    Q_OBJECT
private slots:
    void blendAndAdjustment_data();
    void blendAndAdjustment();
    void noLayersKeepsMergedImage_data();
    void noLayersKeepsMergedImage();
    void needsMergedFallbackIsGone();
    void testNameIsPolicy();
};

void tst_PsdExporterPolicyMergedFallback::blendAndAdjustment_data()
{
    QTest::addColumn<int>("exporter");
    QTest::newRow(PA::label(PA::QtQuickNoGPU)) << int(PA::QtQuickNoGPU);
    QTest::newRow(PA::label(PA::QtForMCU)) << int(PA::QtForMCU);
}

void tst_PsdExporterPolicyMergedFallback::blendAndAdjustment()
{
    QFETCH(int, exporter);
    QTemporaryDir src;
    QVERIFY(src.isValid());
    QString err;
    const QString psd = writeBlendFixture(src.path(), &err);
    QVERIFY2(!psd.isEmpty(), qPrintable(err));

    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::Exporter(exporter), psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));

    QVERIFY2(!hasMergedImage(r.images), qPrintable(r.images.join(u',')));
    for (const QString &name : { QString::fromLatin1(PF::PixelLayerName), QString::fromLatin1(PF::MultiplyLayerName),
                                 QString::fromLatin1(ChildName) })
        QVERIFY2(PA::codeMentionsLayer(r.code, name), qPrintable(name));

    QVERIFY2(PA::isReported(r.unsupported, QString::fromLatin1(PF::MultiplyLayerName), u"blend mode Multiply"_s),
             qPrintable(r.code));
    QVERIFY(PA::isReported(r.unsupported, QString::fromLatin1(GroupName), u"group blend mode Multiply"_s));
    // Qt for MCUs does not apply the Levels layer and reports it. NoGPU still
    // emits the adjustment ShaderEffect (it is applied, not reported), so the
    // line is checked for Qt for MCUs only.
    if (exporter == PA::QtForMCU) {
        QVERIFY2(PA::isReported(r.unsupported, QString::fromLatin1(PF::LevelsLayerName),
                                u"adjustment layer Levels"_s),
                 qPrintable(r.code));
    }

    // Only the image layers' own files: at most one per pixel layer
    QVERIFY2(r.images.size() <= 3, qPrintable(r.images.join(u',')));
}

void tst_PsdExporterPolicyMergedFallback::noLayersKeepsMergedImage_data()
{
    QTest::addColumn<int>("exporter");
    for (PA::Exporter e : PA::allExporters())
        QTest::newRow(PA::label(e)) << int(e);
}

void tst_PsdExporterPolicyMergedFallback::noLayersKeepsMergedImage()
{
    QFETCH(int, exporter);
    QTemporaryDir src;
    QVERIFY(src.isValid());
    QString err;
    const QString psd = PF::writeNoLayers(src.path(), &err);
    QVERIFY2(!psd.isEmpty(), qPrintable(err));

    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::Exporter(exporter), psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(!r.images.isEmpty(), "a PSD without layers must write its merged image");
}

void tst_PsdExporterPolicyMergedFallback::needsMergedFallbackIsGone()
{
    const QString root = QString::fromUtf8(QTPSD_SOURCE_DIR) + u"/src"_s;
    QVERIFY(QDir(root).exists());
    QDirIterator it(root, { u"*.cpp"_s, u"*.h"_s, u"*.qml"_s, u"*.txt"_s }, QDir::Files,
                    QDirIterator::Subdirectories);
    QStringList hits;
    while (it.hasNext()) {
        QFile f(it.next());
        if (f.open(QIODevice::ReadOnly) && f.readAll().contains("needsMergedFallback"))
            hits << f.fileName();
    }
    QVERIFY2(hits.isEmpty(), qPrintable(hits.join(u',')));
}

void tst_PsdExporterPolicyMergedFallback::testNameIsPolicy()
{
    QVERIFY(QCoreApplication::applicationName().startsWith(u"tst_psdexporter_policy"_s));
}

QTEST_MAIN(tst_PsdExporterPolicyMergedFallback)
#include "tst_psdexporter_policy_merged_fallback.moc"
