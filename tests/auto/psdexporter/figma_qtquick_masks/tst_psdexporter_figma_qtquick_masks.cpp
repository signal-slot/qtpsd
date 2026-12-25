// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "figmasynthetic.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Exports the synthetic mask document (masks.json) with the QtQuick exporter
// and no export hints, and checks the generated QML text (no rendering, no
// pixel probes): every masked node is clipped natively, with a MultiEffect
// whose maskSource is a Rectangle with radius or a Shape path, and no
// image is written other than the fixture's own image fills.
class tst_PsdExporterFigmaQtQuickMasks : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void imageInstanceUniformRadius();
    void perCornerRadiiClip();
    void circularClip();
    void outlineFrameStroke();
    void vectorMaskNode();
    void noExtraImages();

private:
    // The element (balanced braces) that contains the line "id: <id>"
    QString elementWithId(const QString &id) const
    {
        const int at = m_qml.indexOf(u"id: "_s + id + u"\n"_s);
        if (at < 0)
            return {};
        int begin = m_qml.lastIndexOf(u'{', at);
        int depth = 1, i = begin + 1;
        for (; i < m_qml.size() && depth > 0; ++i)
            depth += m_qml[i] == u'{' ? 1 : m_qml[i] == u'}' ? -1 : 0;
        return m_qml.mid(begin, i - begin);
    }
    // The Item whose MultiEffect uses maskSource: id, from "Item {" to its end
    QString maskedItem(const QString &id) const
    {
        const int eff = m_qml.indexOf(u"maskSource: "_s + id + u"\n"_s);
        if (eff < 0)
            return {};
        const int at = m_qml.lastIndexOf(u"Item {"_s, m_qml.lastIndexOf(u"id: "_s + id, eff));
        int begin = m_qml.indexOf(u'{', at);
        int depth = 1, i = begin + 1;
        for (; i < m_qml.size() && depth > 0; ++i)
            depth += m_qml[i] == u'{' ? 1 : m_qml[i] == u'}' ? -1 : 0;
        return m_qml.mid(begin, i - begin);
    }
    QStringList maskIds() const
    {
        QStringList ids;
        const QRegularExpression re(u"id: (_vmask_\\d+)\n"_s);
        for (auto it = re.globalMatch(m_qml); it.hasNext();)
            ids << it.next().captured(1);
        return ids;
    }
    static QJsonObject find(const QJsonObject &o, const QString &name)
    {
        if (o["name"_L1].toString() == name)
            return o;
        for (const auto &c : o["children"_L1].toArray()) {
            const auto f = find(c.toObject(), name);
            if (!f.isEmpty())
                return f;
        }
        return {};
    }
    // The mask of the masked node: its mask element and its masked Item
    struct Clip { QString mask, item; };
    Clip clipOf(int n) const
    {
        const auto ids = maskIds();
        if (n >= ids.size())
            return {};
        return { elementWithId(ids[n]), maskedItem(ids[n]) };
    }
    static int count(const QString &s, const QString &sub) { return int(s.count(sub)); }

    QJsonObject m_doc;
    QTemporaryDir m_images;
    QTemporaryDir m_out;
    QString m_qml;
    QStringList m_warnings;
};

static QStringList *s_warnings = nullptr;
static QtMessageHandler s_previous = nullptr;
static void collect(QtMsgType type, const QMessageLogContext &ctx, const QString &msg)
{
    if (s_warnings)
        s_warnings->append(msg);
    s_previous(type, ctx, msg);
}

