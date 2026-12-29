// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "policyfixtures.h"

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;
using Unsupported = QPsdExporterPlugin::UnsupportedAttribute;

// No-rasterization policy (owner, 2026-12-23) for the fills and vector
// strokes of shape layers in the QML exporters: a fill or stroke Qt Quick
// items cannot draw (diamond gradient, pattern fill inside a path, pattern
// stroke) is left out and reported as layer name + attribute. The shape keeps
// its own native element; no image is generated to imitate the fill.
//
// Fixtures: the PsdWriter-made PSDs of ../shared/policyfixtures.h (not
// Photoshop renderings) and Photoshop-authored psd-zoo files. Nothing is
// compared against a rendering here; the test checks what the exporter keeps,
// reports and writes.
class tst_QtQuickFillsPolicy : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void fills_data();
    void fills();

private:
    struct Export {
        QString dir;
        QString qml;                       // every .qml file, concatenated
        QStringList images;                // PNG files, relative to dir
        QList<Unsupported> reported;
        QString reportFile;
    };
    struct Layer {
        QRect rect;
        QColor solidFill;                  // invalid unless a solid fill
        int pixelLayers = 0;               // image layers of the document
    };
    Export exportPsd(const QString &psd, const QString &key, int effectMode);
    static bool findLayer(const QString &psd, const QString &name, Layer *layer);

    QTemporaryDir m_fixtures;
    QTemporaryDir m_out;
    QString m_diamond;
    QString m_angle;
};

void tst_QtQuickFillsPolicy::initTestCase()
{
    QVERIFY(m_fixtures.isValid());
    QVERIFY(m_out.isValid());
    QString error;
    m_diamond = PolicyFixtures::writeGradientShape(m_fixtures.path(), PolicyFixtures::GradientKind::Diamond, &error);
    QVERIFY2(!m_diamond.isEmpty(), qPrintable(error));
    m_angle = PolicyFixtures::writeGradientShape(m_fixtures.path(), PolicyFixtures::GradientKind::Angle, &error);
    QVERIFY2(!m_angle.isEmpty(), qPrintable(error));
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
    QVERIFY(QPsdExporterPlugin::keys().contains("QtForMCU"));
}

// effectMode < 0 keeps the exporter's default
tst_QtQuickFillsPolicy::Export tst_QtQuickFillsPolicy::exportPsd(const QString &psd, const QString &key,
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
            // Text mode: the exporter writes QML in text mode, which is
            // CRLF on Windows; the patterns below expect \n
            QFile file(path);
            if (file.open(QIODevice::ReadOnly | QIODevice::Text))
                result.qml += QString::fromUtf8(file.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
        } else if (path.endsWith(".png"_L1)) {
            result.images.append(relative);
        }
    }
    result.images.sort();
    QFile report(QDir(result.dir).filePath(QPsdExporterPlugin::unsupportedReportFileName()));
    if (report.open(QIODevice::ReadOnly | QIODevice::Text))
        result.reportFile = QString::fromUtf8(report.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    return result;
}

bool tst_QtQuickFillsPolicy::findLayer(const QString &psd, const QString &name, Layer *layer)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    bool found = false;
    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int row = 0; row < model.rowCount(parent); ++row) {
            const QModelIndex index = model.index(row, 0, parent);
            const QPsdAbstractLayerItem *item = model.layerItem(index);
            if (item && item->type() == QPsdAbstractLayerItem::Image)
                ++layer->pixelLayers;
            if (item && !found && item->name() == name) {
                found = true;
                layer->rect = item->rect();
                if (const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(item)) {
                    if (shape->brush().style() == Qt::SolidPattern)
                        layer->solidFill = shape->brush().color();
                }
            }
            walk(index);
        }
    };
    walk({});
    return found;
}

