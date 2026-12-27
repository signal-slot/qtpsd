// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Attributes the React Native exporter used to drop without a word. Each one
// is now reported (layer name + attribute) while its element stays in the
// export, and nothing is rasterized in its place (owner policy of 2026-12-23).
// Fixtures are PolicyFixtures files; Photoshop is the only ground truth.

#include "policyassert.h"
#include "policyfixtures.h"

#include <QtCore/QBuffer>
#include <QtCore/QTemporaryDir>
#include <QtPsdCore/QPsdTypeToolObjectSetting>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;
namespace PF = PolicyFixtures;

namespace {

constexpr char ShapeName[] = "Silent Shape";
constexpr char TextName[] = "Silent Text";

// vstk payload (version 16 + descriptor) of an enabled solid stroke
QByteArray vectorStroke(const QByteArray &joinType)
{
    using namespace PF::detail;
    const QPsdDescriptor d = descriptor("strokeStyle", {
        { "fillEnabled", true },
        { "strokeEnabled", true },
        { "strokeStyleBlendMode", enumValue("BlnM", "Nrml") },
        { "strokeStyleContent", var(descriptor("solidColorLayer", { { "Clr ", rgb(Qt::red) } })) },
        { "strokeStyleLineAlignment", enumValue("strokeStyleLineAlignment", "strokeStyleAlignCenter") },
        { "strokeStyleLineCapType", enumValue("strokeStyleLineCapType", "strokeStyleButtCap") },
        { "strokeStyleLineDashOffset", unitFloat("#Pnt", 0.0) },
        { "strokeStyleLineJoinType", enumValue("strokeStyleLineJoinType", joinType) },
        { "strokeStyleLineWidth", unitFloat("#Pnt", 4.0) },
        { "strokeStyleMiterLimit", 100.0 },
        { "strokeStyleOpacity", unitFloat("#Prc", 100.0) },
        { "strokeStyleResolution", 72.0 },
        { "strokeStyleScaleLock", false },
        { "strokeStyleStrokeAdjust", false },
        { "strokeStyleVersion", 2 },
    });
    QByteArray bytes = u32(16);
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::Append);
    d.write(&buffer);
    return bytes;
}

// A shape layer with a vector stroke; withPath: a rectangular vector mask
QString writeStrokedShape(const QString &dir, const QByteArray &joinType, bool withPath)
{
    using namespace PF::detail;
    QHash<QByteArray, QVariant> ali = {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "SoCo", var(descriptor("null", { { "Clr ", rgb(PF::EffectsShapeFillColor) } })) },
        { "vstk", vectorStroke(joinType) },
    };
    if (withPath)
        ali.insert("vmsk", rectangleVectorMask(PF::FeatureRect));
    const Layer shape = makeLayer(ShapeName, PF::FeatureRect, QColor(), ali);
    return write(dir, u"silent_shape.psd"_s, { pixelLayer(), shape }, mergedImage(), nullptr);
}

// The text fixture with the engine data edited by edit(): a text layer
QString writeText(const QString &dir, const std::function<QByteArray(QByteArray)> &edit,
                  const QByteArray &antiAlias = "antiAliasSharp")
{
    using namespace PF::detail;
    const QPointF origin(40, 100);
    const QRectF bounds(QPointF(0, -24), QPointF(120, 6));
    const QRect rect = bounds.translated(origin).toAlignedRect();
    QVariant tysh = typeTool(QString::fromLatin1(PF::TextContent), origin, bounds);
    auto setting = tysh.value<QPsdTypeToolObjectSetting>();
    QPsdDescriptor textData = setting.textData();
    auto data = textData.data();
    data.insert("AntA", enumValue("Annt", antiAlias));
    data.insert("EngineData", edit(data.value("EngineData").toByteArray()));
    textData.setData(data);
    setting.setTextData(textData);
    const Layer text = makeLayer(TextName, rect, QColor(), {
        { "lyid", layerId(PF::FeatureLayerId) },
        { "TySh", QVariant::fromValue(setting) },
    });
    return write(dir, u"silent_text.psd"_s, { pixelLayer(), text }, mergedImage(), nullptr);
}

} // namespace

