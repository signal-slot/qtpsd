// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdUnitFloat>
#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdImageLayerItem>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

#include <cmath>
#include <functional>
#include <optional>

using namespace Qt::StringLiterals;

// The gradient overlay of a raster layer in the Flutter export, drawn by
// QPsdExporterFlutterPlugin::outputGradientOverlay() as a Flutter gradient
// over the layer asset and kept inside the layer's alpha by a saveLayer
// blend. The gradient emitted for the Photoshop-authored
// psd-zoo effect/gradient_overlay and gradient_overlay2 is evaluated here the
// way Flutter does and compared with the values qtpsd decodes from the file
// (the GrFl descriptor and QPsdAbstractLayerItem::gradientOverlayImage()).
// The options those two files do not use (type, angle, scale, offset,
// reverse, alignment, blend mode) are set in the descriptor Photoshop stored
// in them. How close the render comes to Photoshop's merged Image Data is
// floored by flutter_effects_score.
using Descriptor = QHash<QByteArray, QVariant>;
using Edit = std::function<void(Descriptor *)>;
Q_DECLARE_METATYPE(Edit)
using Tweak = std::function<void(QPsdAbstractLayerItem *)>;

class tst_FlutterGradientOverlay : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void photoshopFile_data();
    void photoshopFile();
    void options_data();
    void options();
    void blendMode();
    void unsupportedBlendMode();
    void diamond();
    void fillOpacity_data();
    void fillOpacity();
    void effectsOff();

private:
    struct Export {
        QString dir;
        QString dart;
        QString asset;
        QStringList layerAssets; // the asset names of all image layers
        QImage own;          // the layer's own pixels
        bool fillInAsset = false; // saveLayerImage() put Fill in the alpha
        QImage expected;     // the overlay's gradient, as qtpsd decodes it
        QRect rect;
        QStringList reported; // of the overlay layer
    };
    // Exports file after edit changed the layer's effects descriptor, with
    // the layer moved by offset and changed by tweak
    void exportPsd(const QString &file, const Edit &edit, Export *out, const QPoint &offset = {}, const Tweak &tweak = {});
    static void verifyDrawn(const Export &e);
    static void verifyNotBaked(const Export &e);

    QString m_zoo;
    QTemporaryDir m_out;
    int m_count = 0;
};

struct FileNames : QPsdExporterPlugin
{
    using QPsdExporterPlugin::imageFileName;
};

static QPsdEnum psdEnum(const QByteArray &type, const QByteArray &value)
{
    QPsdEnum e;
    e.setType(type);
    e.setValue(value);
    return e;
}

static QVariant unit(const QByteArray &type, double value)
{
    return QVariant::fromValue(QPsdUnitFloat(type, value));
}

// An Edit of the effects descriptor that edits every gradient overlay in it
static Edit overlayEdit(const Edit &edit)
{
    return [edit](Descriptor *fx) {
        const auto changed = [&](const QVariant &v) {
            QPsdDescriptor descriptor = v.value<QPsdDescriptor>();
            Descriptor data = descriptor.data();
            edit(&data);
            descriptor.setData(data);
            return QVariant::fromValue(descriptor);
        };
        if (fx->contains("GrFl"))
            fx->insert("GrFl", changed(fx->value("GrFl")));
        if (fx->contains("gradientFillMulti")) {
            QVariantList list = fx->value("gradientFillMulti").toList();
            for (QVariant &v : list)
                v = changed(v);
            fx->insert("gradientFillMulti", list);
        }
    };
}

void tst_FlutterGradientOverlay::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/effect/gradient_overlay.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

static QModelIndex findOverlayLayer(const QPsdExporterTreeItemModel &model, const QModelIndex &parent = {})
{
    for (int i = 0; i < model.rowCount(parent); ++i) {
        const QModelIndex index = model.index(i, 0, parent);
        const auto *item = model.layerItem(index);
        if (item && item->type() == QPsdAbstractLayerItem::Image && item->hasGradientOverlay())
            return index;
        const QModelIndex found = findOverlayLayer(model, index);
        if (found.isValid())
            return found;
    }
    return {};
}

