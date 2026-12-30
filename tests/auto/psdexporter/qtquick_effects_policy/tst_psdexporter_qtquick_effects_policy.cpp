// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "policyfixtures.h"

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;
using Unsupported = QPsdExporterPlugin::UnsupportedAttribute;

// No-rasterization policy (owner, 2026-12-23) for the layer effects and the
// Dissolve blend of the QML exporters: what Qt Quick items cannot draw is
// left out and reported as layer name + attribute. The layer keeps its own
// element; no image is generated to imitate the effect. The fixtures are
// written with QPsdWriter (../shared/policyfixtures.h); they are not
// Photoshop renderings and are never compared against.
class tst_QtQuickEffectsPolicy : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void effectsShape_data();
    void effectsShape();
    void dissolve();

private:
    struct Export {
        QString dir;
        QString qml;                       // every .qml file, concatenated
        QStringList images;                // PNG files, relative to dir
        QList<Unsupported> reported;
        QString reportFile;
    };
    Export exportPsd(const QString &psd, const QString &key, int effectMode);

    QTemporaryDir m_fixtures;
    QTemporaryDir m_out;
    QString m_effectsShape;
    QString m_dissolve;
};

void tst_QtQuickEffectsPolicy::initTestCase()
{
    QVERIFY(m_fixtures.isValid());
    QVERIFY(m_out.isValid());
    QString error;
    m_effectsShape = PolicyFixtures::writeEffectsShape(m_fixtures.path(), &error);
    QVERIFY2(!m_effectsShape.isEmpty(), qPrintable(error));
    m_dissolve = PolicyFixtures::writeDissolve(m_fixtures.path(), &error);
    QVERIFY2(!m_dissolve.isEmpty(), qPrintable(error));
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
    QVERIFY(QPsdExporterPlugin::keys().contains("QtForMCU"));
}

