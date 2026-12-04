#include <QtPsdCore/qpsdadditionallayerinformationplugin.h>

QT_BEGIN_NAMESPACE

class QPsdAdditionalLayerInformationTmplPlugin : public QPsdAdditionalLayerInformationPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QPsdAdditionalLayerInformationFactoryInterface" FILE "tmpl.json")
public:
    QVariant parse(QIODevice *source , quint32 length) const override {
        // The block content is not interpreted; the caller skips it.
        Q_UNUSED(source)
        Q_UNUSED(length)
        return QVariant();
    }
};

QT_END_NAMESPACE

#include "tmpl.moc"