void tst_FlutterGradientOverlay::exportPsd(const QString &file, const Edit &edit, Export *out, const QPoint &offset, const Tweak &tweak)
{
    const QString path = m_zoo + "/effect/" + file + ".psd";
    QVERIFY2(QFileInfo::exists(path), qPrintable(path));
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(path);
    const QModelIndex index = findOverlayLayer(model);
    QVERIFY2(index.isValid(), "no pixel layer with a gradient overlay");
    auto *layer = const_cast<QPsdAbstractLayerItem *>(model.layerItem(index));
    if (tweak)
        tweak(layer);

    if (edit) {
        QPsdLayerRecord record = layer->record();
        auto info = record.additionalLayerInformation();
        for (const QByteArray &key : { "lfx2"_ba, "lmfx"_ba }) {
            if (!info.value(key).canConvert<QPsdDescriptor>())
                continue;
            QPsdDescriptor fx = info.value(key).value<QPsdDescriptor>();
            Descriptor data = fx.data();
            edit(&data);
            fx.setData(data);
            info.insert(key, QVariant::fromValue(fx));
        }
        record.setAdditionalLayerInformation(info);
        record.setRect(record.rect().translated(offset));
        layer->setRect(layer->rect().translated(offset));
        layer->setRecord(record);
    }

    out->rect = layer->rect();
    out->own = layer->image().convertToFormat(QImage::Format_ARGB32);
    out->fillInAsset = layer->fillOpacity() < 1.0 && !layer->dropShadow().isEmpty();
    out->asset = FileNames::imageFileName(layer->name(), "PNG");
    for (int i = 0; i < model.rowCount(); ++i)
        out->layerAssets.append(FileNames::imageFileName(model.layerItem(model.index(i, 0))->name(), "PNG"));
    {
        // The item keeps what it decoded when it was made
        QPsdImageLayerItem decoded(layer->record());
        out->expected = decoded.gradientOverlayImage(out->rect.size()).convertToFormat(QImage::Format_ARGB32);
    }

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    out->dir = m_out.filePath(QString::number(m_count++));
    QVERIFY(QDir().mkpath(out->dir));
    auto *exporter = QPsdExporterPlugin::plugin("Flutter");
    QVERIFY(exporter->exportTo(&model, out->dir, config));
    for (const auto &u : exporter->unsupportedAttributes()) {
        if (u.layerName == layer->name())
            out->reported.append(u.attribute);
    }
    QFile dart(out->dir + "/main_window.dart");
    QVERIFY(dart.open(QIODevice::ReadOnly));
    out->dart = QString::fromUtf8(dart.readAll()).replace(QLatin1String("\r\n"), QLatin1String("\n"));
    // The layer itself is there whatever happens to its overlay
    QVERIFY2(out->dart.contains(u"\"assets/images/%1\""_s.arg(out->asset)), qPrintable(out->dart));
    verifyNotBaked(*out);
}

// The saved layer image holds the layer's own pixels, and there is no
// further image for the overlay
void tst_FlutterGradientOverlay::verifyNotBaked(const Export &e)
{
    const QImage asset(e.dir + "/assets/images/" + e.asset);
    QVERIFY2(!asset.isNull(), qPrintable(e.asset));
    if (e.fillInAsset)
        QCOMPARE(asset.size(), e.own.size());
    else
        QCOMPARE(asset.convertToFormat(QImage::Format_ARGB32), e.own);
    const QStringList files = QDir(e.dir + "/assets/images").entryList(QDir::Files);
    for (const QString &f : files)
        QVERIFY2(e.layerAssets.contains(f), qPrintable(f));
}

namespace {
// A LinearGradient, RadialGradient or SweepGradient of the export
struct Gradient {
    QString type;
    QPointF begin, end, center; // Alignment
    double radius = 0;
    double startAngle = 0;
    double endAngle = 0;
    bool repeated = false;
    QList<double> stops;
    QList<QColor> colors;

