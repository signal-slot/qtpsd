// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include "policyfixtures.h"
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>

#include <QtCore/QCryptographicHash>

#include <memory>

using namespace Qt::StringLiterals;

// Exports the shared policy fixtures through the SwiftUI plugin (owner,
// 2026-12-23: what the target cannot express stays unsupported) and checks
// the generated Swift source text: every feature layer keeps its native view
// (Text, a shape, Image), no image asset is written for a layer that is not
// an image layer, each attribute SwiftUI cannot express is reported as
// "layer name + attribute", and the ordinary pixel layer stays an Image.
// SwiftUI cannot be built or rendered here (no macOS / Xcode), so only the
// text is checked. The fixtures are no ground truth (see policyfixtures.h).

namespace {

namespace PF = PolicyFixtures;

struct Document {
    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
};

std::unique_ptr<Document> load(const QString &path)
{
    auto doc = std::make_unique<Document>();
    doc->model.setSourceModel(&doc->gui);
    doc->model.load(path);
    return doc;
}

// The asset name the SwiftUI exporter gives an image layer
// (QPsdExporterSwiftUIPlugin::sanitizeImageName)
QString assetName(const QString &layerName)
{
    QString sanitized = layerName;
    sanitized.replace(QRegularExpression(u"[^a-zA-Z0-9_]"_s), u"_"_s);
    if (!sanitized.isEmpty() && sanitized[0].isDigit())
        sanitized.prepend(u'_');
    if (sanitized != layerName) {
        sanitized = QString::fromLatin1(
            QCryptographicHash::hash(layerName.toUtf8(), QCryptographicHash::Sha256).toHex().left(16));
    }
    return sanitized;
}

// The directory name of that asset: saveImageAsset() sanitizes the asset
// name once more, so a hashed name that starts with a digit is hashed again
// (an existing mismatch with the Image("...") reference, left as it is here)
QString assetDirName(const QString &layerName)
{
    return assetName(assetName(layerName));
}

QString pixelLayer() { return QString::fromLatin1(PF::PixelLayerName); }

} // namespace

class tst_PsdExporterSwiftUIUnsupported : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void fixtures_data();
    void fixtures();

private:
    struct Export {
        QString swift;                       // Views/MainView.swift
        QStringList imagesets;               // asset names below Assets.xcassets/Images
        QList<QPair<QString, QString>> file; // unsupported_attributes.txt lines
        QList<QPsdExporterPlugin::UnsupportedAttribute> reported;
    };
    bool exportFixture(const QString &psd, Export *out);

    QPsdExporterPlugin *plugin = nullptr;
    QTemporaryDir fixtureDir;
    QMap<QString, QString> paths;
};

