// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdGui/QPsdFontMapper>

#include <QtCore/QDirIterator>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtGui/QFont>
#include <QtGui/QFontDatabase>
#include <QtGui/QImage>
#include <QtTest/QtTest>

static QString testFontDir()
{
    return QStringLiteral(QT_TESTCASE_SOURCEDIR "/fonts");
}

static QString testFontFile()
{
    return testFontDir() + "/LINESeedJP_A_OTF_Rg.otf"_L1;
}

// Text geometry depends on the metrics of the font a text layer resolves to,
// and the Qt for MCU exporter bundles a font it picks through fontconfig.
// To get the same result on every machine, hide the host's fonts so that
// only the font shipped in fonts/ is known:
// - Linux: point fontconfig (for Qt and for the fc-* tools the exporter
//   runs) at a config that only knows fonts/.
// - Windows: the offscreen platform plugin uses Qt's FreeType font database,
//   which only loads the fonts in QT_QPA_FONTDIR.
// - macOS: Core Text always sees the host's fonts; see initTestCase().
//   Its font engine also reports unrounded ascents and descents, where
//   FreeType rounds them to whole pixels, so text geometry would differ by
//   a pixel. The offscreen platform plugin always uses Core Text font
//   engines on macOS; the minimal one can use FreeType's, so use that.
// The Qt for MCU exporter is given the shipped font directly, so it does
// not need fontconfig to find one. This has to happen before the
// application object initializes the font database.
static void pinFontEnvironment()
{
#ifdef Q_OS_DARWIN
    // Platform plugin parameters are separated by colons; without
    // enable_fonts the minimal plugin has no fonts at all.
    qputenv("QT_QPA_PLATFORM", "minimal:enable_fonts:freetype");
#endif

    const QString fontDir = testFontDir();
    qputenv("QT_QPA_FONTDIR", QFile::encodeName(fontDir));
    // Don't let the Qt for MCU exporter take a font chosen by the host.
    qputenv("QTPSD_MCU_FONT_FILE", QFile::encodeName(testFontFile()));

#ifdef QT_TESTCASE_BUILDDIR
    const QString configDir = QStringLiteral(QT_TESTCASE_BUILDDIR "/fontconfig");
#else
    const QString configDir = QDir::current().filePath("fontconfig"_L1);
#endif
    QDir().mkpath(configDir);
    const QString configPath = configDir + "/fonts.conf"_L1;
    QFile config(configPath);
    if (!config.open(QFile::WriteOnly | QFile::Truncate)) {
        qWarning() << "Cannot write" << configPath << "- using the host's fonts";
        return;
    }
    config.write(QStringLiteral(
        "<?xml version=\"1.0\"?>\n"
        "<!DOCTYPE fontconfig SYSTEM \"fonts.dtd\">\n"
        "<fontconfig>\n"
        "  <dir>%1</dir>\n"
        "  <cachedir>%2</cachedir>\n"
        "</fontconfig>\n")
        .arg(fontDir.toHtmlEscaped(), (configDir + "/cache"_L1).toHtmlEscaped()).toUtf8());
    config.close();
    qputenv("FONTCONFIG_FILE", QFile::encodeName(configPath));
    qunsetenv("FONTCONFIG_PATH");
    qunsetenv("FONTCONFIG_SYSROOT");
}
Q_CONSTRUCTOR_FUNCTION(pinFontEnvironment)

class tst_QPsdExporter_Regression : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void exporter_data();
    void exporter();

private:
    void removeContents(const QDir &dir);
    void compareFile(const QString &path1, const QString &path2);
    static bool samePixels(const QByteArray &png1, const QByteArray &png2);
    static bool sameFontString(const QString &font1, const QString &font2);
    static bool sameJson(const QJsonValue &value1, const QJsonValue &value2, const QString &key = {});
    QList<QFileInfo> entryInfoList(const QDir &dir);
    void compareDir(const QString &path1, const QString &path2);
    void createGitKeep(const QString &path);
};

void tst_QPsdExporter_Regression::removeContents(const QDir &dir) {
    const auto contentsInfo = dir.entryInfoList(QDir::AllDirs | QDir::Files | QDir::Filter::NoDotAndDotDot);
    for (auto &contentInfo : contentsInfo) {
        if (contentInfo.isFile()) {
            auto res = QFile(contentInfo.absoluteFilePath()).remove();
        }
        if (contentInfo.isDir()) {
            auto res = QDir(contentInfo.absoluteFilePath()).removeRecursively();
        }
    }
}