    static std::optional<Gradient> parse(const QString &dart)
    {
        static const QRegularExpression head(uR"(gradient: ((Linear|Radial|Sweep)Gradient)\()"_s);
        const auto h = head.match(dart);
        if (!h.hasMatch())
            return std::nullopt;
        // Up to the bracket closing the gradient
        qsizetype end = h.capturedEnd();
        for (int depth = 1; end < dart.size() && depth > 0; ++end) {
            if (dart.at(end) == u'(')
                ++depth;
            else if (dart.at(end) == u')')
                --depth;
        }
        const QString text = dart.mid(h.capturedEnd(), end - h.capturedEnd());
        const auto alignment = [&](const QString &name) {
            const auto m = QRegularExpression(uR"(\b%1: Alignment\(([^,]+), ([^)]+)\))"_s.arg(name)).match(text);
            return QPointF(m.captured(1).toDouble(), m.captured(2).toDouble());
        };
        const auto number = [&](const QString &name) {
            return QRegularExpression(uR"(\b%1: ([-0-9.e+]+))"_s.arg(name)).match(text).captured(1).toDouble();
        };
        Gradient g;
        g.type = h.captured(1);
        g.begin = alignment(u"begin"_s);
        g.end = alignment(u"end"_s);
        g.center = alignment(u"center"_s);
        g.radius = number(u"radius"_s);
        g.startAngle = number(u"startAngle"_s);
        g.endAngle = number(u"endAngle"_s);
        g.repeated = text.contains(u"tileMode: TileMode.repeated"_s);
        const auto stops = QRegularExpression(uR"(\bstops: \[([^\]]*)\])"_s).match(text);
        for (const QString &s : stops.captured(1).split(u',')) {
            if (!s.trimmed().isEmpty())
                g.stops.append(s.trimmed().toDouble());
        }
        static const QRegularExpression argb(uR"(Color\.fromARGB\((\d+), (\d+), (\d+), (\d+)\))"_s);
        for (auto it = argb.globalMatch(text); it.hasNext();) {
            const auto m = it.next();
            g.colors.append(QColor(m.captured(2).toInt(), m.captured(3).toInt(), m.captured(4).toInt(), m.captured(1).toInt()));
        }
        return g;
    }

    // The colour Flutter paints at p in a box of the given size
    QColor at(const QPointF &p, const QSizeF &size) const
    {
        const auto place = [&](const QPointF &a) {
            return QPointF((a.x() + 1) / 2 * size.width(), (a.y() + 1) / 2 * size.height());
        };
        double t = 0;
        if (type == "LinearGradient"_L1) {
            const QPointF b = place(begin);
            const QPointF d = place(end) - b;
            t = QPointF::dotProduct(p - b, d) / QPointF::dotProduct(d, d);
        } else if (type == "RadialGradient"_L1) {
            const QPointF d = p - place(center);
            t = std::hypot(d.x(), d.y()) / (radius * std::min(size.width(), size.height()));
        } else {
            // Clockwise from the positive x axis, 0 to 2 pi
            const QPointF d = p - place(center);
            double a = std::atan2(d.y(), d.x());
            if (a < 0)
                a += 2 * M_PI;
            t = (a - startAngle) / (endAngle - startAngle);
            if (repeated)
                t -= std::floor(t);
        }
        t = std::clamp(t, 0.0, 1.0);
        int i = 0;
        while (i + 2 < stops.size() && stops.at(i + 1) < t)
            ++i;
        const double range = stops.at(i + 1) - stops.at(i);
        const double f = range > 0 ? std::clamp((t - stops.at(i)) / range, 0.0, 1.0) : 0;
        const QColor a = colors.at(i);
        const QColor b = colors.at(i + 1);
        const auto mix = [f](int x, int y) { return qRound(x + (y - x) * f); };
        return QColor(mix(a.red(), b.red()), mix(a.green(), b.green()), mix(a.blue(), b.blue()), mix(a.alpha(), b.alpha()));
    }
};
} // namespace