void tst_PsdExporterSwiftUIUnsupported::initTestCase()
{
    plugin = QPsdExporterPlugin::plugin("SwiftUI");
    QVERIFY2(plugin, "SwiftUI exporter plugin not found");
    QVERIFY(fixtureDir.isValid());
    QString error;
    paths = PF::writeAll(fixtureDir.path(), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(paths.size(), 8);
}

bool tst_PsdExporterSwiftUIUnsupported::exportFixture(const QString &psd, Export *out)
{
    auto doc = load(psd);
    QTemporaryDir to;
    if (!to.isValid())
        return false;
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = doc->model.size();
    if (!plugin->exportTo(&doc->model, to.path(), config))
        return false;
    const QDir dir(to.path());

    QFile swift(dir.filePath(u"Views/MainView.swift"_s));
    if (!swift.open(QIODevice::ReadOnly | QIODevice::Text))
        return false;
    out->swift = QString::fromUtf8(swift.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));

    const QDir images(dir.filePath(u"Assets.xcassets/Images"_s));
    for (const QString &set : images.entryList({ u"*.imageset"_s }, QDir::Dirs)) {
        QString name = set;
        name.chop(int(qstrlen(".imageset")));
        out->imagesets.append(name);
    }

    QFile report(dir.filePath(QPsdExporterPlugin::unsupportedReportFileName()));
    if (report.open(QIODevice::ReadOnly | QIODevice::Text)) {
        for (const QString &line : QString::fromUtf8(report.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n")).split(u'\n', Qt::SkipEmptyParts)) {
            const auto fields = line.split(u'\t');
            if (fields.size() == 2)
                out->file.append({ fields.at(0), fields.at(1) });
        }
    }
    out->reported = plugin->unsupportedAttributes();
    return true;
}

void tst_PsdExporterSwiftUIUnsupported::fixtures_data()
{
    QTest::addColumn<QString>("fixture");
    // The feature layer and the start of its native view in the Swift text
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QString>("view");
    // Modifiers the native view must carry
    QTest::addColumn<QStringList>("modifiers");
    // Modifiers it must not carry (an omitted attribute)
    QTest::addColumn<QStringList>("absent");
    // Exactly the reported attributes of the feature layer
    QTest::addColumn<QStringList>("attributes");
    // Image layers of the document (each writes one asset)
    QTest::addColumn<QStringList>("imageLayers");

    const QString pixel = pixelLayer();
    const QString image = u"Image(\"%1\")"_s;

    QTest::newRow("effects shape")
        << QString::fromLatin1(PF::EffectsShapeId) << QString::fromLatin1(PF::EffectsShapeLayerName)
        << u"Rectangle"_s
        << QStringList { u".fill(Color(red: 0.157, green: 0.314, blue: 0.784))"_s }
        << QStringList { u".shadow("_s, u".overlay("_s }
        << QStringList { u"outer glow effect"_s, u"stroke effect"_s }
        << QStringList { pixel };
    QTest::newRow("gradient diamond")
        << QString::fromLatin1(PF::GradientDiamondId) << QString::fromLatin1(PF::GradientShapeLayerName)
        << u"Rectangle"_s
        << QStringList { u".frame(width: 120.0, height: 120.0)"_s }
        << QStringList { u".fill("_s, u"Gradient("_s }
        << QStringList { u"diamond gradient fill"_s }
        << QStringList { pixel };
    QTest::newRow("gradient angle")
        << QString::fromLatin1(PF::GradientAngleId) << QString::fromLatin1(PF::GradientShapeLayerName)
        << u"Rectangle"_s
        << QStringList { u".fill(AngularGradient("_s }
        << QStringList {}
        << QStringList {}
        << QStringList { pixel };
    QTest::newRow("multiply")
        << QString::fromLatin1(PF::MultiplyId) << QString::fromLatin1(PF::MultiplyLayerName)
        << image.arg(assetName(QString::fromLatin1(PF::MultiplyLayerName)))
        << QStringList { u".blendMode(.multiply)"_s }
        << QStringList {}
        << QStringList {}
        << QStringList { pixel, QString::fromLatin1(PF::MultiplyLayerName) };
    QTest::newRow("dissolve")
        << QString::fromLatin1(PF::DissolveId) << QString::fromLatin1(PF::DissolveLayerName)
        << image.arg(assetName(QString::fromLatin1(PF::DissolveLayerName)))
        << QStringList { u".opacity(0.50)"_s }
        << QStringList { u".blendMode("_s }
        << QStringList { u"blend mode Dissolve"_s }
        << QStringList { pixel, QString::fromLatin1(PF::DissolveLayerName) };
    QTest::newRow("text stroke")
        << QString::fromLatin1(PF::TextStrokeId) << QString::fromLatin1(PF::TextLayerName)
        << u"Text(\"%1\")"_s.arg(QString::fromLatin1(PF::TextContent))
        << QStringList { u".font(.custom("_s }
        << QStringList { u".overlay("_s, u".shadow("_s }
        << QStringList { u"stroke effect"_s }
        << QStringList { pixel };
    QTest::newRow("levels")
        << QString::fromLatin1(PF::LevelsId) << QString::fromLatin1(PF::LevelsLayerName)
        << QString() // an adjustment layer has no SwiftUI view
        << QStringList {}
        << QStringList {}
        << QStringList { u"adjustment layer Levels"_s }
        << QStringList { pixel };
    QTest::newRow("no layers")
        << QString::fromLatin1(PF::NoLayersId) << QString()
        << QString()
        << QStringList {}
        << QStringList {}
        << QStringList {}
        << QStringList { u"merged"_s }; // the merged image asset
}

void tst_PsdExporterSwiftUIUnsupported::fixtures()
{
    QFETCH(QString, fixture);
    QFETCH(QString, layer);
    QFETCH(QString, view);
    QFETCH(QStringList, modifiers);
    QFETCH(QStringList, absent);
    QFETCH(QStringList, attributes);
    QFETCH(QStringList, imageLayers);

    Export out;
    QVERIFY(paths.contains(fixture));
    QVERIFY(exportFixture(paths.value(fixture), &out));
    QVERIFY(out.swift.contains(u"struct MainView: View"_s));

    // (a) The feature layer keeps its native view, with its modifiers (up
    // to the next view at the same indentation)
    if (!view.isEmpty()) {
        const qsizetype start = out.swift.indexOf(view);
        QVERIFY2(start >= 0, qPrintable(u"no %1 view in:\n%2"_s.arg(view, out.swift)));
        const qsizetype lineStart = out.swift.lastIndexOf(u'\n', start) + 1;
        const QString indent = out.swift.mid(lineStart, start - lineStart);
        static const QRegularExpression nextView(u"\n(\\s*)[A-Z]"_s);
        qsizetype end = out.swift.size();
        for (auto it = nextView.globalMatch(out.swift, start); it.hasNext();) {
            const auto m = it.next();
            if (m.captured(1).size() <= indent.size()) {
                end = m.capturedStart();
                break;
            }
        }
        const QString block = out.swift.mid(start, end - start);
        for (const QString &modifier : std::as_const(modifiers))
            QVERIFY2(block.contains(modifier), qPrintable(u"%1 lacks %2:\n%3"_s.arg(view, modifier, block)));
        for (const QString &modifier : std::as_const(absent))
            QVERIFY2(!block.contains(modifier), qPrintable(u"%1 has %2:\n%3"_s.arg(view, modifier, block)));
    }

    // (b) One asset per image layer and none for anything else
    QStringList expectedAssets;
    for (const QString &name : std::as_const(imageLayers))
        expectedAssets.append(assetDirName(name));
    expectedAssets.sort();
    out.imagesets.sort();
    QVERIFY2(out.imagesets == expectedAssets,
             qPrintable(u"assets %1, expected %2 in:\n%3"_s.arg(out.imagesets.join(u", "_s),
                                                             expectedAssets.join(u", "_s), out.swift)));

    // (c) Exactly the expected attributes are reported for the feature
    // layer, in memory and in the report file; the pixel layer has none
    QStringList reported;
    for (const auto &u : std::as_const(out.reported)) {
        QVERIFY2(u.layerName != pixelLayer(), qPrintable(u.attribute));
        if (u.layerName == layer)
            reported.append(u.attribute);
    }
    QStringList expected = attributes;
    reported.sort();
    expected.sort();
    QCOMPARE(reported, expected);
    QCOMPARE(out.file.size(), out.reported.size());
    for (const auto &u : std::as_const(out.reported))
        QVERIFY(out.file.contains(qMakePair(u.layerName, u.attribute)));

    // (d) The ordinary pixel layer stays an Image
    if (imageLayers.contains(pixelLayer())) {
        const QString pixelView = u"Image(\"%1\")"_s.arg(assetName(pixelLayer()));
        QVERIFY2(out.swift.contains(pixelView), qPrintable(out.swift));
    }
}

QTEST_MAIN(tst_PsdExporterSwiftUIUnsupported)

#include "tst_psdexporter_swiftui_unsupported.moc"
