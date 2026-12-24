// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/qpsdexporterplugin.h>
#include <QtPsdExporter/qpsdunsupportednames.h>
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

using namespace QPsdUnsupportedNames;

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

// What the JSON of a layer does not carry. The element stays; the omitted
// attribute is reported with the layer name. Data that is written (opacity,
// fill opacity, the vector mask path, the gradient, the text runs and the
// raw text engine data, the shape path and pen, the enabled stroke as
// "border") is not an omission.
void QPsdExporterJsonPlugin::reportOmissions(const QPsdAbstractLayerItem *item) const
{
    if (item->type() == QPsdAbstractLayerItem::Adjustment) {
        reportUnsupported(item, QPsdUnsupportedNames::adjustmentLayerAttribute(item));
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
    const auto effects = QPsdUnsupportedNames::enabledLayerEffects(item);
    for (int effect = 0; effect < QPsdUnsupportedNames::LayerEffectCount; ++effect) {
        const int count = effects.count[effect];
        if (count == 0)
            continue;
        const QString name = QPsdUnsupportedNames::layerEffectName(QPsdUnsupportedNames::LayerEffect(effect));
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
