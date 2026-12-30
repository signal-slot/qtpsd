// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "fluttercapture.h"
#include "policyfixtures.h"

#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/qpsddescriptor.h>
#include <QtPsdCore/qpsdunitfloat.h>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

#include <optional>

using namespace Qt::StringLiterals;
namespace PF = PolicyFixtures;
namespace PD = PolicyFixtures::detail;

// The Flutter exporter draws Photoshop diamond gradient fills (GdFl Type
// Dmnd) natively: PsdDiamondGradient (psd_diamond.dart) paints the shape's
// outline with a fragment shader (shaders/psd_diamond.frag) that computes the
// diamond per pixel; only the gradient's colour ramp is an image.
//
// On the Photoshop-authored fill/gradient_diamond.psd and
// fill/gradient_interp_perceptual_diamond.psd the suite checks the emitted
// geometry against what qtpsd decodes, that nothing of the layer is baked,
// that the fill is not reported any more, and that the captured app is
// Photoshop's merged composite. The scores are guarded by
// flutter_fills_score. PsdWriter fixtures (no Photoshop rendering, structure
// only) check the clip to the shape's outline and the shadow below the fill.
class tst_FlutterDiamondNative : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void nativeFill_data();
    void nativeFill();
    void onlyWhenUsed();
    void composite_data();
    void composite();
    void outline_data();
    void outline();

private:
    QString exportFile(const QString &key);
    QImage capture(const QString &key, QString *error);

    QHash<QString, QString> m_psds;
    QTemporaryDir m_out;
    FlutterCapture::Batch m_batch;
};

namespace {

const char *const zooFiles[] = { "gradient_diamond", "gradient_interp_perceptual_diamond" };
constexpr char Triangle[] = "triangle";
constexpr char Shadow[] = "shadow";
constexpr char TriangleShadow[] = "triangle_shadow";
const char *const fixtures[] = { Triangle, Shadow, TriangleShadow };
constexpr int ShadowDistance = 20;

const QPsdShapeLayerItem *findDiamond(const QPsdGuiLayerTreeItemModel &model, const QModelIndex &parent = {})
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model.layerItem(index));
        if (shape && shape->fillGradient().type == "Dmnd")
            return shape;
        if (const auto *found = findDiamond(model, index))
            return found;
    }
    return nullptr;
}

// Vector mask: the triangle top left, top right, bottom left of r
QByteArray triangleVectorMask(const QRect &r)
{
    const auto record = [](quint16 type, const QByteArray &body) {
        QByteArray b = PD::u16(type) + body;
        b.append(QByteArray(26 - b.size(), '\0'));
        return b;
    };
    QByteArray out = PD::u32(3) + PD::u32(0);
    out += record(6, {});
    out += record(8, PD::u16(0));
    out += record(0, PD::u16(3) + PD::u16(0xffff) + PD::u16(0));
    const QRectF rf(r);
    for (const QPointF &p : { rf.topLeft(), rf.topRight(), rf.bottomLeft() }) {
        const QByteArray point = PD::pathNumber(p.y() / PF::CanvasHeight) + PD::pathNumber(p.x() / PF::CanvasWidth);
        out += record(1, point + point + point);
    }
    return out;
}

// A hard red shadow, ShadowDistance px to the right
QVariant shadowToTheRight()
{
    return PD::var(PD::descriptor("DrSh", {
        { "enab", true },
        { "Md  ", PD::enumValue("BlnM", "Nrml") },
        { "Clr ", PD::rgb(Qt::red) },
        { "Opct", PD::unitFloat("#Prc", 100.0) },
        { "uglg", false },
        { "lagl", PD::unitFloat("#Ang", 180.0) },
        { "Dstn", PD::unitFloat("#Pxl", ShadowDistance) },
        { "Ckmt", PD::unitFloat("#Pxl", 0.0) },
        { "blur", PD::unitFloat("#Pxl", 0.0) },
        { "Nose", PD::unitFloat("#Prc", 0.0) },
    }));
}

QString readText(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(file.readAll()) : QString();
}

