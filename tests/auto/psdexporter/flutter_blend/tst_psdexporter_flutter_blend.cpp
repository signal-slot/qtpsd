// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/qpsdblend.h>
#include <QtPsdCore/QPsdParser>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QProcess>
#include <QtCore/QRegularExpression>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guards the Flutter blend shader (psd_blend.frag + psd_blend.dart) that the
// Flutter exporter ships for Photoshop blend modes Flutter has no native
// BlendMode for.
//
// Without Flutter (always run):
// - the shipped psd_blend.frag has no long else-if chain: SkSL (Skia backend)
//   rejects a ~25-branch chain with "exceeded max parse depth", and PsdBlend
//   then silently falls back to normal blending;
// - every mode id that flutter.cpp's shaderBlendMode() emits is a case of the
//   shader's switch, under the constant named after the Photoshop mode;
// - the seven psd-zoo blend files emit PsdBlend with the id of the blend mode
//   qtpsd decodes from the Photoshop-authored file, and normal blending (what
//   PsdBlend draws when the shader does not load) scores well below the
//   capture floor against the Photoshop Image Data of each file;
// - psd_blend.dart feeds the uniforms in the order the shader declares them.
//
// With Flutter (QSKIP otherwise): the seven files are exported, captured with
// scripts/flutter2png.sh and compared with the Photoshop-merged Image Data of
// the same PSD, using the metric of scripts/measure_exporter_similarity.sh
// (tst_psdexporter_similarity, compareImages). Each floor is the measured
// score minus two points. Set QTPSD_FLUTTER_BLEND_REPORT=1 to print the
// scores (with what normal blending and a blank capture would score) instead
// of asserting. Photoshop's result is plain white for hardmix, vividlight
// and divide, so those three alone would not catch a blank capture; the
// other four would.
class tst_FlutterBlend : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void shaderHasNoDeepElseIfChain();
    void shaderHandlesEmittedModes();
    void dartUniformOrder();
    void emittedMode_data();
    void emittedMode();
    void capture_data();
    void capture();

private:
    bool exportFile(const QString &file, QString *dir);
    static double compareImages(const QImage &img1, const QImage &img2);
    static QImage decodeImageData(const QString &psd);
    static QImage normalBlend(const QString &psd);
    static QString stripComments(const QString &source);
    static QString readFile(const QString &path);

    QString m_zoo;
    QTemporaryDir m_out;
    QString m_frag;
    QString m_dart;
    QMap<QString, int> m_emitted; // QPsdBlend::Mode name -> shader mode id
    QString m_flutter;
    bool m_report = false;
};

struct BlendFile
{
    const char *file;
    QPsdBlend::Mode mode;
    const char *modeName;
    double minimum;
};

// Floors: measured with Flutter 3.50.2 (flutter_tester) minus two points.
// Before the switch() rewrite the shader did not compile for SkSL and these
// scored 0.00, 0.00, 15.15, 28.97, 38.32, 38.32 and 38.32.
static const BlendFile blendFiles[] = {
    {"blend_mode/hardmix.psd", QPsdBlend::HardMix, "HardMix", 98},
    {"blend_mode/subtract.psd", QPsdBlend::Subtract, "Subtract", 98},
    {"blend_mode/lightercolor.psd", QPsdBlend::LighterColor, "LighterColor", 98},
    {"blend_mode/vividlight.psd", QPsdBlend::VividLight, "VividLight", 98},
    {"blend_mode/divide.psd", QPsdBlend::Divide, "Divide", 98},
    {"blend_mode/linearlight.psd", QPsdBlend::LinearLight, "LinearLight", 98},
    {"blend_mode/pinlight.psd", QPsdBlend::PinLight, "PinLight", 98},
};

QString tst_FlutterBlend::readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    // A Windows checkout (core.autocrlf) has CRLF line endings in the
    // sources; the parsing below expects LF.
    return QString::fromUtf8(file.readAll().replace("\r\n", "\n"));
}

