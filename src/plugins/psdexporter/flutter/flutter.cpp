// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/qpsdexporterplugin.h>
#include <QtPsdExporter/qpsdimagestore.h>

#include <QtCore/QCborMap>
#include <QtCore/QDir>
#include <QtCore/QQueue>

#include <optional>

#include <QtGui/QBrush>
#include <QtGui/QFontMetrics>
#include <QtGui/QPen>

#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdGui/QPsdAdjustmentLayerItem>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/qpsdadjustments.h>

QT_BEGIN_NAMESPACE

class QPsdExporterFlutterPlugin : public QPsdExporterPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QPsdExporterFactoryInterface" FILE "flutter.json")
public:
    int priority() const override { return 50; }
    QIcon icon() const override {
        return QIcon(":/flutter/flutter.png");
    }
    QString name() const override {
        return tr("&Flutter");
    }
    ExportType exportType() const override { return QPsdExporterPlugin::Directory; }

    bool exportTo(const QPsdExporterTreeItemModel *model, const QString &to, const ExportConfig &config) const override;

    struct Element {
        QString type;
        QString id;
        QVariantHash properties;
        QList<Element> children;
        QVariant noNamedParam = QVariant(QMetaType(QMetaType::Void));
    };

private:
    struct PropertyInfo {
        QString type;
        QString format;
        QString objname;
        QString defValue = {};

        QString name() const {
            return toLowerCamelCase(format.arg(objname));
        }

        QString defaultValue() const {
            const QHash<QString, QString> defaultValueHash {
                { "bool"_L1, "false"_L1 },
            };

            if (defValue.isEmpty()) {
                return defaultValueHash.value(type);
            } else {
                return defValue;
            }
        }
    };

    using ImportData = QSet<QString>;
    using ExportData = QHash<QString, PropertyInfo>;

    static QByteArray indentString(int level);
    static QString valueAsText(QVariant value);
    static QString imagePath(const QString &name);
    static QString colorValue(const QColor &color);
    bool saveStaticFile(const QString &name) const;

    bool traverseVariant(QTextStream &out, const QVariant &value, int level, bool skipFirstIndent) const;
    bool traverseElement(QTextStream &out, const Element *element, int level, bool skipFirstIndent) const;
    bool saveTo(const QString &baseName, Element *element, const ImportData &imports, const ExportData &exports) const;

    bool outputRectProp(const QRectF &rect, Element *element, bool skipEmpty = false, bool outputPos = false) const;
    bool outputPositioned(const QModelIndex &index, Element *element) const;
    bool outputPositionedTextBounds(const QModelIndex &index, Element *element) const;
    bool outputFolder(const QModelIndex &folderIndex, Element *element, ImportData *imports, ExportData *exports) const;
    bool outputTextElement(const QPsdTextLayerItem::Run run, const QString &text, Element *element) const;
    bool outputText(const QModelIndex &textIndex, Element *element) const;
    bool outputGradient(const QGradient *gradient, const QRectF &rect, Element *element) const;
    bool outputPathProp(const QPainterPath &path, Element *element, ImportData *imports, ExportData *exports) const;
    bool outputShape(const QModelIndex &shapeIndex, Element *element, ImportData *imports, ExportData *exports) const;
    bool outputImage(const QModelIndex &imageIndex, Element *element) const;

    bool traverseTree(const QModelIndex &index, Element *parent, ImportData *imports, ExportData *exports, std::optional<QPsdExporterTreeItemModel::ExportHint::Type> hintOverload = std::nullopt) const;

    // Photoshop blend modes Flutter's BlendMode covers natively
    static QString flutterBlendMode(QPsdBlend::Mode mode);
    static QList<QPsdBlend::Mode> nativeBlendModes();
    mutable bool m_needsBlendWidget = false;
    mutable bool m_needsAdjustmentWidget = false;
};

Q_DECLARE_METATYPE(QPsdExporterFlutterPlugin::Element)

QByteArray QPsdExporterFlutterPlugin::indentString(int level)
{
    return QByteArray(level * 2, ' ');
}

QString QPsdExporterFlutterPlugin::flutterBlendMode(QPsdBlend::Mode mode)
{
    switch (mode) {
    case QPsdBlend::Mode::Darken: return "BlendMode.darken"_L1;
    case QPsdBlend::Mode::Multiply: return "BlendMode.multiply"_L1;
    case QPsdBlend::Mode::ColorBurn: return "BlendMode.colorBurn"_L1;
    case QPsdBlend::Mode::Lighten: return "BlendMode.lighten"_L1;
    case QPsdBlend::Mode::Screen: return "BlendMode.screen"_L1;
    case QPsdBlend::Mode::ColorDodge: return "BlendMode.colorDodge"_L1;
    case QPsdBlend::Mode::LinearDodge: return "BlendMode.plus"_L1;
    case QPsdBlend::Mode::Overlay: return "BlendMode.overlay"_L1;
    case QPsdBlend::Mode::SoftLight: return "BlendMode.softLight"_L1;
    case QPsdBlend::Mode::HardLight: return "BlendMode.hardLight"_L1;
    case QPsdBlend::Mode::Difference: return "BlendMode.difference"_L1;
    case QPsdBlend::Mode::Exclusion: return "BlendMode.exclusion"_L1;
    case QPsdBlend::Mode::Hue: return "BlendMode.hue"_L1;
    case QPsdBlend::Mode::Saturation: return "BlendMode.saturation"_L1;
    case QPsdBlend::Mode::Color: return "BlendMode.color"_L1;
    case QPsdBlend::Mode::Luminosity: return "BlendMode.luminosity"_L1;
    default: return QString();
    }
}

QList<QPsdBlend::Mode> QPsdExporterFlutterPlugin::nativeBlendModes()
{
    return { QPsdBlend::Mode::Darken, QPsdBlend::Mode::Multiply, QPsdBlend::Mode::ColorBurn,
             QPsdBlend::Mode::Lighten, QPsdBlend::Mode::Screen, QPsdBlend::Mode::ColorDodge,
             QPsdBlend::Mode::LinearDodge, QPsdBlend::Mode::Overlay, QPsdBlend::Mode::SoftLight,
             QPsdBlend::Mode::HardLight, QPsdBlend::Mode::Difference, QPsdBlend::Mode::Exclusion,
             QPsdBlend::Mode::Hue, QPsdBlend::Mode::Saturation, QPsdBlend::Mode::Color,
             QPsdBlend::Mode::Luminosity };
}

