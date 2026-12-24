// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "figmasynthetic.h"

#include <QtTest/QtTest>
#include <QRegularExpression>

using namespace Qt::StringLiterals;

// Exports the synthetic Figma document with the Slint exporter. Later items add
// assertions on the generated files.
class tst_PsdExporterFigmaSlint : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void exportWithoutHints();
    void exportWithFolderIds();
    void positionsWithoutHints();
    void roundedClip_data();
    void roundedClip();

private:
    QString m_json;
    QTemporaryDir m_images;
};

void tst_PsdExporterFigmaSlint::initTestCase()
{
    m_json = QFINDTESTDATA("../../shared/figma_synthetic/document.json");
    QVERIFY2(!m_json.isEmpty(), "document.json not found");
    QVERIFY(m_images.isValid());
    QVERIFY(FigmaSynthetic::writeImages(m_images.path()));
    QVERIFY(QPsdExporterPlugin::keys().contains("Slint"));
}

void tst_PsdExporterFigmaSlint::exportWithoutHints()
{
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_json, m_images.path()));
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("Slint", &model, out.path()));
    QVERIFY(!QDir(out.path()).entryList(QDir::Files | QDir::NoDotAndDotDot).isEmpty());
}

void tst_PsdExporterFigmaSlint::exportWithFolderIds()
{
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_json, m_images.path()));
    FigmaSynthetic::addFolderIds(&model);
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("Slint", &model, out.path()));
    QVERIFY(!QDir(out.path()).entryList(QDir::Files | QDir::NoDotAndDotDot).isEmpty());
}

namespace {
struct SlintElement {
    QString type;
    QMap<QString, double> props; // x, y, width, height in px
    QPointF abs;                 // sum of x/y along the ancestors
    QList<int> children;
    int parent = -1;
};

// Minimal reader for the generated .slint: elements are `Type {` ... `}` blocks,
// properties are `name: 12.5px;`. Absolute position = sum of the ancestors' x/y.
QList<SlintElement> parseSlint(const QString &text)
{
    QList<SlintElement> els;
    QList<int> stack;
    static const QRegularExpression open(u"(?:^|\\s)([A-Z][A-Za-z0-9]*)\\s*(?:[a-z0-9-]+\\s*:=\\s*)?\\{\\s*$"_s);
    static const QRegularExpression openId(u"([a-z0-9-]+)\\s*:=\\s*([A-Z][A-Za-z0-9]*)\\s*\\{\\s*$"_s);
    static const QRegularExpression prop(u"^\\s*(x|y|width|height|border-radius)\\s*:\\s*(-?[0-9.]+)px;"_s);
    for (const QString &raw : text.split(u'\n')) {
        const QString line = raw.trimmed();
        if (line == "}"_L1 || line == "};"_L1) {
            if (!stack.isEmpty())
                stack.removeLast();
            continue;
        }
        QString type;
        if (auto m = openId.match(line); m.hasMatch())
            type = m.captured(2);
        else if (auto m2 = open.match(line); m2.hasMatch() && !line.contains(u':'))
            type = m2.captured(1);
        if (!type.isEmpty()) {
            SlintElement e;
            e.type = type;
            e.parent = stack.isEmpty() ? -1 : stack.last();
            els.append(e);
            if (e.parent >= 0)
                els[e.parent].children.append(els.size() - 1);
            stack.append(els.size() - 1);
            continue;
        }
        if (auto m = prop.match(line); m.hasMatch() && !stack.isEmpty())
            els[stack.last()].props.insert(m.captured(1), m.captured(2).toDouble());
        if (line == "clip: true;"_L1 && !stack.isEmpty())
            els[stack.last()].props.insert("clip"_L1, 1);
    }
    for (int i = 0; i < els.size(); ++i) {
        const int p = els[i].parent;
        const QPointF base = p >= 0 ? els[p].abs : QPointF();
        els[i].abs = base + QPointF(els[i].props.value("x"_L1), els[i].props.value("y"_L1));
    }
    return els;
}

QList<int> findBySize(const QList<SlintElement> &els, double w, double h)
{
    QList<int> r;
    for (int i = 0; i < els.size(); ++i)
        if (qFuzzyCompare(els[i].props.value("width"_L1) + 1, w + 1) && qFuzzyCompare(els[i].props.value("height"_L1) + 1, h + 1))
            r.append(i);
    return r;
}
} // namespace