int channelDistance(QRgb a, QRgb b)
{
    return qMax(qMax(qAbs(qRed(a) - qRed(b)), qAbs(qGreen(a) - qGreen(b))), qAbs(qBlue(a) - qBlue(b)));
}

} // namespace

void tst_FlutterDiamondNative::initTestCase()
{
    const QString zoo = QStringLiteral(PSD_ZOO_DIR "/fill/");
    if (!QFileInfo::exists(zoo + "gradient_diamond.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
    for (const char *name : zooFiles)
        m_psds.insert(QString::fromLatin1(name), zoo + QLatin1StringView(name) + ".psd");

    for (const char *name : fixtures) {
        const QString key = QString::fromLatin1(name);
        QHash<QByteArray, QVariant> info = {
            { "lyid", PD::layerId(PF::FeatureLayerId) },
            { "GdFl", PD::gradientFill(PF::GradientKind::Diamond) },
            { "vmsk", key.startsWith("triangle"_L1) ? triangleVectorMask(PF::GradientShapeRect)
                                                     : PD::rectangleVectorMask(PF::GradientShapeRect) },
        };
        if (key.endsWith("shadow"_L1))
            info.insert("lfx2", PD::effects({ { "DrSh", shadowToTheRight() } }));
        QString error;
        const PD::Layer shape = PD::makeLayer("Diamond Shape", PF::GradientShapeRect, QColor(), info);
        const QString psd = PD::write(m_out.path(), key + ".psd", { PD::pixelLayer(), shape }, PD::mergedImage(), &error);
        QVERIFY2(!psd.isEmpty(), qPrintable(error));
        m_psds.insert(key, psd);
    }
}

// Exports into a directory of its own; the Dart file or empty
QString tst_FlutterDiamondNative::exportFile(const QString &key)
{
    const QString dir = m_out.filePath(key);
    const QString dart = dir + "/main_window.dart";
    if (QFileInfo::exists(dart))
        return dart;
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_psds.value(key));
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    QDir().mkpath(dir);
    return QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, dir, config) ? dart : QString();
}

QImage tst_FlutterDiamondNative::capture(const QString &key, QString *error)
{
    if (!m_batch.isPrepared()) {
        for (const QString &k : m_psds.keys())
            m_batch.add(k, [this, k] { return exportFile(k); });
        m_batch.prepare(QStringLiteral(PROJECT_ROOT));
    }
    const FlutterCapture::Result result = m_batch.result(key);
    *error = result.log.right(3000);
    return result.ok ? QImage(result.png).convertToFormat(QImage::Format_RGB32) : QImage();
}

void tst_FlutterDiamondNative::nativeFill_data()
{
    QTest::addColumn<QString>("name");
    for (const char *name : zooFiles)
        QTest::newRow(name) << QString::fromLatin1(name);
}

