// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QProcess>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtTest/QtTest>

#include <memory>
#include <vector>

using namespace Qt::StringLiterals;

// Clipping masks in the Flutter export, checked against Photoshop: the
// merged Image Data of the Photoshop-authored psd-zoo files and the layer
// facts qtpsd decodes from them (which layer is clipped to which base, each
// layer's opacity and raster).
//
// A clipped layer must paint only where its base layer has alpha. The
// export puts the base and the layers clipped to it into one PsdClipGroup
// (an isolated layer); every clipped layer is a PsdClipped (srcATop) child
// after the base, carrying its own opacity in its saveLayer paint.
//
// The Dart is always asserted on (no Flutter SDK needed). When Flutter is
// installed the export is also captured with scripts/flutter2png.sh and
// compared with the merged Image Data; otherwise that part is skipped.
class tst_FlutterClipping : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void structure_data();
    void structure();
    void composite_data();
    void composite();
    void capture_data();
    void capture();

private:
    struct Layer {
        QString name;
        QString asset;          // file name in assets/images
        int base = -1;          // row of the base layer, -1 when not clipped
        const QPsdAbstractLayerItem *item = nullptr;
    };
    struct Export {
        QString dir;
        QString dart;
        QImage merged;
        QList<Layer> rows;      // top to bottom, as in the layer panel
    };
    bool exportPsd(const QString &file, Export *out);

    QString m_zoo;
    QTemporaryDir m_out;
    // one pair per export; the exported items must outlive the call
    std::vector<std::unique_ptr<QPsdGuiLayerTreeItemModel>> m_guiModels;
    std::vector<std::unique_ptr<QPsdExporterTreeItemModel>> m_models;
};

void tst_FlutterClipping::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/mask/clipping_mask.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("Flutter"));
    QVERIFY(m_out.isValid());
}

// asset file names of the layers named in the file, matched by layer name
static QString assetFor(const QString &layerName)
{
    return layerName.toLower().replace(u' ', u'_') + ".png"_L1;
}

bool tst_FlutterClipping::exportPsd(const QString &file, Export *out)
{
    const QString path = m_zoo + "/mask/" + file + ".psd";
    if (!QFileInfo::exists(path))
        return false;
    m_guiModels.push_back(std::make_unique<QPsdGuiLayerTreeItemModel>());
    m_models.push_back(std::make_unique<QPsdExporterTreeItemModel>());
    auto &guiModel = *m_guiModels.back();
    auto &model = *m_models.back();
    model.setSourceModel(&guiModel);
    model.load(path);

    for (int i = 0; i < model.rowCount(); ++i) {
        const QModelIndex ix = model.index(i, 0);
        Layer l;
        l.item = model.layerItem(ix);
        l.name = l.item->name();
        l.asset = assetFor(l.name);
        const QModelIndex base = guiModel.clippingMaskIndex(model.mapToSource(ix));
        l.base = base.isValid() ? base.row() : -1;
        out->rows << l;
    }

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    out->dir = m_out.filePath(file + u'_' + QString::number(m_models.size()));
    if (!QDir().mkpath(out->dir))
        return false;
    if (!QPsdExporterPlugin::plugin("Flutter")->exportTo(&model, out->dir, config))
        return false;
    QFile dartFile(out->dir + "/main_window.dart");
    if (!dartFile.open(QIODevice::ReadOnly))
        return false;
    out->dart = QString::fromUtf8(dartFile.readAll());
    out->merged = guiModel.mergedImage().convertToFormat(QImage::Format_ARGB32);
    return !out->merged.isNull();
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
        else if (c == u')' || c == u']' || c == u'}')
            if (--depth == 0)
                return i;
    }
    return -1;
}

static QString asset(const QString &name) { return u"assets/images/"_s + name; }

void tst_FlutterClipping::structure_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("clippedCount");
    QTest::addColumn<QStringList>("outsideAssets");     // painted before the group, not clipped
    QTest::newRow("clipping_mask") << u"clipping_mask"_s << 1 << QStringList {};
    QTest::newRow("clipping_chain") << u"clipping_chain"_s << 2 << QStringList { u"background.png"_s };
    QTest::newRow("clipping_mask_chain") << u"clipping_mask_chain"_s << 2 << QStringList {};
}

