// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdShapeLayerItem>

#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtCore/QtEndian>
#include <QtGui/QConicalGradient>
#include <QtTest/QtTest>

#include <cmath>
#include <functional>

// Flutter clamps the directions outside [startAngle, endAngle] of a
// SweepGradient to an end colour, and measures them in [0, 2 pi): a sweep that
// does not start at 0 needs TileMode.repeated to cover the full turn.
//
// The psd-zoo files only hold angle gradients at 0 degrees, and no angle
// gradient stroke, so the other angles and the strokes are decoded settings
// edited here; only the emitted structure is checked.
class tst_FlutterSweepGradient : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void fill_data();
    void fill();
    void vectorStroke_data();
    void vectorStroke();
    void strokeEffect_data();
    void strokeEffect();
    void otherTypes_data();
    void otherTypes();

private:
    using Edit = std::function<void(QPsdAbstractLayerItem *)>;
    QString exportDart(const QString &psd, const Edit &edit = {});

    QString m_zoo;
    QTemporaryDir m_out;
    int m_count = 0;
};

namespace {

struct Sweep {
    bool found = false;
    bool repeated = false;
    double start = 0;
    double end = 0;
    QList<QColor> colors;
    QList<double> stops;
};

Sweep parseSweep(const QString &dart)
{
    Sweep s;
    const qsizetype at = dart.indexOf("SweepGradient(");
    if (at < 0)
        return s;
    // Up to the parenthesis that closes SweepGradient(
    qsizetype end = dart.indexOf('(', at) + 1;
    for (int depth = 1; end < dart.size() && depth > 0; ++end) {
        if (dart.at(end) == '(')
            ++depth;
        else if (dart.at(end) == ')')
            --depth;
    }
    const QString body = dart.mid(at, end - at);
    s.found = true;
    s.repeated = body.contains("tileMode: TileMode.repeated,");
    const auto number = [&body](const QString &name) {
        const QRegularExpression re(name + R"(:\s*([-0-9.eE+]+))");
        const auto m = re.match(body);
        return m.hasMatch() ? m.captured(1).toDouble() : qQNaN();
    };
    s.start = number("startAngle");
    s.end = number("endAngle");
    static const QRegularExpression colorRe(R"(Color\.fromARGB\(\s*(\d+),\s*(\d+),\s*(\d+),\s*(\d+)\))");
    for (auto it = colorRe.globalMatch(body); it.hasNext();) {
        const auto m = it.next();
        s.colors << QColor(m.captured(2).toInt(), m.captured(3).toInt(), m.captured(4).toInt(),
                           m.captured(1).toInt());
    }
    static const QRegularExpression stopsRe(R"(stops:\s*\[([^\]]*)\])");
    const QString list = stopsRe.match(body).captured(1);
    for (const QString &n : list.split(',', Qt::SkipEmptyParts)) {
        if (!n.trimmed().isEmpty())
            s.stops << n.trimmed().toDouble();
    }
    return s;
}

// Difference of two directions, in (-pi, pi]
double angleDifference(double a, double b)
{
    return std::remainder(a - b, 2 * M_PI);
}

// -angle, normalised to [0, 2 pi)
void verifyStart(const Sweep &s, double angle)
{
    QVERIFY2(s.start >= 0 && s.start < 2 * M_PI, qPrintable(QString::number(s.start)));
    QVERIFY2(qAbs(angleDifference(s.start, -angle * M_PI / 180)) < 1e-4,
             qPrintable(QString::number(s.start)));
}

// The emitted ramp is the decoded one of qtpsd, which runs counter-clockwise
// (QConicalGradient), turned round
void compareStops(const Sweep &s, const QGradientStops &qtStops)
{
    QCOMPARE(s.colors.size(), qtStops.size());
    QCOMPARE(s.stops.size(), qtStops.size());
    for (qsizetype i = 0; i < qtStops.size(); ++i) {
        const auto &stop = qtStops.at(qtStops.size() - 1 - i);
        QVERIFY(qAbs(s.stops.at(i) - (1.0 - stop.first)) < 1e-4);
        QCOMPARE(s.colors.at(i).rgba(), stop.second.rgba());
    }
}

// The first layer with a gradient: a fill, a vector stroke or a stroke effect
QPsdAbstractLayerItem *findGradientLayer(const QPsdExporterTreeItemModel &model, const QModelIndex &parent = {})
{
    for (int i = 0; i < model.rowCount(parent); ++i) {
        const QModelIndex index = model.index(i, 0, parent);
        const auto *item = model.layerItem(index);
        if (item) {
            const auto *border = item->border();
            bool found = border && border->isEnable() && border->fillType() == QPsdBorder::Gradient;
            if (item->type() == QPsdAbstractLayerItem::Shape) {
                const auto *shape = static_cast<const QPsdShapeLayerItem *>(item);
                found = found || shape->brush().gradient() || shape->pen().brush().gradient();
            }
            if (found)
                return const_cast<QPsdAbstractLayerItem *>(item);
        }
        if (auto *layer = findGradientLayer(model, index))
            return layer;
    }
    return nullptr;
}

QBrush conical(const QGradient *ramp, const QSize &size, double angle)
{
    QConicalGradient gradient(size.width() / 2.0, size.height() / 2.0, angle);
    gradient.setStops(ramp->stops());
    return QBrush(gradient);
}

} // namespace