void tst_PsdExporterFigmaQtQuickMasks::initTestCase()
{
    const QString jsonPath = QFINDTESTDATA("../../shared/figma_synthetic/masks.json");
    QVERIFY2(!jsonPath.isEmpty(), "masks.json not found");
    QFile f(jsonPath);
    QVERIFY(f.open(QIODevice::ReadOnly));
    m_doc = QJsonDocument::fromJson(f.readAll()).object()["document"_L1].toObject();
    QVERIFY(m_images.isValid());
    QVERIFY(m_out.isValid());
    QVERIFY(FigmaSynthetic::writeImages(m_images.path()));
    QVERIFY(QPsdImporterPlugin::plugin("figma"));
    QVERIFY(QPsdExporterPlugin::plugin("QtQuick"));

    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, jsonPath, m_images.path()));
    // no export hints: no folder gets an id
    s_warnings = &m_warnings;
    s_previous = qInstallMessageHandler(collect);
    const bool ok = FigmaSynthetic::exportWith("QtQuick", &model, m_out.path());
    qInstallMessageHandler(s_previous);
    s_warnings = nullptr;
    QVERIFY(ok);

    QFile qml(m_out.filePath(u"MainWindow.ui.qml"_s));
    QVERIFY(qml.open(QIODevice::ReadOnly));
    m_qml = QString::fromUtf8(qml.readAll());
    m_qml.replace(u"\r\n"_s, u"\n"_s); // Windows line endings
    // one clip per masked node, in document order: Photo Card, Corner Frame,
    // Circle Clip (Outline Frame and Mask Frame have none)
    QCOMPARE(maskIds().size(), 3);
}

// INSTANCE with an image fill and a uniform radius: the Item is a layer
// whose MultiEffect mask is a Rectangle with the node's radius.
void tst_PsdExporterFigmaQtQuickMasks::imageInstanceUniformRadius()
{
    const auto j = find(m_doc, u"Photo Card"_s);
    const auto clip = clipOf(0);
    QVERIFY(!clip.mask.isEmpty());
    QVERIFY(clip.mask.startsWith(u"{"_s));
    QVERIFY(m_qml.contains(u"Rectangle {\n"_s + QString(u"                id: _vmask_0"_s)));
    QVERIFY(clip.mask.contains(u"radius: %1\n"_s.arg(j["cornerRadius"_L1].toDouble())));
    QVERIFY(clip.mask.contains(u"visible: false"_s));
    QVERIFY(clip.mask.contains(u"layer.enabled: true"_s));
    QVERIFY(clip.item.contains(u"layer.enabled: true"_s));
    QVERIFY(clip.item.contains(u"layer.effect: MultiEffect {"_s));
    QVERIFY(clip.item.contains(u"maskEnabled: true"_s));
    // the image fill and the tag that sticks out are inside the clipped item
    QVERIFY(clip.item.contains(u"source: \"images/photo_card_image.png\""_s));
    QVERIFY(clip.item.contains(u"color: \"#ffe63333\""_s));
}

// FRAME with rectangleCornerRadii: different radii are a Shape path as the
// mask source, a PathCubic for each corner with a radius and none for the
// square one; the rectangle that sticks out is inside the clipped Item.
void tst_PsdExporterFigmaQtQuickMasks::perCornerRadiiClip()
{
    const auto j = find(m_doc, u"Corner Frame"_s);
    int rounded = 0;
    for (const auto &r : j["rectangleCornerRadii"_L1].toArray())
        rounded += r.toDouble() > 0;
    QCOMPARE(rounded, 3);
    const auto clip = clipOf(1);
    QVERIFY(!clip.mask.isEmpty());
    QVERIFY(m_qml.contains(u"Shape {\n                id: _vmask_1"_s));
    QVERIFY(clip.mask.contains(u"visible: false"_s));
    QVERIFY(clip.mask.contains(u"layer.enabled: true"_s));
    QVERIFY(clip.mask.contains(u"ShapePath {"_s));
    QCOMPARE(count(clip.mask, u"PathCubic {"_s), rounded);
    QVERIFY(clip.item.contains(u"layer.effect: MultiEffect {"_s));
    QVERIFY(clip.item.contains(u"maskEnabled: true"_s));
    QVERIFY(clip.item.contains(u"color: \"#ff3366e6\""_s)); // Sticking Rect
}