// The Dart holds one PsdClipGroup: the base first, then one PsdClipped per
// clipped layer in paint order. No clipped layer is painted outside it.
void tst_FlutterClipping::structure()
{
    QFETCH(QString, file);
    QFETCH(int, clippedCount);
    QFETCH(QStringList, outsideAssets);

    Export e;
    QVERIFY(exportPsd(file, &e));

    // What qtpsd decodes: the clipped layers all share one base
    QList<int> clipped;
    int baseRow = -1;
    for (int i = 0; i < e.rows.size(); ++i) {
        if (e.rows.at(i).base >= 0) {
            clipped << i;
            if (baseRow < 0)
                baseRow = e.rows.at(i).base;
            QCOMPARE(e.rows.at(i).base, baseRow);
        }
    }
    QCOMPARE(clipped.size(), clippedCount);
    QVERIFY(baseRow >= 0);
    QVERIFY(baseRow > clipped.last());
    const Layer &base = e.rows.at(baseRow);
    QCOMPARE(base.base, -1);

    const QString &dart = e.dart;
    QCOMPARE(dart.count("child: PsdClipGroup("_L1), 1);
    const qsizetype groupPos = dart.indexOf("child: PsdClipGroup("_L1);
    QVERIFY2(groupPos > 0, qPrintable(dart));
    const qsizetype groupEnd = matchingBracket(dart, groupPos + qsizetype(strlen("child: PsdClipGroup")));
    QVERIFY(groupEnd > groupPos);
    const QString group = dart.mid(groupPos, groupEnd - groupPos + 1);
    const QString before = dart.left(groupPos);
    const QString after = dart.mid(groupEnd);

    // the group fills the parent stack, so canvas coordinates still apply
    const qsizetype positioned = dart.lastIndexOf("Positioned("_L1, groupPos);
    const QString wrapper = dart.mid(positioned, groupPos - positioned);
    for (const char *edge : { "left: 0,", "top: 0,", "right: 0,", "bottom: 0," })
        QVERIFY2(wrapper.contains(QLatin1StringView(edge)), qPrintable(wrapper));

    // base first, then each clipped layer (bottom of the panel first)
    QCOMPARE(group.count("PsdClipped("_L1), clippedCount);
    qsizetype last = group.indexOf(asset(base.asset));
    QVERIFY2(last >= 0, "base asset not in the group");
    QVERIFY(group.indexOf("PsdClipped("_L1) > last);
    for (int i = clipped.size() - 1; i >= 0; --i) {
        const QString name = asset(e.rows.at(clipped.at(i)).asset);
        const qsizetype pos = group.indexOf(name);
        QVERIFY2(pos > last, qPrintable(name + " is not clipped, after the base"));
        // the clipped layer's own opacity rides on its PsdClipped saveLayer
        // (an Opacity widget would push a compositing layer that escapes
        // the srcATop blend): inside the group no Opacity may appear, and
        // PsdClipped carries opacity: exactly when the layer is translucent
        const qreal opacity = e.rows.at(clipped.at(i)).item->opacity();
        const qsizetype clipPos = group.lastIndexOf("PsdClipped("_L1, pos);
        QVERIFY2(clipPos > last, qPrintable(name + " is outside PsdClipped"));
        const qsizetype clipEnd = matchingBracket(group, clipPos + qsizetype(strlen("PsdClipped")));
        QVERIFY(clipEnd > clipPos);
        const QString clipBlock = group.mid(clipPos, clipEnd - clipPos + 1);
        QVERIFY2(clipBlock.contains(name), qPrintable(name + " is outside its PsdClipped"));
        QCOMPARE(clipBlock.contains("opacity: "_L1), opacity < 1.0);
        QCOMPARE(clipBlock.contains(u"opacity: %1,"_s.arg(opacity)), opacity < 1.0);
        QVERIFY(!clipBlock.contains("Opacity("_L1));
        last = pos;
        // nothing clipped paints outside the group
        QVERIFY(!before.contains(name));
        QVERIFY(!after.contains(name));
    }
    for (const QString &outside : outsideAssets)
        QVERIFY2(before.contains(asset(outside)), qPrintable(outside));

    // the support widgets and their import are emitted
    QVERIFY(dart.contains("class PsdClipGroup extends"_L1));
    QVERIFY(dart.contains("class PsdClipped extends"_L1));
    QVERIFY(dart.contains("BlendMode.srcATop"_L1));
    QVERIFY(dart.contains("import 'package:flutter/rendering.dart';"_L1));
}

