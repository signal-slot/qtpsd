// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/qpsdblend.h>
#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdLayerInfo>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdVectorStrokeData>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;

// Blend modes written in layer-effect descriptors of the Photoshop-authored
// psd-zoo files. Photoshop writes the "BlnM" enum either as a four-character
// code ("Mltp") or, in newer versions, as the string ID ("multiply"); both
// must map to the same mode. The corpus rows list every value found in
// psd-zoo (psd and psb) with the repository's own parser.
class tst_BlendModes : public QObject
{
    Q_OBJECT
private slots:
    void names_data();
    void names();
    void unknownStaysInvalid();
    void corpusValues();
    void descriptors_data();
    void descriptors();
    void strokeBlendMode();
};

void tst_BlendModes::names_data()
{
    QTest::addColumn<QByteArray>("name");
    QTest::addColumn<int>("mode");
    using namespace QPsdBlend;
    // Adobe's BlendMode constants: four-character code and string ID
    const struct { const char *code; const char *id; Mode mode; } rows[] = {
        { "Nrml", "normal", Normal },
        { "Dslv", "dissolve", Dissolve },
        { "Drkn", "darken", Darken },
        { "Mltp", "multiply", Multiply },
        { "CBrn", "colorBurn", ColorBurn },
        { nullptr, "linearBurn", LinearBurn },
        { nullptr, "darkerColor", DarkerColor },
        { "Lghn", "lighten", Lighten },
        { "Scrn", "screen", Screen },
        { "CDdg", "colorDodge", ColorDodge },
        { nullptr, "linearDodge", LinearDodge },
        { nullptr, "lighterColor", LighterColor },
        { "Ovrl", "overlay", Overlay },
        { "SftL", "softLight", SoftLight },
        { "HrdL", "hardLight", HardLight },
        { nullptr, "vividLight", VividLight },
        { nullptr, "linearLight", LinearLight },
        { nullptr, "pinLight", PinLight },
        { nullptr, "hardMix", HardMix },
        { "Dfrn", "difference", Difference },
        { "Xclu", "exclusion", Exclusion },
        { nullptr, "blendSubtraction", Subtract },
        { nullptr, "blendDivide", Divide },
        { "H   ", "hue", Hue },
        { "Strt", "saturation", Saturation },
        { "Clr ", "color", Color },
        { "Lmns", "luminosity", Luminosity },
        { nullptr, "passThrough", PassThrough },
    };
    for (const auto &r : rows) {
        if (r.code)
            QTest::newRow(r.code) << QByteArray(r.code) << int(r.mode);
        QTest::newRow(r.id) << QByteArray(r.id) << int(r.mode);
    }
}

void tst_BlendModes::names()
{
    QFETCH(QByteArray, name);
    QFETCH(int, mode);
    QCOMPARE(int(QPsdBlend::from(name)), mode);
}

void tst_BlendModes::unknownStaysInvalid()
{
    // A string that is not one of Adobe's documented names is not guessed
    QCOMPARE(QPsdBlend::from("bogus"), QPsdBlend::Invalid);
    QCOMPARE(QPsdBlend::from("Multiply"), QPsdBlend::Invalid);
    QCOMPARE(QPsdBlend::from(QByteArray()), QPsdBlend::Invalid);
}

namespace {
struct Found { QByteArray path, value; QString file, layer; };
QList<Found> g_found;
QString g_file, g_layer;

void walk(const QVariant &v, const QByteArray &path);
void walkDescriptor(const QHash<QByteArray, QVariant> &h, const QByteArray &path)
{
    for (auto it = h.begin(); it != h.end(); ++it) {
        const QByteArray p = path + '/' + it.key();
        if (it.value().metaType() == QMetaType::fromType<QPsdEnum>()) {
            const auto e = it.value().value<QPsdEnum>();
            if (e.type() == "BlnM")
                g_found.append({ p, e.value(), g_file, g_layer });
        } else {
            walk(it.value(), p);
        }
    }
}
void walk(const QVariant &v, const QByteArray &path)
{
    if (v.metaType() == QMetaType::fromType<QPsdDescriptor>())
        walkDescriptor(v.value<QPsdDescriptor>().data(), path);
    else if (v.metaType() == QMetaType::fromType<QPsdVectorStrokeData>())
        walkDescriptor(v.value<QPsdVectorStrokeData>().descriptor().data(), path);
    else if (v.metaType().id() == QMetaType::QVariantList)
        for (const auto &x : v.toList())
            walk(x, path);
}

QDir zooDir()
{
    return QDir(QFINDTESTDATA("../../3rdparty/psd-zoo"));
}

// Every "BlnM" enum of every layer of every psd-zoo file (psd and psb)
QList<Found> scanCorpus()
{
    static QList<Found> cached;
    static bool done = false;
    if (done)
        return cached;
    done = true;
    const QDir zoo = zooDir();
    if (!zoo.exists() || zoo.path().isEmpty())
        return cached;
    g_found.clear();
    QDirIterator it(zoo.path(), { "*.psd", "*.psb" }, QDir::Files, QDirIterator::Subdirectories);
    QStringList files;
    while (it.hasNext())
        files << it.next();
    files.sort();
    for (const auto &f : files) {
        g_file = zoo.relativeFilePath(f);
        QPsdParser parser;
        parser.load(f);
        const auto lm = parser.layerAndMaskInformation();
        for (const auto &r : lm.layerInfo().records()) {
            g_layer = r.name();
            const auto ai = r.additionalLayerInformation();
            for (auto i = ai.begin(); i != ai.end(); ++i)
                walk(i.value(), i.key());
        }
    }
    cached = g_found;
    return cached;
}

// The meaning of every value found in the corpus, from Adobe's names. A new
// value that is not listed fails corpusValues(): map it, or report it.
const QHash<QByteArray, QPsdBlend::Mode> &knownValues()
{
    static const QHash<QByteArray, QPsdBlend::Mode> known = {
        { "Nrml", QPsdBlend::Normal },     { "normal", QPsdBlend::Normal },
        { "Mltp", QPsdBlend::Multiply },   { "multiply", QPsdBlend::Multiply },
        { "Scrn", QPsdBlend::Screen },     { "screen", QPsdBlend::Screen },
        { "Ovrl", QPsdBlend::Overlay },
    };
    return known;
}
} // namespace

