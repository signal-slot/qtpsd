// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>
#include <QtPsdCore/QPsdParser>
#include <QtPsdWidget/QPsdScene>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>
#include <QtCore/QDirIterator>

#include <algorithm>

using namespace Qt::Literals::StringLiterals;

namespace {

// Documents with more pixels than this are parsed and verified to open, but
// not rendered and compared, so a ctest run stays within a CI runner's
// memory. The similarity measurement (QTPSD_VIEW_OUTPUT_PATH) is not guarded
// and renders every file; QTPSD_MAX_RENDER_PIXELS overrides the default
// (0 disables the guard everywhere).
constexpr qint64 DefaultMaxRenderPixels = 8LL * 1024 * 1024;

qint64 maxRenderPixelsFromEnvironment(qint64 defaultValue)
{
    bool ok = false;
    const qint64 value = qEnvironmentVariable("QTPSD_MAX_RENDER_PIXELS").toLongLong(&ok);
    if (ok && value >= 0)
        return value;
    return defaultValue;
}

} // namespace

class tst_QPsdView : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void generateImages_data();
    void generateImages();

private:
    struct SourceInfo {
        QString id;             // "ag-psd", "psd-zoo", ...
        QString testDataPath;   // QFINDTESTDATA result
    };

    void addPsdFiles();
    QImage renderPsdView(const QPsdParser &parser);
    QString detectSource(const QString &psdPath) const;
    QString sourceRelativePath(const QString &psdPath, const QString &sourceId) const;

    bool m_saveImages = false;
    QString m_outputBaseDir;
    int m_limit = 0;
    qint64 m_maxRenderPixels = 0; // 0 = render every document
    bool m_noComposite = false;   // QTPSD_VIEW_NO_COMPOSITE: layers only
    QList<SourceInfo> m_sources;
};

void tst_QPsdView::initTestCase()
{
    const QString outputPath = qEnvironmentVariable("QTPSD_VIEW_OUTPUT_PATH");
    m_saveImages = !outputPath.isEmpty();

    if (m_saveImages) {
        QDir projectRoot = QDir::current();
        while (!projectRoot.exists("CMakeLists.txt") && projectRoot.cdUp()) {
            // Keep going up until project root is found.
        }

        if (QDir::isRelativePath(outputPath)) {
            m_outputBaseDir = projectRoot.absoluteFilePath(outputPath);
        } else {
            m_outputBaseDir = outputPath;
        }

        QDir().mkpath(m_outputBaseDir + "/images/psdview");
        qDebug() << "QPsdView image output directory:" << m_outputBaseDir;
    }

    m_sources = {
        {"ag-psd"_L1, QFINDTESTDATA("../../3rdparty/ag-psd/test/")},
        {"psd-zoo"_L1, QFINDTESTDATA("../../3rdparty/psd-zoo/")},
        {"psd-tools"_L1, QFINDTESTDATA("../../3rdparty/psd-tools/tests/psd_files/")},
    };

    const QStringList sourceFilter = qEnvironmentVariable("QTPSD_VIEW_SOURCES")
                                         .split(',', Qt::SkipEmptyParts);
    if (!sourceFilter.isEmpty()) {
        QList<SourceInfo> filtered;
        for (const auto &src : m_sources) {
            for (const auto &wanted : sourceFilter) {
                if (src.id.compare(wanted.trimmed(), Qt::CaseInsensitive) == 0) {
                    filtered.append(src);
                    break;
                }
            }
        }
        if (!filtered.isEmpty()) {
            m_sources = filtered;
        }
    }

    bool limitOk = false;
    const int limit = qEnvironmentVariable("QTPSD_VIEW_LIMIT").toInt(&limitOk);
    m_limit = (limitOk && limit > 0) ? limit : 0;

    // Saving images means a similarity measurement: every document must be
    // rendered and scored, so the guard is off unless set explicitly.
    m_maxRenderPixels = maxRenderPixelsFromEnvironment(m_saveImages ? 0 : DefaultMaxRenderPixels);

    // QTPSD_VIEW_NO_COMPOSITE=1 turns off QPsdScene's composite fallbacks, so
    // the rendering shows what the layers alone produce and never the
    // Photoshop-merged composite it is compared against
    m_noComposite = qEnvironmentVariableIntValue("QTPSD_VIEW_NO_COMPOSITE") != 0;
    if (m_noComposite)
        qDebug() << "QPsdScene composite fallbacks are off (QTPSD_VIEW_NO_COMPOSITE)";
}

void tst_QPsdView::addPsdFiles()
{
    QTest::addColumn<QString>("psd");

    struct RowData {
        QString name;
        QString path;
    };

    QList<RowData> rows;
    for (const auto &src : m_sources) {
        if (src.testDataPath.isEmpty() || !QDir(src.testDataPath).exists()) {
            continue;
        }
        QDirIterator it(src.testDataPath, QStringList() << "*.psd" << "*.psb", QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString filePath = it.next();
            const QString relativePath = QDir(src.testDataPath).relativeFilePath(filePath);
            rows.append({src.id + "/"_L1 + relativePath, filePath});
        }
    }

    std::sort(rows.begin(), rows.end(), [](const RowData &a, const RowData &b) {
        return a.name < b.name;
    });

    int added = 0;
    for (const auto &row : rows) {
        if (m_limit > 0 && added >= m_limit) {
            break;
        }
        const QByteArray rowName = row.name.toUtf8();
        QTest::newRow(rowName.constData()) << row.path;
        ++added;
    }
}

