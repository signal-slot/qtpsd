// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/qpsdqmlexporterplugin.h>

#include <QtCore/QFile>

QT_BEGIN_NAMESPACE

class QPsdExporterQtQuickPlugin : public QPsdQmlExporterPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QPsdExporterFactoryInterface" FILE "qtquick.json")
    Q_PROPERTY(EffectMode effectMode READ effectMode WRITE setEffectMode NOTIFY effectModeChanged FINAL)
public:
    int priority() const override { return 10; }
    QIcon icon() const override {
        return QIcon(":/qtquick/qtquick.png");
    }
    QString name() const override {
        return tr("&Qt Quick");
    }
    ExportType exportType() const override { return QPsdExporterPlugin::Directory; }

    // Shadows the base class non-virtual ABI; we still override the virtual
    // dispatch via effectMode() so the base implementation sees this value.
    EffectMode effectMode() const override { return m_effectMode; }

public slots:
    void setEffectMode(EffectMode effectMode) {
        if (m_effectMode == effectMode) return;
        m_effectMode = effectMode;
        emit effectModeChanged(effectMode);
    }
signals:
    void effectModeChanged(EffectMode effectMode);

protected:
    // Copy the bundled blend / adjustment / Camera Raw / inner glow / satin shaders into the output directory
    // when the traversal emitted ShaderEffect items that reference them.
    void onAfterExport(const ExportConfig & /*config*/) const override {
        // The text warp shaders (vertex and fragment stage)
        if (m_needsTextWarpShader) {
            for (const auto name : { "textwarp.vert.qsb"_L1, "textwarp.frag.qsb"_L1 }) {
                QFile shader(":/qtquick/"_L1 + name);
                if (shader.open(QIODevice::ReadOnly)) {
                    QFile output(dir.absoluteFilePath(name));
                    if (output.open(QIODevice::WriteOnly))
                        output.write(shader.readAll());
                }
            }
            m_needsTextWarpShader = false;
        }
        // The diamond gradient fill shader
        if (m_needsDiamondShader) {
            QFile shader(":/qtquick/diamond.frag.qsb"_L1);
            if (shader.open(QIODevice::ReadOnly)) {
                QFile output(dir.absoluteFilePath("diamond.frag.qsb"_L1));
                if (output.open(QIODevice::WriteOnly))
                    output.write(shader.readAll());
            }
            m_needsDiamondShader = false;
        }
        if (m_needsBlendShader) {
            QFile shader(":/qtquick/blend.frag.qsb"_L1);
            if (shader.open(QIODevice::ReadOnly)) {
                QFile output(dir.absoluteFilePath("blend.frag.qsb"_L1));
                if (output.open(QIODevice::WriteOnly))
                    output.write(shader.readAll());
            }
            m_needsBlendShader = false;
        }
        // The outer glow shader
        if (m_needsOuterGlowShader) {
            QFile shader(":/qtquick/outerglow.frag.qsb"_L1);
            if (shader.open(QIODevice::ReadOnly)) {
                QFile output(dir.absoluteFilePath("outerglow.frag.qsb"_L1));
                if (output.open(QIODevice::WriteOnly))
                    output.write(shader.readAll());
            }
            m_needsOuterGlowShader = false;
        }
        // The Dissolve blend mode shader
        if (m_needsDissolveShader) {
            QFile shader(":/qtquick/dissolve.frag.qsb"_L1);
            if (shader.open(QIODevice::ReadOnly)) {
                QFile output(dir.absoluteFilePath("dissolve.frag.qsb"_L1));
                if (output.open(QIODevice::WriteOnly))
                    output.write(shader.readAll());
            }
            m_needsDissolveShader = false;
        }
        if (m_needsAdjustmentShader) {
            QFile shader(":/qtquick/adjustment.frag.qsb"_L1);
            if (shader.open(QIODevice::ReadOnly)) {
                QFile output(dir.absoluteFilePath("adjustment.frag.qsb"_L1));
                if (output.open(QIODevice::WriteOnly))
                    output.write(shader.readAll());
            }
            m_needsAdjustmentShader = false;
        }
        // The raster layer mask shader
        if (m_needsLayerMaskShader) {
            QFile shader(":/qtquick/layermask.frag.qsb"_L1);
            if (shader.open(QIODevice::ReadOnly)) {
                QFile output(dir.absoluteFilePath("layermask.frag.qsb"_L1));
                if (output.open(QIODevice::WriteOnly))
                    output.write(shader.readAll());
            }
            m_needsLayerMaskShader = false;
        }
        if (m_needsCameraRawShader) {
            QFile shader(":/qtquick/cameraraw.frag.qsb"_L1);
            if (shader.open(QIODevice::ReadOnly)) {
                QFile output(dir.absoluteFilePath("cameraraw.frag.qsb"_L1));
                if (output.open(QIODevice::WriteOnly))
                    output.write(shader.readAll());
            }
            m_needsCameraRawShader = false;
        }
        if (m_needsColorOverlayShader) {
            QFile shader(":/qtquick/coloroverlay.frag.qsb"_L1);
            if (shader.open(QIODevice::ReadOnly)) {
                QFile output(dir.absoluteFilePath("coloroverlay.frag.qsb"_L1));
                if (output.open(QIODevice::WriteOnly))
                    output.write(shader.readAll());
            }
            m_needsColorOverlayShader = false;
        }
        if (m_needsInnerGlowShader) {
            QFile shader(":/qtquick/innerglow.frag.qsb"_L1);
            if (shader.open(QIODevice::ReadOnly)) {
                QFile output(dir.absoluteFilePath("innerglow.frag.qsb"_L1));
                if (output.open(QIODevice::WriteOnly))
                    output.write(shader.readAll());
            }
            m_needsInnerGlowShader = false;
        }
        if (m_needsInnerShadowShader) {
            QFile shader(":/qtquick/innershadow.frag.qsb"_L1);
            if (shader.open(QIODevice::ReadOnly)) {
                QFile output(dir.absoluteFilePath("innershadow.frag.qsb"_L1));
                if (output.open(QIODevice::WriteOnly))
                    output.write(shader.readAll());
            }
            m_needsInnerShadowShader = false;
        }
        if (m_needsSatinShader) {
            QFile shader(":/qtquick/satin.frag.qsb"_L1);
            if (shader.open(QIODevice::ReadOnly)) {
                QFile output(dir.absoluteFilePath("satin.frag.qsb"_L1));
                if (output.open(QIODevice::WriteOnly))
                    output.write(shader.readAll());
            }
            m_needsSatinShader = false;
        }
        if (m_needsBevelShader) {
            QFile shader(":/qtquick/bevel.frag.qsb"_L1);
            if (shader.open(QIODevice::ReadOnly)) {
                QFile output(dir.absoluteFilePath("bevel.frag.qsb"_L1));
                if (output.open(QIODevice::WriteOnly))
                    output.write(shader.readAll());
            }
            m_needsBevelShader = false;
        }
    }

private:
    EffectMode m_effectMode = EffectMaker;
};

QT_END_NAMESPACE

#include "qtquick.moc"