void tst_FlutterDiamondNative::nativeFill()
{
    QFETCH(QString, name);

    QPsdGuiLayerTreeItemModel guiModel;
    guiModel.load(m_psds.value(name));
    const auto *shape = findDiamond(guiModel);
    QVERIFY(shape);
    const auto fill = shape->fillGradient();
    QVERIFY(fill.lut.size() >= 2);

    const QString dart = exportFile(name);
    QVERIFY(!dart.isEmpty());
    const QString code = readText(dart);
    const QString dir = QFileInfo(dart).absolutePath();

    // Drawn, so nothing of the layer is reported
    for (const auto &u : QPsdExporterPlugin::plugin("Flutter")->unsupportedAttributes())
        QVERIFY2(!u.attribute.contains("gradient fill"_L1), qPrintable(u.layerName + ": "_L1 + u.attribute));
    QVERIFY(!readText(dir + u'/' + QPsdExporterPlugin::unsupportedReportFileName()).contains("diamond gradient fill"_L1));

    // One shader fill with the decoded centre, angle and extent
    static const QRegularExpression fillRe(
        uR"re(PsdDiamondGradient\(\s*angle: ([-\d.e]+),\s*center: const Offset\(([-\d.e]+), ([-\d.e]+)\),(?:\s*dither: true,)?\s*extent: ([-\d.e]+),\s*lutAsset: "assets/images/([^"]+)",\s*\))re"_s);
    QCOMPARE(code.count("PsdDiamondGradient("_L1), 1);
    const auto m = fillRe.match(code);
    QVERIFY2(m.hasMatch(), qPrintable(code));
    const auto near = [](const QString &text, double expected) { return qAbs(text.toDouble() - expected) < 1e-6; };
    QVERIFY2(near(m.captured(1), fill.angle), qPrintable(m.captured(1)));
    QVERIFY2(near(m.captured(2), fill.center.x()), qPrintable(m.captured(2)));
    QVERIFY2(near(m.captured(3), fill.center.y()), qPrintable(m.captured(3)));
    QVERIFY2(near(m.captured(4), fill.extent), qPrintable(m.captured(4)));
    // The extent is half the longer side times the gradient's Scale
    const auto gdfl = shape->record().additionalLayerInformation().value("GdFl").value<QPsdDescriptor>().data();
    const double scale = gdfl.contains("Scl ") ? gdfl.value("Scl ").value<QPsdUnitFloat>().value() / 100.0 : 1.0;
    QVERIFY(near(m.captured(4), qMax(shape->rect().width(), shape->rect().height()) / 2.0 * scale));

    // The only generated image is the ramp, one texel per step
    const QString lutName = m.captured(5);
    const QImage lut = QImage(dir + "/assets/images/" + lutName).convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(lut.size(), QSize(int(fill.lut.size()), 1));
    for (int i = 0; i < lut.width(); ++i)
        QCOMPARE(lut.pixel(i, 0), fill.lut.at(i));
    for (const QString &file : QDir(dir + "/assets/images").entryList(QDir::Files))
        QVERIFY2(file == lutName || file == "background.png"_L1, qPrintable(file));

    // The widget and its shader ship with the export
    QVERIFY(code.contains("import './psd_diamond.dart';"_L1));
    QVERIFY(QFileInfo(dir + "/psd_diamond.dart").size() > 0);
    QVERIFY(QFileInfo(dir + "/shaders/psd_diamond.frag").size() > 0);
}

// An export without a diamond after one with it ships neither file
void tst_FlutterDiamondNative::onlyWhenUsed()
{
    const QString key = u"gradient_radial"_s;
    const QString psd = QStringLiteral(PSD_ZOO_DIR "/fill/gradient_radial.psd");
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in the psd-zoo checkout");
    QVERIFY(!exportFile(QString::fromLatin1(zooFiles[0])).isEmpty());
    m_psds.insert(key, psd);
    const QString dart = exportFile(key);
    m_psds.remove(key);
    QVERIFY(!dart.isEmpty());
    const QString dir = QFileInfo(dart).absolutePath();
    QVERIFY(!readText(dart).contains("PsdDiamondGradient"_L1));
    QVERIFY(!QFileInfo::exists(dir + "/psd_diamond.dart"));
    QVERIFY(!QFileInfo::exists(dir + "/shaders/psd_diamond.frag"));
}

void tst_FlutterDiamondNative::composite_data()
{
    nativeFill_data();
}

// The captured app is Photoshop's merged Image Data, pixel by pixel
void tst_FlutterDiamondNative::composite()
{
    QFETCH(QString, name);
    if (FlutterCapture::flutterExecutable().isEmpty())
        QSKIP("Flutter SDK is not available (set FLUTTER, CONNECTED_DEPS_DIR or put flutter on PATH)");
    QPsdParser parser;
    parser.load(m_psds.value(name));
    const QImage truth = QtPsdGui::imageDataToImage(parser.imageData(), parser.fileHeader(),
                                                    parser.colorModeData(), parser.iccProfile())
        .convertToFormat(QImage::Format_RGB32);
    QVERIFY(!truth.isNull());

    QString error;
    const QImage captured = capture(name, &error);
    QVERIFY2(!captured.isNull(), qPrintable(error));
    QCOMPARE(captured.size(), truth.size());
    int worst = 0;
    QPoint at;
    double sum = 0;
    for (int y = 0; y < truth.height(); ++y) {
        for (int x = 0; x < truth.width(); ++x) {
            const int d = channelDistance(captured.pixel(x, y), truth.pixel(x, y));
            sum += d;
            if (d > worst) {
                worst = d;
                at = QPoint(x, y);
            }
        }
    }
    const QString summary = u"largest channel difference %1 at %2,%3, mean %4"_s
        .arg(worst).arg(at.x()).arg(at.y()).arg(sum / (truth.width() * truth.height()));
    qInfo().noquote() << name << summary;
    QVERIFY2(worst <= 4, qPrintable(summary));
}

void tst_FlutterDiamondNative::outline_data()
{
    QTest::addColumn<QString>("name");
    for (const char *name : fixtures)
        QTest::newRow(name) << QString::fromLatin1(name);
}

// A diamond fill of a vector shape stays inside the outline, and the shape's
// drop shadow is below the fill
void tst_FlutterDiamondNative::outline()
{
    QFETCH(QString, name);
    const bool triangle = name.startsWith("triangle"_L1);
    const bool shadow = name.endsWith("shadow"_L1);
    QPsdGuiLayerTreeItemModel guiModel;
    guiModel.load(m_psds.value(name));
    const auto *shape = findDiamond(guiModel);
    QVERIFY(shape);
    const auto fill = shape->fillGradient();
    const QRect rect = shape->rect();

    const QString dart = exportFile(name);
    QVERIFY(!dart.isEmpty());
    const QString code = readText(dart);
    static const QRegularExpression pathRe(uR"re(PsdDiamondGradient\([^;]*?path: Path\(\))re"_s);
    QVERIFY2(code.contains(pathRe), qPrintable(code));

    if (FlutterCapture::flutterExecutable().isEmpty())
        QSKIP("Flutter SDK is not available (set FLUTTER, CONNECTED_DEPS_DIR or put flutter on PATH)");
    QString error;
    const QImage captured = capture(name, &error);
    QVERIFY2(!captured.isNull(), qPrintable(error));

    const auto check = [&](const QPoint &p, QRgb expected, const char *what) {
        return channelDistance(captured.pixel(p), expected) <= 3 ? QString()
            : u"%1 at %2,%3: %4, expected %5"_s.arg(QLatin1StringView(what)).arg(p.x()).arg(p.y())
                  .arg(QColor(captured.pixel(p)).name(), QColor(expected).name());
    };
    const auto ramp = [&](const QPoint &p) {
        const QPointF d = QPointF(p - rect.topLeft()) - fill.center;   // the fixture's angle is a right one
        const double t = qBound(0.0, (qAbs(d.x()) + qAbs(d.y())) / fill.extent, 1.0);
        return fill.lut.at(qRound(t * (fill.lut.size() - 1)));
    };
    QCOMPARE(fill.angle, 90.0);

    QStringList wrong;
    // Inside: the ramp, also where the shadow passes below it
    for (const QPoint &offset : { QPoint(5, 5), QPoint(30, 20), QPoint(50, 50), QPoint(90, 10) })
        wrong << check(rect.topLeft() + offset, ramp(rect.topLeft() + offset), "fill");
    // The lower right half is outside the triangle
    const QPoint corner = rect.bottomRight() - QPoint(5, 5);
    wrong << check(corner, triangle ? PF::PixelLayerColor.rgb() : ramp(corner), "lower right corner");
    // Right of the outline: the shadow, or the layer below
    const QPoint right = QPoint(rect.right() + ShadowDistance / 2, rect.top() + 5);
    wrong << check(right, shadow ? QColor(Qt::red).rgb() : PF::PixelLayerColor.rgb(), "right of the shape");
    wrong.removeAll(QString());
    QVERIFY2(wrong.isEmpty(), qPrintable(wrong.join(u'\n')));
}

QTEST_MAIN(tst_FlutterDiamondNative)
#include "tst_psdexporter_flutter_diamond_native.moc"