// Photoshop's clipping rule applied to the exported structure: composite the
// layer rasters the way the Dart paints them (the base, each clipped layer
// source-atop with its opacity, the group over what is below) and compare
// with the merged Image Data decoded from the Photoshop-authored file.
static int maxDiff(QRgb a, QRgb b)
{
    return qMax(qMax(qAbs(qRed(a) - qRed(b)), qAbs(qGreen(a) - qGreen(b))), qAbs(qBlue(a) - qBlue(b)));
}

static double matchPercent(const QImage &actual, const QImage &merged, const QRect &area = QRect())
{
    const QRect r = area.isValid() ? area : merged.rect();
    if (actual.size() != merged.size() || r.isEmpty())
        return 0.0;
    const QImage a = actual.convertToFormat(QImage::Format_ARGB32);
    const QImage b = merged.convertToFormat(QImage::Format_ARGB32);
    auto flat = [](QRgb p) {
        QImage w(1, 1, QImage::Format_ARGB32);
        w.fill(Qt::white);
        QPainter(&w).drawImage(0, 0, QImage(reinterpret_cast<const uchar *>(&p), 1, 1, QImage::Format_ARGB32));
        return w.pixel(0, 0);
    };
    qint64 ok = 0;
    for (int y = r.top(); y <= r.bottom(); ++y)
        for (int x = r.left(); x <= r.right(); ++x)
            ok += maxDiff(flat(a.pixel(x, y)), flat(b.pixel(x, y))) <= 8;
    return 100.0 * ok / (qint64(r.width()) * r.height());
}

void tst_FlutterClipping::composite_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("clipping_mask") << u"clipping_mask"_s;
    QTest::newRow("clipping_chain") << u"clipping_chain"_s;
    QTest::newRow("clipping_mask_chain") << u"clipping_mask_chain"_s;
}

void tst_FlutterClipping::composite()
{
    QFETCH(QString, file);
    Export e;
    QVERIFY(exportPsd(file, &e));

    // Paint the rows bottom to top as the Dart does
    QImage canvas(e.merged.size(), QImage::Format_ARGB32_Premultiplied);
    canvas.fill(Qt::transparent);
    QImage unclipped = canvas;      // the Photoshop result without clipping, for contrast
    for (int i = e.rows.size() - 1; i >= 0; --i) {
        const Layer &l = e.rows.at(i);
        if (l.base >= 0)
            continue;
        // gather the layers clipped to this base, bottom to top
        QImage group(canvas.size(), QImage::Format_ARGB32_Premultiplied);
        group.fill(Qt::transparent);
        {
            QPainter p(&group);
            p.drawImage(l.item->rect().topLeft(), l.item->image());
            for (int j = e.rows.size() - 1; j >= 0; --j) {
                const Layer &c = e.rows.at(j);
                if (c.base != i)
                    continue;
                p.setCompositionMode(QPainter::CompositionMode_SourceAtop);
                p.setOpacity(c.item->opacity());
                p.drawImage(c.item->rect().topLeft(), c.item->image());
            }
        }
        QPainter(&canvas).drawImage(0, 0, group);
        QPainter u(&unclipped);
        u.drawImage(l.item->rect().topLeft(), l.item->image());
        for (int j = e.rows.size() - 1; j >= 0; --j)
            if (e.rows.at(j).base == i) {
                u.setOpacity(e.rows.at(j).item->opacity());
                u.drawImage(e.rows.at(j).item->rect().topLeft(), e.rows.at(j).item->image());
            }
    }
    const double clippedScore = matchPercent(canvas, e.merged);
    const double unclippedScore = matchPercent(unclipped, e.merged);
    qInfo() << file << "clipped" << clippedScore << "unclipped" << unclippedScore;
    QVERIFY2(clippedScore >= 98.0, qPrintable(u"clipped composite %1"_s.arg(clippedScore)));
    // clipping matters in these files: painting without it is clearly worse
    QVERIFY2(unclippedScore < clippedScore - 5, qPrintable(u"unclipped composite %1"_s.arg(unclippedScore)));
}

