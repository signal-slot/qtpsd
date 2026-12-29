// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef QPSDEXPORTERPLUGIN_H
#define QPSDEXPORTERPLUGIN_H

#include <QtPsdExporter/qpsdexporterglobal.h>
#include <QtPsdExporter/qpsdexportertreeitemmodel.h>
#include <QtPsdExporter/qpsdimagestore.h>

#include <QtPsdCore/qpsdabstractplugin.h>
#include <QtPsdGui/qpsdfolderlayeritem.h>
#include <QtPsdGui/qpsdtextlayeritem.h>
#include <QtPsdGui/qpsdshapelayeritem.h>
#include <QtPsdGui/qpsdimagelayeritem.h>

#include <QtCore/QCborMap>
#include <QtCore/QDir>
#include <QtCore/QMimeDatabase>
#include <QtCore/QSet>
#include <QtGui/QIcon>
#include <QtGui/QPainterPath>
#include <QtGui/QPen>

#include <optional>

QT_BEGIN_NAMESPACE

#define QPsdExporterFactoryInterface_iid "org.qt-project.Qt.QPsdExporterFactoryInterface"

class Q_PSDEXPORTER_EXPORT QPsdExporterPlugin : public QPsdAbstractPlugin
{
    Q_OBJECT
public:
    enum ExportType {
        File,
        Directory,
    };

    struct Q_PSDEXPORTER_EXPORT ExportConfig {
        QSize targetSize;           // empty = original size
        qreal fontScaleFactor = 1.0;
        bool makeCompact = false;
        bool imageScaling = false;
        bool artboardToOrigin = false;
        QString licenseText;

        QVariantMap toVariantMap() const;
        static ExportConfig fromVariantMap(const QVariantMap &map);
    };

    explicit QPsdExporterPlugin(QObject *parent = nullptr);
    virtual ~QPsdExporterPlugin();

    virtual int priority() const = 0;
    virtual QIcon icon() const { return QIcon(); }
    virtual QString name() const = 0;
    virtual ExportType exportType() const = 0;
    virtual QHash<QString, QString> filters() const { return {}; }

    virtual bool exportTo(const QPsdExporterTreeItemModel *model, const QString &to, const ExportConfig &config) const = 0;

    const QPsdExporterTreeItemModel *model() const;
    void setModel(const QPsdExporterTreeItemModel *model) const;

    static QByteArrayList keys() {
        return QPsdAbstractPlugin::keys<QPsdExporterPlugin>(QPsdExporterFactoryInterface_iid, "psdexporter");
    }
    static QPsdExporterPlugin *plugin(const QByteArray &key) {
        return QPsdAbstractPlugin::plugin<QPsdExporterPlugin>(QPsdExporterFactoryInterface_iid, "psdexporter", key);
    }

    static QString toUpperCamelCase(const QString &str, const QString &separator = QString());

    // A layer attribute the export target cannot express natively. The
    // exporter keeps the layer and omits only this attribute.
    struct Q_PSDEXPORTER_EXPORT UnsupportedAttribute {
        QString layerName;
        QString attribute;

        friend bool operator==(const UnsupportedAttribute &a, const UnsupportedAttribute &b) noexcept
        {
            return a.layerName == b.layerName && a.attribute == b.attribute;
        }
        friend bool operator!=(const UnsupportedAttribute &a, const UnsupportedAttribute &b) noexcept
        {
            return !(a == b);
        }
    };

    // What saveLayerImage() does with the layer effects no export target
    // can express natively (satin, inner glow, gradient overlay):
    // - OmitEffects (default): the layer's own pixels are saved without them,
    //   and each omitted effect is reported with reportUnsupported().
    // - BakeEffects: they are painted into the saved image. Only for an
    //   image a person asked for (export hint, see the policy in
    //   docs/export_policy.md); never to imitate Photoshop's look.
    // A layer that a Native Button names as its imageSource (an export hint,
    // isMergedSourceLayer()) is always saved with BakeEffects.
    // Fill opacity (when the layer has effects) and the raster layer mask
    // only change the alpha of the layer's own pixels and are always applied.
    // BakeEffects is hint-only: no exporter in src/ passes it (every
    // saveLayerImage() caller uses one of the Omit values); the only other
    // way to reach it is isMergedSourceLayer(), i.e. a layer a Native
    // Button's export hint names as textSource or imageSource.
    // - OmitEffectsCallerReportsInnerGlow: as OmitEffects, but the inner
    //   glow is left to the caller, which draws it natively or reports it
    //   itself (the Qt Quick exporter).
    // - OmitInnerEffectsDrawnNatively: as OmitEffects, but satin and inner
    //   glow are not reported: the caller draws them natively over the saved
    //   pixels (the React Native exporter's react-native-svg filters, the
    //   LVGL exporter's child objects) and reports what it leaves out of
    //   them itself.
    // - OmitInnerEffectsAndGradientOverlayDrawnNatively: as
    //   OmitInnerEffectsDrawnNatively, and the gradient overlay is not
    //   reported either: the caller draws it natively over the saved pixels
    //   (the LVGL exporter on opaque pixel layers).
    enum class LayerImageEffects {
        OmitEffects,
        BakeEffects,
        OmitEffectsCallerReportsInnerGlow,
        OmitInnerEffectsDrawnNatively,
        OmitInnerEffectsAndGradientOverlayDrawnNatively,
    };

