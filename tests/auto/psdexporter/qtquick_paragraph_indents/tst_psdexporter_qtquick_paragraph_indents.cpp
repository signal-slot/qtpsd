// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// The QtQuick export does not draw paragraph indents and spacing: each one
// that would move something is reported once with the layer name. No
// psd-zoo file has a non-zero value outside its lists, so the values are set
// on the runs of a Photoshop-authored text layer in memory.

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>

#include <QtCore/QDirIterator>
#include <QtCore/QFileInfo>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

class tst_QtQuickParagraphIndents : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void report_data();
    void report();
    void unmodified_data();
    void unmodified();

private:
    QString m_zoo;
};

namespace {

using Run = QPsdTextLayerItem::Run;

QList<QPsdTextLayerItem *> textLayers(const QPsdGuiLayerTreeItemModel &model,
                                      const QModelIndex &parent = {})
{
    QList<QPsdTextLayerItem *> layers;
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *item = model.layerItem(index);
        if (item && item->type() == QPsdAbstractLayerItem::Text)
            layers.append(const_cast<QPsdTextLayerItem *>(static_cast<const QPsdTextLayerItem *>(item)));
        layers += textLayers(model, index);
    }
    return layers;
}

// The paragraph entries of the report of an export of `model`, as
// "layer: attribute"
bool paragraphReports(QPsdExporterTreeItemModel *model, QStringList *reports)
{
    QTemporaryDir out;
    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model->size();
    if (!out.isValid() || !exporter || !exporter->exportTo(model, out.path(), config))
        return false;
    for (const auto &entry : exporter->unsupportedAttributes()) {
        if (entry.attribute.startsWith("paragraph "_L1))
            reports->append(entry.layerName + ": "_L1 + entry.attribute);
    }
    return true;
}

} // namespace

void tst_QtQuickParagraphIndents::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR) + u'/';
    if (!QFileInfo::exists(m_zoo + "text/paragraph_spacing.psd"_L1))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

void tst_QtQuickParagraphIndents::report_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QStringList>("texts"); // one run each
    QTest::addColumn<QStringList>("values"); // the members set on every run
    QTest::addColumn<QStringList>("attributes"); // expected

    const QStringList two { u"one\n"_s, u"two"_s };
    const QStringList one { u"one two"_s };
    for (const char *file : { "text/paragraph_spacing.psd", "text/single_text_layer.psd" }) {
        const auto row = [&](const char *tag, const QStringList &texts, const QStringList &values,
                             const QStringList &attributes) {
            QTest::addRow("%s: %s", file, tag) << QString::fromLatin1(file) << texts << values << attributes;
        };
        row("none", two, {}, {});
        row("first line indent", one, { u"firstLineIndent"_s }, { u"paragraph first line indent"_s });
        row("start indent", one, { u"startIndent"_s }, { u"paragraph start indent"_s });
        row("end indent", one, { u"endIndent"_s }, { u"paragraph end indent"_s });
        row("space before", two, { u"spaceBefore"_s }, { u"paragraph space before"_s });
        row("space after", two, { u"spaceAfter"_s }, { u"paragraph space after"_s });
        row("all, in two runs of each paragraph", { u"o"_s, u"ne\nt"_s, u"wo"_s },
            { u"firstLineIndent"_s, u"startIndent"_s, u"endIndent"_s, u"spaceBefore"_s, u"spaceAfter"_s },
            { u"paragraph first line indent"_s, u"paragraph start indent"_s, u"paragraph end indent"_s,
              u"paragraph space before"_s, u"paragraph space after"_s });
        row("spacing of one paragraph", one, { u"spaceBefore"_s, u"spaceAfter"_s }, {});
        row("spacing before a trailing line break", { u"one\n"_s },
            { u"spaceBefore"_s, u"spaceAfter"_s }, {});
    }
    // The list layout takes its indents from the markers, not from these
    // values: an indent of a list item is left out as well
    for (const char *file : { "text/list_bullet.psd", "text/list_bullet_paragraph_box.psd" }) {
        QTest::addRow("%s: list item indent", file)
            << QString::fromLatin1(file) << one << QStringList { u"startIndent"_s }
            << QStringList { u"paragraph start indent"_s };
    }
}

void tst_QtQuickParagraphIndents::report()
{
    QFETCH(QString, file);
    QFETCH(QStringList, texts);
    QFETCH(QStringList, values);
    QFETCH(QStringList, attributes);

    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(m_zoo + file);
    const auto layers = textLayers(gui);
    QCOMPARE(layers.size(), 1);
    auto *text = layers.first();
    QVERIFY(!text->runs().isEmpty());

    QList<Run> runs;
    for (const QString &string : std::as_const(texts)) {
        Run run = text->runs().first();
        run.text = string;
        const std::pair<QLatin1StringView, qreal Run::*> members[] = {
            { "firstLineIndent"_L1, &Run::firstLineIndent },
            { "startIndent"_L1, &Run::startIndent },
            { "endIndent"_L1, &Run::endIndent },
            { "spaceBefore"_L1, &Run::spaceBefore },
            { "spaceAfter"_L1, &Run::spaceAfter },
        };
        for (const auto &[name, member] : members)
            run.*member = values.contains(name) ? 12.0 : 0.0;
        runs.append(run);
    }
    text->setRuns(runs);

    QStringList expected;
    for (const QString &attribute : std::as_const(attributes))
        expected.append(text->name() + ": "_L1 + attribute);
    QStringList reports;
    QVERIFY(paragraphReports(&model, &reports));
    reports.sort();
    expected.sort();
    QCOMPARE(reports, expected);
}

void tst_QtQuickParagraphIndents::unmodified_data()
{
    QTest::addColumn<QString>("file");
    QDirIterator it(m_zoo, { u"*.psd"_s, u"*.psb"_s }, QDir::Files, QDirIterator::Subdirectories);
    QStringList files;
    while (it.hasNext())
        files.append(it.next().mid(m_zoo.size()));
    files.sort();
    for (const QString &file : std::as_const(files)) {
        if (file.startsWith("text/"_L1))
            QTest::newRow(qPrintable(file)) << file;
    }
}

// The paragraph and list files as Photoshop saved them
void tst_QtQuickParagraphIndents::unmodified()
{
    QFETCH(QString, file);

    QPsdGuiLayerTreeItemModel gui;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&gui);
    model.load(m_zoo + file);
    for (const auto *text : textLayers(gui)) {
        for (const auto &run : text->runs()) {
            if (run.firstLineIndent != 0 || run.startIndent != 0 || run.endIndent != 0
                || run.spaceBefore != 0 || run.spaceAfter != 0) {
                qInfo() << text->name() << run.listId << run.firstLineIndent << run.startIndent
                        << run.endIndent << run.spaceBefore << run.spaceAfter;
            }
        }
    }
    QStringList reports;
    QVERIFY(paragraphReports(&model, &reports));
    QCOMPARE(reports, QStringList());
}

QTEST_MAIN(tst_QtQuickParagraphIndents)
#include "tst_psdexporter_qtquick_paragraph_indents.moc"
