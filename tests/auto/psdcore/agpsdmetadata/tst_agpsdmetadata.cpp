// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/qpsdblend.h>
#include <QtPsdCore/qpsdsectiondividersetting.h>
#include <QtTest/QtTest>

// Compares the parsed document and layer properties of every ag-psd read case
// with the expectations in the case's data.json: document size, channels,
// depth and colour mode; per layer name, bounds, opacity, fill opacity, blend
// mode, hidden, clipping and the group nesting.
//
// Known mismatches are listed in knownFailures() as "case|field" and marked
// with QEXPECT_FAIL; a listed mismatch that is fixed (XPASS) fails the test so
// the list is kept current.

namespace {

struct Node {
    bool isGroup = false;
    int depth = 0;
    QString name;
    QRect rect;
    int opacity = 255;       // 0-255
    double fillOpacity = 1;
    QString blend;
    bool hidden = false;
    bool clipping = false;
};

const QHash<QString, QString> &knownFailures()
{
    static const QHash<QString, QString> f = {
        // 16/32-bit documents keep their layers in the document-level Lr16 / Lr32
        // block; the layer info section is empty (src/psdcore/qpsdlayerandmaskinformation.cpp:40).
        { "16bits|layerCount", "layers of 16/32-bit files live in Lr16/Lr32, not parsed as layer info" },
        // 16/32-bit documents keep their layers in the document-level Lr16 / Lr32
        // block; the layer info section is empty (src/psdcore/qpsdlayerandmaskinformation.cpp:40).
        { "32bits|layerCount", "layers of 16/32-bit files live in Lr16/Lr32, not parsed as layer info" },
        { "artboards|blendMode", "group blend mode is in the lsct/lsdk key, the record header says norm (QPsdLayerRecord::blendMode, qpsdlayerrecord.cpp)" },
        { "group-drop-shadows|blendMode", "group blend mode is in the lsct/lsdk key, the record header says norm (QPsdLayerRecord::blendMode, qpsdlayerrecord.cpp)" },
        { "groups|blendMode", "group blend mode is in the lsct/lsdk key, the record header says norm (QPsdLayerRecord::blendMode, qpsdlayerrecord.cpp)" },
        { "linked-layers|blendMode", "group blend mode is in the lsct/lsdk key, the record header says norm (QPsdLayerRecord::blendMode, qpsdlayerrecord.cpp)" },
        { "pass-through|blendMode", "group blend mode is in the lsct/lsdk key, the record header says norm (QPsdLayerRecord::blendMode, qpsdlayerrecord.cpp)" },
        { "text-bug|blendMode", "group blend mode is in the lsct/lsdk key, the record header says norm (QPsdLayerRecord::blendMode, qpsdlayerrecord.cpp)" },
    };
    return f;
}

QString blendName(QPsdBlend::Mode m)
{
    static const QHash<int, QString> names = {
        { QPsdBlend::PassThrough, "pass through" }, { QPsdBlend::Normal, "normal" },
        { QPsdBlend::Dissolve, "dissolve" }, { QPsdBlend::Darken, "darken" },
        { QPsdBlend::Multiply, "multiply" }, { QPsdBlend::ColorBurn, "color burn" },
        { QPsdBlend::LinearBurn, "linear burn" }, { QPsdBlend::DarkerColor, "darker color" },
        { QPsdBlend::Lighten, "lighten" }, { QPsdBlend::Screen, "screen" },
        { QPsdBlend::ColorDodge, "color dodge" }, { QPsdBlend::LinearDodge, "linear dodge" },
        { QPsdBlend::LighterColor, "lighter color" }, { QPsdBlend::Overlay, "overlay" },
        { QPsdBlend::SoftLight, "soft light" }, { QPsdBlend::HardLight, "hard light" },
        { QPsdBlend::VividLight, "vivid light" }, { QPsdBlend::LinearLight, "linear light" },
        { QPsdBlend::PinLight, "pin light" }, { QPsdBlend::HardMix, "hard mix" },
        { QPsdBlend::Difference, "difference" }, { QPsdBlend::Exclusion, "exclusion" },
        { QPsdBlend::Subtract, "subtract" }, { QPsdBlend::Divide, "divide" },
        { QPsdBlend::Hue, "hue" }, { QPsdBlend::Saturation, "saturation" },
        { QPsdBlend::Color, "color" }, { QPsdBlend::Luminosity, "luminosity" },
    };
    return names.value(m, QStringLiteral("invalid"));
}

void flattenJson(const QJsonArray &children, int depth, QList<Node> &out)
{
    for (const auto &v : children) {
        const auto o = v.toObject();
        Node n;
        n.isGroup = o.contains("children");
        n.depth = depth;
        n.name = o["name"].toString();
        n.rect = QRect(QPoint(o["left"].toInt(), o["top"].toInt()),
                       QPoint(o["right"].toInt() - 1, o["bottom"].toInt() - 1));
        n.opacity = qRound(o.value("opacity").toDouble(1.0) * 255);
        n.fillOpacity = o.value("fillOpacity").toDouble(1.0);
        n.blend = o["blendMode"].toString();
        n.hidden = o["hidden"].toBool();
        n.clipping = o["clipping"].toBool();
        out.append(n);
        if (n.isGroup)
            flattenJson(o["children"].toArray(), depth + 1, out);
    }
}

// Records are stored bottom-to-top like ag-psd's children arrays. A group's
// end marker (bounding section divider) precedes its children and the group
// header record follows them. The tree is rebuilt with a stack and flattened
// in pre-order (group first, then its children).
struct Tree {
    Node node;
    QList<Tree> children;
};

void flattenTree(const QList<Tree> &trees, int depth, QList<Node> &out)
{
    for (const auto &t : trees) {
        Node n = t.node;
        n.depth = depth;
        out.append(n);
        flattenTree(t.children, depth + 1, out);
    }
}

QList<Node> flattenParsed(const QList<QPsdLayerRecord> &records)
{
    QList<QList<Tree>> stack;
    stack.append(QList<Tree>());
    for (const auto &r : records) {
        const auto ali = r.additionalLayerInformation();
        QPsdSectionDividerSetting::Type type = QPsdSectionDividerSetting::AnyOtherTypeOfLayer;
        if (ali.contains("lsdk"))
            type = ali.value("lsdk").value<QPsdSectionDividerSetting>().type();
        else if (ali.contains("lsct"))
            type = ali.value("lsct").value<QPsdSectionDividerSetting>().type();
        if (type == QPsdSectionDividerSetting::BoundingSectionDivider) {
            stack.append(QList<Tree>());
            continue;
        }
        Tree t;
        Node &n = t.node;
        n.isGroup = type == QPsdSectionDividerSetting::OpenFolder
                 || type == QPsdSectionDividerSetting::ClosedFolder;
        n.name = ali.contains("luni") ? ali.value("luni").toString()
                                      : QString::fromUtf8(r.name());
        n.rect = r.rect();
        n.opacity = r.opacity();
        n.fillOpacity = ali.contains("iOpa") ? ali.value("iOpa").toDouble() / 255.0 : 1.0;
        n.blend = blendName(r.blendMode());
        // Bit 1 of the record flags is the "hidden" bit.
        n.hidden = r.flags() & 0x02;
        n.clipping = r.clipping() == QPsdLayerRecord::NonBase;
        if (n.isGroup && stack.size() > 1)
            t.children = stack.takeLast();
        stack.last().append(t);
    }
    // Unbalanced markers: fold what is left into the top level.
    while (stack.size() > 1) {
        const auto l = stack.takeLast();
        stack.last().append(l);
    }
    QList<Node> out;
    flattenTree(stack.first(), 0, out);
    return out;
}

} // namespace