QString QPsdExporterFlutterPlugin::valueAsText(QVariant value)
{
    QString valueAsText;
    switch (value.typeId()) {
    case QMetaType::QString:
        valueAsText = value.toString();
        break;
    case QMetaType::Int:
        valueAsText = QString::number(value.toInt());
        break;
    case QMetaType::Float:
        valueAsText = QString::number(value.toFloat());
        break;
    case QMetaType::Double:
        valueAsText = QString::number(value.toDouble());
        break;
    case QMetaType::Bool:
        valueAsText = value.toBool() ? "true" : "false";
        break;
    default:
        qFatal() << value.typeName() << "is not supported";
    }
    return valueAsText;
}

QString QPsdExporterFlutterPlugin::imagePath(const QString &name)
{
    return "assets/images/" + name;
}

QString QPsdExporterFlutterPlugin::colorValue(const QColor &color)
{
    return u"Color.fromARGB(%1, %2, %3, %4)"_s.arg(color.alpha()).arg(color.red()).arg(color.green()).arg(color.blue());
}

bool QPsdExporterFlutterPlugin::saveStaticFile(const QString &name) const
{
    QFile src(":/flutter/%1"_L1.arg(name));
    return src.copy(dir.absoluteFilePath(name));
}

bool QPsdExporterFlutterPlugin::traverseVariant(QTextStream &out, const QVariant &value, int level, bool skipFirstIndent) const
{
    if (!skipFirstIndent) {
        out << indentString(level);
    }

    switch (value.typeId()) {
    case QMetaType::QString:
        out << value.toString();
        break;
    case QMetaType::Int:
        out << QString::number(value.toInt());
        break;
    case QMetaType::Float:
        out << QString::number(value.toFloat());
        break;
    case QMetaType::Double:
        out << QString::number(value.toDouble());
        break;
    case QMetaType::Bool:
        out << (value.toBool() ? "true" : "false");
        break;
    case QMetaType::QStringList: {
        bool first = true;
        for (const auto &l : value.value<QStringList>()) {
            if (first) {
                first = false;
            } else {
                out << Qt::endl << indentString(level);
            }
            out << l;
        }
        break; }
    case QMetaType::QVariantList:
        out << "[\n";
        for (const auto &item : value.value<QVariantList>()) {
            traverseVariant(out, item, level + 1, false);
            out << ",\n";
        }
        out << indentString(level) << "]";
        break;
    default:
        if (value.typeId() == qMetaTypeId<Element>()) {
            Element elem = value.value<Element>();
            traverseElement(out, &elem, level, true);
            break;
        }
        qFatal() << value.typeName() << "is not supported";
    }

    return true;
}

bool QPsdExporterFlutterPlugin::traverseElement(QTextStream &out, const Element *element, int level, bool skipFirstIndent) const
{
    if (!skipFirstIndent) {
        out << indentString(level);
    }

    out << element->type << "(\n";
    level++;

    if (element->noNamedParam.isValid() && element->noNamedParam.typeId() != QMetaType::Void) {
        out << indentString(level) << valueAsText(element->noNamedParam) << ", \n";
    }

    auto keys = element->properties.keys();
    QList<QString> elementKeys;
    std::sort(keys.begin(), keys.end(), std::less<QString>());
    keys.removeAll("child"_L1);
    keys.removeAll("children"_L1);
    for (const auto &key : keys) {
        const auto value = element->properties.value(key);

        if (value.typeId() == qMetaTypeId<Element>()) {
            elementKeys.append(key);
        } else {
            out << indentString(level) << key << ": ";
            traverseVariant(out, value, level, true);
            out << ",\n";
        }
    }

    for (const auto &key : elementKeys) {
        const auto value = element->properties.value(key);

        Element elem = value.value<Element>();
        out << indentString(level) << key << ": ";

        traverseElement(out, &elem, level, true);
        out << ",\n";
    }

    if (element->properties.contains("child")) {
        out << indentString(level) << "child: ";

        const auto value = element->properties.value("child");
        Element elem = value.value<Element>();

        traverseElement(out, &elem, level, true);
        out << ",\n";
    }

    if (!element->children.isEmpty()) {
        out << indentString(level) << "children: [\n";

        for (auto &child : element->children) {
            traverseElement(out, &child, level + 1, false);
            out << ",\n";
        }

        out << indentString(level) << "],\n";
    }

    level--;
    out << indentString(level) << ")";
    return true;
}