QString tst_FlutterBlend::stripComments(const QString &source)
{
    static const QRegularExpression block(u"/\\*.*?\\*/"_s, QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression line(u"//[^\\n]*"_s);
    QString s = source;
    s.replace(block, u" "_s);
    s.replace(line, QString());
    return s;
}

bool tst_FlutterBlend::exportFile(const QString &file, QString *dir)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/" + file);
    if (model.rowCount() <= 0)
        return false;
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    *dir = m_out.filePath(QString(file).replace(u'/', u'_').replace(u".psd"_s, QString()));
    if (!QDir().mkpath(*dir))
        return false;
    return QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, *dir, config);
}

void tst_FlutterBlend::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/blend_mode/hardmix.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
    m_report = qEnvironmentVariableIsSet("QTPSD_FLUTTER_BLEND_REPORT");

    // The shader and widget exactly as the exporter ships them
    QString dir;
    QVERIFY(exportFile(u"blend_mode/hardmix.psd"_s, &dir));
    m_frag = readFile(dir + "/shaders/psd_blend.frag");
    m_dart = readFile(dir + "/psd_blend.dart");
    QVERIFY2(!m_frag.isEmpty(), "shaders/psd_blend.frag is not exported");
    QVERIFY2(!m_dart.isEmpty(), "psd_blend.dart is not exported");

    // The ids shaderBlendMode() emits, read from the exporter source
    const QString cpp = readFile(QStringLiteral(FLUTTER_PLUGIN_SOURCE));
    QVERIFY2(!cpp.isEmpty(), FLUTTER_PLUGIN_SOURCE);
    const qsizetype begin = cpp.indexOf("::shaderBlendMode(QPsdBlend::Mode mode)\n{");
    QVERIFY2(begin >= 0, "shaderBlendMode() definition not found");
    const qsizetype end = cpp.indexOf("\n}\n", begin);
    QVERIFY(end > begin);
    static const QRegularExpression caseRe(u"case QPsdBlend::Mode::(\\w+): return (\\d+);"_s);
    const QString body = cpp.mid(begin, end - begin);
    auto it = caseRe.globalMatch(body);
    while (it.hasNext()) {
        const auto m = it.next();
        m_emitted.insert(m.captured(1), m.captured(2).toInt());
    }
    QVERIFY2(!m_emitted.isEmpty(), "shaderBlendMode() emits no mode id");

    // Same lookup as flutter_clipping: FLUTTER, PATH, then the dependency
    // cache; FLUTTER_ROOT is kept as a further fallback.
    m_flutter = qEnvironmentVariable("FLUTTER");
    if (m_flutter.isEmpty())
        m_flutter = QStandardPaths::findExecutable(u"flutter"_s);
    if (m_flutter.isEmpty()) {
        const QString deps = qEnvironmentVariable("CONNECTED_DEPS_DIR");
        if (!deps.isEmpty() && QFileInfo::exists(deps + "/flutter/bin/flutter"))
            m_flutter = deps + "/flutter/bin/flutter";
    }
    const QString root = qEnvironmentVariable("FLUTTER_ROOT");
    if (m_flutter.isEmpty() && !root.isEmpty() && QFileInfo::exists(root + "/bin/flutter"))
        m_flutter = root + "/bin/flutter";
}