// The emitted gradient paints what qtpsd decodes, inside the layer's alpha
void tst_FlutterGradientOverlay::verifyDrawn(const Export &e)
{
    const auto g = Gradient::parse(e.dart);
    QVERIFY2(g, qPrintable(e.dart));
    QVERIFY(g->stops.size() >= 2);
    QCOMPARE(g->colors.size(), g->stops.size());
    QCOMPARE(e.expected.size(), e.rect.size());

    int different = 0;
    int compared = 0;
    int worst = 0;
    for (int y = 0; y < e.rect.height(); y += 5) {
        for (int x = 0; x < e.rect.width(); x += 5) {
            const QColor painted = g->at(QPointF(x + 0.5, y + 0.5), e.rect.size());
            const QColor decoded = e.expected.pixelColor(x, y);
            const int d = std::max({ qAbs(painted.red() - decoded.red()), qAbs(painted.green() - decoded.green()),
                                     qAbs(painted.blue() - decoded.blue()), qAbs(painted.alpha() - decoded.alpha()) });
            ++compared;
            worst = qMax(worst, d);
            if (d > 4)
                ++different;
        }
    }
    QVERIFY(compared > 100);
    // A step in the gradient (the seam of an angle gradient) may fall on
    // either side of a pixel
    QVERIFY2(different <= compared / 100,
             qPrintable(u"%1 of %2 pixels differ, by up to %3\n%4"_s.arg(different).arg(compared).arg(worst).arg(e.dart)));

    // Painted with saveLayer Paints
    QVERIFY(e.dart.contains("class PsdLayerEffect extends SingleChildRenderObjectWidget"));
    QVERIFY2(!e.dart.contains("ColorFiltered(") && !e.dart.contains("ImageFiltered(") && !e.dart.contains("ShaderMask("),
             qPrintable(e.dart));
}

void tst_FlutterGradientOverlay::photoshopFile_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("gradient_overlay") << u"gradient_overlay"_s;
    QTest::newRow("gradient_overlay2") << u"gradient_overlay2"_s;
}

void tst_FlutterGradientOverlay::photoshopFile()
{
    QFETCH(QString, file);
    Export e;
    Descriptor data;
    exportPsd(file, overlayEdit([&](Descriptor *d) { data = *d; }), &e);
    if (QTest::currentTestFailed())
        return;
    verifyDrawn(e);
    if (QTest::currentTestFailed())
        return;
    const auto g = Gradient::parse(e.dart);

    // The parameters of the GrFl descriptor
    QCOMPARE(data.value("Type").value<QPsdEnum>().value(), "Lnr "_ba);
    QCOMPARE(g->type, u"LinearGradient"_s);
    const double angle = qDegreesToRadians(data.value("Angl").value<QPsdUnitFloat>().value());
    const double scale = data.value("Scl ").value<QPsdUnitFloat>().value() / 100;
    const auto offset = data.value("Ofst").value<QPsdDescriptor>().data();
    const QSizeF size(e.rect.size());
    const QPointF from((g->begin.x() + 1) / 2 * size.width(), (g->begin.y() + 1) / 2 * size.height());
    const QPointF to((g->end.x() + 1) / 2 * size.width(), (g->end.y() + 1) / 2 * size.height());
    const double extent = (qAbs(size.width() * std::cos(angle)) + qAbs(size.height() * std::sin(angle))) * scale;
    QCOMPARE_LE(qAbs(to.x() - from.x() - std::cos(angle) * extent), 0.01);
    QCOMPARE_LE(qAbs(to.y() - from.y() + std::sin(angle) * extent), 0.01);
    const QPointF middle = (from + to) / 2;
    QCOMPARE_LE(qAbs(middle.x() - size.width() * (0.5 + offset.value("Hrzn").value<QPsdUnitFloat>().value() / 100)), 0.01);
    QCOMPARE_LE(qAbs(middle.y() - size.height() * (0.5 + offset.value("Vrtc").value<QPsdUnitFloat>().value() / 100)), 0.01);

    // The opacity, and a normal overlay kept inside the alpha by srcATop
    QCOMPARE(data.value("Md  ").value<QPsdEnum>().value(), "Nrml"_ba);
    QVERIFY2(e.dart.contains("blendMode: BlendMode.srcATop,"), qPrintable(e.dart));
    const double opacity = data.value("Opct").value<QPsdUnitFloat>().value() / 100;
    const auto m = QRegularExpression(uR"(\bopacity: ([0-9.]+),)"_s).match(e.dart);
    QCOMPARE(m.hasMatch() ? m.captured(1).toDouble() : 1.0, opacity);

    // Drawn, so not reported
    QCOMPARE(e.reported, QStringList());
}

