// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QGradient>
#include <QtGui/QImage>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

// Guards the Flutter export of solid fills, gradient fills and basic shapes
// that already come out right. Everything is asserted on the emitted Dart
// source (no Flutter SDK, no rendering) against facts qtpsd decodes from the
// Photoshop-authored psd-zoo files and the Photoshop-merged composite.
// Pattern fills, diamond gradients and no-fill shapes have suites of their
// own (flutter_pattern_native, flutter_diamond_native, flutter_fills).
class tst_FlutterGuardFills : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void layers_data();
    void layers();

private:
    QString m_zoo;
    QTemporaryDir m_out;
};

struct FileNames : QPsdExporterPlugin
{
    using QPsdExporterPlugin::imageFileName;
};

void tst_FlutterGuardFills::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/fill/solid_color_fill.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

void tst_FlutterGuardFills::layers_data()
{
    QTest::addColumn<QString>("file");
    const char *files[] = {
        "fill/solid_color_fill", "fill/multiple_solid_colors", "fill/opacity", "fill/opacity_1",
        "fill/vs_opacity",
        "fill/gradient_linear", "fill/gradient_three_stops", "fill/gradient_radial",
        "fill/gradient_reflected", "fill/gradient_dither",
        "fill/gradient_opacity_stops", "fill/gradient_interp_classic",
        "fill/gradient_interp_linear", "fill/gradient_interp_smooth",
        "fill/gradient_interp_perceptual", "fill/gradient_interp_stripes",
        "fill/gradient_interp_stripes_five", "fill/gradient_interp_stripes_radial",
        "fill/gradient_interp_all_stacked",
        "shape/rect_small", "shape/rect_full", "shape/square", "shape/circle",
        "shape/ellipse", "shape/ellipse_tall", "shape/ellipse_wide",
        "shape/multiple_on_layer", "shape/gradient_fill", "shape/gradient_fill_perceptual",
        "shape/gradient_fill_stripes",
    };
    for (const char *f : files)
        QTest::newRow(f) << QString::fromLatin1(f);
}

// Index of the bracket closing the one at open, or -1.
static qsizetype matchingBracket(const QString &text, qsizetype open)
{
    int depth = 0;
    bool inString = false;
    for (qsizetype i = open; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (inString) {
            if (c == u'\\')
                ++i;
            else if (c == u'"')
                inString = false;
            continue;
        }
        if (c == u'"')
            inString = true;
        else if (c == u'(' || c == u'[' || c == u'{')
            ++depth;
        else if (c == u')' || c == u']' || c == u'}' )
            if (--depth == 0)
                return i;
    }
    return -1;
}

// The Positioned(...) blocks of the Stack, in paint order (bottom first).
static QStringList positionedBlocks(const QString &dart)
{
    QStringList blocks;
    qsizetype pos = 0;
    while ((pos = dart.indexOf("Positioned(", pos)) >= 0) {
        const qsizetype open = pos + qsizetype(strlen("Positioned"));
        const qsizetype close = matchingBracket(dart, open);
        if (close < 0)
            break;
        blocks << dart.mid(pos, close - pos + 1);
        pos = close;
    }
    return blocks;
}

static QList<QColor> emittedColors(const QString &block, qsizetype from = 0)
{
    static const QRegularExpression re(u"Color\\.fromARGB\\((\\d+), (\\d+), (\\d+), (\\d+)\\)"_s);
    QList<QColor> colors;
    auto it = re.globalMatch(block, from);
    while (it.hasNext()) {
        const auto m = it.next();
        colors << QColor(m.captured(2).toInt(), m.captured(3).toInt(), m.captured(4).toInt(), m.captured(1).toInt());
    }
    return colors;
}

static int intArg(const QString &block, const QString &name)
{
    const QRegularExpression re(u"\\n\\s*%1: (-?\\d+),"_s.arg(name));
    const auto m = re.match(block);
    return m.hasMatch() ? m.captured(1).toInt() : INT_MIN;
}

static void compareColor(const QColor &actual, const QColor &expected, int tolerance, const QString &what)
{
    QVERIFY2(qAbs(actual.red() - expected.red()) <= tolerance
                 && qAbs(actual.green() - expected.green()) <= tolerance
                 && qAbs(actual.blue() - expected.blue()) <= tolerance
                 && qAbs(actual.alpha() - expected.alpha()) <= tolerance,
             qPrintable(u"%1: emitted %2 expected %3"_s.arg(what, actual.name(QColor::HexArgb), expected.name(QColor::HexArgb))));
}