class tst_AgPsdMetadata : public QObject
{
    Q_OBJECT

private slots:
    void metadata_data();
    void metadata();
    void isVisibleMatchesHiddenFlag();

private:
    QString caseName;
    void check(bool ok, const char *field, const QString &message);
};

void tst_AgPsdMetadata::check(bool ok, const char *field, const QString &message)
{
    const QString key = caseName + QLatin1Char('|') + QLatin1String(field);
    const auto reason = knownFailures().value(key);
    if (!reason.isEmpty()) {
        QEXPECT_FAIL("", qPrintable(reason), Continue);
    }
    QVERIFY2(ok, qPrintable(key + QLatin1String(": ") + message));
}

void tst_AgPsdMetadata::metadata_data()
{
    QTest::addColumn<QString>("dir");
    const QString root = QFINDTESTDATA("../../3rdparty/ag-psd/test/read");
    if (root.isEmpty())
        QSKIP("ag-psd submodule not available");
    const QDir readDir(root);
    for (const auto &name : readDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        const QString dir = readDir.filePath(name);
        if (QFileInfo::exists(dir + "/src.psd") && QFileInfo::exists(dir + "/data.json"))
            QTest::newRow(qPrintable(name)) << dir;
    }
}

void tst_AgPsdMetadata::metadata()
{
    QFETCH(QString, dir);
    caseName = QDir(dir).dirName();

    QFile jf(dir + "/data.json");
    QVERIFY(jf.open(QIODevice::ReadOnly));
    QJsonParseError err;
    const auto doc = QJsonDocument::fromJson(jf.readAll(), &err);
    QVERIFY2(doc.isObject(), qPrintable(err.errorString()));
    const auto root = doc.object();

    QPsdParser parser;
    parser.load(dir + "/src.psd");
    const auto header = parser.fileHeader();

    check(header.width() == quint32(root["width"].toInt()), "width",
          QString("%1 != %2").arg(header.width()).arg(root["width"].toInt()));
    check(header.height() == quint32(root["height"].toInt()), "height",
          QString("%1 != %2").arg(header.height()).arg(root["height"].toInt()));
    check(header.channels() == root["channels"].toInt(), "channels",
          QString("%1 != %2").arg(header.channels()).arg(root["channels"].toInt()));
    check(header.depth() == root["bitsPerChannel"].toInt(), "bitsPerChannel",
          QString("%1 != %2").arg(header.depth()).arg(root["bitsPerChannel"].toInt()));
    check(int(header.colorMode()) == root["colorMode"].toInt(), "colorMode",
          QString("%1 != %2").arg(int(header.colorMode())).arg(root["colorMode"].toInt()));

    QList<Node> expected;
    flattenJson(root["children"].toArray(), 0, expected);
    const auto actual = flattenParsed(parser.layerAndMaskInformation().layerInfo().records());

    check(expected.size() == actual.size(), "layerCount",
          QString("%1 != %2").arg(actual.size()).arg(expected.size()));
    if (expected.size() != actual.size())
        return;

    // Collect per-field failures across layers; one check per field.
    QHash<QByteArray, QString> bad;
    auto note = [&](const char *f, int i, const QString &got, const QString &want) {
        if (!bad.contains(f))
            bad.insert(f, QString("layer %1: got %2, expected %3").arg(i).arg(got, want));
    };
    for (int i = 0; i < expected.size(); ++i) {
        const auto &e = expected.at(i);
        const auto &a = actual.at(i);
        if (e.isGroup != a.isGroup) note("group", i, QString::number(a.isGroup), QString::number(e.isGroup));
        if (e.depth != a.depth) note("depth", i, QString::number(a.depth), QString::number(e.depth));
        if (e.name != a.name) note("name", i, a.name, e.name);
        if (e.rect != a.rect && !(e.rect.isEmpty() && a.rect.isEmpty()))
            note("rect", i, QDebug::toString(a.rect), QDebug::toString(e.rect));
        if (e.opacity != a.opacity) note("opacity", i, QString::number(a.opacity), QString::number(e.opacity));
        if (!qFuzzyCompare(e.fillOpacity + 1, a.fillOpacity + 1) && qAbs(e.fillOpacity - a.fillOpacity) > 1.0 / 255)
            note("fillOpacity", i, QString::number(a.fillOpacity), QString::number(e.fillOpacity));
        if (e.blend != a.blend) note("blendMode", i, a.blend, e.blend);
        if (e.hidden != a.hidden) note("hidden", i, QString::number(a.hidden), QString::number(e.hidden));
        if (e.clipping != a.clipping) note("clipping", i, QString::number(a.clipping), QString::number(e.clipping));
    }
    static const char *const fields[] = { "group", "depth", "name", "rect", "opacity",
                                          "fillOpacity", "blendMode", "hidden", "clipping" };
    for (const char *f : fields)
        check(!bad.contains(f), f, bad.value(f));
}

// QPsdLayerRecord::isVisible() returns the raw "hidden" bit (flags & 2), so it
// is true for hidden layers.
void tst_AgPsdMetadata::isVisibleMatchesHiddenFlag()
{
    const QString psd = QFINDTESTDATA("../../3rdparty/ag-psd/test/read/layers/src.psd");
    if (psd.isEmpty())
        QSKIP("ag-psd submodule not available");
    QPsdParser parser;
    parser.load(psd);
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    QVERIFY(!records.isEmpty());
    const auto &r = records.first(); // a visible layer
    QVERIFY(!(r.flags() & 0x02));
    QEXPECT_FAIL("", "isVisible() returns flags & 0x02 (the hidden bit); qpsdlayerrecord.cpp:152", Continue);
    QVERIFY(r.isVisible());
}

QTEST_GUILESS_MAIN(tst_AgPsdMetadata)
#include "tst_agpsdmetadata.moc"