void tst_FlutterSweepGradient::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/fill/gradient_angle.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

// Exports psd (absolute, or relative to psd-zoo) after editing its first layer
// with a gradient, and returns main_window.dart
QString tst_FlutterSweepGradient::exportDart(const QString &psd, const Edit &edit)
{
    const QString path = QDir(m_zoo).absoluteFilePath(psd);
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(path);
    QPsdAbstractLayerItem *layer = findGradientLayer(model);
    if (!layer) {
        qWarning() << "no layer with a gradient in" << path;
        return {};
    }
    if (edit)
        edit(layer);
    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    const QString dir = m_out.filePath(QString::number(m_count++));
    auto *exporter = QPsdExporterPlugin::plugin("Flutter");
    if (!QDir().mkpath(dir) || !exporter || !exporter->exportTo(&model, dir, config))
        return {};
    QFile file(dir + "/main_window.dart");
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll());
}

void tst_FlutterSweepGradient::fill_data()
{
    QTest::addColumn<QString>("psd");
    QTest::addColumn<bool>("edit");
    QTest::addColumn<double>("angle");

    for (const char *name : { "gradient_angle", "gradient_interp_perceptual_angle" }) {
        const QString psd = QStringLiteral("fill/%1.psd").arg(QLatin1String(name));
        QTest::newRow(name) << psd << false << 0.0;
        for (double angle : { 90.0, -90.0, 180.0, 37.0 })
            QTest::addRow("%s at %g", name, angle) << psd << true << angle;
    }
}

void tst_FlutterSweepGradient::fill()
{
    QFETCH(QString, psd);
    QFETCH(bool, edit);
    QFETCH(double, angle);

    QGradientStops decoded;
    const QString dart = exportDart(psd, [&](QPsdAbstractLayerItem *layer) {
        QCOMPARE(layer->type(), QPsdAbstractLayerItem::Shape);
        auto *shape = static_cast<QPsdShapeLayerItem *>(layer);
        const QGradient *g = shape->brush().gradient();
        QCOMPARE(g->type(), QGradient::ConicalGradient);
        if (edit)
            shape->setBrush(conical(g, shape->rect().size(), angle));
        else
            QCOMPARE(static_cast<const QConicalGradient *>(g)->angle(), angle);
        decoded = shape->brush().gradient()->stops();
    });
    const Sweep s = parseSweep(dart);
    QVERIFY2(s.found, qPrintable(dart));
    QVERIFY(s.repeated);
    QVERIFY(qAbs(s.end - s.start - 2 * M_PI) < 1e-4);
    // Counterclockwise from 3 o'clock, as Flutter's clockwise start angle.
    // Inferred, not checked against Photoshop: no psd-zoo file has an angle
    // gradient fill at another angle than 0
    verifyStart(s, angle);
    compareStops(s, decoded);
}

void tst_FlutterSweepGradient::vectorStroke_data()
{
    QTest::addColumn<double>("angle");
    for (double angle : { 0.0, 90.0, -90.0 })
        QTest::addRow("%g", angle) << angle;
}