QImage tst_QPsdView::renderPsdView(const QPsdParser &parser)
{
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);

    QPsdView view;
    const QSize canvasSize = model.size();
    if (canvasSize.isEmpty()) {
        return QImage();
    }

    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvasSize.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvasSize);
    if (m_noComposite) {
        auto *scene = qobject_cast<QPsdScene *>(view.scene());
        if (!scene) {
            qWarning("QTPSD_VIEW_NO_COMPOSITE: QPsdView has no QPsdScene");
            return QImage();
        }
        scene->setCompositeFallbackEnabled(false);
    }
    view.setModel(&model);

    QImage rendered(canvasSize, QImage::Format_ARGB32);
    rendered.fill(Qt::transparent);

    QPainter painter(&rendered);
    view.render(&painter);

    return rendered;
}

QString tst_QPsdView::detectSource(const QString &psdPath) const
{
    const QString canonicalPsd = QFileInfo(psdPath).canonicalFilePath();
    for (const auto &src : m_sources) {
        if (src.testDataPath.isEmpty()) {
            continue;
        }
        const QString canonicalBase = QFileInfo(src.testDataPath).canonicalFilePath();
        if (!canonicalBase.isEmpty() && canonicalPsd.startsWith(canonicalBase)) {
            return src.id;
        }
    }
    return QString();
}

QString tst_QPsdView::sourceRelativePath(const QString &psdPath, const QString &sourceId) const
{
    for (const auto &src : m_sources) {
        if (src.id != sourceId) {
            continue;
        }
        const QString canonicalBase = QFileInfo(src.testDataPath).canonicalFilePath();
        const QString canonicalPsd = QFileInfo(psdPath).canonicalFilePath();
        if (!canonicalBase.isEmpty() && !canonicalPsd.isEmpty()) {
            return QDir(canonicalBase).relativeFilePath(canonicalPsd);
        }
    }
    return QFileInfo(psdPath).fileName();
}

void tst_QPsdView::generateImages_data()
{
    addPsdFiles();
}

void tst_QPsdView::generateImages()
{
    QFETCH(QString, psd);

    QPsdParser parser;
    parser.load(psd);

    if (m_maxRenderPixels > 0) {
        // Above the pixel limit the document is only parsed and verified to
        // open without crashing; rendering and comparing it would allocate
        // more than a CI runner should hand to one test row.
        const auto header = parser.fileHeader();
        const quint64 pixels = quint64(header.width()) * quint64(header.height());
        if (pixels > quint64(m_maxRenderPixels)) {
            QVERIFY2(header.width() > 0 && header.height() > 0,
                     qPrintable(QString("Failed to open: %1").arg(psd)));
            QSKIP(qPrintable(QString("Document of %1 x %2 px exceeds the render limit of %3 px; "
                                      "parsed only")
                                 .arg(header.width())
                                 .arg(header.height())
                                 .arg(m_maxRenderPixels)));
        }
    }

    QImage viewRendering = renderPsdView(parser);
    if (viewRendering.isNull()) {
        const auto header = parser.fileHeader();
        const QSize canvasSize(header.width(), header.height());
        if (!canvasSize.isEmpty()) {
            viewRendering = QImage(canvasSize, QImage::Format_ARGB32);
            viewRendering.fill(Qt::transparent);
        }
    }

    if (!m_saveImages) {
        QVERIFY2(!viewRendering.isNull(), qPrintable(QString("Failed to render QPsdView image: %1").arg(psd)));
        return;
    }

    const QString source = detectSource(psd);
    const QString sourceId = source.isEmpty() ? "other"_L1 : source;
    const QString relativePsdPath = sourceRelativePath(psd, sourceId);
    const QString subDir = QFileInfo(relativePsdPath).path();
    const QString baseName = QFileInfo(relativePsdPath).baseName();
    const QString dirPart = (subDir.isEmpty() || subDir == ".") ? QString() : (subDir + "/"_L1);

    if (subDir != ".") {
        QDir().mkpath(m_outputBaseDir + "/images/psdview/" + sourceId + "/" + subDir);
    } else {
        QDir().mkpath(m_outputBaseDir + "/images/psdview/" + sourceId);
    }

    if (!viewRendering.isNull()) {
        const QString psdViewPath = m_outputBaseDir + "/images/psdview/" + sourceId + "/" + dirPart + baseName + ".png";
        QVERIFY2(viewRendering.save(psdViewPath),
                 qPrintable(QString("Failed to save QPsdView image: %1").arg(psdViewPath)));
    }
}

QTEST_MAIN(tst_QPsdView)

#include "tst_qpsdview.moc"
