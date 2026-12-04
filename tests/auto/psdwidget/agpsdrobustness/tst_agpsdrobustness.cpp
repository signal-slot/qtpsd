// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include <QtTest/QtTest>
#include <QtCore/QDirIterator>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdImageData>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

// Robustness check over every .psd/.psb in the ag-psd submodule: parse,
// decode Image Data, build the layer tree model and render it with QPsdView.
// A row passes when nothing crashes, asserts or hangs. Accuracy is not checked.
//
// Known failures/exclusions (keyed by path relative to the ag-psd root) go in
// knownIssues(), with the owning item's name in the reason.
class tst_AgPsdRobustness : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void render_data();
    void render();

private:
    QString m_root;
};

static const QHash<QString, QString> &skipped()
{
    // Files that crash or hang. Not fixed here; reported in the handoff.
    static const QHash<QString, QString> h = {
    };
    return h;
}

void tst_AgPsdRobustness::initTestCase()
{
    m_root = QFINDTESTDATA("../../3rdparty/ag-psd");
    if (m_root.isEmpty() || !QDir(m_root + QStringLiteral("/test")).exists())
        QSKIP("ag-psd submodule not initialised");
}

void tst_AgPsdRobustness::render_data()
{
    QTest::addColumn<QString>("path");
    QTest::addColumn<QString>("relative");

    QStringList files;
    QDirIterator it(m_root, { QStringLiteral("*.psd"), QStringLiteral("*.psb") }, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        files << it.next();
    files.sort();
    const QDir root(m_root);
    for (const QString &f : std::as_const(files)) {
        const QString rel = root.relativeFilePath(f);
        QTest::newRow(qPrintable(rel)) << f << rel;
    }
}

void tst_AgPsdRobustness::render()
{
    QFETCH(QString, path);
    QFETCH(QString, relative);

    if (skipped().contains(relative))
        QSKIP(qPrintable(skipped().value(relative)));

    QPsdParser parser;
    parser.load(path);
    const QPsdImageData imageData = parser.imageData();
    // Decode (may be empty for files without merged data)
    const QByteArray bytes = imageData.imageData();
    Q_UNUSED(bytes);

    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    const QSize canvasSize = model.size();
    if (canvasSize.isEmpty() || canvasSize.width() > 16384 || canvasSize.height() > 16384
        || qint64(canvasSize.width()) * canvasSize.height() > 64 * 1024 * 1024)
        return; // nothing sensible to render

    QPsdView view;
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvasSize.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvasSize);
    view.setModel(&model);

    QImage rendered(canvasSize, QImage::Format_ARGB32);
    QVERIFY(!rendered.isNull());
    rendered.fill(Qt::transparent);
    QPainter painter(&rendered);
    view.render(&painter);
    painter.end();
}

QTEST_MAIN(tst_AgPsdRobustness)
#include "tst_agpsdrobustness.moc"