// effectMode < 0 keeps the exporter's default
tst_QtQuickEffectsPolicy::Export tst_QtQuickEffectsPolicy::exportPsd(const QString &psd, const QString &key,
                                                                     int effectMode)
{
    Export result;
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);

    auto *exporter = QPsdExporterPlugin::plugin(key.toLatin1());
    if (!exporter)
        return result;
    if (effectMode >= 0 && !exporter->setProperty("effectMode", effectMode))
        return result;
    static int counter = 0;
    result.dir = m_out.filePath(u"%1_%2"_s.arg(key).arg(++counter));
    QDir().mkpath(result.dir);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    if (!exporter->exportTo(&model, result.dir, config))
        return result;
    result.reported = exporter->unsupportedAttributes();

    QDirIterator it(result.dir, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        const QString relative = QDir(result.dir).relativeFilePath(path);
        if (path.endsWith(".qml"_L1)) {
            QFile file(path);
            if (file.open(QIODevice::ReadOnly))
                result.qml += QString::fromUtf8(file.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
        } else if (path.endsWith(".png"_L1)) {
            result.images.append(relative);
        }
    }
    result.images.sort();
    QFile report(QDir(result.dir).filePath(QPsdExporterPlugin::unsupportedReportFileName()));
    if (report.open(QIODevice::ReadOnly))
        result.reportFile = QString::fromUtf8(report.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    return result;
}

// Shape layer with an outer glow and a stroke effect (fixture 2)
void tst_QtQuickEffectsPolicy::effectsShape_data()
{
    QTest::addColumn<QString>("key");
    QTest::addColumn<int>("effectMode");
    // QPsdQmlExporterPlugin::EffectMode: NoGPU 0, Qt5Effects 1, EffectMaker 2
    QTest::newRow("QtQuick EffectMaker") << u"QtQuick"_s << 2;
    QTest::newRow("QtQuick Qt5Effects") << u"QtQuick"_s << 1;
    QTest::newRow("QtQuick NoGPU") << u"QtQuick"_s << 0;
    QTest::newRow("QtForMCU") << u"QtForMCU"_s << -1;
}

void tst_QtQuickEffectsPolicy::effectsShape()
{
    QFETCH(QString, key);
    QFETCH(int, effectMode);

    const Export out = exportPsd(m_effectsShape, key, effectMode);
    QVERIFY(!out.dir.isEmpty());
    QVERIFY(!out.qml.isEmpty());

    // The shape is kept as a native element with its own fill colour
    const QString fill = PolicyFixtures::EffectsShapeFillColor.name(QColor::HexArgb);
    QVERIFY2(out.qml.contains(fill, Qt::CaseInsensitive), qPrintable(out.qml));

    // No image stands in for the shape or its effects: the only image is the
    // pixel layer's own
    QCOMPARE(out.images.size(), 1);
    QCOMPARE(out.qml.count(QRegularExpression(u"\\bImage\\s*\\{"_s)), 1);

    // The stroke is reported with the layer name, and so is the glow where
    // no shader draws it (qtquick_outer_glow)
    const bool drawsGlow = effectMode > 0;
    const QString layer = QString::fromLatin1(PolicyFixtures::EffectsShapeLayerName);
    QVERIFY(out.reported.contains(Unsupported{layer, u"stroke effect"_s}));
    QCOMPARE(out.reported.contains(Unsupported{layer, u"outer glow effect"_s}), !drawsGlow);
    QVERIFY(out.reportFile.contains(layer + u"\tstroke effect\n"_s));
    QCOMPARE(out.reportFile.contains(layer + u"\touter glow effect\n"_s), !drawsGlow);
    // Nothing is reported for the plain pixel layer
    for (const Unsupported &u : out.reported)
        QCOMPARE(u.layerName, layer);
}

// Pixel layer in Dissolve at 50 % opacity (fixture 4), drawn natively by a
// shader (tests/auto/psdexporter/qtquick_dissolve). Only QtQuick's
// default mode (EffectMaker): in NoGPU and on Qt for MCUs any blend mode still turns the
// screen into the merged image (qml-merged-fallback).
void tst_QtQuickEffectsPolicy::dissolve()
{
    // The plugin instance is shared: set the default mode explicitly
    const Export out = exportPsd(m_dissolve, u"QtQuick"_s, 2 /* EffectMaker */);
    QVERIFY(!out.dir.isEmpty());
    QVERIFY(!out.qml.isEmpty());

    // Two layers, two Image elements, two images: the layers' own pixels
    QCOMPARE(out.images.size(), 2);
    QCOMPARE(out.qml.count(QRegularExpression(u"\\bImage\\s*\\{"_s)), 2);
    // ... named after the layers, no derived (e.g. "_dissolve") image
    QCOMPARE(out.images, QStringList({ u"images/policy_dissolve.png"_s, u"images/policy_pixel.png"_s }));

    // The Dissolve layer's image is its pixels unchanged: no threshold, no
    // pixel dropped
    int found = 0;
    for (const QString &relative : out.images) {
        const QImage image = QImage(QDir(out.dir).filePath(relative)).convertToFormat(QImage::Format_ARGB32);
        QVERIFY(!image.isNull());
        if (image.size() != PolicyFixtures::FeatureRect.size())
            continue;
        ++found;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                const QRgb p = image.pixel(x, y);
                QVERIFY2(qAlpha(p) == 255 && QColor(p).rgb() == PolicyFixtures::DissolveColor.rgb(),
                         qPrintable(u"%1,%2: %3"_s.arg(x).arg(y).arg(QColor::fromRgba(p).name(QColor::HexArgb))));
            }
        }
    }
    QCOMPARE(found, 1);

    // Dissolve is drawn natively: a ShaderEffect running dissolve.frag.qsb
    // with the layer's opacity is the layer.effect of its element; no blend
    // shader stands in for it and nothing is reported
    QVERIFY2(out.qml.contains(QRegularExpression(
                 u"layer\\.effect: ShaderEffect \\{[^{}]*fragmentShader: \"dissolve\\.frag\\.qsb\"\\n"
                 "[^{}]*property real dissolveOpacity: 0\\.50?"_s)),
             qPrintable(out.qml));
    QVERIFY2(!out.qml.contains("blendMode"_L1), qPrintable(out.qml));
    QVERIFY(QFileInfo::exists(QDir(out.dir).filePath(u"dissolve.frag.qsb"_s)));

    QVERIFY2(out.reported.isEmpty(), qPrintable(out.reportFile));
    QVERIFY(!out.reportFile.contains("Dissolve"_L1));
}

QTEST_MAIN(tst_QtQuickEffectsPolicy)
#include "tst_psdexporter_qtquick_effects_policy.moc"