bool QPsdExporterFlutterPlugin::saveTo(const QString &baseName, Element *element, const ImportData &imports, const ExportData &exports) const
{
    QFile file(dir.absoluteFilePath(toSnakeCase(baseName) + ".dart"));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    QTextStream out(&file);

    writeLicenseHeader(out);

    auto importValues = imports.values();
    std::sort(importValues.begin(), importValues.end(), std::less<QString>());
    for (const auto &import : importValues) {
        out << "import '" << import << "';\n";
    }

    auto exportKeys = exports.keys();
    std::sort(exportKeys.begin(), exportKeys.end(), std::less<QString>());
    out << "\n";
    out << "class " << element->type << " extends StatelessWidget {\n";
    out << indentString(1);
    if (exportKeys.size() == 0) {
        out << "const ";
    }
    out << element->type << "({super.key";

    QString properties;
    QTextStream propStream(&properties);
    for (const auto &key : exportKeys) {
        const PropertyInfo &prop = exports.value(key);
        const auto defValue = prop.defaultValue();
        if (defValue.isEmpty()) {
            out << ", required this." << key;
        } else {
            out << ", this." << key << " = " << defValue;
        }
        propStream << indentString(1) << prop.type << " " << key << ";\n";
    }

    out << "});\n";
    out << "\n";

    if (exportKeys.size() > 0) {
        out << properties;
        out << "\n";
    }

    out << indentString(1) << "@override\n";
    out << indentString(1) << "Widget build(BuildContext context) {\n";
    out << indentString(2) << "return ";

    auto child = element->properties.value("child");
    auto typeId = qMetaTypeId<Element>();
    if (child.typeId() == typeId) {
        Element elem = child.value<Element>();
        traverseElement(out, &elem, 2, true);
    }
    out << ";\n";
    out << indentString(1) << "}\n";
    out << "}\n";

    if (m_needsBlendWidget) {
        out << R"(
// Composites its child against the backdrop with a Photoshop blend mode
class PsdBlend extends SingleChildRenderObjectWidget {
  const PsdBlend({super.key, required this.blendMode, super.child});

  final BlendMode blendMode;

  @override
  RenderObject createRenderObject(BuildContext context) =>
      _PsdBlendRender(blendMode);

  @override
  void updateRenderObject(
      BuildContext context, covariant _PsdBlendRender renderObject) {
    renderObject.blendMode = blendMode;
  }
}

class _PsdBlendRender extends RenderProxyBox {
  _PsdBlendRender(this._blendMode);

  BlendMode _blendMode;
  set blendMode(BlendMode value) {
    if (value == _blendMode) return;
    _blendMode = value;
    markNeedsPaint();
  }

  @override
  void paint(PaintingContext context, Offset offset) {
    if (child == null) return;
    context.canvas
        .saveLayer(offset & size, Paint()..blendMode = _blendMode);
    context.paintChild(child!, offset);
    context.canvas.restore();
  }
}
)";
    }

    return true;
}

bool QPsdExporterFlutterPlugin::outputRectProp(const QRectF &rect, Element *element, bool skipEmpty, bool outputPos) const
{
    if (outputPos) {
        element->properties.insert("left", rect.x() * horizontalScale);
        element->properties.insert("top", rect.y() * verticalScale);
    }
    if (rect.isEmpty() && skipEmpty)
        return true;
    element->properties.insert("width", rect.width() * horizontalScale);
    element->properties.insert("height", rect.height() * verticalScale);
    return true;
}

bool QPsdExporterFlutterPlugin::outputPositioned(const QModelIndex &index, Element *element) const
{
    const auto *item = model()->layerItem(index);
    QRect rect = item->rect();
    if (makeCompact) {
        rect = indexRectMap.value(index);
    }
    if (model()->layerHint(index).type == QPsdExporterTreeItemModel::ExportHint::Merged) {
        auto parentIndex = indexMergeMap.key(index);
        while (parentIndex.isValid()) {
            const auto *parent = model()->layerItem(parentIndex);
            rect.translate(-parent->rect().topLeft());
            parentIndex = model()->parent(parentIndex);
        }
    }
    if (rect.isEmpty()) {
        return false;
    } else {
        element->type = "Positioned";
        outputRectProp(rect, element, false, true);
    }

    //TODO QPsdSofiEffect support

    //TODO vectorMask support

    //TODO dropShadow support

    return true;
}

bool QPsdExporterFlutterPlugin::outputPositionedTextBounds(const QModelIndex &index, Element *element) const
{
    const auto *item = dynamic_cast<const QPsdTextLayerItem *>(model()->layerItem(index));
    // Warped text is exported as the layer raster; position it by the layer
    // rect so the Positioned box matches the image dimensions
    QRect rect = item->isWarped() ? item->rect() : computeTextBounds(item);
    if (model()->layerHint(index).type == QPsdExporterTreeItemModel::ExportHint::Merged) {
        auto parentIndex = indexMergeMap.key(index);
        while (parentIndex.isValid()) {
            const auto *parent = model()->layerItem(parentIndex);
            rect.translate(-parent->rect().topLeft());
            parentIndex = model()->parent(parentIndex);
        }
    }
    if (rect.isEmpty()) {
        return false;
    } else {
        element->type = "Positioned";
        outputRectProp(rect, element, false, true);
    }

    return true;
}

bool QPsdExporterFlutterPlugin::outputFolder(const QModelIndex &folderIndex, Element *element, ImportData *imports, ExportData *exports) const
{
    const auto *folder = dynamic_cast<const QPsdFolderLayerItem *>(model()->layerItem(folderIndex));
    element->type = "Container";
    if (folder->artboardRect().isValid() && folder->artboardBackground() != Qt::transparent) {
        element->properties.insert("color", colorValue(folder->artboardBackground()));
        if (!outputRectProp(folder->artboardRect(), element))
            return false;
    }

    //TODO don't need Stack widget if chidlen.size() == 1
    Element stackElement;
    stackElement.type = "Stack";
    for (int i = model()->rowCount(folderIndex) - 1; i >= 0; i--) {
        QModelIndex childIndex = model()->index(i, 0, folderIndex);
        if (!traverseTree(childIndex, &stackElement, imports, exports, std::nullopt))
            return false;
    }

    element->properties.insert("child", QVariant::fromValue(stackElement));

    return true;
}

bool QPsdExporterFlutterPlugin::outputTextElement(const QPsdTextLayerItem::Run run, const QString &text, Element *element) const
{
    element->type = "Text";
    element->noNamedParam = u"\"%1\""_s.arg(text.trimmed());

    Element textStyleElement;
    textStyleElement.type = "TextStyle";
    textStyleElement.properties.insert("fontFamily",  u"\"%1\""_s.arg(run.font.family()));
    textStyleElement.properties.insert("fontSize", run.font.pointSizeF() * fontScaleFactor);
    textStyleElement.properties.insert("height", 1.0);
    int weight = (run.font.bold() || run.fauxBold) ? 800 : 600;
    textStyleElement.properties.insert("fontVariations", u"[FontVariation.weight(%1)]"_s.arg(weight));
    if (run.fauxItalic)
        textStyleElement.properties.insert("fontStyle", "FontStyle.italic"_L1);
    textStyleElement.properties.insert("color", colorValue(run.color));
    if (run.underline && run.strikethrough)
        textStyleElement.properties.insert("decoration", "TextDecoration.combine([TextDecoration.underline, TextDecoration.lineThrough])"_L1);
    else if (run.underline)
        textStyleElement.properties.insert("decoration", "TextDecoration.underline"_L1);
    else if (run.strikethrough)
        textStyleElement.properties.insert("decoration", "TextDecoration.lineThrough"_L1);
    
    element->properties.insert("textAlign"_L1,
        horizontalAlignmentString(run.alignment, {"TextAlign.left"_L1, "TextAlign.right"_L1, "TextAlign.center"_L1, "TextAlign.justify"_L1}));

    //TODO alignment vertical

    element->properties.insert("style", QVariant::fromValue(textStyleElement));
    element->properties.insert("textScaler"_L1, "TextScaler.linear(1)"_L1);
    return true;
}

