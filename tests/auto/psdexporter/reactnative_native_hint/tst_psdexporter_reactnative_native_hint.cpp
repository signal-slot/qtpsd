// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "policyassert.h"

#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
using Hint = QPsdExporterTreeItemModel::ExportHint;

// Native export hints of the React Native exporter. A hint comes from the
// export-hint sidecar of a PSD; the hint is set on the model the same way
// here. The Native Container and Native Button elements draw the layer's box
// (position, size, opacity, visibility and a native blend mode) and nothing
// else, so what the layer has beyond that is reported through
// reportUnsupported() (layer name + attribute) and never baked into an
// image. A folder Native Container holds the folder's children in its View.
// The inputs are Photoshop-authored psd-zoo files; the sidecar hint is applied
// to the layer named in the row.
class tst_ReactNativeNativeHint : public QObject
{
    Q_OBJECT
private slots:
    void reports_data();
    void reports();
    void containerHoldsChildren_data();
    void containerHoldsChildren();
    void noHintStaysEmbedded();
};

namespace {

struct Result
{
    bool ok = false;
    QList<PA::UnsupportedEntry> unsupported;
    QString code;
    QStringList images;
};

Result exportHinted(const QString &file, const QString &layer, Hint::NativeComponent base, bool hint = true)
{
    static QTemporaryDir out;
    Result r;
    const QString dir = out.filePath(QString::number(qHash(file + layer) ^ int(hint) ^ int(base)));
    QDir().mkpath(dir);
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(QStringLiteral(PSD_ZOO_DIR "/") + file);
    // The layer is found at any depth
    std::function<void(const QModelIndex &)> mark = [&](const QModelIndex &parent) {
        for (int i = 0; i < model.rowCount(parent); ++i) {
            const QModelIndex index = model.index(i, 0, parent);
            if (hint && model.layerName(index) == layer) {
                auto h = model.layerHint(index);
                h.type = Hint::Native;
                h.baseElement = base;
                h.id = u"hinted"_s;
                model.setLayerHint(index, h);
            }
            mark(index);
        }
    };
    mark({});
    auto *exporter = QPsdExporterPlugin::plugin(PA::pluginKey(PA::ReactNative));
    if (!exporter)
        return r;
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    r.ok = exporter->exportTo(&model, dir, config);
    r.unsupported = PA::readUnsupportedReport(dir);
    r.code = PA::readGeneratedCode(dir);
    r.images = PA::listImageFiles(dir);
    return r;
}

Hint::NativeComponent baseOf(const QString &name)
{
    return name == u"button" ? Hint::Button : Hint::Container;
}

} // namespace

void tst_ReactNativeNativeHint::reports_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("layer");
    QTest::addColumn<QString>("base");
    QTest::addColumn<QStringList>("reported");
    QTest::addColumn<QStringList>("notReported");

    QTest::newRow("button drop shadow") << u"effect/drop_shadow.psd"_s << u"Drop Shadow Layer"_s << u"button"_s
        << QStringList { u"drop shadow effect"_s } << QStringList {};
    QTest::newRow("container satin") << u"effect/satin.psd"_s << u"Satin"_s << u"container"_s
        << QStringList { u"satin effect"_s } << QStringList {};
    QTest::newRow("button stroke") << u"effect/stroke_center.psd"_s << u"StrokeCenter"_s << u"button"_s
        << QStringList { u"stroke effect"_s } << QStringList {};
    // Multiply is a native mixBlendMode that outputBase() emits: consumed
    QTest::newRow("folder multiply consumed") << u"group/blend_multiply.psd"_s << u"Multiply Group"_s << u"container"_s
        << QStringList {} << QStringList { u"group blend mode Multiply"_s, u"blend mode Multiply"_s };
}

void tst_ReactNativeNativeHint::reports()
{
    QFETCH(QString, file);
    QFETCH(QString, layer);
    QFETCH(QString, base);
    QFETCH(QStringList, reported);
    QFETCH(QStringList, notReported);

    const Result r = exportHinted(file, layer, baseOf(base));
    QVERIFY(r.ok);
    for (const QString &attribute : reported)
        QVERIFY2(PA::isReported(r.unsupported, layer, attribute), qPrintable(layer + u": "_s + attribute));
    for (const QString &attribute : notReported)
        QVERIFY2(!PA::isReported(r.unsupported, layer, attribute), qPrintable(layer + u": "_s + attribute));
    // Nothing is baked: no image is written for the hinted layer
    for (const QString &image : r.images)
        QVERIFY2(!image.contains(u"_baked"_s), qPrintable(image));
}

void tst_ReactNativeNativeHint::containerHoldsChildren_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("folder");
    QTest::addColumn<QStringList>("children");

    QTest::newRow("group") << u"group/group.psd"_s << u"Group 1"_s
        << QStringList { u"Child Layer 1"_s, u"Child Layer 2"_s };
    QTest::newRow("multiply group") << u"group/blend_multiply.psd"_s << u"Multiply Group"_s
        << QStringList { u"Content"_s };
}

void tst_ReactNativeNativeHint::containerHoldsChildren()
{
    QFETCH(QString, file);
    QFETCH(QString, folder);
    QFETCH(QStringList, children);

    const Result r = exportHinted(file, folder, Hint::Container);
    QVERIFY(r.ok);
    const Result plain = exportHinted(file, folder, Hint::Container, false);
    QVERIFY(plain.ok);
    // The container View (its id is the hint's) holds the children the
    // group has without a hint: they follow it in the code
    const qsizetype at = r.code.indexOf(u"hinted"_s);
    QVERIFY2(at >= 0, qPrintable(r.code));
    for (const QString &child : children) {
        QVERIFY2(PA::codeMentionsLayer(plain.code, child), qPrintable(child + u" missing without hint"_s));
        QVERIFY2(PA::codeMentionsLayer(r.code.mid(at), child), qPrintable(child + u" lost under the Native Container"_s));
    }
    QCOMPARE(r.images.size(), plain.images.size());
    // A folder Container has no omission of its own: it is the same group
    QVERIFY(r.unsupported.size() == plain.unsupported.size());
}

void tst_ReactNativeNativeHint::noHintStaysEmbedded()
{
    const Result r = exportHinted(u"effect/satin.psd"_s, u"Satin"_s, Hint::Container, false);
    QVERIFY(r.ok);
    // Embed draws a satin natively (outputInnerEffects()), so it reports none;
    // a Native hint does not draw it and reports it (see reports())
    QVERIFY(!PA::isReported(r.unsupported, u"Satin"_s, u"satin effect"_s));
}

QTEST_MAIN(tst_ReactNativeNativeHint)
#include "tst_psdexporter_reactnative_native_hint.moc"
