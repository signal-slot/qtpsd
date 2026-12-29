// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "reactnativecapture.h"
#include "reactnativereport.h"

#include <QtPsdGui/QPsdTextLayerItem>

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtGui/QFontDatabase>
#include <QtGui/QPainter>
#include <QtTest/QtTest>

#include <functional>

using namespace Qt::StringLiterals;

// Vertical text (Photoshop's vertical type tool) exported to React Native
// (outputVerticalText in src/plugins/psdexporter/reactnative/reactnative.cpp).
//
// The only psd-zoo files with vertical text are found by scanning text/ and
// psb/ for text layers qtpsd decodes as vertical: text/vertical.psd, one line
// of Latin text. Expected values are facts decoded by qtpsd from that
// Photoshop-authored file and Photoshop's merged composite (the Image Data)
// stored in it; nothing else is ground truth.
//
// structure(): the vertical text stays a native <Text>, turned a quarter
// clockwise (transform rotate 90deg about the text origin) into its column;
// "vertical text" is no longer reported and nothing is rasterized.
//
// upright(): psd-zoo has no vertical CJK text, so a copy of text/vertical.psd
// whose text (UTF-16, same length) is replaced by CJK characters with a
// Latin run checks the shape of the export only (no score: it is not a
// Photoshop render): one <Text> per upright character in a View, the Latin
// run one turned <Text>, the vertical forms of the punctuation reported as
// "vertical glyph forms".
//
// render(): QSKIPs without the capture toolchain (tools/reactnative_capture,
// $CONNECTED_DEPS_DIR/reactnative_capture) or without Roboto. The capture's
// ink must form the column where Photoshop's does and the score against the
// Image Data must not drop below the floor. QTPSD_REACTNATIVE_REPORT=1
// prints the scores instead of asserting the floors.
class tst_ReactNativeTextVertical : public QObject
{
    Q_OBJECT
private slots:
    void verticalFiles();
    void structure();
    void upright();
    void render_data();
    void render();

private:
    static QStringList scanVerticalFiles();
    static QString readComponents(const QString &exportDir);
    static bool exportPsd(const QString &path, const QString &outDir, QString *reported);
    static QRect inkRect(const QImage &image);
};

// Floors: the scores measured with this exporter (Chromium's text
// rasterization on a host with Roboto) minus 1.5 points
struct Floor { const char *file; double floor; };
static const Floor floors[] = {
    { "text/vertical.psd", 94.4 },  // 95.91 (91.52 while it was exported as horizontal text)
};

QStringList tst_ReactNativeTextVertical::scanVerticalFiles()
{
    QStringList files;
    for (const QString &dir : { u"text"_s, u"psb"_s }) {
        const QStringList names = QDir(QStringLiteral(PSD_ZOO_DIR) + u'/' + dir)
                                      .entryList({ u"*.psd"_s, u"*.psb"_s }, QDir::Files, QDir::Name);
        for (const QString &name : names) {
            QPsdGuiLayerTreeItemModel model;
            model.load(QStringLiteral(PSD_ZOO_DIR) + u'/' + dir + u'/' + name);
            bool vertical = false;
            std::function<void(const QModelIndex &)> visit = [&](const QModelIndex &parent) {
                for (int row = 0; row < model.rowCount(parent) && !vertical; ++row) {
                    const QModelIndex index = model.index(row, 0, parent);
                    const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(index));
                    vertical = text && text->orientation() == Qt::Vertical;
                    visit(index);
                }
            };
            visit({});
            if (vertical)
                files.append(dir + u'/' + name);
        }
    }
    return files;
}

QString tst_ReactNativeTextVertical::readComponents(const QString &exportDir)
{
    QString all;
    QDirIterator it(exportDir + u"/components"_s, { u"*.tsx"_s }, QDir::Files);
    while (it.hasNext()) {
        QFile f(it.next());
        if (f.open(QIODevice::ReadOnly | QIODevice::Text))
            all += QString::fromUtf8(f.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    }
    return all;
}

bool tst_ReactNativeTextVertical::exportPsd(const QString &path, const QString &outDir, QString *reported)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(path);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto *plugin = QPsdExporterPlugin::plugin("ReactNative");
    if (!plugin->exportTo(&model, outDir, config))
        return false;
    *reported = ReactNativeReport::reported(plugin);
    return ReactNativeReport::reportFile(outDir) == *reported;
}

// The box of the dark pixels of image composited over white
QRect tst_ReactNativeTextVertical::inkRect(const QImage &image)
{
    QImage white(image.size(), QImage::Format_ARGB32);
    white.fill(Qt::white);
    {
        QPainter p(&white);
        p.drawImage(0, 0, image.convertToFormat(QImage::Format_ARGB32));
    }
    QRect ink;
    for (int y = 0; y < white.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(white.constScanLine(y));
        for (int x = 0; x < white.width(); ++x) {
            if (qGray(line[x]) < 128)
                ink = ink.united(QRect(x, y, 1, 1));
        }
    }
    return ink;
}

