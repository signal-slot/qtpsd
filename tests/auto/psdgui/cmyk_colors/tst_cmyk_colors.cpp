// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdCore/QPsdOglwEffect>
#include <QtPsdCore/QPsdVectorStrokeData>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdImageLayerItem>
#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdGui/private/qpsddescriptorcolor_p.h>

#include <QtCore/QBuffer>
#include <QtCore/QCborMap>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;

// Solid colours of a CMYK document that are not layer pixels (solid fills,
// vector strokes and layer-effect colours) must be the colour Photoshop
// shows: their CMYK values taken through the document ICC profile, not a
// plain CMYK->RGB formula.
//
// Truth: psb/cmyk.psb (Photoshop-authored, CMYK) holds a shape whose solid
// fill is a CMYK colour descriptor; the Photoshop-merged Image Data at the
// centre of the shape is that colour as Photoshop composited it. The same
// CMYK descriptor is put into Photoshop-authored effect and stroke
// descriptors (drop shadow, colour overlay, inner glow, satin, stroke
// effect, vector stroke, taken from psd-zoo files) on that layer, and every
// colour PsdGui exposes for them must match the composite pixel.
class tst_CmykColors : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void effectAndStrokeColors();
    void rgbDocumentUnchanged();

private:
    QPsdParser m_cmyk;
    QPsdLayerRecord m_shapeRecord;
    QPsdDescriptor m_cmykColor;   // 'Clr ' of the shape's SoCo, class CMYC
    QColor m_truth;               // Photoshop composite at the shape centre
};

static QString zoo(const QString &file)
{
    return QStringLiteral(PSD_ZOO_DIR) + u'/' + file;
}

static QList<QPsdLayerRecord> records(const QPsdParser &parser)
{
    return parser.layerAndMaskInformation().layerInfo().records();
}

// The first enabled lfx2 entry 'key' of a Photoshop-authored psd-zoo file
static QPsdDescriptor effectDescriptor(const QString &file, const QByteArray &key)
{
    QPsdParser parser;
    parser.load(zoo(file));
    for (const auto &record : records(parser)) {
        const auto ali = record.additionalLayerInformation();
        if (!ali.contains("lfx2"))
            continue;
        const auto fx = ali.value("lfx2").value<QPsdDescriptor>().data();
        if (fx.contains(key))
            return fx.value(key).value<QPsdDescriptor>();
    }
    return QPsdDescriptor();
}

static bool close(const QColor &a, const QColor &b, int tolerance = 3)
{
    return qAbs(a.red() - b.red()) <= tolerance && qAbs(a.green() - b.green()) <= tolerance
        && qAbs(a.blue() - b.blue()) <= tolerance;
}

void tst_CmykColors::initTestCase()
{
    const QString path = zoo(u"psb/cmyk.psb"_s);
    if (!QFileInfo::exists(path))
        QSKIP("psd-zoo submodule is not checked out");
    m_cmyk.load(path);
    QCOMPARE(m_cmyk.fileHeader().colorMode(), QPsdFileHeader::CMYK);
    QVERIFY(!m_cmyk.iccProfile().isEmpty());

    const QImage composite = QtPsdGui::imageDataToImage(m_cmyk.imageData(), m_cmyk.fileHeader(),
                                                        m_cmyk.colorModeData(), m_cmyk.iccProfile());
    QVERIFY(!composite.isNull());

    for (const auto &record : records(m_cmyk)) {
        const auto ali = record.additionalLayerInformation();
        if (!ali.contains("SoCo"))
            continue;
        const auto clr = ali.value("SoCo").value<QPsdDescriptor>().data().value("Clr ").value<QPsdDescriptor>();
        if (!QtPsdGui::descriptorCmykColor(clr).isValid())
            continue;
        m_shapeRecord = record;
        m_cmykColor = clr;
        m_truth = composite.pixelColor(record.rect().center());
        break;
    }
    QVERIFY2(m_cmykColor.data().contains("Cyn "), "no CMYK solid fill in psb/cmyk.psb");
    QCOMPARE(m_truth.alpha(), 255);

    // The plain formula is visibly off: the test can tell them apart
    const QColor naive = QtPsdGui::descriptorCmykColor(m_cmykColor).toRgb();
    QVERIFY2(!close(naive, m_truth, 10),
             qPrintable(u"plain CMYK %1 is already Photoshop's %2"_s.arg(naive.name(), m_truth.name())));
    // The shared conversion is the colour Photoshop composited
    const QColor converted = QtPsdGui::cmykColorThroughProfile(
        QtPsdGui::descriptorCmykColor(m_cmykColor), QColorSpace::fromIccProfile(m_cmyk.iccProfile()));
    QVERIFY2(close(converted, m_truth),
             qPrintable(u"converted %1 vs Photoshop %2"_s.arg(converted.name(), m_truth.name())));
}