void tst_FlutterGradientOverlay::options_data()
{
    QTest::addColumn<Edit>("edit");
    QTest::addColumn<QString>("type");
    const auto type = [](const char *value) {
        return [value](Descriptor *d) { d->insert("Type", QVariant::fromValue(psdEnum("GrdT", value))); };
    };
    const QString linear = u"LinearGradient"_s;
    const QString radial = u"RadialGradient"_s;
    const QString sweep = u"SweepGradient"_s;
    QTest::newRow("reverse") << Edit([](Descriptor *d) { d->insert("Rvrs", !d->value("Rvrs").toBool()); }) << linear;
    QTest::newRow("angle") << Edit([](Descriptor *d) { d->insert("Angl", unit("#Ang", 30)); }) << linear;
    QTest::newRow("scale") << Edit([](Descriptor *d) { d->insert("Scl ", unit("#Prc", 50)); }) << linear;
    const auto offset = [](Descriptor *d) {
        QPsdDescriptor point;
        point.setData({ { "Hrzn", unit("#Prc", 20) }, { "Vrtc", unit("#Prc", -30) } });
        d->insert("Ofst", QVariant::fromValue(point));
    };
    QTest::newRow("offset") << Edit(offset) << linear;
    // Spans the canvas; options() moves the layer, which fills it
    QTest::newRow("not aligned") << Edit([](Descriptor *d) { d->insert("Algn", false); }) << linear;
    QTest::newRow("reflected") << Edit(type("Rflc")) << linear;
    QTest::newRow("radial") << Edit([=](Descriptor *d) { type("Rdl ")(d); offset(d); }) << radial;
    QTest::newRow("angle gradient") << Edit([=](Descriptor *d) {
        type("Angl")(d);
        offset(d);
        d->insert("Angl", unit("#Ang", 60));
    }) << sweep;
}

void tst_FlutterGradientOverlay::options()
{
    QFETCH(Edit, edit);
    QFETCH(QString, type);
    Export e;
    exportPsd(u"gradient_overlay"_s, overlayEdit(edit), &e, QPoint(40, 60));
    if (QTest::currentTestFailed())
        return;
    verifyDrawn(e);
    if (QTest::currentTestFailed())
        return;
    QCOMPARE(Gradient::parse(e.dart)->type, type);
    QCOMPARE(e.reported, QStringList());
}

// A blend mode Flutter has is used, at the effect's opacity, and dstIn puts
// the layer's alpha back
void tst_FlutterGradientOverlay::blendMode()
{
    Export e;
    exportPsd(u"gradient_overlay"_s, overlayEdit([](Descriptor *d) {
        d->insert("Md  ", QVariant::fromValue(psdEnum("BlnM", "Mltp")));
        d->insert("Opct", unit("#Prc", 40));
    }), &e);
    if (QTest::currentTestFailed())
        return;
    verifyDrawn(e);
    if (QTest::currentTestFailed())
        return;
    QVERIFY2(e.dart.contains("blendMode: BlendMode.multiply,"), qPrintable(e.dart));
    QVERIFY2(e.dart.contains("opacity: 0.4,"), qPrintable(e.dart));
    QVERIFY2(e.dart.contains("blendMode: BlendMode.dstIn,"), qPrintable(e.dart));
    QCOMPARE(e.reported, QStringList());
}