class tst_PsdExporterReactNativeSilent : public QObject
{
    Q_OBJECT
private slots:
    void roundJoinOnRectangle();
    void bevelJoinOnRectangle();
    void strokeOfShapeWithoutPath();
    void miterJoinIsNative();
    void antiAliasing();
    void sharpAntiAliasingIsNative();
    void ligatures();
    void paragraphIndentAndSpacing();
    void justifiedLastLine();

private:
    // Export psd, then check: ok, element kept, attribute reported, and the
    // only image is the pixel layer's own
    void exportAndCheck(const QString &psd, const QString &layer, const QString &kept,
                          const QStringList &attributes, QTemporaryDir *out)
    {
        const PA::ExportResult r = PA::exportWith(PA::ReactNative, psd, out);
        QVERIFY2(r.ok, qPrintable(r.error));
        // React Native code names no layers: the element itself is the proof
        QVERIFY2(r.code.contains(kept), qPrintable(r.code));
        const auto unsupported = PA::readUnsupportedReport(out->path());
        for (const QString &a : attributes)
            QVERIFY2(PA::isReported(unsupported, layer, a), qPrintable(a));
        for (const QString &image : r.images)
            QVERIFY2(!image.contains(u"silent"_s, Qt::CaseInsensitive), qPrintable(image));
        QCOMPARE(r.images.size(), 1);
    }
    static QByteArray editEngine(QByteArray in, const QByteArray &key, const QByteArray &insert)
    {
        const QByteArray marker = "/" + key + "\n";
        const qsizetype i = in.indexOf(marker);
        return i < 0 ? QByteArray() : in.insert(i, insert);
    }
};

#define CHECK_EXPORT(psd, layer, kept, attrs) \
    do { \
        QTemporaryDir out; \
        QVERIFY(out.isValid()); \
        exportAndCheck(psd, layer, QString::fromLatin1(kept), attrs, &out); \
        if (QTest::currentTestFailed()) \
            return; \
    } while (false)

void tst_PsdExporterReactNativeSilent::roundJoinOnRectangle()
{
    QTemporaryDir dir;
    const QString psd = writeStrokedShape(dir.path(), "strokeStyleRoundJoin", true);
    QVERIFY(!psd.isEmpty());
    // The join is the strokeLinejoin of the outline's SVG stroke: drawn, so
    // not reported (reactnative_shape_stroke)
    CHECK_EXPORT(psd, QString::fromLatin1(ShapeName), "strokeLinejoin=\"round\"", QStringList {});
    QTemporaryDir out;
    PA::exportWith(PA::ReactNative, psd, &out);
    QVERIFY(!PA::isReported(PA::readUnsupportedReport(out.path()), QString::fromLatin1(ShapeName), u"stroke join Round"_s));
}

void tst_PsdExporterReactNativeSilent::bevelJoinOnRectangle()
{
    QTemporaryDir dir;
    const QString psd = writeStrokedShape(dir.path(), "strokeStyleBevelJoin", true);
    QVERIFY(!psd.isEmpty());
    // The join is the strokeLinejoin of the outline's SVG stroke: drawn, so
    // not reported (reactnative_shape_stroke)
    CHECK_EXPORT(psd, QString::fromLatin1(ShapeName), "strokeLinejoin=\"bevel\"", QStringList {});
    QTemporaryDir out;
    PA::exportWith(PA::ReactNative, psd, &out);
    QVERIFY(!PA::isReported(PA::readUnsupportedReport(out.path()), QString::fromLatin1(ShapeName), u"stroke join Bevel"_s));
}

