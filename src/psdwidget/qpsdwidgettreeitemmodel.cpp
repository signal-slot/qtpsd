#include "qpsdwidgettreeitemmodel.h"

#include <QtCore/QtEndian>
#include <QtPsdCore/QPsdImageResourceBlock>
#include <QtPsdCore/QPsdParser>

class QPsdWidgetTreeItemModel::Private
{
public:
    Private(const ::QPsdWidgetTreeItemModel *model);
    ~Private();

    bool isValidIndex(const QModelIndex &index) const;

    bool isVisible(const QModelIndex &index);
    void setVisible(const QModelIndex &index, bool visible);

    const ::QPsdWidgetTreeItemModel *q;
    QMap<QString, bool> visibleMap;
    qreal globalLightAngle = 120.0;
    qreal globalLightAltitude = 30.0;
};

QPsdWidgetTreeItemModel::Private::Private(const ::QPsdWidgetTreeItemModel *model) : q(model)
{
}

QPsdWidgetTreeItemModel::Private::~Private()
{
}

bool QPsdWidgetTreeItemModel::Private::isValidIndex(const QModelIndex &index) const
{
    return index.isValid() && index.model() == q;
}

bool QPsdWidgetTreeItemModel::Private::isVisible(const QModelIndex &index)
{
    if (!isValidIndex(index)) {
        return false;
    }

    const auto *item = q->layerItem(index);
    if (item == nullptr) {
        return false;
    }
    QString idstr = QString::number(item->id());

    if (!visibleMap.contains(idstr)) {
        visibleMap.insert(idstr, item->isVisible());
    }

    return visibleMap.value(idstr);
}

void QPsdWidgetTreeItemModel::Private::setVisible(const QModelIndex &index, bool visible)
{
    if (!isValidIndex(index)) {
        return;
    }

    const auto *item = q->layerItem(index);
    if (item == nullptr) {
        return;
    }
    QString idstr = QString::number(item->id());

    visibleMap.insert(idstr, visible);
}

QPsdWidgetTreeItemModel::QPsdWidgetTreeItemModel(QObject *parent)
    : QPsdGuiLayerTreeItemModel(parent), d(new Private(this))
{
}

QPsdWidgetTreeItemModel::~QPsdWidgetTreeItemModel()
{
}

void QPsdWidgetTreeItemModel::fromParser(const QPsdParser &parser)
{
    d->globalLightAngle = 120.0;
    d->globalLightAltitude = 30.0;
    for (const auto &block : parser.imageResources().imageResourceBlocks()) {
        const QByteArray data = block.data();
        if (data.size() < 4)
            continue;
        const qint32 value = qFromBigEndian<qint32>(data.constData());
        if (block.id() == 1037) // Global Angle
            d->globalLightAngle = value;
        else if (block.id() == 1049) // Global Altitude
            d->globalLightAltitude = value;
    }
    QPsdGuiLayerTreeItemModel::fromParser(parser);
}

qreal QPsdWidgetTreeItemModel::globalLightAngle() const
{
    return d->globalLightAngle;
}

qreal QPsdWidgetTreeItemModel::globalLightAltitude() const
{
    return d->globalLightAltitude;
}

QHash<int, QByteArray> QPsdWidgetTreeItemModel::roleNames() const
{
    auto roles = QPsdGuiLayerTreeItemModel::roleNames();
    roles.insert(Roles::VisibleRole, QByteArrayLiteral("Visible"));

    return roles;
}

QVariant QPsdWidgetTreeItemModel::data(const QModelIndex &index, int role) const
{
    if (!d->isValidIndex(index))
        return QVariant();

    switch (role) {
    case Roles::VisibleRole:
        return isVisible(index);
    default:
        return QPsdGuiLayerTreeItemModel::data(index, role);
    }

    return {};
}

bool QPsdWidgetTreeItemModel::isVisible(const QModelIndex &index) const
{
    return d->isVisible(index);
}

void QPsdWidgetTreeItemModel::setVisible(const QModelIndex &index, bool visible)
{
    return d->setVisible(index, visible);
}
