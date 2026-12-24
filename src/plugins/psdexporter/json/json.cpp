// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/qpsdexporterplugin.h>
#include <QtPsdCore/QPsdTypeToolObjectSetting>
#include <QtPsdCore/QPsdEngineDataParser>

#include <QtCore/QJsonDocument>

#include <QtPsdCore/QPsdSectionDividerSetting>
#include <QtPsdCore/qpsdbevleffect.h>
#include <QtPsdCore/qpsddescriptor.h>
#include <QtPsdCore/qpsdenum.h>
#include <QtPsdCore/qpsdiglweffect.h>
#include <QtPsdCore/qpsdoglweffect.h>
#include <QtPsdCore/qpsdshadoweffect.h>
#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdGui/QPsdAdjustmentLayerItem>
#include <QtPsdGui/QPsdBorder>

QT_BEGIN_NAMESPACE

class QPsdExporterJsonPlugin : public QPsdExporterPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QPsdExporterFactoryInterface" FILE "json.json")
public:
    int priority() const override { return 1000; }
    QIcon icon() const override {
        auto mimeType = mimeDatabase.mimeTypeForName("application/json");
        return QIcon::fromTheme(mimeType.iconName());
    }
    QString name() const override {
        return tr("&JSON");
    }
    ExportType exportType() const override { return QPsdExporterPlugin::File; }
    QHash<QString, QString> filters() const override { return {{ tr("JSON (*.json)"), ".json" }}; }
    bool exportTo(const QPsdExporterTreeItemModel *model, const QString &to, const ExportConfig &config) const override;

private:
    void reportOmissions(const QPsdAbstractLayerItem *item) const;
};