void tst_FlutterGuardFills::layers()
{
    QFETCH(QString, file);

    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/" + file + ".psd");
    QVERIFY(model.rowCount() > 0);

    // Visible layers, top-most first as decoded; Flutter paints bottom first.
    QList<const QPsdAbstractLayerItem *> layers;
    for (int row = model.rowCount() - 1; row >= 0; --row) {
        const auto *item = model.layerItem(model.index(row, 0));
        QVERIFY(item);
        QVERIFY2(item->type() == QPsdAbstractLayerItem::Shape || item->type() == QPsdAbstractLayerItem::Image,
                 "unexpected layer type in a fill/shape file");
        if (item->isVisible())
            layers << item;
    }
    QVERIFY(!layers.isEmpty());

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const QString to = m_out.filePath(QString(file).replace(u'/', u'_'));
    QVERIFY(QDir().mkpath(to));
    QVERIFY(QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, to, config));

    QFile dartFile(to + "/main_window.dart");
    QVERIFY(dartFile.open(QIODevice::ReadOnly));
    const QString dart = QString::fromUtf8(dartFile.readAll());
    QVERIFY(dart.contains("class MainWindow extends StatelessWidget"));
    QVERIFY(dart.contains(u"width: %1,"_s.arg(model.size().width())));
    QVERIFY(dart.contains(u"height: %1,"_s.arg(model.size().height())));

    // Every visible layer is emitted, in order
    const QStringList blocks = positionedBlocks(dart);
    QCOMPARE(blocks.size(), layers.size());

    const QImage merged = guiModel.mergedImage().convertToFormat(QImage::Format_ARGB32);

    for (int i = 0; i < layers.size(); ++i) {
        const auto *item = layers.at(i);
        const QString &block = blocks.at(i);
        const QString what = u"%1 layer '%2'"_s.arg(file, item->name());

        // Position and size come from the decoded layer rectangle
        const QRect rect = item->rect();
        QCOMPARE(intArg(block, "left"), rect.x());
        QCOMPARE(intArg(block, "top"), rect.y());
        QCOMPARE(intArg(block, "width"), rect.width());
        QCOMPARE(intArg(block, "height"), rect.height());

        if (item->type() == QPsdAbstractLayerItem::Image) {
            const QString asset = FileNames::imageFileName(item->name(), "PNG");
            QVERIFY2(block.contains(u"\"assets/images/%1\""_s.arg(asset)), qPrintable(what + ": asset not referenced"));
            QVERIFY2(QFileInfo::exists(to + "/assets/images/" + asset), qPrintable(what + ": asset missing"));
            // Fill/layer opacity combine into one Opacity widget
            const qreal opacity = item->opacity() * item->fillOpacity();
            if (opacity < 0.999) {
                static const QRegularExpression re(u"opacity: ([0-9.eE+-]+),"_s);
                const auto m = re.match(block);
                QVERIFY2(m.hasMatch(), qPrintable(what + ": Opacity missing"));
                QVERIFY2(qAbs(m.captured(1).toDouble() - opacity) < 0.001, qPrintable(what + ": wrong opacity"));
            } else {
                QVERIFY2(!block.contains("Opacity("), qPrintable(what + ": unexpected Opacity"));
            }
            continue;
        }

        const auto *shape = static_cast<const QPsdShapeLayerItem *>(item);
        const QBrush brush = shape->brush();
        const QGradient *gradient = brush.gradient();
        const QList<QColor> colors = emittedColors(block);
        if (gradient) {
            // Gradient: same stops, in order, with the decoded colours
            const QGradientStops stops = gradient->stops();
            QVERIFY(stops.size() >= 2);
            QCOMPARE(colors.size(), stops.size());
            static const QRegularExpression stopRe(u"stops: \\[([^\\]]*)\\]"_s);
            const auto sm = stopRe.match(block);
            QVERIFY2(sm.hasMatch(), qPrintable(what + ": stops missing"));
            QStringList positions = sm.captured(1).split(u',');
            positions.removeIf([](const QString &p) { return p.trimmed().isEmpty(); });
            QCOMPARE(positions.size(), stops.size());
            for (int s = 0; s < stops.size(); ++s) {
                compareColor(colors.at(s), stops.at(s).second, 1, what + u" stop %1"_s.arg(s));
                QVERIFY2(qAbs(positions.at(s).toDouble() - stops.at(s).first) < 0.001,
                         qPrintable(what + u": stop %1 position"_s.arg(s)));
            }
            const char *type = nullptr;
            switch (gradient->type()) {
            case QGradient::LinearGradient: type = "LinearGradient("; break;
            case QGradient::RadialGradient: type = "RadialGradient("; break;
            case QGradient::ConicalGradient: type = "SweepGradient("; break;
            default: QFAIL("unexpected gradient type");
            }
            QVERIFY2(block.contains(type), qPrintable(what + ": wrong gradient widget"));
        } else {
            // Solid shape: the decoded colour, which is also what Photoshop
            // composited in the middle of the shape.
            QVERIFY2(!colors.isEmpty(), qPrintable(what + ": no colour"));
            compareColor(colors.first(), brush.color(), 0, what);
            QVERIFY(!merged.isNull());
            // (two rectangles on one layer leave the box centre empty)
            if (file != "shape/multiple_on_layer") {
                const QColor center = merged.pixelColor(rect.center());
                compareColor(colors.first(), QColor(center.red(), center.green(), center.blue(), 255), 1,
                             what + " vs Photoshop composite");
            }
            QVERIFY2(!block.contains("Gradient("), qPrintable(what + ": unexpected gradient"));
        }

        // Rounded/elliptic shapes keep their geometry inside the box
        static const QRegularExpression pathRe(u"\\.\\.(?:moveTo|cubicTo|lineTo)\\(([^)]*)\\)"_s);
        auto it = pathRe.globalMatch(block);
        while (it.hasNext()) {
            const QStringList nums = it.next().captured(1).split(u',');
            for (int n = 0; n + 1 < nums.size(); n += 2) {
                const double x = nums.at(n).toDouble();
                const double y = nums.at(n + 1).toDouble();
                QVERIFY2(x >= -0.01 && x <= rect.width() + 0.01 && y >= -0.01 && y <= rect.height() + 0.01,
                         qPrintable(what + ": path outside its box"));
            }
        }
    }
}

QTEST_MAIN(tst_FlutterGuardFills)
#include "tst_psdexporter_flutter_guard_fills.moc"