bool QPsdExporterFlutterPlugin::outputText(const QModelIndex &textIndex, Element *element) const
{
    const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model()->layerItem(textIndex));

    // Warped text: the layer raster contains Photoshop's warped rendering,
    // which run-based Text widgets cannot reproduce
    if (text->isWarped()) {
        const QString name = saveLayerImage(static_cast<const QPsdAbstractLayerItem *>(text));
        if (!name.isEmpty()) {
            element->type = "Image.asset";
            element->noNamedParam = u"\"%1\""_s.arg(imagePath(name));
            outputRectProp(text->rect(), element);
            element->properties.insert("fit", "BoxFit.contain");
            return true;
        }
    }

    const auto runs = text->runs();

    Element columnElem;
    columnElem.type = "Column";

    if (runs.size() == 1) {
        auto run = runs.first();
        outputTextElement(run, run.text.trimmed().replace("\n", "\\n"), element);
    } else {
        Element rowElem;
        rowElem.type = "Row";

        for (const auto &run : runs) {
            auto texts = run.text.trimmed().split("\n");
            bool first = true;
            for (const auto &textLine : texts) {
                if (first) {
                    first = false;
                } else {
                    if (rowElem.children.size() == 1) {
                        columnElem.children.append(rowElem.children.at(0));
                    } else {
                        columnElem.children.append(rowElem);
                    }
                    rowElem.children.clear();
                }

                Element textElement;
                outputTextElement(run, textLine, &textElement);
                rowElem.children.append(textElement);
            }
        }

        if (rowElem.children.size() == 1) {
            columnElem.children.append(rowElem.children.at(0));
        } else {
            columnElem.children.append(rowElem);
        }
        *element = columnElem;
    }

    return true;
}

bool QPsdExporterFlutterPlugin::outputGradient(const QGradient *gradient, const QRectF &rect, Element *element) const
{
    switch (gradient->type()) {
    case QGradient::LinearGradient: {
        element->type = "LinearGradient";

        const QLinearGradient *linear = reinterpret_cast<const QLinearGradient*>(gradient);

        element->properties.insert("begin", u"Alignment(%1, %2)"_s.arg((linear->start().x() * 2 - rect.width()) / rect.width()).arg((linear->start().y() * 2 - rect.height()) / rect.height()));
        element->properties.insert("end", u"Alignment(%1, %2)"_s.arg((linear->finalStop().x() * 2 - rect.width()) / rect.width()).arg((linear->finalStop().y() * 2 - rect.height()) / rect.height()));

        break;
    }
    case QGradient::RadialGradient: {
        element->type = "RadialGradient";

        const QRadialGradient *radial = reinterpret_cast<const QRadialGradient*>(gradient);

        element->properties.insert("center", u"Alignment(%1, %2)"_s.arg((radial->center().x() * 2 - rect.width()) / rect.width()).arg((radial->center().y() * 2 - rect.height()) / rect.height()));
        element->properties.insert("radius", radial->radius() / std::min(rect.width(), rect.height()));
        if (radial->focalPoint() != radial->center()) {
            element->properties.insert("focal", u"Alignment(%1, %2)"_s.arg((radial->focalPoint().x() * 2 - rect.width()) / rect.width()).arg((radial->focalPoint().y() * 2 - rect.height()) / rect.height()));
        }
        if (radial->focalRadius() > 0) {
            element->properties.insert("focalRadius", radial->focalRadius() / std::min(rect.width(), rect.height()));
        }

        break;
    }
    case QGradient::ConicalGradient: {
        element->type = "SweepGradient";
        const auto conical = reinterpret_cast<const QConicalGradient *>(gradient);
        element->properties.insert("center", u"Alignment(%1, %2)"_s
            .arg((conical->center().x() * 2 - rect.width()) / rect.width())
            .arg((conical->center().y() * 2 - rect.height()) / rect.height()));
        element->properties.insert("startAngle", conical->angle() * M_PI / 180.0);
        element->properties.insert("endAngle", conical->angle() * M_PI / 180.0 + 2 * M_PI);
        // Un-reverse stops (Qt CCW → Flutter CW)
        QVariantList stops;
        QVariantList colors;
        const auto qtStops = conical->stops();
        for (int i = qtStops.size() - 1; i >= 0; --i) {
            stops.append(1.0 - qtStops.at(i).first);
            colors.append(colorValue(qtStops.at(i).second));
        }
        element->properties.insert("stops", stops);
        element->properties.insert("colors", colors);
        return true;
    }
    default:
        break;
    }

    QVariantList stops;
    QVariantList colors;
    for (const auto &stop : gradient->stops()) {
        stops.append(stop.first);
        colors.append(colorValue(stop.second));
    }
    element->properties.insert("stops", stops);
    element->properties.insert("colors", colors);

    return true;
}

bool QPsdExporterFlutterPlugin::outputPathProp(const QPainterPath &path, Element *element, ImportData *imports, ExportData *exports) const
{
    saveStaticFile("qtpsd_path.dart"_L1);
    imports->insert(u"./qtpsd_path.dart"_s);

    QStringList list;
    list.append("Path()"_L1);

    switch (path.fillRule()) {
    case Qt::OddEvenFill:
        list.append("..fillType = PathFillType.evenOdd"_L1);
        break;
    case Qt::WindingFill:
        list.append("..fillType = PathFillType.nonZero"_L1);
        break;
    }

    const auto commands = pathToCommands(path, horizontalScale, verticalScale);
    for (const auto &cmd : commands) {
        switch (cmd.type) {
        case PathCommand::MoveTo:
            list.append(u"..moveTo(%1, %2)"_s.arg(cmd.x).arg(cmd.y));
            break;
        case PathCommand::LineTo:
            list.append(u"..lineTo(%1, %2)"_s.arg(cmd.x).arg(cmd.y));
            break;
        case PathCommand::CubicTo:
            list.append(u"..cubicTo(%1, %2, %3, %4, %5, %6)"_s.arg(cmd.c1x).arg(cmd.c1y).arg(cmd.c2x).arg(cmd.c2y).arg(cmd.x).arg(cmd.y));
            break;
        case PathCommand::Close:
            list.append("..close()"_L1);
            break;
        }
    }
    element->properties.insert("path", list);

    return true;
}

