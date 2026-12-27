// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The React Native exporter reports every non-default advanced blending
// option (knockout, blend-if, blend clipped layers as group, blend interior
// effects as group, layer mask hides effects) as
// layer name + attribute; React Native cannot draw any of them. A layer with
// the defaults gains no line. psd-zoo is read as is (Photoshop-authored);
// the blend-if, blend-clipped and mask-hides-effects cases are written by
// the policy fixtures, as psd-zoo carries no such file.

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtCore/QBuffer>
#include <QtCore/QDir>
#include <QtCore/QTemporaryDir>
#include <QtPsdCore/QPsdLayerBlendingRangesData>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;

namespace {

const QStringList blendingAttributes = {
    u"knockout"_s, u"blend-if"_s, u"blend clipped as group"_s,
    u"blend interior effects as group"_s,
    u"layer mask hides effects"_s,
};

QVariant u8(quint8 v) { return QVariant::fromValue(v); }

QPsdLayerBlendingRangesData ranges(const QList<QPsdLayerBlendingRangesData::Range> &list)
{
    QByteArray body;
    for (const auto &r : list)
        for (quint8 v : { r.blackLow, r.blackHigh, r.whiteLow, r.whiteHigh })
            body.append(char(v));
    QByteArray data(4, '\0');
    data[3] = char(body.size());
    data += body;
    QBuffer buffer;
    buffer.setData(data);
    buffer.open(QIODevice::ReadOnly);
    return QPsdLayerBlendingRangesData(&buffer);
}

// Attributes of the blending set reported for any layer of the export
QStringList reportedBlending(const QList<QPair<QString, QString>> &entries)
{
    QStringList found;
    for (const auto &e : entries)
        if (blendingAttributes.contains(e.second))
            found.append(e.second);
    found.sort();
    return found;
}

} // namespace

class tst_ReactNativeReportBlending : public QObject
{
    Q_OBJECT
private slots:
    void zoo_data();
    void zoo();
    void synthetic_data();
    void synthetic();
    void defaultsGainNoLine_data();
    void defaultsGainNoLine();
};

void tst_ReactNativeReportBlending::zoo_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("attribute");
    QTest::newRow("knockout_deep") << u"effect/knockout_deep.psd"_s << u"knockout"_s;
    QTest::newRow("knockout_shallow") << u"effect/knockout_shallow.psd"_s << u"knockout"_s;
    QTest::newRow("blend_interior_effects") << u"blend_mode/blend_interior_effects.psd"_s
                                            << u"blend interior effects as group"_s;
}

void tst_ReactNativeReportBlending::zoo()
{
    QFETCH(QString, file);
    QFETCH(QString, attribute);
    const QString psd = QStringLiteral(PSD_ZOO_DIR) + u'/' + file;
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::ReactNative, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(reportedBlending(r.unsupported), QStringList { attribute });
}

void tst_ReactNativeReportBlending::synthetic_data()
{
    QTest::addColumn<QString>("attribute");
    QTest::addColumn<QByteArray>("key");
    QTest::addColumn<QVariant>("value");
    QTest::newRow("knockout") << u"knockout"_s << "knko"_ba << u8(1);
    QTest::newRow("blend clipped") << u"blend clipped as group"_s << "clbl"_ba << u8(0);
    QTest::newRow("interior effects") << u"blend interior effects as group"_s << "infx"_ba << u8(1);
    QTest::newRow("mask hides effects") << u"layer mask hides effects"_s << "lmgm"_ba
                                        << QVariant(QByteArray("\x01\0\0\0", 4));
    QTest::newRow("blend-if") << u"blend-if"_s << QByteArray() << QVariant();
}

void tst_ReactNativeReportBlending::synthetic()
{
    QFETCH(QString, attribute);
    QFETCH(QByteArray, key);
    QFETCH(QVariant, value);
    using namespace PF::detail;
    QHash<QByteArray, QVariant> ali = { { "lyid", layerId(PF::FeatureLayerId) } };
    if (!key.isEmpty())
        ali.insert(key, value);
    Layer layer = makeLayer("Blend Layer", PF::FeatureRect, PF::MultiplyColor, ali);
    if (key.isEmpty())
        layer.record.setLayerBlendingRangesData(ranges({
            { 0, 0, 255, 255 }, { 81, 255, 255, 255 }, { 0, 0, 255, 255 }, { 0, 0, 255, 255 } }));
    QTemporaryDir dir;
    const QString psd = write(dir.path(), u"report_blending.psd"_s, { pixelLayer(), layer }, mergedImage(), nullptr);
    QVERIFY(!psd.isEmpty());
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::ReactNative, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(PA::isReported(r.unsupported, u"Blend Layer"_s, attribute), qPrintable(attribute));
    QCOMPARE(reportedBlending(r.unsupported), QStringList { attribute });
    // The element is kept; nothing is rasterized in its place
    QVERIFY2(r.code.contains(u"<View"_s), qPrintable(r.code));
}

void tst_ReactNativeReportBlending::defaultsGainNoLine_data()
{
    QTest::addColumn<QString>("file");
    for (const char *file : { "layer/opacity.psd", "layer/hidden.psd", "layer/transparency_shapes_layer.psd", "effect/drop_shadow.psd",
                              "effect/drop_shadow_knockout.psd", "group/blend_clipped.psd",
                              "blend_mode/difference.psd" })
        QTest::newRow(file) << QString::fromLatin1(file);
}

void tst_ReactNativeReportBlending::defaultsGainNoLine()
{
    QFETCH(QString, file);
    const QString psd = QStringLiteral(PSD_ZOO_DIR) + u'/' + file;
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::ReactNative, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY2(reportedBlending(r.unsupported).isEmpty(), qPrintable(reportedBlending(r.unsupported).join(u", "_s)));
}

QTEST_MAIN(tst_ReactNativeReportBlending)
#include "tst_psdexporter_reactnative_report_blending.moc"