void tst_PsdExporterReactNativeSilent::strokeOfShapeWithoutPath()
{
    QTemporaryDir dir;
    const QString psd = writeStrokedShape(dir.path(), "strokeStyleMiterJoin", false);
    QVERIFY(!psd.isEmpty());
    CHECK_EXPORT(psd, QString::fromLatin1(ShapeName), "<View style={styles.style1}", QStringList { u"stroke"_s });
}

// Control: a miter join is the View border as it is, nothing to report
void tst_PsdExporterReactNativeSilent::miterJoinIsNative()
{
    QTemporaryDir dir;
    const QString psd = writeStrokedShape(dir.path(), "strokeStyleMiterJoin", true);
    QVERIFY(!psd.isEmpty());
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::ReactNative, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    const auto unsupported = PA::readUnsupportedReport(out.path());
    QVERIFY(!PA::isReported(unsupported, QString::fromLatin1(ShapeName), u"stroke join Round"_s));
    QVERIFY(!PA::isReported(unsupported, QString::fromLatin1(ShapeName), u"stroke join Bevel"_s));
}

void tst_PsdExporterReactNativeSilent::antiAliasing()
{
    for (const auto &[method, attribute] : { std::pair<QByteArray, QString> { "Anno", u"anti-aliasing None"_s },
                                             { "AnSt", u"anti-aliasing Strong"_s } }) {
        QTemporaryDir dir;
        const QString psd = writeText(dir.path(), [](QByteArray d) { return d; }, method);
        QVERIFY(!psd.isEmpty());
        CHECK_EXPORT(psd, QString::fromLatin1(TextName), "<Text style={styles.style1}", QStringList { attribute });
    }
}

// Sharp is ordinary smoothing: nothing to report
void tst_PsdExporterReactNativeSilent::sharpAntiAliasingIsNative()
{
    QTemporaryDir dir;
    const QString psd = writeText(dir.path(), [](QByteArray d) { return d; });
    QVERIFY(!psd.isEmpty());
    QTemporaryDir out;
    const PA::ExportResult r = PA::exportWith(PA::ReactNative, psd, &out);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY(!PA::isReported(PA::readUnsupportedReport(out.path()), QString::fromLatin1(TextName)));
}

void tst_PsdExporterReactNativeSilent::ligatures()
{
    QTemporaryDir dir;
    const QString psd = writeText(dir.path(), [](QByteArray d) {
        return editEngine(d, "AutoKerning", "/Ligatures\nfalse\n");
    });
    QVERIFY(!psd.isEmpty());
    CHECK_EXPORT(psd, QString::fromLatin1(TextName), "<Text style={styles.style1}", QStringList { u"ligatures"_s });
}

void tst_PsdExporterReactNativeSilent::paragraphIndentAndSpacing()
{
    QTemporaryDir dir;
    const QString psd = writeText(dir.path(), [](QByteArray d) {
        return editEngine(d, "Justification", "/FirstLineIndent\n12.0\n/SpaceBefore\n6.0\n");
    });
    QVERIFY(!psd.isEmpty());
    CHECK_EXPORT(psd, QString::fromLatin1(TextName), "<Text style={styles.style1}",
                 (QStringList { u"paragraph indent"_s, u"paragraph spacing"_s }));
}

void tst_PsdExporterReactNativeSilent::justifiedLastLine()
{
    QTemporaryDir dir;
    const QString psd = writeText(dir.path(), [](QByteArray d) {
        // Justification 0 (left) -> 6 (justify all)
        qsizetype i = d.indexOf("/Justification\n");
        if (i < 0)
            return QByteArray();
        i += 15;
        while (i < d.size() && d.at(i) == '\t')
            ++i;
        d[i] = '6';
        return d;
    });
    QVERIFY(!psd.isEmpty());
    CHECK_EXPORT(psd, QString::fromLatin1(TextName), "<Text style={styles.style1}", QStringList { u"justified last line"_s });
}

QTEST_MAIN(tst_PsdExporterReactNativeSilent)
#include "tst_psdexporter_reactnative_silent.moc"