bool QPsdExporterFlutterPlugin::outputShape(const QModelIndex &shapeIndex, Element *element, ImportData *imports, ExportData *exports) const
{
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model()->layerItem(shapeIndex));
    const auto hint = model()->layerHint(shapeIndex);
    const auto path = shape->pathInfo();
    const auto id = toLowerCamelCase(hint.id);

    Element containerElement;
    if (!id.isEmpty()) {
        containerElement.type = "Container"_L1;
    } else {
        containerElement.type = "Container"_L1;        
    }

    Element decorationElement;

    switch (path.type) {
    case QPsdAbstractLayerItem::PathInfo::Rectangle:
    case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
        decorationElement.type = "BoxDecoration"_L1;
        if (shape->pen().style() != Qt::NoPen) {
            qreal dw = computeStrokeWidth(shape->pen(), unitScale);
            outputRectProp(adjustRectForStroke(path.rect, shape->strokeAlignment(), dw), &containerElement);
            Element borderElement;
            borderElement.type = "Border.all"_L1;
            borderElement.properties.insert("width"_L1, dw);
            borderElement.properties.insert("color"_L1, colorValue(shape->pen().color()));
            decorationElement.properties.insert("border"_L1, QVariant::fromValue(borderElement));
        }
        if (path.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle) {
            decorationElement.properties.insert("borderRadius"_L1, u"BorderRadius.circular(%1)"_s.arg(path.radius * unitScale));
        }
        break;
    case QPsdAbstractLayerItem::PathInfo::Path: {
        decorationElement.type = "ShapeDecoration"_L1;
        Element borderElement;
        borderElement.type = "QtPsdPathBorder"_L1;
        if (shape->pen().style() != Qt::NoPen) {
            qreal dw = computeStrokeWidth(shape->pen(), unitScale);
            borderElement.properties.insert("color"_L1, colorValue(shape->pen().color()));
            borderElement.properties.insert("width"_L1, dw);
        }
        outputPathProp(path.path, &borderElement, imports, exports);
        decorationElement.properties.insert("shape"_L1, QVariant::fromValue(borderElement));
        break; }
    case QPsdAbstractLayerItem::PathInfo::None:
        decorationElement.type = "BoxDecoration"_L1;
        break;
    }

    const auto *g = effectiveGradient(shape);
    if (g) {
        Element gradientElement;
        outputGradient(g, shape->rect(), &gradientElement);
        decorationElement.properties.insert("gradient"_L1, QVariant::fromValue(gradientElement));
    } else if (shape->brush().style() != Qt::NoBrush) {
        decorationElement.properties.insert("color"_L1, colorValue(shape->brush().color()));
    }

    QVariantList listDropShadow;
    const auto shadow = parseDropShadow(shape->dropShadow());
    if (shadow) {
        Element effect;
        effect.type = "BoxShadow"_L1;

        effect.properties.insert("color"_L1, colorValue(shadow->color));
        const auto angle = M_PI - shadow->angleRad;
        const auto distance = shadow->distance * unitScale;
        effect.properties.insert("offset"_L1, u"Offset.fromDirection(%1, %2)"_s.arg(angle).arg(distance));
        effect.properties.insert("spreadRadius"_L1, shadow->spread * unitScale);
        effect.properties.insert("blurRadius"_L1, shadow->blur * unitScale);

        listDropShadow.append(QVariant::fromValue(effect));
    }

    if (!id.isEmpty() && hint.interactive) {
        PropertyInfo prop {
            "void Function()?"_L1, "on_%1_Tap"_L1, hint.id
        };
        exports->insert(prop.name(), prop);

        Element inkWell;
        inkWell.type = "InkWell"_L1;
        inkWell.properties.insert("onTap"_L1, prop.name());
        if (path.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle) {
            inkWell.properties.insert("borderRadius"_L1, u"BorderRadius.circular(%1)"_s.arg(path.radius * unitScale));
        }

        containerElement.properties.insert("child"_L1, QVariant::fromValue(inkWell));
        containerElement.properties.insert("decoration"_L1, QVariant::fromValue(decorationElement));

        Element materialElement;
        materialElement.type = "Material"_L1;
        materialElement.properties.insert("type"_L1, "MaterialType.transparency"_L1);
        materialElement.properties.insert("child"_L1, QVariant::fromValue(containerElement));

        if (!listDropShadow.isEmpty()) {
            Element decorationElement;
            decorationElement.type = "BoxDecoration"_L1;

            decorationElement.properties.insert("boxShadow"_L1, listDropShadow);
            element->type = "Container"_L1;
            element->properties.insert("decoration"_L1, QVariant::fromValue(decorationElement));
            element->properties.insert("child"_L1, QVariant::fromValue(materialElement));
        } else {
            *element = materialElement;
        }
    } else {
        if (!listDropShadow.isEmpty()) {
            decorationElement.properties.insert("boxShadow"_L1, listDropShadow);
        }
        containerElement.properties.insert("decoration"_L1, QVariant::fromValue(decorationElement));

        *element = containerElement;
    }

    return true;
}