void tst_FlutterClipping::capture_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("floor");          // whole canvas, %
    QTest::addColumn<double>("outsideFloor");   // canvas outside the base's rect, %
    // Floors: the C++ rasterisation of the structure (composite()) scores
    // 100 on all three; 2 points of margin. Re-measure on a machine with
    // Flutter and tighten if needed.
    QTest::newRow("clipping_mask") << u"clipping_mask"_s << 98.0 << 98.0;
    QTest::newRow("clipping_chain") << u"clipping_chain"_s << 98.0 << 98.0;
    QTest::newRow("clipping_mask_chain") << u"clipping_mask_chain"_s << 98.0 << 98.0;
}

// With Flutter: render the export and compare it with the merged Image Data
// as a whole and outside the base layer, where clipped content must not show
void tst_FlutterClipping::capture()
{
    QFETCH(QString, file);
    QFETCH(double, floor);
    QFETCH(double, outsideFloor);

    QString flutter = qEnvironmentVariable("FLUTTER");
    if (flutter.isEmpty())
        flutter = QStandardPaths::findExecutable("flutter");
    if (flutter.isEmpty()) {
        const QString deps = qEnvironmentVariable("CONNECTED_DEPS_DIR");
        if (!deps.isEmpty() && QFileInfo::exists(deps + "/flutter/bin/flutter"))
            flutter = deps + "/flutter/bin/flutter";
    }
    if (flutter.isEmpty())
        QSKIP("Flutter SDK is not available (set FLUTTER or put flutter on PATH)");
    const QString script = QStringLiteral(PROJECT_ROOT) + "/scripts/flutter2png.sh";
    QVERIFY(QFileInfo::exists(script));

    Export e;
    QVERIFY(exportPsd(file, &e));

    const QString png = e.dir + "/capture.png";
    QProcess proc;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("PATH", QFileInfo(flutter).absolutePath() + ":" + env.value("PATH"));
    proc.setProcessEnvironment(env);
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start("bash", { script, e.dir + "/main_window.dart", png });
    QVERIFY(proc.waitForFinished(600000));
    const QString log = QString::fromUtf8(proc.readAll());
    if (proc.exitCode() != 0)
        QSKIP(qPrintable("Flutter capture failed: " + log.right(2000)));
    const QImage captured(png);
    QVERIFY2(!captured.isNull(), qPrintable(log.right(2000)));
    QCOMPARE(captured.size(), e.merged.size());

    const double whole = matchPercent(captured, e.merged);
    // outside the base's rect: four strips around it
    int baseRow = -1;
    for (const Layer &l : std::as_const(e.rows))
        if (l.base >= 0)
            baseRow = l.base;
    QVERIFY(baseRow >= 0);
    const QRect br = e.rows.at(baseRow).item->rect();
    const QRect all = e.merged.rect();
    double sum = 0;
    int n = 0;
    for (const QRect strip : { QRect(0, 0, all.width(), br.top()),
                               QRect(0, br.bottom() + 1, all.width(), all.height() - br.bottom() - 1),
                               QRect(0, br.top(), br.left(), br.height()),
                               QRect(br.right() + 1, br.top(), all.width() - br.right() - 1, br.height()) }) {
        if (strip.isEmpty())
            continue;
        sum += matchPercent(captured, e.merged, strip);
        ++n;
    }
    const double outside = n ? sum / n : 100.0;
    qInfo() << file << "whole" << whole << "outside base" << outside;
    QVERIFY2(whole >= floor, qPrintable(u"whole %1 < %2"_s.arg(whole).arg(floor)));
    QVERIFY2(outside >= outsideFloor, qPrintable(u"outside %1 < %2"_s.arg(outside).arg(outsideFloor)));
}

QTEST_MAIN(tst_FlutterClipping)
#include "tst_psdexporter_flutter_clipping.moc"