void tst_QtQuickFillsPolicy::fills_data()
{
    QTest::addColumn<QString>("psd");        // "fixture:<kind>" or a psd-zoo path
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QString>("attribute");  // empty: drawn natively, nothing reported
    QTest::addColumn<QString>("nativeType"); // QML text that must remain in the export
    QTest::addColumn<QString>("key");
    QTest::addColumn<int>("effectMode");

    struct Case {
        const char *tag;
        QString psd;
        QString layer;
        QString attribute;
        QString nativeType;
        // Drawn natively with a GPU scene graph (QtQuick EffectMaker and
        // Qt5Effects; tests/auto/psdexporter/qtquick_pattern_path), so only
        // NoGPU and Qt for MCUs still leave it out
        bool nativeOnGpu = false;
    };
    const QString gradientShape = QString::fromLatin1(PolicyFixtures::GradientShapeLayerName);
    const QList<Case> cases = {
        // Vector shape (rectangle vector mask) with a diamond gradient fill:
        // no ShaderEffect in NoGPU and Qt for MCUs, so it is left out there
        { "fixture diamond", u"fixture:diamond"_s, gradientShape, u"diamond gradient fill"_s, {} },
        // The angle gradient is a native ConicalGradient: kept, not reported
        // (Qt for MCUs and NoGPU have no Shapes gradient either, but the
        // exporter emits it; this checks only that no image is made)
        { "fixture angle", u"fixture:angle"_s, gradientShape, {}, {} },
        // Photoshop-authored fill layer (no path) with a diamond gradient
        { "zoo fill/gradient_diamond", u"fill/gradient_diamond.psd"_s, {},
          u"diamond gradient fill"_s, {} },
        // Photoshop-authored circle filled with a pattern: the circle stays
        // a rounded Rectangle, the pattern inside it is left out
        { "zoo shape/pattern_fill_angle", u"shape/pattern_fill_angle.psd"_s, {}, u"pattern fill"_s,
          u"radius: 80\n"_s, true },
        // Photoshop-authored vector shape with a pattern stroke: the shape
        // keeps its fill, the stroke is left out
        { "zoo shape/stroke_pattern_angle", u"shape/stroke_pattern_angle.psd"_s, {}, u"pattern stroke"_s,
          {}, true },
    };
    struct Config {
        const char *tag;
        QString key;
        int effectMode;
    };
    // QPsdQmlExporterPlugin::EffectMode: NoGPU 0, Qt5Effects 1, EffectMaker 2
    const QList<Config> configs = {
        { "QtQuick EffectMaker", u"QtQuick"_s, 2 },
        { "QtQuick Qt5Effects", u"QtQuick"_s, 1 },
        { "QtQuick NoGPU", u"QtQuick"_s, 0 },
        { "QtForMCU", u"QtForMCU"_s, -1 },
    };
    for (const Case &c : cases) {
        for (const Config &config : configs) {
            if (c.nativeOnGpu && config.effectMode > 0)
                continue;
            QTest::addRow("%s, %s", c.tag, config.tag)
                << c.psd << c.layer << c.attribute << c.nativeType << config.key << config.effectMode;
        }
    }
}

void tst_QtQuickFillsPolicy::fills()
{
    QFETCH(QString, psd);
    QFETCH(QString, layer);
    QFETCH(QString, attribute);
    QFETCH(QString, nativeType);
    QFETCH(QString, key);
    QFETCH(int, effectMode);

    // With a GPU scene graph (EffectMaker, Qt5Effects) the diamond gradient
    // fill is drawn natively by a ShaderEffect: checked by
    // tests/auto/psdexporter/qtquick_gradient_diamond
    if (attribute == "diamond gradient fill"_L1 && effectMode > 0)
        QSKIP("Drawn natively with a GPU scene graph (qtquick_gradient_diamond)");

    if (psd == "fixture:diamond"_L1) {
        psd = m_diamond;
    } else if (psd == "fixture:angle"_L1) {
        psd = m_angle;
    } else {
        psd = QStringLiteral(PSD_ZOO_DIR "/") + psd;
        if (!QFileInfo::exists(psd))
            QSKIP("psd-zoo submodule is not checked out");
    }

    const Export out = exportPsd(psd, key, effectMode);
    QVERIFY(!out.dir.isEmpty());
    QVERIFY(!out.qml.isEmpty());

    // The psd-zoo files hold one such layer; take its name from the
    // report when the row does not name it
    if (layer.isEmpty()) {
        for (const Unsupported &u : out.reported) {
            if (u.attribute == attribute)
                layer = u.layerName;
        }
    }
    QVERIFY2(!layer.isEmpty(), qPrintable(attribute + u" not reported"_s));
    Layer info;
    QVERIFY2(findLayer(psd, layer, &info), qPrintable(layer));

    // No image stands in for the fill: the only images are the document's
    // own pixel layers, each shown by one Image element
    QVERIFY2(out.images.size() <= info.pixelLayers, qPrintable(out.images.join(u", "_s)));
    QCOMPARE(out.qml.count(QRegularExpression(u"\\bImage\\s*\\{"_s)), out.images.size());

    // The layer keeps a native element at its own place and size (the
    // properties are written in alphabetical order)
    const QRegularExpression element(
        u"\\b(Rectangle|Item|Shape)\\s*\\{[^{}]*?\\bheight: %1\\n[^{}]*?\\bwidth: %2\\n[^{}]*?\\bx: %3\\n[^{}]*?\\by: %4\\n"_s
            .arg(info.rect.height()).arg(info.rect.width()).arg(info.rect.x()).arg(info.rect.y()));
    QVERIFY2(out.qml.contains(element), qPrintable(out.qml));
    if (!nativeType.isEmpty())
        QVERIFY2(out.qml.contains(nativeType), qPrintable(out.qml));
    // A shape whose stroke is left out still draws its own solid fill
    if (info.solidFill.isValid())
        QVERIFY2(out.qml.contains(info.solidFill.name(QColor::HexArgb), Qt::CaseInsensitive), qPrintable(out.qml));

    if (attribute.isEmpty()) {
        for (const Unsupported &u : out.reported)
            QVERIFY2(u.layerName != layer, qPrintable(u.attribute));
    } else {
        // Reported once, with the layer name, as a warning and in the file
        QCOMPARE(out.reported.count(Unsupported{layer, attribute}), 1);
        QVERIFY(out.reportFile.contains(layer + u"\t"_s + attribute + u"\n"_s));
    }
}

QTEST_MAIN(tst_QtQuickFillsPolicy)
#include "tst_psdexporter_qtquick_fills_policy.moc"