// Longest chain "if (...) ... else if (...) ... else if ..." in the source.
static int longestElseIfChain(const QString &src)
{
    auto skipSpace = [&](qsizetype i) {
        while (i < src.size() && src.at(i).isSpace())
            ++i;
        return i;
    };
    auto matching = [&](qsizetype open) -> qsizetype {
        const QChar o = src.at(open);
        const QChar c = o == u'(' ? u')' : u'}';
        int depth = 0;
        for (qsizetype i = open; i < src.size(); ++i) {
            if (src.at(i) == o)
                ++depth;
            else if (src.at(i) == c && --depth == 0)
                return i;
        }
        return -1;
    };
    auto isWord = [&](qsizetype i, QLatin1StringView word) {
        if (QStringView(src).mid(i, word.size()) != word)
            return false;
        const qsizetype after = i + word.size();
        const bool leftOk = i == 0 || !(src.at(i - 1).isLetterOrNumber() || src.at(i - 1) == u'_');
        const bool rightOk = after >= src.size() || !(src.at(after).isLetterOrNumber() || src.at(after) == u'_');
        return leftOk && rightOk;
    };
    // End (exclusive) of the "if (cond) body" starting at i, or -1.
    auto ifEnd = [&](qsizetype i) -> qsizetype {
        qsizetype p = skipSpace(i + 2);
        if (p >= src.size() || src.at(p) != u'(')
            return -1;
        p = matching(p);
        if (p < 0)
            return -1;
        p = skipSpace(p + 1);
        if (p < src.size() && src.at(p) == u'{') {
            p = matching(p);
            return p < 0 ? -1 : p + 1;
        }
        const qsizetype semi = src.indexOf(u';', p);
        return semi < 0 ? -1 : semi + 1;
    };

    int longest = 0;
    for (qsizetype i = 0; i < src.size(); ++i) {
        if (!isWord(i, "if"_L1))
            continue;
        int chain = 1;
        qsizetype p = ifEnd(i);
        while (p > 0) {
            p = skipSpace(p);
            if (!isWord(p, "else"_L1))
                break;
            p = skipSpace(p + 4);
            if (!isWord(p, "if"_L1))
                break;
            ++chain;
            p = ifEnd(p);
        }
        longest = qMax(longest, chain);
    }
    return longest;
}

void tst_FlutterBlend::shaderHasNoDeepElseIfChain()
{
    const QString src = stripComments(m_frag);
    // Self-check of the scanner on a chain like the one SkSL rejected
    QString chain = u"void f() { if (m == 0) a = 1;"_s;
    for (int i = 1; i < 25; ++i)
        chain += u" else if (m == %1) a = %1;"_s.arg(i);
    chain += u" else a = 0; }"_s;
    QCOMPARE(longestElseIfChain(chain), 25);

    const int longest = longestElseIfChain(src);
    QVERIFY2(longest <= 4,
             qPrintable(u"psd_blend.frag has an if/else-if chain of %1 branches; SkSL fails with "
                        "\"exceeded max parse depth\" on long chains, use switch"_s.arg(longest)));
    QVERIFY2(src.contains(QRegularExpression(u"switch\\s*\\(\\s*mode\\s*\\)"_s)), "no switch (mode) in psd_blend.frag");
}

static QString upperSnake(const QString &camel)
{
    QString out;
    for (qsizetype i = 0; i < camel.size(); ++i) {
        if (i > 0 && camel.at(i).isUpper())
            out += u'_';
        out += camel.at(i).toUpper();
    }
    return out;
}

void tst_FlutterBlend::shaderHandlesEmittedModes()
{
    const QString src = stripComments(m_frag);
    QMap<QString, int> constants;
    static const QRegularExpression constRe(u"const\\s+int\\s+(\\w+)\\s*=\\s*(\\d+)\\s*;"_s);
    auto it = constRe.globalMatch(src);
    while (it.hasNext()) {
        const auto m = it.next();
        constants.insert(m.captured(1), m.captured(2).toInt());
    }

    for (auto e = m_emitted.cbegin(); e != m_emitted.cend(); ++e) {
        const QString name = upperSnake(e.key());
        const QString what = u"%1 (id %2)"_s.arg(e.key()).arg(e.value());
        QVERIFY2(constants.contains(name), qPrintable(what + ": no constant " + name + " in psd_blend.frag"));
        QVERIFY2(constants.value(name) == e.value(),
                 qPrintable(what + u": psd_blend.frag has %1 = %2"_s.arg(name).arg(constants.value(name))));
        // The case label exists and computes something else than the
        // normal-blend fallback
        const QRegularExpression caseRe(u"case\\s+(?:%1|%2)\\s*:\\s*([^;]*);"_s.arg(name).arg(e.value()));
        const auto m = caseRe.match(src);
        QVERIFY2(m.hasMatch(), qPrintable(what + ": no case in the switch of psd_blend.frag"));
        QVERIFY2(!QRegularExpression(u"^B\\s*=\\s*Cs$"_s).match(m.captured(1).trimmed()).hasMatch()
                     && !m.captured(1).trimmed().startsWith(u"break"_s),
                 qPrintable(what + ": case falls back to normal blending"));
    }
}