    // Report an attribute that was omitted because the target cannot
    // express it. Emits a warning, records the (layer, attribute) pair once
    // and appends it to unsupportedReportFileName() in the export root.
    // An item with an empty name is reported as "<unnamed layer #ID>" (ID is
    // the item's layer id), or "<unnamed layer>" for a null item. Hidden
    // layers are reported like visible ones.
    void reportUnsupported(const QPsdAbstractLayerItem *item, const QString &attribute) const;
    void reportUnsupported(const QString &layerName, const QString &attribute) const;
    // What the last export reported, in report order, without duplicates.
    QList<UnsupportedAttribute> unsupportedAttributes() const;
    static QString unsupportedReportFileName();

protected:
    static QString toLowerCamelCase(const QString &str);
    static QString toSnakeCase(const QString &str);
    static QString toKebabCase(const QString &str);

    static QString imageFileName(const QString &name, const QString &format, const QByteArray &uniqueId = {});
    bool generateMaps() const;

    // Clears the unsupported-attribute list and removes a stale report file
    // from reportDir. An empty reportDir keeps the report in memory only
    // (file exporters). initializeExport() calls this with its 'to'.
    void beginUnsupportedReport(const QString &reportDir) const;

    bool initializeExport(const QPsdExporterTreeItemModel *model,
                          const QString &to,
                          const ExportConfig &config,
                          const QString &imageSubDir = {}) const;

    static void applyFillOpacity(QImage &image, qreal fillOpacity);

    QString saveLayerImage(const QPsdImageLayerItem *image,
                           LayerImageEffects effects = LayerImageEffects::OmitEffects) const;
    QString saveLayerImage(const QPsdAbstractLayerItem *item,
                           LayerImageEffects effects = LayerImageEffects::OmitEffects) const;

    struct OpacityResult {
        qreal opacity;
        bool hasEffects;
    };
    static OpacityResult computeEffectiveOpacity(const QPsdAbstractLayerItem *item);
    static std::optional<qreal> displayOpacity(const QPsdAbstractLayerItem *item);

    QRect adjustRectForMerge(const QModelIndex &index, QRect rect) const;
    QRect computeBaseRect(const QModelIndex &index, QRect rectBounds = {}) const;
    QSize canvasSize() const;

    // True when the layer is referenced by some Native Button's textSource
    // or imageSource. Such layers are absorbed into the button and must not
    // be emitted independently.
    bool isMergedSource(const QModelIndex &index) const;
    // The same for a layer item of the model being exported.
    bool isMergedSourceLayer(const QPsdAbstractLayerItem *item) const;

    static QRect computeTextBounds(const QPsdTextLayerItem *text);

    static QRectF adjustRectForStroke(const QRectF &rect,
                                       QPsdShapeLayerItem::StrokeAlignment alignment,
                                       qreal strokeWidth);

    struct HAlignStrings {
        QString left;
        QString right;
        QString center;
        QString justify;
    };

    struct VAlignStrings {
        QString top;
        QString bottom;
        QString center;
    };

    static QString horizontalAlignmentString(Qt::Alignment alignment,
                                              const HAlignStrings &strings);
    static QString verticalAlignmentString(Qt::Alignment alignment,
                                            const VAlignStrings &strings);

    static const QGradient *effectiveGradient(const QPsdShapeLayerItem *item);

    static qreal computeStrokeWidth(const QPen &pen, qreal unitScale);

    struct DropShadowInfo {
        QColor color;       // opacity already applied
        qreal angleRad;     // in radians
        qreal distance;     // raw pixels (not scaled)
        qreal spread;       // raw (0.0-1.0)
        qreal blur;         // raw pixels (not scaled)
    };
    static std::optional<DropShadowInfo> parseDropShadow(const QCborMap &dropShadow);
    static QPointF dropShadowOffset(const DropShadowInfo &shadow, bool flipAngle = false);

    struct PathCommand {
        enum Type { MoveTo, LineTo, CubicTo, Close };
        Type type;
        qreal x = 0;       // endpoint (MoveTo/LineTo/CubicTo)
        qreal y = 0;
        qreal c1x = 0;     // control point 1 (CubicTo only)
        qreal c1y = 0;
        qreal c2x = 0;     // control point 2 (CubicTo only)
        qreal c2y = 0;
    };
    static QList<PathCommand> pathToCommands(const QPainterPath &path,
                                              qreal hScale = 1.0,
                                              qreal vScale = 1.0);

    static bool isFilledRect(const QPsdAbstractLayerItem::PathInfo &path,
                              const QPsdShapeLayerItem *shape);

    void writeLicenseHeader(QTextStream &out, const QString &commentPrefix = u"// "_s) const;

protected:
    static QMimeDatabase mimeDatabase;

    mutable QDir dir;
    mutable QPsdImageStore imageStore;
    mutable qreal horizontalScale = 1.0;
    mutable qreal verticalScale = 1.0;
    mutable qreal unitScale = 1.0;
    mutable qreal fontScaleFactor = 1.0;
    mutable bool makeCompact = false;
    mutable bool imageScaling = false;
    mutable bool artboardToOrigin = false;
    mutable QPoint artboardOffset;
    mutable QSize effectiveCanvasSize;
    mutable QString licenseText;

    mutable QHash<const QPersistentModelIndex, QRect> childrenRectMap;
    mutable QHash<const QPersistentModelIndex, QRect> indexRectMap;
    mutable QMultiMap<const QPersistentModelIndex, QPersistentModelIndex> indexMergeMap;
    mutable QSet<QPersistentModelIndex> mergedSourceIndices;

private:
    // Omits and reports, or bakes, the effects of a saved layer image
    // (see LayerImageEffects)
    void finishLayerImage(QImage &image, const QPsdAbstractLayerItem *item,
                          LayerImageEffects effects) const;

    class Private;
    QScopedPointer<Private> d;
};

QT_END_NAMESPACE

#endif // QPSDEXPORTERPLUGIN_H