// Circular clip: a Rectangle with radius = size / 2 as the mask source. The
// frame fill is a Rectangle with the same radius in the clipped Item.
void tst_PsdExporterFigmaQtQuickMasks::circularClip()
{
    const auto j = find(m_doc, u"Circle Clip"_s);
    const qreal radius = j["cornerRadius"_L1].toDouble();
    QCOMPARE(radius, j["size"_L1].toObject()["x"_L1].toDouble() / 2);
    const auto clip = clipOf(2);
    QVERIFY(!clip.mask.isEmpty());
    QVERIFY(m_qml.contains(u"Rectangle {\n                id: _vmask_2"_s));
    QVERIFY(clip.mask.contains(u"radius: %1\n"_s.arg(radius)));
    QVERIFY(clip.mask.contains(u"visible: false"_s));
    QVERIFY(clip.item.contains(u"layer.effect: MultiEffect {"_s));
    QVERIFY(clip.item.contains(u"maskEnabled: true"_s));
    QCOMPARE(count(clip.item, u"radius: %1\n"_s.arg(radius)), 2); // mask and fill
}

// Rounded outline frame without clipsContent: no mask at all, the stroke is a
// transparent Rectangle with radius and border.
void tst_PsdExporterFigmaQtQuickMasks::outlineFrameStroke()
{
    const auto j = find(m_doc, u"Outline Frame"_s);
    QVERIFY(!j["clipsContent"_L1].toBool());
    const int at = m_qml.indexOf(u"text: \"Outline\""_s);
    QVERIFY(at >= 0);
    const int begin = m_qml.lastIndexOf(u"Item {"_s, at);
    int depth = 0, i = m_qml.indexOf(u'{', begin);
    int start = i;
    for (; i < m_qml.size(); ++i) {
        depth += m_qml[i] == u'{' ? 1 : m_qml[i] == u'}' ? -1 : 0;
        if (depth == 0)
            break;
    }
    const QString item = m_qml.mid(start, i - start + 1);
    QVERIFY(item.contains(u"text: \"Outline\""_s));
    QVERIFY(!item.contains(u"MultiEffect"_s));
    QVERIFY(!item.contains(u"layer.enabled"_s));
    QVERIFY(item.contains(u"radius: %1\n"_s.arg(j["cornerRadius"_L1].toDouble())));
    QVERIFY(item.contains(u"border.width: %1\n"_s.arg(j["strokeWeight"_L1].toDouble())));
    QVERIFY(item.contains(u"color: \"transparent\""_s));
}

// A VECTOR child with isMask masks its siblings. The importer keeps it as a
// hidden shape, not as a vector mask, so QtQuick has no clip to emit for
// 'Masked Rect' (no native clip, nothing baked); the omission is reported
// with the layer name and the attribute, as a warning and in the report file.
void tst_PsdExporterFigmaQtQuickMasks::vectorMaskNode()
{
    QVERIFY(find(m_doc, u"Triangle Mask"_s)["isMask"_L1].toBool());
    QVERIFY(!m_qml.contains(u"_vmask_3"_s)); // no native clip for it
    const auto w = m_warnings.filter(u"Masked Rect"_s);
    QVERIFY2(!w.isEmpty(), "no warning names Masked Rect");
    QVERIFY(w.first().contains(u"clipping mask"_s));
    QFile report(m_out.filePath(u"unsupported_attributes.txt"_s));
    QVERIFY(report.open(QIODevice::ReadOnly));
    const QString text = QString::fromUtf8(report.readAll());
    QVERIFY(text.contains(u"Masked Rect"_s));
}

// The only image the export writes is the image fill of Photo Card; the
// rounded clips are not baked, so the image keeps its opaque corners.
void tst_PsdExporterFigmaQtQuickMasks::noExtraImages()
{
    QStringList images;
    QDirIterator it(m_out.path(), QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QString rel = QDir(m_out.path()).relativeFilePath(it.filePath());
        if (!rel.endsWith(u".qml"_s) && rel != u"unsupported_attributes.txt"_s)
            images << rel;
    }
    QCOMPARE(images, QStringList { u"images/photo_card_image.png"_s });
    QImage image(m_out.filePath(u"images/photo_card_image.png"_s));
    QVERIFY(!image.isNull());
    QCOMPARE(image.pixelColor(0, 0).alpha(), 255);
    QCOMPARE(image.pixelColor(image.width() - 1, image.height() - 1).alpha(), 255);
}

QTEST_MAIN(tst_PsdExporterFigmaQtQuickMasks)
#include "tst_psdexporter_figma_qtquick_masks.moc"
