// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "policyassert.h"

#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdCore/qpsdblend.h>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;
namespace PA = PolicyAssert;

// A Color Overlay (SoFi) with a non-Normal blend mode is drawn by the
// coloroverlay.frag ShaderEffect with a blendMode uniform (the numbering of
// blend.frag), clipped to the layer alpha, instead of being omitted. Checked
// on the Photoshop-authored psd-zoo file effect/color_overlay_blendmode.psd:
// the mode qtpsd decodes from it, the shader element and the property the
// export writes, and that nothing is reported or baked. The score against
// Photoshop's composite is measured by scripts/measure_exporter_similarity.sh
// (software rendering of in-process tests cannot run the shader).
class tst_QtQuickOverlayBlend : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void nativeBlend();
    void noGpuReports();

private:
    QString m_psd;
    int m_index = -1;
    QColor m_color;
    qreal m_opacity = 1.0;
    QString m_layer;
};

static int blendIndex(QPsdBlend::Mode mode)
{
    switch (mode) {
    case QPsdBlend::Multiply: return 0;
    case QPsdBlend::Screen: return 1;
    case QPsdBlend::Overlay: return 2;
    case QPsdBlend::Darken: return 3;
    case QPsdBlend::Lighten: return 4;
    case QPsdBlend::ColorDodge: return 5;
    case QPsdBlend::ColorBurn: return 6;
    case QPsdBlend::HardLight: return 7;
    case QPsdBlend::SoftLight: return 8;
    case QPsdBlend::Difference: return 9;
    case QPsdBlend::Exclusion: return 10;
    case QPsdBlend::LinearBurn: return 11;
    case QPsdBlend::LinearDodge: return 12;
    default: return -1;
    }
}

static bool findSofi(const QPsdGuiLayerTreeItemModel &model, const QModelIndex &parent,
                     QString *name, QPsdSofiEffect *out)
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        const QModelIndex index = model.index(row, 0, parent);
        if (const auto *item = model.layerItem(index)) {
            for (const QVariant &effect : item->effects()) {
                if (effect.canConvert<QPsdSofiEffect>()) {
                    *out = effect.value<QPsdSofiEffect>();
                    *name = item->name();
                    return true;
                }
            }
        }
        if (findSofi(model, index, name, out))
            return true;
    }
    return false;
}

void tst_QtQuickOverlayBlend::initTestCase()
{
    m_psd = QStringLiteral(PSD_ZOO_DIR "/effect/color_overlay_blendmode.psd");
    if (!QFileInfo::exists(m_psd))
        QSKIP("psd-zoo submodule is not checked out");

    QPsdGuiLayerTreeItemModel guiModel;
    guiModel.load(m_psd);
    QPsdSofiEffect sofi;
    QVERIFY(findSofi(guiModel, {}, &m_layer, &sofi));
    // Photoshop wrote a blend mode other than Normal into the file
    QVERIFY2(sofi.blendMode() != QPsdBlend::Mode::Normal, "the file has a Normal overlay");
    m_index = blendIndex(sofi.blendMode());
    QVERIFY2(m_index >= 0, qPrintable(u"mode %1 has no shader index"_s.arg(int(sofi.blendMode()))));
    m_color = QColor(sofi.nativeColor());
    m_opacity = sofi.opacity();
}

void tst_QtQuickOverlayBlend::nativeBlend()
{
    QTemporaryDir dir;
    const auto r = PA::exportWith(PA::QtQuick, m_psd, &dir);
    QVERIFY2(r.ok, qPrintable(r.error));

    QCOMPARE(r.code.count(u"fragmentShader: \"coloroverlay.frag.qsb\""_s), 1);
    QVERIFY2(r.code.contains(u"property int blendMode: %1\n"_s.arg(m_index)), qPrintable(r.code));
    QVERIFY2(r.code.contains(u"property color overlayColor: \"%1\""_s.arg(m_color.name())), qPrintable(r.code));
    QVERIFY2(r.code.contains(u"property real overlayOpacity: %1"_s.arg(m_opacity)), qPrintable(r.code));
    QVERIFY(QFileInfo(dir.filePath(u"coloroverlay.frag.qsb"_s)).size() > 500);

    // Supported mode: no "color overlay effect" report, nothing baked
    QVERIFY2(!PA::isReported(r.unsupported, m_layer, u"color overlay effect"_s),
             "a supported blend mode must not be reported");
    for (const QString &image : r.images) {
        QVERIFY2(!image.contains("_baked"_L1), qPrintable(image));
        QVERIFY2(!image.contains("merged"_L1), qPrintable(image));
    }
}

void tst_QtQuickOverlayBlend::noGpuReports()
{
    // Without effects the overlay is still omitted and reported
    QTemporaryDir dir;
    const auto r = PA::exportWith(PA::QtQuickNoGPU, m_psd, &dir);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY(PA::isReported(r.unsupported, m_layer, u"color overlay effect"_s));
    QVERIFY(!r.code.contains(u"coloroverlay.frag.qsb"_s));
}

QTEST_MAIN(tst_QtQuickOverlayBlend)
#include "tst_psdexporter_qtquick_overlay_blend.moc"