namespace {

// The attribute names follow docs/export_unsupported_inventory.md.

QPsdBlend::Mode effectiveBlendMode(const QPsdAbstractLayerItem *item)
{
    if (item->type() == QPsdAbstractLayerItem::Folder) {
        // A group's blend mode lives in its section divider (lsdk, else lsct)
        const auto ali = item->record().additionalLayerInformation();
        for (const QByteArray &key : { QByteArray("lsdk"), QByteArray("lsct") }) {
            if (ali.contains(key)) {
                const auto mode = ali.value(key).value<QPsdSectionDividerSetting>().key();
                if (mode != QPsdBlend::Invalid)
                    return mode;
            }
        }
    }
    return item->record().blendMode();
}

QString blendModeName(QPsdBlend::Mode mode)
{
    static const char *const names[] = {
        "Invalid", "PassThrough", "Normal", "Dissolve", "Darken", "Multiply", "ColorBurn",
        "LinearBurn", "DarkerColor", "Lighten", "Screen", "ColorDodge", "LinearDodge",
        "LighterColor", "Overlay", "SoftLight", "HardLight", "VividLight", "LinearLight",
        "PinLight", "HardMix", "Difference", "Exclusion", "Subtract", "Divide", "Hue",
        "Saturation", "Color", "Luminosity",
    };
    static_assert(std::size(names) == QPsdBlend::Luminosity + 1);
    if (mode >= 0 && mode < int(std::size(names)))
        return QString::fromLatin1(names[mode]);
    return QString::fromLatin1(QPsdBlend::toKey(mode)).trimmed();
}

QString adjustmentKindName(const QByteArray &key)
{
    static const std::pair<const char *, const char *> names[] = {
        { "brit", "Brightness/Contrast" }, { "levl", "Levels" }, { "curv", "Curves" },
        { "expA", "Exposure" }, { "vibA", "Vibrance" }, { "hue2", "Hue/Saturation" },
        { "blnc", "Color Balance" }, { "blwh", "Black & White" }, { "phfl", "Photo Filter" },
        { "mixr", "Channel Mixer" }, { "clrL", "Color Lookup" }, { "nvrt", "Invert" },
        { "post", "Posterize" }, { "thrs", "Threshold" }, { "grdm", "Gradient Map" },
        { "selc", "Selective Color" }, { "grnA", "Grain" },
    };
    for (const auto &[k, name] : names) {
        if (key == k)
            return QString::fromLatin1(name);
    }
    return {};
}

// The enabled layer effects (name, instance count) in Photoshop's order:
// lmfx before lfx2, the legacy lrFX only without either; none when
// masterFXSwitch hides them
QList<std::pair<QString, int>> enabledEffects(const QPsdAbstractLayerItem *item)
{
    QList<std::pair<QString, int>> ret;
    auto add = [&](const char *name, int count) {
        if (count > 0)
            ret.append({ QString::fromLatin1(name), count });
    };
    const auto info = item->record().additionalLayerInformation();
    const QByteArray key = info.contains("lmfx") ? QByteArray("lmfx")
        : info.contains("lfx2")                  ? QByteArray("lfx2")
                                                 : QByteArray();
    if (!key.isEmpty()) {
        const QVariant v = info.value(key);
        if (!v.canConvert<QPsdDescriptor>())
            return ret;
        const auto fx = v.value<QPsdDescriptor>().data();
        if (!fx.value("masterFXSwitch", true).toBool())
            return ret;
        if (key == "lmfx" && info.contains("lfx2")) {
            const QVariant l = info.value("lfx2");
            if (l.canConvert<QPsdDescriptor>()
                && !l.value<QPsdDescriptor>().data().value("masterFXSwitch", true).toBool())
                return ret;
        }
        struct Kind {
            const char *single;
            const char *multi;
            const char *name;
            bool enabledByDefault;
        };
        static const Kind kinds[] = {
            { "DrSh", "dropShadowMulti", "drop shadow effect", true },
            { "IrSh", "innerShadowMulti", "inner shadow effect", false },
            { "OrGl", nullptr, "outer glow effect", false },
            { "IrGl", nullptr, "inner glow effect", false },
            { "ebbl", nullptr, "bevel and emboss effect", false },
            { "ChFX", nullptr, "satin effect", false },
            { "SoFi", "solidFillMulti", "color overlay effect", false },
            { "GrFl", "gradientFillMulti", "gradient overlay effect", false },
            { "patternFill", nullptr, "pattern overlay effect", false },
            { "FrFX", "frameFXMulti", "stroke effect", false },
        };
        for (const auto &kind : kinds) {
            QList<QHash<QByteArray, QVariant>> descriptors;
            if (kind.multi && fx.contains(kind.multi)) {
                for (const auto &d : fx.value(kind.multi).toList()) {
                    if (d.canConvert<QPsdDescriptor>())
                        descriptors.append(d.value<QPsdDescriptor>().data());
                }
            }
            if (descriptors.isEmpty() && fx.contains(kind.single)) {
                const QVariant d = fx.value(kind.single);
                if (d.canConvert<QPsdDescriptor>())
                    descriptors.append(d.value<QPsdDescriptor>().data());
            }
            int count = 0;
            for (const auto &data : descriptors) {
                if (data.value("enab", kind.enabledByDefault).toBool())
                    ++count;
            }
            add(kind.name, count);
        }
        return ret;
    }

    int dropShadow = 0, innerShadow = 0, innerGlow = 0, outerGlow = 0, bevel = 0, colorOverlay = 0;
    for (const QVariant &v : item->effects()) {
        if (v.metaType() == QMetaType::fromType<QPsdShadowEffect>()) {
            const auto e = v.value<QPsdShadowEffect>();
            if (e.isEnabled())
                ++(e.type() == QPsdAbstractEffect::InnerShadow ? innerShadow : dropShadow);
        } else if (v.metaType() == QMetaType::fromType<QPsdIglwEffect>()) {
            innerGlow += v.value<QPsdIglwEffect>().isEnabled();
        } else if (v.metaType() == QMetaType::fromType<QPsdOglwEffect>()) {
            outerGlow += v.value<QPsdOglwEffect>().isEnabled();
        } else if (v.metaType() == QMetaType::fromType<QPsdBevlEffect>()) {
            bevel += v.value<QPsdBevlEffect>().isEnabled();
        } else if (v.metaType() == QMetaType::fromType<QPsdSofiEffect>()) {
            colorOverlay += v.value<QPsdSofiEffect>().isEnabled();
        }
    }
    add("drop shadow effect", dropShadow);
    add("inner shadow effect", innerShadow);
    add("outer glow effect", outerGlow);
    add("inner glow effect", innerGlow);
    add("bevel and emboss effect", bevel);
    add("color overlay effect", colorOverlay);
    return ret;
}

} // namespace