// text/vertical.psd is the one vertical file of text/ and psb/; vertical
// scale is a character attribute, not the orientation
void tst_ReactNativeTextVertical::verticalFiles()
{
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR) + u"/text/vertical.psd"_s))
        QSKIP("psd-zoo submodule is not checked out");
    const QStringList files = scanVerticalFiles();
    qInfo().noquote() << "vertical text files:" << files.join(u", "_s);
    QCOMPARE(files, QStringList { u"text/vertical.psd"_s });
    for (const QString &file : files) {
        const bool listed = std::any_of(std::begin(floors), std::end(floors), [&](const Floor &f) {
            return file == QLatin1StringView(f.file);
        });
        QVERIFY2(listed, qPrintable(file));
    }
}

void tst_ReactNativeTextVertical::structure()
{
    const QString psd = QStringLiteral(PSD_ZOO_DIR) + u"/text/vertical.psd"_s;
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("ReactNative"));
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString reported;
    QVERIFY(exportPsd(psd, out.path(), &reported));

    // The orientation is drawn: nothing of the layer is reported
    QVERIFY2(!reported.contains(u"layer 'Vertical'"_s), qPrintable(reported));

    // Nothing is rasterized: no composite raster, no image of the text
    QCOMPARE(ReactNativeReport::compositeRasters(out.path()), QStringList());
    QDirIterator images(out.filePath(u"assets/images"_s), QDir::Files);
    while (images.hasNext()) {
        const QString name = QFileInfo(images.next()).fileName();
        QVERIFY2(!name.contains(u"vertical"_s, Qt::CaseInsensitive), qPrintable(u"raster written: "_s + name));
    }

    const QString tsx = readComponents(out.path());
    QVERIFY2(!tsx.isEmpty(), "no components/*.tsx written");
    // One native <Text> with the text, its style turned a quarter clockwise
    static const QRegularExpression textElement(u"<Text style=\\{styles\\.(\\w+)\\}>\\{'Vertical'\\}</Text>"_s);
    const auto element = textElement.match(tsx);
    QVERIFY2(element.hasMatch(), "no native <Text> with the text");
    QCOMPARE(tsx.count(u"<Text "_s), 1);
    const qsizetype styleStart = tsx.indexOf(u"  "_s + element.captured(1) + u": {"_s);
    QVERIFY(styleStart > 0);
    const QString style = tsx.mid(styleStart, tsx.indexOf(u"},\n"_s, styleStart) - styleStart);
    static const QRegularExpression transform(u"transform: \\[\\{ translateX: (-[0-9.]+) \\}, \\{ rotate: '90deg' \\}\\]"_s);
    const auto turn = transform.match(style);
    QVERIFY2(turn.hasMatch(), qPrintable(style));
    // moved left by half the cap height of Roboto at 24 px (about 8.5; 8.4
    // on a host without the face, such as offscreen Windows, where Qt has
    // only its box engine)
    QVERIFY2(turn.captured(1).toDouble() < -6 && turn.captured(1).toDouble() > -11, qPrintable(style));
    // About the text origin on the first baseline: (100, 42) in the document
    static const QRegularExpression number(u"(left|top|width): ([-0-9.]+),"_s);
    QHash<QString, double> box;
    for (auto it = number.globalMatch(style); it.hasNext();) {
        const auto m = it.next();
        box.insert(m.captured(1), m.captured(2).toDouble());
    }
    static const QRegularExpression origin(u"transformOrigin: '([-0-9.]+)px ([-0-9.]+)px'"_s);
    const auto pivot = origin.match(style);
    QVERIFY2(pivot.hasMatch(), qPrintable(style));
    QPsdGuiLayerTreeItemModel model;
    model.load(psd);
    QPointF textOrigin;
    QRectF bounds;
    for (int row = 0; row < model.rowCount(); ++row) {
        if (const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(model.index(row, 0)))) {
            textOrigin = text->textOrigin();
            bounds = text->bounds();
        }
    }
    QVERIFY(!bounds.isEmpty());
    QVERIFY2(qAbs(box.value(u"left"_s) + pivot.captured(1).toDouble() - textOrigin.x()) < 1.0, qPrintable(style));
    QVERIFY2(qAbs(box.value(u"top"_s) + pivot.captured(2).toDouble() - textOrigin.y()) < 1.0, qPrintable(style));
    // Laid out unwrapped: the box is longer than the column
    QVERIFY2(box.value(u"width"_s) > std::max(bounds.width(), bounds.height()), qPrintable(style));
}

