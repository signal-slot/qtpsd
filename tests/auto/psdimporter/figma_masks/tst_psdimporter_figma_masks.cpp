#include "figmasynthetic.h"
#include <QtPsdGui/QPsdShapeLayerItem>
#include <QtTest/QtTest>
using namespace Qt::StringLiterals;
class T : public QObject { Q_OBJECT
private slots:
    void dump() {
        QTemporaryDir images; FigmaSynthetic::writeImages(images.path());
        QPsdExporterTreeItemModel m;
        auto jp=QFINDTESTDATA("../../shared/figma_synthetic/masks.json"); qDebug()<<jp; QVERIFY(FigmaSynthetic::importDocument(&m, jp, images.path()));
        std::function<void(const QModelIndex&,int)> w=[&](const QModelIndex&p,int d){
            for(int i=0;i<m.rowCount(p);++i){auto ix=m.index(i,0,p);auto*it=m.layerItem(ix);
                auto vm=it->vectorMask(); auto pi=it->type()==QPsdAbstractLayerItem::Shape?static_cast<const QPsdShapeLayerItem*>(it)->pathInfo():QPsdAbstractLayerItem::PathInfo();
                qDebug().noquote()<<QString(d*2,' ')<<it->name()<<it->type()<<it->rect()<<"vm"<<vm.type<<vm.rect<<vm.radius<<vm.path.elementCount()<<"pi"<<pi.type<<pi.radius<<"vis"<<it->isVisible();
                w(ix,d+1);} };
        w({},0);
    }
};
QTEST_MAIN(T)
#include "tst_psdimporter_figma_masks.moc"