// What the JSON of a layer does not carry. The element stays; the omitted
// attribute is reported with the layer name. Data that is written (opacity,
// fill opacity, the vector mask path, the gradient, the text runs and the
// raw text engine data, the shape path and pen, the enabled stroke as
// "border") is not an omission.
void QPsdExporterJsonPlugin::reportOmissions(const QPsdAbstractLayerItem *item) const
{
    if (item->type() == QPsdAbstractLayerItem::Adjustment) {
        const auto *adjustment = dynamic_cast<const QPsdAdjustmentLayerItem *>(item);
        const QString kind = adjustment ? adjustmentKindName(adjustment->adjustmentKey()) : QString();
        reportUnsupported(item, kind.isEmpty() ? u"adjustment layer"_s : u"adjustment layer %1"_s.arg(kind));
        return;
    }

    const auto blend = effectiveBlendMode(item);
    const bool folder = item->type() == QPsdAbstractLayerItem::Folder;
    if (blend != QPsdBlend::Invalid && blend != QPsdBlend::Normal
        && !(folder && blend == QPsdBlend::PassThrough)) {
        reportUnsupported(item, (folder ? u"group blend mode %1"_s : u"blend mode %1"_s).arg(blendModeName(blend)));
    }
    if (item->record().clipping() == QPsdLayerRecord::NonBase)
        reportUnsupported(item, u"clipping mask"_s);
    if (!item->layerMask().isNull())
        reportUnsupported(item, u"layer mask"_s);

    const auto *border = item->border();
    const bool strokeWritten = border && border->isEnable();
    for (const auto &[name, count] : enabledEffects(item)) {
        if (name == "stroke effect"_L1 && strokeWritten && count == 1)
            continue;
        if (name == "gradient overlay effect"_L1 && item->gradient())
            continue;
        reportUnsupported(item, count > 1 ? u"multiple %1s"_s.arg(name) : name);
    }

    // The gradient is written as "Linear" or "Radial" only: an angle,
    // reflected or diamond gradient loses its kind
    QString gradientKind;
    const auto info = item->record().additionalLayerInformation();
    if (info.contains("GdFl")) {
        const QByteArray type = info.value("GdFl").value<QPsdDescriptor>().data().value("Type").value<QPsdEnum>().value();
        if (type == "Angl")
            gradientKind = u"angle"_s;
        else if (type == "Rflc")
            gradientKind = u"reflected"_s;
        else if (type == "Dmnd")
            gradientKind = u"diamond"_s;
    }
    if (gradientKind.isEmpty() && item->gradient() && item->gradient()->type() == QGradient::ConicalGradient)
        gradientKind = u"angle"_s;
    if (!gradientKind.isEmpty())
        reportUnsupported(item, u"%1 gradient fill"_s.arg(gradientKind));
}