void tst_FlutterBlend::dartUniformOrder()
{
    // Shader: float uniforms uSize (0, 1) then uMode (2); samplers uBg (0) then uFg (1)
    const QString frag = stripComments(m_frag);
    static const QRegularExpression uniformRe(u"uniform\\s+(\\w+)\\s+(\\w+)\\s*;"_s);
    QStringList floats, samplers;
    auto it = uniformRe.globalMatch(frag);
    while (it.hasNext()) {
        const auto m = it.next();
        (m.captured(1) == "sampler2D"_L1 ? samplers : floats) << m.captured(1) + u' ' + m.captured(2);
    }
    QCOMPARE(floats, (QStringList { u"vec2 uSize"_s, u"float uMode"_s }));
    QCOMPARE(samplers, (QStringList { u"sampler2D uBg"_s, u"sampler2D uFg"_s }));

    const QString dart = stripComments(m_dart);
    QVERIFY(dart.contains("FragmentProgram.fromAsset('shaders/psd_blend.frag')"));
    QVERIFY(dart.contains(QRegularExpression(u"setFloat\\(0, width"_s)));
    QVERIFY(dart.contains(QRegularExpression(u"setFloat\\(1, height"_s)));
    QVERIFY(dart.contains(QRegularExpression(u"setFloat\\(2, mode"_s)));
    QVERIFY(dart.contains(QRegularExpression(u"setImageSampler\\(0, bg\\)"_s)));
    QVERIFY(dart.contains(QRegularExpression(u"setImageSampler\\(1, image\\)"_s)));
}

void tst_FlutterBlend::emittedMode_data()
{
    QTest::addColumn<int>("index");
    for (int i = 0; i < int(std::size(blendFiles)); ++i)
        QTest::newRow(blendFiles[i].file) << i;
}

void tst_FlutterBlend::emittedMode()
{
    QFETCH(int, index);
    const BlendFile &bf = blendFiles[index];

    // The blend mode Photoshop stored on the top layer
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/" + bf.file);
    QVERIFY(model.rowCount() > 0);
    QList<QPsdBlend::Mode> modes;
    for (int row = 0; row < model.rowCount(); ++row) {
        const auto *item = model.layerItem(model.index(row, 0));
        QVERIFY(item);
        if (item->isVisible())
            modes << item->record().blendMode();
    }
    QVERIFY2(modes.contains(bf.mode), "the file has no layer with the expected blend mode");
    QVERIFY2(m_emitted.contains(QLatin1StringView(bf.modeName)),
             qPrintable(u"shaderBlendMode() does not emit %1"_s.arg(QLatin1StringView(bf.modeName))));
    const int id = m_emitted.value(QLatin1StringView(bf.modeName));

    QString dir;
    QVERIFY(exportFile(QLatin1StringView(bf.file), &dir));
    const QString dart = readFile(dir + "/main_window.dart");
    QVERIFY(dart.contains("import './psd_blend.dart';"));
    const QRegularExpression re(u"PsdBlend\\(\\s*mode: (\\d+),"_s);
    const auto m = re.match(dart);
    QVERIFY2(m.hasMatch(), "no PsdBlend in main_window.dart");
    QCOMPARE(m.captured(1).toInt(), id);
    QVERIFY(QFileInfo::exists(dir + "/shaders/psd_blend.frag"));
    QVERIFY(QFileInfo::exists(dir + "/psd_blend.dart"));

    // The capture floor rejects what PsdBlend draws without a working shader
    // (normal blending; that is what these files scored before the fix)
    const QImage imageData = decodeImageData(m_zoo + "/" + bf.file);
    QVERIFY2(!imageData.isNull(), "no Photoshop Image Data in the file");
    const double fallback = compareImages(imageData, normalBlend(m_zoo + "/" + bf.file));
    QVERIFY2(fallback < bf.minimum - 10,
             qPrintable(u"normal blending already scores %1%"_s.arg(fallback, 0, 'f', 2)));
}

