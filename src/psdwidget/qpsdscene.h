// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef QPSDSCENE_H
#define QPSDSCENE_H

#include <QtPsdWidget/qpsdwidgetglobal.h>

#include <QtCore/QModelIndex>
#include <QtGui/QColor>
#include <QtGui/QImage>
#include <QtWidgets/QGraphicsScene>

QT_BEGIN_NAMESPACE

class QPsdWidgetTreeItemModel;

class Q_PSDWIDGET_EXPORT QPsdScene : public QGraphicsScene
{
    Q_OBJECT

public:
    QPsdScene(QObject *parent = nullptr);
    virtual ~QPsdScene();

    QPsdWidgetTreeItemModel *model() const;
    QImage patternImage(const QString &patternId) const;
    bool showChecker() const;
    QColor canvasColor() const;
    // True when the scene contains items that read back the composited
    // result (adjustment layers, document alpha mask) and therefore must be
    // rendered onto a QImage paint device
    bool needsImageBackbuffer() const;
    // True (the default) when the scene may show the Photoshop-merged
    // composite ("Image Data") in place of, or on top of, its layers: for
    // CMYK documents, for documents without layer records, as the document
    // alpha mask, and over grain adjustment layers. Turning it off renders
    // the layers only; similarity measurements use that to score what the
    // layers alone produce, since the composite is the reference itself.
    bool compositeFallbackEnabled() const;
    void setCompositeFallbackEnabled(bool enabled);

protected:
    void drawBackground(QPainter *painter, const QRectF &rect) override;
    void drawForeground(QPainter *painter, const QRectF &rect) override;

public slots:
    void setModel(QPsdWidgetTreeItemModel *model);
    void setItemVisible(quint32 id, bool visible);
    void selectItem(const QModelIndex &index);
    void reset();
    void setShowChecker(bool showChecker);
    void setCanvasColor(const QColor &color);

signals:
    void itemSelected(const QModelIndex &index);
    void itemsSelected(const QModelIndexList &indexes);
    void modelChanged(QPsdWidgetTreeItemModel *model);
    void showCheckerChanged(bool show);

private:
    class Private;
    QScopedPointer<Private> d;
};

QT_END_NAMESPACE

#endif // QPSDSCENE_H