void tst_BlendModes::corpusValues()
{
    const auto found = scanCorpus();
    if (found.isEmpty())
        QSKIP("psd-zoo is not checked out");
    QStringList unmapped, unknown;
    for (const auto &f : found) {
        if (QPsdBlend::from(f.value) == QPsdBlend::Invalid)
            unmapped << u"%1 %2 %3"_s.arg(f.file, QString::fromLatin1(f.path), QString::fromLatin1(f.value));
        else if (!knownValues().contains(f.value))
            unknown << QString::fromLatin1(f.value);
    }
    QVERIFY2(unmapped.isEmpty(), qPrintable("unmapped blend modes:\n" + unmapped.join('\n')));
    QVERIFY2(unknown.isEmpty(), qPrintable("add to knownValues(): " + unknown.join(' ')));
    for (const auto &f : found)
        QCOMPARE(QPsdBlend::from(f.value), knownValues().value(f.value));
}

void tst_BlendModes::descriptors_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QByteArray>("path");
    QTest::addColumn<QByteArray>("value");
    QTest::addColumn<int>("mode");

    // The string-ID descriptors of psd-zoo: the enabled black drop shadows of the
    // two files of the finding, the disabled stored effect sets of the others
    const char *const files[] = {
        "adjustment/grain_blend_overlay.psd",
        "effect/gradient_overlay_classic.psd",
        "effect/gradient_overlay_linear.psd",
        "effect/gradient_overlay_perceptual.psd",
        "effect/gradient_overlay_perceptual_radial.psd",
        "effect/gradient_overlay_smooth.psd",
        "effect/gradient_overlay_stripes.psd",
        "effect/pattern_overlay_angle.psd",
        "effect/stroke_gradient_smooth.psd",
        "effect/stroke_gradient_stripes.psd",
        "effect/stroke_pattern_angle.psd",
        "psb/text_and_effects.psb",
        "text/list_bullet_with_effect.psd",
    };
    const struct { const char *path; const char *value; QPsdBlend::Mode mode; } rows[] = {
        { "lfx2/ChFX/Md  ", "multiply", QPsdBlend::Multiply },
        { "lfx2/IrGl/Md  ", "screen", QPsdBlend::Screen },
        { "lfx2/OrGl/Md  ", "screen", QPsdBlend::Screen },
        { "lfx2/ebbl/hglM", "screen", QPsdBlend::Screen },
        { "lfx2/ebbl/sdwM", "multiply", QPsdBlend::Multiply },
    };
    for (const auto *file : files)
        for (const auto &r : rows)
            QTest::addRow("%s %s", file, r.path) << QString::fromLatin1(file) << QByteArray(r.path)
                                                 << QByteArray(r.value) << int(r.mode);
    for (const auto *file : { "psb/text_and_effects.psb", "text/list_bullet_with_effect.psd" })
        QTest::addRow("%s DrSh", file) << QString::fromLatin1(file) << QByteArray("lfx2/DrSh/Md  ")
                                       << QByteArray("multiply") << int(QPsdBlend::Multiply);
}

void tst_BlendModes::descriptors()
{
    QFETCH(QString, file);
    QFETCH(QByteArray, path);
    QFETCH(QByteArray, value);
    QFETCH(int, mode);

    const auto found = scanCorpus();
    if (found.isEmpty())
        QSKIP("psd-zoo is not checked out");
    int n = 0;
    for (const auto &f : found) {
        if (f.file != file || f.path != path)
            continue;
        ++n;
        QCOMPARE(f.value, value);
        QCOMPARE(int(QPsdBlend::from(f.value)), mode);
    }
    QVERIFY2(n > 0, "descriptor not found in the file");
}

void tst_BlendModes::strokeBlendMode()
{
    // QPsdVectorStrokeData parses the descriptor's "strokeStyleBlendMode" enum
    const QDir zoo = zooDir();
    if (!zoo.exists())
        QSKIP("psd-zoo is not checked out");
    int n = 0;
    QDirIterator it(zoo.path(), { "*.psd", "*.psb" }, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QPsdParser parser;
        parser.load(it.next());
        for (const auto &r : parser.layerAndMaskInformation().layerInfo().records()) {
            const auto ai = r.additionalLayerInformation();
            if (!ai.contains("vstk"))
                continue;
            const auto vstk = ai.value("vstk").value<QPsdVectorStrokeData>();
            const auto value = vstk.descriptor().data().value("strokeStyleBlendMode").value<QPsdEnum>().value();
            QVERIFY(knownValues().contains(value));
            QCOMPARE(vstk.strokeStyleBlendMode(), knownValues().value(value));
            ++n;
        }
    }
    QVERIFY(n > 0);
}

QTEST_MAIN(tst_BlendModes)
#include "tst_blendmodes.moc"