// PNG files with identical pixels differ in bytes between Qt versions: the
// embedded ICC profile records the Qt version in its creator field, and
// the compressed image data depends on the zlib/libpng in use. Compare the
// decoded pixels and color spaces instead.
bool tst_QPsdExporter_Regression::samePixels(const QByteArray &png1, const QByteArray &png2)
{
    if (png1 == png2)
        return true;
    const QImage image1 = QImage::fromData(png1, "PNG");
    const QImage image2 = QImage::fromData(png2, "PNG");
    if (image1.isNull() || image2.isNull())
        return false;
    if (image1.colorSpace() != image2.colorSpace())
        return false;
    return image1.convertToFormat(QImage::Format_ARGB32) == image2.convertToFormat(QImage::Format_ARGB32);
}

// QFont::toString() gained trailing fields in Qt 6.11 (written as 0 for the
// fonts in the test data). Accept strings that only differ by such fields.
bool tst_QPsdExporter_Regression::sameFontString(const QString &font1, const QString &font2)
{
    const QStringList fields1 = font1.split(u',');
    const QStringList fields2 = font2.split(u',');
    const qsizetype common = qMin(fields1.size(), fields2.size());
    if (fields1.mid(0, common) != fields2.mid(0, common))
        return false;
    const QStringList extra = fields1.size() > common ? fields1.mid(common) : fields2.mid(common);
    return std::all_of(extra.cbegin(), extra.cend(), [](const QString &field) {
        return field == "0"_L1;
    });
}

// Like QJsonValue::operator==, but strings holding base64 encoded PNG data
// (figma "images") are compared by their decoded pixels, and "font" values
// (QFont::toString()) by sameFontString().
bool tst_QPsdExporter_Regression::sameJson(const QJsonValue &value1, const QJsonValue &value2, const QString &key)
{
    if (value1.type() != value2.type())
        return false;
    switch (value1.type()) {
    case QJsonValue::Object: {
        const QJsonObject object1 = value1.toObject();
        const QJsonObject object2 = value2.toObject();
        if (object1.keys() != object2.keys())
            return false;
        for (auto it = object1.begin(); it != object1.end(); ++it) {
            if (!sameJson(it.value(), object2.value(it.key()), it.key()))
                return false;
        }
        return true;
    }
    case QJsonValue::Array: {
        const QJsonArray array1 = value1.toArray();
        const QJsonArray array2 = value2.toArray();
        if (array1.size() != array2.size())
            return false;
        for (qsizetype i = 0; i < array1.size(); ++i) {
            if (!sameJson(array1.at(i), array2.at(i)))
                return false;
        }
        return true;
    }
    case QJsonValue::String: {
        const QString string1 = value1.toString();
        const QString string2 = value2.toString();
        if (string1 == string2)
            return true;
        if (key == "font"_L1)
            return sameFontString(string1, string2);
        const auto pngMagic = "iVBORw0KGgo"_L1; // base64 of the PNG signature
        if (!string1.startsWith(pngMagic) || !string2.startsWith(pngMagic))
            return false;
        return samePixels(QByteArray::fromBase64(string1.toLatin1()),
                          QByteArray::fromBase64(string2.toLatin1()));
    }
    default:
        return value1 == value2;
    }
}

void tst_QPsdExporter_Regression::compareFile(const QString &path1, const QString &path2)
{
    QFile file1(path1);
    QFile file2(path2);

    const QString suffix = QFileInfo(path1).suffix().toLower();
    if (suffix == "png"_L1 || suffix == "json"_L1) {
        QVERIFY2(file1.open(QIODeviceBase::ReadOnly), qPrintable(path1));
        QVERIFY2(file2.open(QIODeviceBase::ReadOnly), qPrintable(path2));
        const QByteArray bytes1 = file1.readAll();
        const QByteArray bytes2 = file2.readAll();
        if (bytes1 == bytes2)
            return;
        if (suffix == "png"_L1) {
            QVERIFY2(samePixels(bytes1, bytes2), qPrintable(path1 + " differs from "_L1 + path2));
        } else {
            QJsonParseError error1;
            QJsonParseError error2;
            const QJsonDocument json1 = QJsonDocument::fromJson(bytes1, &error1);
            const QJsonDocument json2 = QJsonDocument::fromJson(bytes2, &error2);
            QCOMPARE(error1.error, QJsonParseError::NoError);
            QCOMPARE(error2.error, QJsonParseError::NoError);
            const QJsonValue value1 = json1.isArray() ? QJsonValue(json1.array()) : QJsonValue(json1.object());
            const QJsonValue value2 = json2.isArray() ? QJsonValue(json2.array()) : QJsonValue(json2.object());
            QVERIFY2(sameJson(value1, value2), qPrintable(path1 + " differs from "_L1 + path2));
        }
        return;
    }

    // The other files are generated source code. Exporters write them in
    // text mode, so they have CRLF line endings on Windows; compare them
    // regardless of line endings.
    QVERIFY2(file1.open(QIODeviceBase::ReadOnly), qPrintable(path1));
    QVERIFY2(file2.open(QIODeviceBase::ReadOnly), qPrintable(path2));
    const QByteArray bytes1 = file1.readAll().replace("\r\n", "\n");
    const QByteArray bytes2 = file2.readAll().replace("\r\n", "\n");
    if (bytes1 != bytes2) {
        const QList<QByteArray> lines1 = bytes1.split('\n');
        const QList<QByteArray> lines2 = bytes2.split('\n');
        for (qsizetype i = 0; i < qMin(lines1.size(), lines2.size()); ++i) {
            if (lines1.at(i) != lines2.at(i)) {
                qWarning().noquote() << path1 << "line" << i + 1 << "differs from" << path2;
                QCOMPARE(lines1.at(i), lines2.at(i));
            }
        }
        QCOMPARE(lines1.size(), lines2.size());
    }
}