bool QPsdExporterJsonPlugin::exportTo(const QPsdExporterTreeItemModel *model, const QString &to, const ExportConfig &config) const
{
    Q_UNUSED(config)
    beginUnsupportedReport({}); // file export: no export root for the report file
    auto toJson = [](const QPainterPath &path){
        QJsonArray paths;
        QJsonObject bezier;
        for (int i = 0; i < path.elementCount(); i++) {
            const auto element =path.elementAt(i);

            switch (element.type) {
            case QPainterPath::MoveToElement:
                paths.append(
                    QJsonObject {
                        {"type", "MoveTo"},
                        {"x", element.x},
                        {"y", element.y}
                    });
                break;
            case QPainterPath::LineToElement:
                paths.append(
                    QJsonObject {
                        {"type", "LineTo"},
                        {"x", element.x},
                        {"y", element.y}
                    });
                break;
            case QPainterPath::CurveToElement:
                bezier = QJsonObject {
                    {"type", "CurveTo"},
                    {"x", element.x},
                    {"y", element.y}
                };
                break;
            case QPainterPath::CurveToDataElement:
                if (!bezier.contains("c1")) {
                    bezier.insert("c1", QJsonObject {
                                            { "x", element.x },
                                            { "y", element.y }
                                        });
                } else {
                    bezier.insert("c2", QJsonObject {
                                            { "x", element.x },
                                            { "y", element.y }
                                        });
                    paths.append(bezier);
                }
                break;
            default:
                qFatal() << "Unknown path element type" << element.type;
            }
        }
        return paths;
    };

    std::function<void(const QModelIndex &, QJsonArray *)> traverseTree =
        [&](const QModelIndex &index, QJsonArray *array) {
        QString key;
        QJsonObject object;

        const auto *item = model->layerItem(index);
        const auto hint = model->layerHint(index);
        if (hint.type == QPsdExporterTreeItemModel::ExportHint::Skip)
            return;
        object.insert("id", QString::number(item->id()));
        object.insert("name", item->name());
        QJsonObject rect;
        rect.insert("x", item->rect().x());
        rect.insert("y", item->rect().y());
        rect.insert("width", item->rect().width());
        rect.insert("height", item->rect().height());
        if (item->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None)
            rect.insert("mask", toJson(item->vectorMask().path));
        object.insert("rect", rect);
        object.insert("visible", hint.visible);
        reportOmissions(item);
        object.insert("opacity", item->opacity());
        object.insert("fillOpacity", item->fillOpacity());
        const auto *g = item->gradient();
        if (g) {
            QJsonObject gradientObj;
            gradientObj.insert("type", g->type() == QGradient::LinearGradient ? "Linear" : "Radial");
            gradientObj.insert("opacity", item->gradientOpacity());
            QJsonArray stops;
            for (const auto &stop : g->stops()) {
                stops.append(QJsonObject{
                    {"position", stop.first},
                    {"color", stop.second.name(QColor::HexArgb)}
                });
            }
            gradientObj.insert("stops", stops);
            object.insert("gradient", gradientObj);
        }
        switch (item->type()) {
        case QPsdAbstractLayerItem::Folder:
            break;
        case QPsdAbstractLayerItem::Text: {
            object.insert("type", "Text");
            const auto text = dynamic_cast<const QPsdTextLayerItem *>(item);
            QJsonArray runs;
            for (const auto &run : text->runs()) {
                QJsonObject runObject;
                runObject.insert("text", run.text);
                runObject.insert("font", run.font.toString());
                runObject.insert("color", run.color.name());
                runObject.insert("alignment", int(run.alignment));
                runs.append(runObject);
            }
            object.insert("runs", runs);
            const QPsdLayerRecord record = text->record();
            const auto additionalLayerInformation = record.additionalLayerInformation();
            const auto tysh = additionalLayerInformation.value("TySh").value<QPsdTypeToolObjectSetting>();
            const auto textData = tysh.textData();
            const auto engineDataData = textData.data().value("EngineData").toByteArray();
            const auto engineData = QPsdEngineDataParser::parseEngineData(engineDataData);

            const auto engineDict = engineData.value("EngineDict"_L1).toMap();

            QJsonObject textDataJson;
            textDataJson.insert("engineDict", engineDict.toJsonObject());

            QJsonObject typeToolObjectSettingJson;
            typeToolObjectSettingJson.insert("textData", textDataJson);

            object.insert("typeToolObjectSetting", typeToolObjectSettingJson);
            break; }
        case QPsdAbstractLayerItem::Shape: {
            object.insert("type", "Shape");
            const auto shape = dynamic_cast<const QPsdShapeLayerItem *>(item);
            object.insert("path", toJson(shape->pathInfo().path));
            switch (shape->strokeAlignment()) {
            case QPsdShapeLayerItem::StrokeInside:
                object.insert("strokeAlignment", "inside");
                break;
            case QPsdShapeLayerItem::StrokeCenter:
                object.insert("strokeAlignment", "center");
                break;
            case QPsdShapeLayerItem::StrokeOutside:
                object.insert("strokeAlignment", "outside");
                break;
            }
            if (shape->pen().style() != Qt::NoPen) {
                QJsonObject penObject;
                penObject.insert("color", shape->pen().color().name());
                penObject.insert("width", shape->pen().width());
                object.insert("pen", penObject);
            }
            break; }
        case QPsdAbstractLayerItem::Image:
            object.insert("type", "Image");
            break;
        default:
            break;
        }

        const auto *border = item->border();
        if (border && border->isEnable()) {
            QJsonObject borderObject;
            borderObject.insert("size", border->size());
            borderObject.insert("color", border->color().name());
            borderObject.insert("opacity", border->opacity());
            borderObject.insert("position", border->position() == QPsdBorder::Outer ? "outer"
                               : border->position() == QPsdBorder::Inner ? "inner" : "center");
            borderObject.insert("fillType", border->fillType() == QPsdBorder::Solid ? "solid"
                               : border->fillType() == QPsdBorder::Gradient ? "gradient" : "pattern");
            object.insert("border", borderObject);
        }

        key = item->name();
        
        QJsonArray children;
        for (int i = 0; i < model->rowCount(index); i++) {
            traverseTree(model->index(i, 0, index), &children);
        }

        if (children.size() > 0) {
            object.insert("children", children);
        }

        array->append(object);
    };

    QJsonArray array;
    QModelIndex rootIndex;
    for (int i = 0; i < model->rowCount(rootIndex); i++) {
        traverseTree(model->index(i, 0, rootIndex), &array);
    }
    QJsonObject root;
    root.insert("layers", array);

    QJsonDocument doc;
    doc.setObject(root);
    QFile file(to);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(doc.toJson());
    file.close();
    return true;
}

QT_END_NAMESPACE

#include "json.moc"