void tst_ReactNativeTextVertical::upright()
{
    const QString psd = QStringLiteral(PSD_ZOO_DIR) + u"/text/vertical.psd"_s;
    if (!QFileInfo::exists(psd))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("ReactNative"));
    QTemporaryDir out;
    QVERIFY(out.isValid());

    // The same file with the text "Vertical" replaced by eight other UTF-16
    // characters (the Txt descriptor, the engine data and the Unicode layer
    // name keep their lengths)
    QFile in(psd);
    QVERIFY(in.open(QIODevice::ReadOnly));
    QByteArray data = in.readAll();
    const auto utf16be = [](const QString &s) {
        QByteArray ret;
        for (const QChar c : s) {
            ret.append(char(c.unicode() >> 8));
            ret.append(char(c.unicode() & 0xff));
        }
        return ret;
    };
    const QString cjk = u"縦書きAB。ー字"_s;
    QCOMPARE(cjk.size(), 8);
    QVERIFY(data.count(utf16be(u"Vertical"_s)) >= 2);
    data.replace(utf16be(u"Vertical"_s), utf16be(cjk));
    const QString copy = out.filePath(u"vertical_cjk.psd"_s);
    QFile file(copy);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(data);
    file.close();

    QPsdGuiLayerTreeItemModel model;
    model.load(copy);
    QString decoded;
    for (int row = 0; row < model.rowCount(); ++row) {
        if (const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model.layerItem(model.index(row, 0)))) {
            QCOMPARE(text->orientation(), Qt::Vertical);
            for (const auto &run : text->runs())
                decoded += run.text;
        }
    }
    QCOMPARE(decoded.trimmed(), cjk);

    const QString exportDir = out.filePath(u"export"_s);
    QString reported;
    QVERIFY(exportPsd(copy, exportDir, &reported));
    // The column is drawn; the vertical forms of 。 and ー are not
    QVERIFY2(!reported.contains(u": vertical text"_s), qPrintable(reported));
    QVERIFY2(reported.contains(u": vertical glyph forms"_s), qPrintable(reported));
    QCOMPARE(ReactNativeReport::compositeRasters(exportDir), QStringList());

    const QString tsx = readComponents(exportDir);
    // One <Text> per upright character, the Latin run one <Text>
    for (const QString &ch : { u"縦"_s, u"書"_s, u"き"_s, u"。"_s, u"ー"_s, u"字"_s, u"AB"_s })
        QVERIFY2(tsx.contains(u"}>{'%1'}</Text>"_s.arg(ch)), qPrintable(ch));
    QCOMPARE(tsx.count(u"<Text "_s), 7);
    // in a View of their own
    QVERIFY(tsx.contains(u"<View style={styles.style1}>\n        <Text style={styles.style2}>{'縦'}</Text>"_s));
    // The Latin run alone is turned
    QCOMPARE(tsx.count(u"{ rotate: '90deg' }"_s), 1);
    QCOMPARE(tsx.count(u"textAlign: 'center'"_s), 6);
}

void tst_ReactNativeTextVertical::render_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floorScore");
    for (const Floor &f : floors)
        QTest::newRow(f.file) << QString::fromLatin1(f.file) << f.floor;
}

void tst_ReactNativeTextVertical::render()
{
    QFETCH(QString, file);
    QFETCH(double, floorScore);
    if (!QFileInfo::exists(QStringLiteral(PSD_ZOO_DIR) + u'/' + file))
        QSKIP("psd-zoo submodule is not checked out");
    QString reason;
    if (!ReactNativeCapture::toolchainAvailable(&reason))
        QSKIP(qPrintable(reason));
    if (!QFontDatabase::hasFamily(u"Roboto"_s))
        QSKIP("Roboto is not installed; the renderer would substitute another face");

    const QImage imageData = ReactNativeCapture::decodeImageData(QStringLiteral(PSD_ZOO_DIR) + u'/' + file);
    QVERIFY2(!imageData.isNull(), "no Photoshop Image Data in the file");

    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString error;
    const QImage captured = ReactNativeCapture::exportAndCapture(file, out.path(), &error);
    QVERIFY2(!captured.isNull(), qPrintable(error));
    QCOMPARE(captured.size(), imageData.size());

    // The ink is a column where Photoshop's is
    const QRect expected = inkRect(imageData);
    const QRect actual = inkRect(captured);
    QVERIFY2(actual.height() > 2 * actual.width(), qPrintable(u"not a column: %1x%2"_s.arg(actual.width()).arg(actual.height())));
    const auto near = [](int a, int b) { return qAbs(a - b) <= 3; };
    QVERIFY2(near(actual.left(), expected.left()) && near(actual.right(), expected.right())
                 && near(actual.top(), expected.top()) && near(actual.bottom(), expected.bottom()),
             qPrintable(u"ink (%1,%2 %3x%4), Photoshop (%5,%6 %7x%8)"_s
                            .arg(actual.x()).arg(actual.y()).arg(actual.width()).arg(actual.height())
                            .arg(expected.x()).arg(expected.y()).arg(expected.width()).arg(expected.height())));

    const double score = ReactNativeCapture::compareImages(imageData, captured);
    if (ReactNativeCapture::reportOnly()) {
        qInfo("%s: %.2f", qPrintable(file), score);
        return;
    }
    QVERIFY2(score >= floorScore, qPrintable(u"%1: %2% < floor %3%"_s.arg(file).arg(score, 0, 'f', 2).arg(floorScore)));
}

QTEST_MAIN(tst_ReactNativeTextVertical)
#include "tst_psdexporter_reactnative_text_vertical.moc"