void tst_FlutterSweepGradient::vectorStroke()
{
    QFETCH(double, angle);

    QGradientStops decoded;
    const QString dart = exportDart("shape/stroke_gradient.psd", [&](QPsdAbstractLayerItem *layer) {
        QCOMPARE(layer->type(), QPsdAbstractLayerItem::Shape);
        auto *shape = static_cast<QPsdShapeLayerItem *>(layer);
        QPen pen = shape->pen();
        QVERIFY(pen.brush().gradient());
        pen.setBrush(conical(pen.brush().gradient(), shape->rect().size(), angle));
        shape->setPen(pen);
        decoded = pen.brush().gradient()->stops();
    });
    QVERIFY2(dart.contains("QtPsdStroke("), qPrintable(dart));
    const Sweep s = parseSweep(dart);
    QVERIFY2(s.found, qPrintable(dart));
    QVERIFY(s.repeated);
    QVERIFY(qAbs(s.end - s.start - 2 * M_PI) < 1e-4);
    verifyStart(s, angle);
    compareStops(s, decoded);
}

void tst_FlutterSweepGradient::strokeEffect_data()
{
    QTest::addColumn<double>("angle");
    for (double angle : { 0.0, 90.0, -90.0, 37.0 })
        QTest::addRow("%g", angle) << angle;
}

// QPsdBorder has no setters: a copy of the Photoshop file gets an angle
// gradient at the wanted angle in place of its linear one
void tst_FlutterSweepGradient::strokeEffect()
{
    QFETCH(double, angle);

    QFile source(m_zoo + "/effect/stroke_gradient.psd");
    QVERIFY(source.open(QIODevice::ReadOnly));
    QByteArray data = source.readAll();
    const QByteArray linear("GrdT\0\0\0\0Lnr ", 12);
    QVERIFY(data.contains(linear));
    data.replace(linear, QByteArray("GrdT\0\0\0\0Angl", 12));
    const QByteArray key("AnglUntF#Ang");
    int angles = 0;
    for (qsizetype at = data.indexOf(key); at >= 0; at = data.indexOf(key, at + 1), ++angles)
        qToBigEndian(angle, data.data() + at + key.size());
    QVERIFY(angles > 0);
    const QString psd = m_out.filePath(QStringLiteral("stroke_%1.psd").arg(angle));
    QFile copy(psd);
    QVERIFY(copy.open(QIODevice::WriteOnly));
    QCOMPARE(copy.write(data), data.size());
    copy.close();

    bool decoded = false;
    const QString dart = exportDart(psd, [&](QPsdAbstractLayerItem *layer) {
        const QPsdBorder *border = layer->border();
        QVERIFY(border);
        QCOMPARE(border->gradientType(), QByteArray("Angl"));
        QCOMPARE(border->gradientAngle(), angle);
        decoded = true;
    });
    QVERIFY(decoded);
    const Sweep s = parseSweep(dart);
    QVERIFY2(s.found, qPrintable(dart));
    QVERIFY(s.repeated);
    QVERIFY(qAbs(s.end - s.start - 2 * M_PI) < 1e-4);
    // Counterclockwise in Photoshop, clockwise in Flutter
    QVERIFY(qAbs(angleDifference(s.start, -angle * M_PI / 180)) < 1e-4);
    QVERIFY(s.colors.size() >= 2);
    QCOMPARE(s.colors.size(), s.stops.size());
    QCOMPARE(s.stops.first(), 0.0);
    QCOMPARE(s.stops.last(), 1.0);
}

void tst_FlutterSweepGradient::otherTypes_data()
{
    QTest::addColumn<QString>("psd");
    QTest::addColumn<QString>("type");
    QTest::newRow("linear fill") << "fill/gradient_linear.psd" << "LinearGradient(";
    QTest::newRow("radial fill") << "fill/gradient_radial.psd" << "RadialGradient(";
    QTest::newRow("reflected fill") << "fill/gradient_reflected.psd" << "LinearGradient(";
    QTest::newRow("vector stroke") << "shape/stroke_gradient.psd" << "LinearGradient(";
    QTest::newRow("stroke effect") << "effect/stroke_gradient.psd" << "LinearGradient(";
}

void tst_FlutterSweepGradient::otherTypes()
{
    QFETCH(QString, psd);
    QFETCH(QString, type);

    const QString dart = exportDart(psd);
    QVERIFY2(dart.contains(type), qPrintable(dart));
    QVERIFY(!dart.contains("SweepGradient("));
    QVERIFY(!dart.contains("tileMode: TileMode.repeated"));
}

QTEST_MAIN(tst_FlutterSweepGradient)
#include "tst_psdexporter_flutter_sweep_gradient.moc"