QList<QFileInfo> tst_QPsdExporter_Regression::entryInfoList(const QDir &dir) {
    auto entriesInfo = dir.entryInfoList(QDir::Filter::AllDirs | QDir::Filter::Files | QDir::Filter::NoDotAndDotDot);
    entriesInfo.removeIf([](const auto &entryInfo) {
        if (entryInfo.fileName() == ".gitkeep"_L1)
            return true;
        // Bundled font binaries are megabytes each and depend on the host's
        // fontconfig — neither comparable byte-for-byte nor worth committing.
        // The qmlproject's text reference still catches structural changes.
        const auto suffix = entryInfo.suffix().toLower();
        return suffix == "otf"_L1 || suffix == "ttf"_L1;
    });

    return entriesInfo;
}

void tst_QPsdExporter_Regression::compareDir(const QString &path1, const QString &path2)
{
    QDir dir1(path1);
    QDir dir2(path2);

    QVERIFY(dir1.exists());
    QVERIFY(dir2.exists());

    const auto entriesInfo = entryInfoList(dir1);
    QCOMPARE(entriesInfo.size(), entryInfoList(dir2).size());

    for (const auto &entryInfo : entriesInfo) {
        if (entryInfo.isFile()) {
            compareFile(entryInfo.absoluteFilePath(), dir2.filePath(entryInfo.fileName()));
        }

        if (entryInfo.isDir()) {
            compareDir(entryInfo.absoluteFilePath(), dir2.filePath(entryInfo.fileName()));
        }
    }
}

void tst_QPsdExporter_Regression::createGitKeep(const QString &path) {
    QDir dir(path);

    const auto entries = dir.entryInfoList(QDir::Filter::AllDirs | QDir::Filter::Files | QDir::Filter::NoDotAndDotDot);

    if (entries.size() == 0) {
        QFile keep(dir.filePath(".gitkeep"_L1));
        keep.open(QFile::WriteOnly);
        keep.close();
    } else {
        for (const auto &entry : entries) {
            if (entry.isDir()) {
                createGitKeep(entry.absoluteFilePath());
            }
        }
    }
}

void tst_QPsdExporter_Regression::initTestCase()
{
    // Where the host's fonts cannot be hidden (Core Text on macOS), the
    // families used by the test data would fall back to some host font.
    // Register the shipped font and let those families resolve to it, as
    // they do on hosts where it is the only font. QPsdFontMapper keeps the
    // family names of the PSD, so the output does not change. This has to
    // happen before QPsdFontMapper takes its snapshot of the font database.
    // A PSD added to data/ that uses another font needs its family here.
    const int fontId = QFontDatabase::addApplicationFont(testFontFile());
    QVERIFY2(fontId >= 0, qPrintable(testFontFile()));
    const QStringList testFamilies = QFontDatabase::applicationFontFamilies(fontId);
    QVERIFY(!testFamilies.isEmpty());
    for (const auto &family : { "Source Han Sans"_L1, "Koz Go Pr6N"_L1 })
        QFont::insertSubstitution(family, testFamilies.first());

    // Font mappings saved by a user in QSettings would change the output.
    auto *fontMapper = QPsdFontMapper::instance();
    const auto mappings = fontMapper->globalMappings();
    for (auto it = mappings.cbegin(); it != mappings.cend(); ++it)
        fontMapper->removeGlobalMapping(it.key());
}