void tst_CmykColors::effectAndStrokeColors()
{
    // Photoshop-authored descriptors, recoloured with the CMYK colour
    struct Source { QByteArray key; QString file; } sources[] = {
        { "DrSh", u"effect/drop_shadow.psd"_s },
        { "SoFi", u"effect/color_overlay.psd"_s },
        { "IrGl", u"effect/inner_glow.psd"_s },
        { "ChFX", u"effect/satin.psd"_s },
        { "FrFX", u"effect/stroke_effect.psd"_s },
    };
    QHash<QByteArray, QVariant> fx;
    for (const auto &source : sources) {
        QPsdDescriptor descriptor = effectDescriptor(source.file, source.key);
        auto data = descriptor.data();
        QVERIFY2(data.contains("Clr "), qPrintable(source.file));
        QVERIFY2(data.value("enab").toBool(), qPrintable(source.file));
        data.insert("Clr ", QVariant::fromValue(m_cmykColor));
        descriptor.setData(data);
        fx.insert(source.key, QVariant::fromValue(descriptor));
    }
    QPsdDescriptor lfx2;
    lfx2.setClassID("null");
    lfx2.setData(fx);

    // Vector stroke of a Photoshop-authored shape, with the CMYK colour
    QPsdVectorStrokeData vstk;
    {
        QPsdParser parser;
        parser.load(zoo(u"shape/vector_stroke.psd"_s));
        QPsdDescriptor strokeDescriptor;
        for (const auto &record : records(parser)) {
            const auto ali = record.additionalLayerInformation();
            if (ali.contains("vstk") && ali.value("vstk").value<QPsdVectorStrokeData>().strokeEnabled()) {
                strokeDescriptor = ali.value("vstk").value<QPsdVectorStrokeData>().descriptor();
                break;
            }
        }
        auto data = strokeDescriptor.data();
        QVERIFY(data.contains("strokeStyleContent"));
        QPsdDescriptor content = data.value("strokeStyleContent").value<QPsdDescriptor>();
        auto contentData = content.data();
        QVERIFY(contentData.contains("Clr "));
        contentData.insert("Clr ", QVariant::fromValue(m_cmykColor));
        content.setData(contentData);
        data.insert("strokeStyleContent", QVariant::fromValue(content));
        strokeDescriptor.setData(data);

        QByteArray bytes;
        QBuffer buffer(&bytes);
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        const char version[4] = { 0, 0, 0, 16 };
        buffer.write(version, 4);
        strokeDescriptor.write(&buffer);
        buffer.close();
        QVERIFY(buffer.open(QIODevice::ReadOnly));
        vstk = QPsdVectorStrokeData(&buffer, quint32(bytes.size()));
        QVERIFY(vstk.strokeEnabled());
    }

    QPsdLayerRecord record = m_shapeRecord;
    auto ali = record.additionalLayerInformation();
    ali.insert("lfx2", QVariant::fromValue(lfx2));
    ali.insert("vstk", QVariant::fromValue(vstk));
    record.setAdditionalLayerInformation(ali);

    QPsdShapeLayerItem item(record);
    item.setIccProfile(m_cmyk.iccProfile());

    auto check = [&](const char *what, const QColor &color) {
        QVERIFY2(color.isValid(), what);
        QVERIFY2(close(color, m_truth),
                 qPrintable(u"%1: %2 vs Photoshop %3"_s.arg(QLatin1StringView(what), color.name(), m_truth.name())));
    };

    check("solid fill", item.brush().color());
    check("vector stroke", item.pen().color());
    check("drop shadow", QColor(item.dropShadow().value("color"_L1).toString()));
    check("inner glow", QColor(item.innerGlow().value("color"_L1).toString()));
    check("satin", QColor(item.satin().value("color"_L1).toString()));
    QVERIFY(item.border());
    check("stroke effect", item.border()->color());
    QCOMPARE(item.borders().size(), 1);
    check("stroke effect (borders)", item.borders().first()->color());
    int overlays = 0;
    for (const auto &effect : item.effects()) {
        if (effect.metaType() != QMetaType::fromType<QPsdSofiEffect>())
            continue;
        check("color overlay", QColor(effect.value<QPsdSofiEffect>().nativeColor()));
        ++overlays;
    }
    QCOMPARE(overlays, 1);
}

// RGB colours are left as they were decoded
void tst_CmykColors::rgbDocumentUnchanged()
{
    const QString path = zoo(u"effect/drop_shadow.psd"_s);
    if (!QFileInfo::exists(path))
        QSKIP("psd-zoo submodule is not checked out");
    QPsdParser parser;
    parser.load(path);
    int checked = 0;
    for (const auto &record : records(parser)) {
        const auto ali = record.additionalLayerInformation();
        if (!ali.contains("lfx2"))
            continue;
        const auto drsh = ali.value("lfx2").value<QPsdDescriptor>().data().value("DrSh").value<QPsdDescriptor>();
        if (!drsh.data().value("enab").toBool())
            continue;
        const QColor expected = QtPsdGui::descriptorColor(drsh.data().value("Clr "));
        QPsdImageLayerItem item(record);
        item.setIccProfile(parser.iccProfile());
        QCOMPARE(item.dropShadow().value("color"_L1).toString(), expected.name());
        ++checked;
    }
    QVERIFY(checked > 0);
}

QTEST_MAIN(tst_CmykColors)
#include "tst_cmyk_colors.moc"