// Drawn as normal, and the blend mode reported
void tst_FlutterGradientOverlay::unsupportedBlendMode()
{
    Export e;
    exportPsd(u"gradient_overlay"_s, overlayEdit([](Descriptor *d) {
        d->insert("Md  ", QVariant::fromValue(psdEnum("BlnM", "linearLight")));
    }), &e);
    if (QTest::currentTestFailed())
        return;
    verifyDrawn(e);
    if (QTest::currentTestFailed())
        return;
    QVERIFY2(e.dart.contains("blendMode: BlendMode.srcATop,"), qPrintable(e.dart));
    QCOMPARE(e.reported, QStringList{ u"gradient overlay effect blend mode Linear Light"_s });
}

// Flutter has no diamond gradient: left out and reported, never an image
void tst_FlutterGradientOverlay::diamond()
{
    Export e;
    exportPsd(u"gradient_overlay"_s, overlayEdit([](Descriptor *d) {
        d->insert("Type", QVariant::fromValue(psdEnum("GrdT", "Dmnd")));
    }), &e);
    if (QTest::currentTestFailed())
        return;
    QVERIFY2(!Gradient::parse(e.dart), qPrintable(e.dart));
    QCOMPARE(e.reported, QStringList{ u"diamond gradient overlay effect"_s });
}

// Photoshop's Fill does not fade effects, but it fades the drawn overlay: the
// gradient stays and that is reported. Without another effect Fill is in the
// opacity around the layer, with a drop shadow in the alpha of its asset.
void tst_FlutterGradientOverlay::fillOpacity_data()
{
    QTest::addColumn<int>("fill");
    QTest::addColumn<bool>("shadow");
    QTest::addColumn<bool>("diamond");
    QTest::addColumn<QStringList>("reported");
    const QStringList faded{ u"gradient overlay effect under fill opacity"_s };
    QTest::newRow("0") << 0 << false << false << faded;
    QTest::newRow("50 %") << 128 << false << false << faded;
    QTest::newRow("100 %") << 255 << false << false << QStringList();
    QTest::newRow("0, drop shadow") << 0 << true << false << faded;
    // Not drawn at all: only that is reported
    QTest::newRow("0, diamond") << 0 << false << true << QStringList{ u"diamond gradient overlay effect"_s };
}

void tst_FlutterGradientOverlay::fillOpacity()
{
    QFETCH(int, fill);
    QFETCH(bool, shadow);
    QFETCH(bool, diamond);
    QFETCH(QStringList, reported);
    Export e;
    exportPsd(u"gradient_overlay"_s, overlayEdit([&](Descriptor *d) {
        if (diamond)
            d->insert("Type", QVariant::fromValue(psdEnum("GrdT", "Dmnd")));
    }), &e, {}, [&](QPsdAbstractLayerItem *layer) {
        layer->setFillOpacity(fill / 255.0);
        if (shadow) {
            layer->setDropShadow({ { u"color"_s, u"#000000"_s }, { u"opacity"_s, 1.0 }, { u"angle"_s, 90.0 },
                                   { u"distance"_s, 5.0 }, { u"spread"_s, 0.0 }, { u"size"_s, 5.0 } });
        }
    });
    if (QTest::currentTestFailed())
        return;
    QCOMPARE(Gradient::parse(e.dart).has_value(), !diamond);
    QCOMPARE(e.reported, reported);
}

// The "Effects" switch of the layer hides the overlay: neither drawn nor
// reported
void tst_FlutterGradientOverlay::effectsOff()
{
    Export e;
    exportPsd(u"gradient_overlay"_s, [](Descriptor *fx) { fx->insert("masterFXSwitch", false); }, &e);
    if (QTest::currentTestFailed())
        return;
    QVERIFY2(!Gradient::parse(e.dart), qPrintable(e.dart));
    QCOMPARE(e.reported, QStringList());
}

QTEST_MAIN(tst_FlutterGradientOverlay)
#include "tst_psdexporter_flutter_gradient_overlay.moc"