void tst_QPsdExporter_Regression::exporter_data() {
    QTest::addColumn<QDir>("subdir");
    QTest::addColumn<QString>("psd");
    QTest::addColumn<QByteArray>("pluginKey");
    QTest::addColumn<QString>("to");
    QTest::addColumn<QString>("expect");
    QTest::addColumn<bool>("updateExpects");
    bool updateExpects = qEnvironmentVariable("UPDATE_EXPECTS", "0") == "1";

    // Exports go to QTPSD_REGRESSION_OUTPUT_PATH if set, otherwise to
    // "exports" under the current working directory (the build tree under ctest).
    QString exportRootPath = qEnvironmentVariable("QTPSD_REGRESSION_OUTPUT_PATH");
    if (exportRootPath.isEmpty())
        exportRootPath = QDir::current().filePath("exports"_L1);
    const QDir exportRootDir(QDir(exportRootPath).absolutePath());

    QDir dir;
    dir.cd(QFINDTESTDATA("data/"_L1));
    const auto subdirs = dir.entryList(QDir::Filter::AllDirs | QDir::Filter::NoDotAndDotDot);
    const auto keys = QPsdExporterPlugin::keys();
    for (const QString &sub : subdirs) {
        QDir subdir = dir;
        subdir.cd(sub);
        const auto fileNames = subdir.entryList(QStringList() << "*.psd"_L1);
        for (const QString &filename : fileNames) {
            for (const auto &key : keys) {
                QFileInfo psdInfo(subdir, filename);
                QString psdBaseName = psdInfo.completeBaseName();

                QDir exportDir(exportRootDir.filePath(psdBaseName + ".exports"_L1));
                QDir exportPluginDir(exportDir.filePath(key));

                auto exporter = QPsdExporterPlugin::plugin(key);

                QDir expectsDir(subdir.filePath(psdBaseName + ".expects"_L1));
                QDir expectsPluginDir(expectsDir.filePath(key));

                QString to;
                QString expect;
                switch (exporter->exportType()) {
                case QPsdExporterPlugin::File: {
                    QString exportFileName = "export"_L1 + exporter->filters().values().at(0);
                    to = exportPluginDir.filePath(exportFileName);
                    expect = expectsPluginDir.filePath(exportFileName);
                    break;
                }
                case QPsdExporterPlugin::Directory:
                    to = exportPluginDir.absolutePath();
                    expect = expectsPluginDir.absolutePath();
                    break;
                }

                if (updateExpects) {
                    QTest::newRow("%1_%2_%3"_L1.arg(sub).arg(filename).arg(key).toLatin1().data()) << subdir << filename << key << expect << u""_s << true;
                } else {
                    QTest::newRow("%1_%2_%3"_L1.arg(sub).arg(filename).arg(key).toLatin1().data()) << subdir << filename << key << to << expect << false;
                }
            }
        }
    }
}

void tst_QPsdExporter_Regression::exporter() {
    QFETCH(QDir, subdir);
    QFETCH(QString, psd);
    QFETCH(QByteArray, pluginKey);
    QFETCH(QString, to);
    QFETCH(QString, expect);
    QFETCH(bool, updateExpects);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(subdir.filePath(psd));

    QPsdExporterPlugin::ExportConfig defaultConfig;
    defaultConfig.targetSize = model.size();

    auto exporter = QPsdExporterPlugin::plugin(pluginKey);

    QFileInfo toInfo(to);
    QFileInfo expectInfo(expect);

    QDir toParent(toInfo.absoluteDir());
    switch (exporter->exportType()) {
    case QPsdExporterPlugin::File:
        QDir().mkpath(toInfo.absolutePath());
        break;
    case QPsdExporterPlugin::Directory:
        QDir().mkpath(toInfo.absoluteFilePath());
        removeContents(toInfo.absoluteFilePath());
        break;
    }

    exporter->exportTo(&model, to, defaultConfig);

    if (updateExpects && toInfo.isDir()) {
        // Font binaries are bundled per-host and pulled in by the exporter
        // from fontconfig. Don't snapshot them — entryInfoList() filters
        // them out at compare time, so leaving them here would only bloat
        // the committed expects.
        QDirIterator it(to, {"*.otf"_L1, "*.ttf"_L1}, QDir::Files,
                        QDirIterator::Subdirectories);
        while (it.hasNext())
            QFile::remove(it.next());
        createGitKeep(to);
    }

    if (expectInfo.exists()) {
        if (toInfo.isFile() && expectInfo.isFile()) {
            compareFile(toInfo.absoluteFilePath(), expectInfo.absoluteFilePath());
        } else if (toInfo.isDir() && expectInfo.isDir()) {
            compareDir(toInfo.absoluteFilePath(), expectInfo.absoluteFilePath());
        } else {
            QFAIL("invalid expect");
        }
    }
}

QTEST_MAIN(tst_QPsdExporter_Regression)
#include "tst_qpsdexporter_regression.moc"