// Without export hints every folder is flattened or kept by the exporter; the
// children must still end up at their absolute place in the document.
void tst_PsdExporterFigmaSlint::positionsWithoutHints()
{
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_json, m_images.path()));
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("Slint", &model, out.path()));
    QFile f(out.filePath("MainWindow.slint"));
    QVERIFY(f.open(QIODevice::ReadOnly));
    const auto src = QString::fromUtf8(f.readAll());
    const auto els = parseSlint(src);

    // Section 1 is 1300x1000 at 100,100; Frame A is at 180,240 (80,140 inside it)
    // and Frame B 560 to the right of it.
    const auto section = findBySize(els, 1300, 1000);
    // the section's own fill is emitted as a second element of the same size inside it
    QVERIFY(!section.isEmpty());
    const QPointF secPos = els[section.first()].abs;
    const auto frames = findBySize(els, 480, 480);
    QVERIFY2(frames.size() >= 2, "Frame A and Frame B are missing");
    QList<QPointF> framePos;
    for (int i : frames)
        if (els[i].parent == section.first())
            framePos.append(els[i].abs - secPos);
    std::sort(framePos.begin(), framePos.end(), [](const QPointF &a, const QPointF &b) { return a.x() < b.x(); });
    QVERIFY(framePos.size() >= 2);
    QCOMPARE(framePos.first(), QPointF(80, 140));
    QCOMPARE(framePos.last(), QPointF(80 + 560, 140));

    // Row is 500x140 at 80,680 in the section; its three cells are 140x100,
    // 160 apart, 20px in from the row's top-left corner.
    const auto rows = findBySize(els, 500, 140);
    QVERIFY(!rows.isEmpty()); // the frame's own fill is a second, inner element
    QCOMPARE(els[rows.first()].parent, section.first());
    const auto &row = els[rows.first()];
    QCOMPARE(row.abs - secPos, QPointF(80, 680));
    const auto cells = findBySize(els, 140, 100);
    QCOMPARE(cells.size(), 3);
    for (int n = 0; n < 3; ++n)
        QCOMPARE(els[cells[n]].abs - row.abs, QPointF(20 + 160 * n, 20));
}

void tst_PsdExporterFigmaSlint::roundedClip_data()
{
    QTest::addColumn<bool>("hinted");
    QTest::newRow("no hints") << false;
    QTest::newRow("folder ids") << true;
}

// A frame with clipsContent and a corner radius becomes a Rectangle with the
// same border-radius and clip: true; Slint clips children to that shape
// natively. Judged from the generated .slint text, not from pixels.
void tst_PsdExporterFigmaSlint::roundedClip()
{
    QFETCH(bool, hinted);
    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, m_json, m_images.path()));
    if (hinted)
        FigmaSynthetic::addFolderIds(&model);
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QVERIFY(FigmaSynthetic::exportWith("Slint", &model, out.path()));
    QFile f(out.filePath("MainWindow.slint"));
    QVERIFY(f.open(QIODevice::ReadOnly));
    const auto src = QString::fromUtf8(f.readAll());
    const auto els = parseSlint(src);

    // sizes and radii come from the document so that no frame size is hardcoded
    QFile jf(m_json);
    QVERIFY(jf.open(QIODevice::ReadOnly));
    const auto doc = QJsonDocument::fromJson(jf.readAll()).object();
    QMultiMap<QString, QPair<double, double>> wanted; // name -> (size, radius)
    std::function<void(const QJsonObject &)> walk = [&](const QJsonObject &n) {
        const auto name = n["name"_L1].toString();
        if (n["type"_L1].toString() != "COMPONENT"_L1
            && (name == "Frame A"_L1 || name == "Frame B"_L1 || name == "Card"_L1 || name == "Badge"_L1))
            wanted.insert(name, { n["size"_L1].toObject()["x"_L1].toDouble(), n["cornerRadius"_L1].toDouble() });
        for (const auto &c : n["children"_L1].toArray())
            walk(c.toObject());
    };
    walk(doc.contains("document"_L1) ? doc["document"_L1].toObject() : doc);
    QCOMPARE(wanted.size(), 4);

    for (auto it = wanted.cbegin(); it != wanted.cend(); ++it) {
        const double size = it.value().first;
        const double radius = it.value().second;
        QVERIFY2(radius > 0, qPrintable(it.key()));
        bool found = false;
        for (const auto &e : els) {
            if (e.props.contains("clip"_L1) && qFuzzyCompare(e.props.value("width"_L1) + 1, size + 1)
                && qFuzzyCompare(e.props.value("height"_L1) + 1, size + 1)
                && qFuzzyCompare(e.props.value("border-radius"_L1) + 1, radius + 1))
                found = true;
        }
        QVERIFY2(found, qPrintable(u"no clipping Rectangle for %1 (%2, radius %3)"_s.arg(it.key()).arg(size).arg(radius)));
    }
    // two frames of the same size: Frame A and Frame B both clip
    int clipCount = 0;
    for (const auto &e : els)
        clipCount += e.props.contains("clip"_L1);
    QVERIFY(clipCount >= 4);

    // the frame fill is emitted as an inner background shape that has the frame's radius
    for (const QString &name : { u"Frame A"_s, u"Frame B"_s }) {
        const auto [size, radius] = wanted.value(name);
        bool background = false;
        for (const auto &e : els) {
            background |= !e.props.contains("clip"_L1) && e.parent >= 0
                && els[e.parent].props.contains("clip"_L1)
                && qFuzzyCompare(e.props.value("width"_L1) + 1, size + 1)
                && qFuzzyCompare(e.props.value("border-radius"_L1) + 1, radius + 1);
        }
        QVERIFY2(background, qPrintable(name + " background has no border-radius"_L1));
    }

    // the clips are native: the images directory holds only the Figma image fills, none for the frames
    const QStringList images = QDir(out.filePath("images")).entryList(QDir::Files);
    for (const QString &img : images) {
        QVERIFY2(!img.contains("frame"_L1, Qt::CaseInsensitive), qPrintable(img));
        QVERIFY2(!img.contains("card"_L1, Qt::CaseInsensitive), qPrintable(img));
    }
}

QTEST_MAIN(tst_PsdExporterFigmaSlint)
#include "tst_psdexporter_figma_slint.moc"