bool QPsdExporterFlutterPlugin::outputImage(const QModelIndex &imageIndex, Element *element) const
{
    const auto *image = dynamic_cast<const QPsdImageLayerItem *>(model()->layerItem(imageIndex));

    QString name = saveLayerImage(image);

    // Color overlay (SOFI) effects are baked into the exported PNG, like the
    // Slint exporter does. Effects are applied in order, first one first.
    for (const auto &effect : image->effects()) {
        if (!effect.canConvert<QPsdSofiEffect>())
            continue;
        const auto sofi = effect.value<QPsdSofiEffect>();
        if (sofi.blendMode() != QPsdBlend::Mode::Normal) {
            qWarning() << sofi.blendMode() << "not supported blend mode for Flutter color overlay";
            continue;
        }
        const QString path = dir.absoluteFilePath("assets/images/"_L1 + name);
        QImage img(path);
        if (img.isNull())
            continue;
        img = img.convertToFormat(QImage::Format_ARGB32);
        const QColor overlay(sofi.nativeColor());
        const qreal opacity = sofi.opacity();
        for (int y = 0; y < img.height(); ++y) {
            auto *line = reinterpret_cast<QRgb *>(img.scanLine(y));
            for (int x = 0; x < img.width(); ++x) {
                const int a = qAlpha(line[x]);
                if (a == 0)
                    continue;
                line[x] = qRgba(qRound(qRed(line[x]) * (1.0 - opacity) + overlay.red() * opacity),
                                qRound(qGreen(line[x]) * (1.0 - opacity) + overlay.green() * opacity),
                                qRound(qBlue(line[x]) * (1.0 - opacity) + overlay.blue() * opacity),
                                a);
            }
        }
        img.save(path);
    }

    element->type = "Image.asset";
    element->noNamedParam = u"\"%1\""_s.arg(imagePath(name));
    outputRectProp(image->rect(), element);
    element->properties.insert("fit", "BoxFit.contain");

    const auto *border = image->border();
    if (border && border->isEnable()) {
        // Draw the stroke as a sibling of the image so it doesn't shrink the
        // image: Outer extends outward, Center straddles the edge, Inner
        // stays inside.
        const qreal bw = border->size() * unitScale;
        qreal out = 0;
        switch (border->position()) {
        case QPsdBorder::Outer: out = bw; break;
        case QPsdBorder::Center: out = bw / 2.0; break;
        case QPsdBorder::Inner: break;
        }
        Element decorationElement;
        decorationElement.type = "BoxDecoration";
        Element borderElement;
        borderElement.type = "Border.all";
        borderElement.properties.insert("width", bw);
        borderElement.properties.insert("color", colorValue(border->color()));
        decorationElement.properties.insert("border", QVariant::fromValue(borderElement));
        Element containerElement;
        containerElement.type = "Container";
        containerElement.properties.insert("decoration", QVariant::fromValue(decorationElement));
        Element borderPositioned;
        borderPositioned.type = "Positioned";
        for (const char *edge : {"left", "top", "right", "bottom"})
            borderPositioned.properties.insert(QString::fromLatin1(edge), -out);
        borderPositioned.properties.insert("child", QVariant::fromValue(containerElement));

        Element imagePositioned;
        imagePositioned.type = "Positioned.fill";
        imagePositioned.properties.insert("child", QVariant::fromValue(*element));

        Element stackElement;
        stackElement.type = "Stack";
        stackElement.properties.insert("clipBehavior", "Clip.none");
        stackElement.children.append(imagePositioned);
        stackElement.children.append(borderPositioned);
        *element = stackElement;
    }

    return true;
}