// What PsdBlend draws when the shader cannot load: the visible layers
// composited with normal blending.
QImage tst_FlutterBlend::normalBlend(const QString &psd)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(psd);
    QImage image(model.size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    for (int row = model.rowCount() - 1; row >= 0; --row) {
        const auto *item = model.layerItem(model.index(row, 0));
        if (!item || !item->isVisible())
            continue;
        painter.setOpacity(item->opacity() * item->fillOpacity());
        painter.drawImage(item->rect().topLeft(), item->image());
    }
    painter.end();
    return image;
}

QImage tst_FlutterBlend::decodeImageData(const QString &psd)
{
    QPsdParser parser;
    parser.load(psd);
    const auto header = parser.fileHeader();
    const auto imageData = parser.imageData();
    QImage image;
    if (imageData.width() > 0 && imageData.height() > 0) {
        image = QtPsdGui::imageDataToImage(imageData, header, parser.colorModeData(), parser.iccProfile());
        if (!parser.layerAndMaskInformation().hasMergedAlpha())
            image = image.convertToFormat(QImage::Format_RGB32);
    }
    return image;
}

// Same metric as tst_psdexporter_similarity::compareImages
double tst_FlutterBlend::compareImages(const QImage &img1, const QImage &img2)
{
    if (img1.size() != img2.size() || img1.isNull() || img2.isNull())
        return 0.0;
    const QImage a = img1.convertToFormat(QImage::Format_ARGB32);
    const QImage b = img2.convertToFormat(QImage::Format_ARGB32);

    auto compositeOverWhite = [](int r, int g, int b, int alpha) -> std::tuple<int, int, int> {
        return { (r * alpha + 255 * (255 - alpha)) / 255,
                 (g * alpha + 255 * (255 - alpha)) / 255,
                 (b * alpha + 255 * (255 - alpha)) / 255 };
    };
    auto rgbToHsv = [](int r, int g, int b) -> std::tuple<double, double, double> {
        const double rf = r / 255.0, gf = g / 255.0, bf = b / 255.0;
        const double cmax = qMax(qMax(rf, gf), bf);
        const double cmin = qMin(qMin(rf, gf), bf);
        const double diff = cmax - cmin;
        double h = 0.0;
        if (diff > 0.0) {
            if (cmax == rf)
                h = 60.0 * fmod((gf - bf) / diff, 6.0);
            else if (cmax == gf)
                h = 60.0 * ((bf - rf) / diff + 2.0);
            else
                h = 60.0 * ((rf - gf) / diff + 4.0);
        }
        if (h < 0.0)
            h += 360.0;
        return { h, cmax > 0.0 ? diff / cmax : 0.0, cmax };
    };
    auto pixelDist = [&](QRgb p1, QRgb p2) -> double {
        const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
        const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));
        const auto [h1, s1, v1] = rgbToHsv(cr1, cg1, cb1);
        const auto [h2, s2, v2] = rgbToHsv(cr2, cg2, cb2);
        double hDiff = qAbs(h1 - h2);
        if (hDiff > 180.0)
            hDiff = 360.0 - hDiff;
        hDiff /= 180.0;
        const double vDiff = qAbs(v1 - v2);
        return qMax(hDiff * 0.3 + qAbs(s1 - s2) * 0.3 + vDiff * 0.4, vDiff);
    };
    constexpr double rampStart = 0.08;
    constexpr double rampFull = 0.30;
    auto ramp = [](double d) { return qBound(0.0, (d - rampStart) / (rampFull - rampStart), 1.0); };

    const int w = a.width();
    const int h = a.height();
    double totalDiff = 0.0;
    qint64 pixelsWithContent = 0;
    for (int y = 0; y < h; ++y) {
        const QRgb *lineA = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const QRgb *lineB = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgb p1 = lineA[x];
            const QRgb p2 = lineB[x];
            const auto [cr1, cg1, cb1] = compositeOverWhite(qRed(p1), qGreen(p1), qBlue(p1), qAlpha(p1));
            const auto [cr2, cg2, cb2] = compositeOverWhite(qRed(p2), qGreen(p2), qBlue(p2), qAlpha(p2));
            if (cr1 >= 250 && cg1 >= 250 && cb1 >= 250 && cr2 >= 250 && cg2 >= 250 && cb2 >= 250)
                continue;
            ++pixelsWithContent;
            double d = pixelDist(p1, p2);
            for (int dy = -1; dy <= 1 && d > rampStart; ++dy) {
                const int ny = y + dy;
                if (ny < 0 || ny >= h)
                    continue;
                const QRgb *nA = reinterpret_cast<const QRgb *>(a.constScanLine(ny));
                const QRgb *nB = reinterpret_cast<const QRgb *>(b.constScanLine(ny));
                for (int dx = -1; dx <= 1 && d > rampStart; ++dx) {
                    const int nx = x + dx;
                    if (nx < 0 || nx >= w || (dx == 0 && dy == 0))
                        continue;
                    d = qMin(d, pixelDist(p1, nB[nx]));
                    d = qMin(d, pixelDist(nA[nx], p2));
                }
            }
            totalDiff += ramp(d);
        }
    }
    if (pixelsWithContent == 0)
        return 100.0;
    return 100.0 * (1.0 - totalDiff / static_cast<double>(pixelsWithContent));
}