bool QPsdExporterFlutterPlugin::traverseTree(const QModelIndex &index, Element *parent, ImportData *imports, ExportData *exports, std::optional<QPsdExporterTreeItemModel::ExportHint::Type> hintOverload) const
{
    const auto *item = model()->layerItem(index);
    const auto hint = model()->layerHint(index);
    const auto id = toLowerCamelCase(hint.id);
    auto type = hint.type;
    if (hintOverload.has_value()) {
        type = *hintOverload;
    }

    // Layer is consumed by a Native Button's textSource/imageSource; the
    // button emits its content, so don't emit this layer standalone.
    if (isMergedSource(index))
        return true;

    switch (type) {
    case QPsdExporterTreeItemModel::ExportHint::Embed: {
        Element element;
        Element positionedElement;
        bool existsPositioned = false;

        switch (item->type()) {
        case QPsdAbstractLayerItem::Folder: {
            outputFolder(index, &element, imports, exports);
            break; }
        case QPsdAbstractLayerItem::Text: {
            outputText(index, &element);
            existsPositioned = outputPositionedTextBounds(index, &positionedElement);
            break; }
        case QPsdAbstractLayerItem::Shape: {
            outputShape(index, &element, imports, exports);
            existsPositioned = outputPositioned(index, &positionedElement);
            break; }
        case QPsdAbstractLayerItem::Image: {
            outputImage(index, &element);
            existsPositioned = outputPositioned(index, &positionedElement);
            break; }
        case QPsdAbstractLayerItem::Adjustment: {
            // Adjustment layers modify all layers below them: rasterize the
            // previously emitted siblings through the psd_adjustment.frag
            // fragment shader. Disabled adjustments must not render.
            if (!hint.visible || !item->isVisible())
                return true;
            const auto *adj = dynamic_cast<const QPsdAdjustmentLayerItem *>(item);
            const auto params = QtPsdGui::adjustmentShaderParams(adj);
            if (params.type < 0 || parent->children.isEmpty())
                return true;

            const auto *guiModel = model()->guiLayerTreeItemModel();
            const QModelIndex sourceIndex = model()->mapToSource(index);
            const QModelIndex clipBaseSourceIndex = guiModel->clippingMaskIndex(sourceIndex);
            const QPsdAbstractLayerItem *clipBase = clipBaseSourceIndex.isValid()
                ? guiModel->layerItem(clipBaseSourceIndex) : nullptr;

            QString paramText = u"const {'uType': %1.0"_s.arg(params.type);
            for (auto it = params.floats.cbegin(); it != params.floats.cend(); ++it)
                paramText += u", '%1': %2"_s.arg(it.key()).arg(it.value());
            paramText += u"}"_s;

            Element adjustment;
            adjustment.type = "PsdAdjustment"_L1;
            adjustment.properties.insert("params"_L1, paramText);
            if (!params.lut.isNull()) {
                const QString lutName = imageStore.save(
                    imageFileName(item->name() + "_lut"_L1, "PNG"_L1), params.lut, "PNG");
                if (!lutName.isEmpty())
                    adjustment.properties.insert("lutAsset"_L1, u"\"%1\""_s.arg(imagePath(lutName)));
            }
            const QImage weight = QtPsdGui::adjustmentWeightMask(adj, clipBase, canvasSize());
            if (!weight.isNull()) {
                const QString weightName = imageStore.save(
                    imageFileName(item->name() + "_weight"_L1, "PNG"_L1), weight, "PNG");
                if (!weightName.isEmpty())
                    adjustment.properties.insert("weightAsset"_L1, u"\"%1\""_s.arg(imagePath(weightName)));
            }

            Element stack;
            stack.type = "Stack"_L1;
            stack.children = parent->children;
            parent->children.clear();
            adjustment.properties.insert("child"_L1, QVariant::fromValue(stack));
            parent->children.append(adjustment);
            imports->insert(u"./psd_adjustment.dart"_s);
            m_needsAdjustmentWidget = true;
            return true; }
        default:
            break;
        }

        Element *pElement = &element;

        Element materialElement;
        if (!id.isEmpty() && item->type() != QPsdAbstractLayerItem::Shape
            && hint.interactive) {
            PropertyInfo prop {
                "void Function()?"_L1, "on_%1_Tap"_L1, hint.id
            };
            exports->insert(prop.name(), prop);
    
            Element inkWell;
            inkWell.type = "InkWell"_L1;
            inkWell.properties.insert("onTap"_L1, prop.name());
            inkWell.properties.insert("child"_L1, QVariant::fromValue(*pElement));
                    
            materialElement.type = "Material";
            materialElement.properties.insert("type"_L1, "MaterialType.transparency"_L1);
            materialElement.properties.insert("child"_L1, QVariant::fromValue(inkWell));
            pElement = &materialElement;
        }

        Element visibilityElement;
        if (hint.properties.contains("visible")) {
            PropertyInfo prop {
                "bool"_L1, "%1_visibility"_L1, hint.id, hint.visible ? "true"_L1 : "false"_L1
            };
            visibilityElement.type = "Visibility";
            visibilityElement.properties.insert("visible", prop.name());
            visibilityElement.properties.insert("child", QVariant::fromValue(*pElement));
            exports->insert(prop.name(), prop);
            pElement = &visibilityElement;
        } else if (!hint.visible || !item->isVisible()) {
            // Hidden in Photoshop: keep the layer but don't paint it
            visibilityElement.type = "Visibility";
            visibilityElement.properties.insert("visible", "false");
            visibilityElement.properties.insert("child", QVariant::fromValue(*pElement));
            pElement = &visibilityElement;
        }

        Element opacityElement;
        if (auto opac = displayOpacity(item)) {
            opacityElement.type = "Opacity";
            opacityElement.properties.insert("opacity", *opac);
            opacityElement.properties.insert("child", QVariant::fromValue(*pElement));
            pElement = &opacityElement;
        }

        // Photoshop blend mode via a saveLayer-based wrapper; outermost of
        // the content chain so the blend sees the real backdrop
        Element blendElement;
        {
            const QString fm = flutterBlendMode(item->record().blendMode());
            if (!fm.isEmpty()) {
                m_needsBlendWidget = true;
                imports->insert("package:flutter/rendering.dart");
                blendElement.type = "PsdBlend";
                blendElement.properties.insert("blendMode", fm);
                blendElement.properties.insert("child", QVariant::fromValue(*pElement));
                pElement = &blendElement;
            }
        }

        if (existsPositioned) {
            positionedElement.properties.insert("child"_L1, QVariant::fromValue(*pElement));
            pElement = &positionedElement;
        }

        parent->children.append(*pElement);
        break; }
    case QPsdExporterTreeItemModel::ExportHint::Native: {
        Element element;
        switch (hint.baseElement) {
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Container:
            element.type = "Container"_L1;
            break;
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button:
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted: {
            PropertyInfo prop {
                "void Function()?"_L1, "on_%1_Pressed"_L1, hint.id
            };
            exports->insert(prop.name(), prop);
            if (hint.baseElement == QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button) {
                element.type = "ElevatedButton"_L1;
            } else {
                element.type = "FilledButton"_L1;
            }
            element.properties.insert("onPressed"_L1, prop.name());

            if (indexMergeMap.contains(index)) {
                const auto &mergedLayers = indexMergeMap.values(index);
                for (const auto &mergedIndex : mergedLayers) {
                    const auto *i = model()->layerItem(mergedIndex);
                    switch (i->type()) {
                    case QPsdAbstractLayerItem::Text: {
                        Element textElem;
                        outputText(mergedIndex, &textElem);
                        element.properties.insert("child", QVariant::fromValue(textElem));
                        break; }
                    case QPsdAbstractLayerItem::Image:
                    case QPsdAbstractLayerItem::Shape: {
                        Element imageElem;
                        const QString name = saveLayerImage(i);
                        imageElem.type = "Image.asset"_L1;
                        imageElem.noNamedParam = u"\"%1\""_s.arg(imagePath(name));
                        imageElem.properties.insert("fit", "BoxFit.contain");
                        element.properties.insert("child", QVariant::fromValue(imageElem));
                        break; }
                    default:
                        qWarning() << i->type() << "is not supported";
                    }
                }
            } else {
                element.properties.insert("child", "null");
            }
            break;
        }
        }
        Element visibilityElement;
        Element *pElement = &element;

        if (hint.properties.contains("visible")) {
            PropertyInfo prop {
                "bool"_L1, "%1_visibility"_L1, hint.id, hint.visible ? "true"_L1 : "false"_L1
            };
            visibilityElement.type = "Visibility";
            visibilityElement.properties.insert("visible", prop.name());
            visibilityElement.properties.insert("child", QVariant::fromValue(element));
            exports->insert(prop.name(), prop);
            pElement = &visibilityElement;
        }

        Element positionedElement;
        if (outputPositioned(index, &positionedElement)) {
            positionedElement.properties.insert("child", QVariant::fromValue(*pElement));
            parent->children.append(positionedElement);
        } else {
            parent->children.append(*pElement);
        }
        break;
    }
    case QPsdExporterTreeItemModel::ExportHint::Component: {
        ImportData i;
        i.insert("package:flutter/material.dart");
        ExportData x;

        Element component;
        Element positionedElement;
        bool existsPositioned = false;

        switch (item->type()) {
        case QPsdAbstractLayerItem::Folder: {
            outputFolder(index, &component, &i, &x);
            break; }
        case QPsdAbstractLayerItem::Text: {
            outputText(index, &component);
            existsPositioned = outputPositionedTextBounds(index, &positionedElement);
            break; }
        case QPsdAbstractLayerItem::Shape: {
            outputShape(index, &component, &i, &x);
            existsPositioned = outputPositioned(index, &positionedElement);
            break; }
        case QPsdAbstractLayerItem::Image: {
            outputImage(index, &component);
            existsPositioned = outputPositioned(index, &positionedElement);
            break; }
        default:
            break;
        }

        Element base;
        bool isMaterial = false;
        switch (hint.baseElement) {
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Container:
            base.type = "Container";
            break;
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button: {
            PropertyInfo prop {
                "void Function()?"_L1, "on_%1_Pressed"_L1, {}
            };
            x.insert(prop.name(), prop);
            base.type = "ElevatedButton";
            base.properties.insert("onPressed", prop.name());
            break;
        }
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted: {
            PropertyInfo prop {
                "void Function()?"_L1, "on_%1_Pressed"_L1, {}
            };
            x.insert(prop.name(), prop);
            base.type = "FilledButton";
            base.properties.insert("onPressed", prop.name());
            break;
        }
        }

        base.properties.insert("child", QVariant::fromValue(component));
        Element *pBase = &base;
        Element materialElement;
        if (isMaterial) {
            materialElement.type = "Material";
            materialElement.properties.insert("child", QVariant::fromValue(base));
            pBase = &materialElement;
        }

        Element classElement;
        classElement.type = hint.componentName;
        if (existsPositioned) {
            positionedElement.properties.insert("child", QVariant::fromValue(*pBase));
            classElement.properties.insert("child", QVariant::fromValue(positionedElement));
        } else {
            classElement.properties.insert("child", QVariant::fromValue(*pBase));
        }

        saveTo(hint.componentName, &classElement, i, x);

        imports->insert(u"./%1.dart"_s.arg(toSnakeCase(hint.componentName)));

        Element element;
        element.type = hint.componentName;
        const auto keys = x.keys();
        for (const auto &key : keys) {
            const PropertyInfo &iprop = x.value(key);
            PropertyInfo prop {
                iprop.type,
                iprop.format,
                "%1_%2"_L1.arg(hint.id.isEmpty() ? hint.componentName : hint.id, iprop.objname)
            };
            exports->insert(prop.name(), prop);
            element.properties.insert(iprop.name(), prop.name());
        }

        Element visibilityElement;
        if (hint.properties.contains("visible")) {
            PropertyInfo prop {
                "bool"_L1, "%1_visibility"_L1, hint.componentName, hint.visible ? "true"_L1 : "false"_L1
            };
            visibilityElement.type = "Visibility";
            visibilityElement.properties.insert("visible", prop.name());
            visibilityElement.properties.insert("child", QVariant::fromValue(element));
            exports->insert(prop.name(), prop);
            parent->children.append(visibilityElement);
        } else {
            parent->children.append(element);
        }

        break;
    }
    case QPsdExporterTreeItemModel::ExportHint::Merged:
    case QPsdExporterTreeItemModel::ExportHint::Skip:
        return true;
    }

    return true;
}