void tst_FlutterBlend::capture_data()
{
    emittedMode_data();
}

void tst_FlutterBlend::capture()
{
    if (m_flutter.isEmpty())
        QSKIP("Flutter is not installed (set FLUTTER, or flutter in PATH, FLUTTER_ROOT or $CONNECTED_DEPS_DIR/flutter)");
    const QString bash = QStandardPaths::findExecutable(u"bash"_s);
    if (bash.isEmpty())
        QSKIP("bash is not available to run scripts/flutter2png.sh");
    QFETCH(int, index);
    const BlendFile &bf = blendFiles[index];
    const QString psd = m_zoo + "/" + bf.file;

    const QImage imageData = decodeImageData(psd);
    QVERIFY2(!imageData.isNull(), "no Photoshop Image Data in the file");

    QString dir;
    QVERIFY(exportFile(QLatin1StringView(bf.file), &dir));
    const QString png = dir + "/capture.png";

    QProcess process;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(u"PATH"_s, QFileInfo(m_flutter).absolutePath() + QDir::listSeparator() + env.value(u"PATH"_s));
    if (!env.contains(u"TMPDIR"_s))
        env.insert(u"TMPDIR"_s, m_out.path());
    process.setProcessEnvironment(env);
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(bash, { QStringLiteral(FLUTTER_CAPTURE_SCRIPT), dir + "/main_window.dart", png });
    QVERIFY(process.waitForStarted());
    QVERIFY2(process.waitForFinished(600000), "flutter2png.sh timed out");
    const QByteArray log = process.readAll();
    QVERIFY2(process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0, log.right(4000).constData());

    const QImage captured(png);
    QVERIFY2(!captured.isNull(), "no capture");
    QCOMPARE(captured.size(), imageData.size());

    const double score = compareImages(imageData, captured);
    if (m_report) {
        QImage blank(imageData.size(), QImage::Format_ARGB32);
        blank.fill(Qt::transparent);
        qInfo("%s: %.2f (normal-blend fallback %.2f, blank %.2f)", bf.file, score,
              compareImages(imageData, normalBlend(psd)), compareImages(imageData, blank));
        return;
    }
    QVERIFY2(score >= bf.minimum,
             qPrintable(u"%1: %2% < floor %3%"_s.arg(QLatin1StringView(bf.file)).arg(score, 0, 'f', 2).arg(bf.minimum)));
}

QTEST_MAIN(tst_FlutterBlend)
#include "tst_psdexporter_flutter_blend.moc"