bool QPsdExporterFlutterPlugin::exportTo(const QPsdExporterTreeItemModel *model, const QString &to, const ExportConfig &config) const
{
    if (!initializeExport(model, to, config, "assets/images"_L1)) {
        return false;
    }

    ImportData imports;
    imports.insert("package:flutter/material.dart");
    ExportData exports;

    Element sizedBox;
    sizedBox.type = "SizedBox";
    outputRectProp(QRect { QPoint { 0, 0 }, canvasSize() }, &sizedBox);

    Element container;
    container.type = "Stack";

    m_needsBlendWidget = false;
    m_needsAdjustmentWidget = false;
    for (int i = model->rowCount(QModelIndex {}) - 1; i >= 0; i--) {
        QModelIndex childIndex = model->index(i, 0, QModelIndex {});
        if (!traverseTree(childIndex, &container, &imports, &exports, std::nullopt))
            return false;
    }

    if (m_needsAdjustmentWidget) {
        QFile widgetSrc(":/flutter/psd_adjustment.dart"_L1);
        if (widgetSrc.open(QIODevice::ReadOnly)) {
            QFile widgetDst(dir.absoluteFilePath("psd_adjustment.dart"_L1));
            if (widgetDst.open(QIODevice::WriteOnly))
                widgetDst.write(widgetSrc.readAll());
        }
        dir.mkpath("shaders"_L1);
        QFile shaderSrc(":/flutter/psd_adjustment.frag"_L1);
        if (shaderSrc.open(QIODevice::ReadOnly)) {
            QFile shaderDst(dir.absoluteFilePath("shaders/psd_adjustment.frag"_L1));
            if (shaderDst.open(QIODevice::WriteOnly))
                shaderDst.write(shaderSrc.readAll());
        }
    }

    // Flattened PSD fallback: if no layers were produced, use the merged image
    if (container.children.isEmpty()) {
        const QImage merged = model->guiLayerTreeItemModel()->mergedImage();
        if (!merged.isNull()) {
            imageStore = QPsdImageStore(dir, "assets/images"_L1);
            const QString name = imageStore.save("merged.png"_L1, merged, "PNG");
            Element img;
            img.type = "Image.asset";
            img.noNamedParam = u"\"%1\""_s.arg(imagePath(name));
            outputRectProp(QRect { QPoint { 0, 0 }, canvasSize() }, &img);
            img.properties.insert("fit", "BoxFit.contain");
            container.children.append(img);
        }
    }

    sizedBox.properties.insert("child", QVariant::fromValue(container));

    Element window;
    window.type = "MainWindow";
    window.properties.insert("child", QVariant::fromValue(sizedBox));

    return saveTo("MainWindow", &window, imports, exports);
}

QT_END_NAMESPACE

#include "flutter.moc"
