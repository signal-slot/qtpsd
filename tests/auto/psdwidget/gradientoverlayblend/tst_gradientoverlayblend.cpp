// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtWidgets/QApplication>
#include <QtPsdCore/QPsdParser>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

using namespace Qt::Literals::StringLiterals;

class tst_GradientOverlayBlend : public QObject
{
    Q_OBJECT
private slots:
    void normalIsDefault();
    void multiplyDarkens();
    void screenLightens();
};

static QString effectsPsd()
{
    return QFINDTESTDATA("../../3rdparty/ag-psd/test/read/effects/src.psd");
}

static QString plainName(const QString &raw)
{
    QString out;
    for (const QChar c : raw)
        if (c.unicode() >= 0x20)
            out += c;
    return out;
}

static const QPsdAbstractLayerItem *findLayer(const QAbstractItemModel *model, const QModelIndex &parent, const QString &name)
{
    const auto *guiModel = qobject_cast<const QPsdGuiLayerTreeItemModel *>(model);
    for (int i = 0; i < model->rowCount(parent); ++i) {
        const auto idx = model->index(i, 0, parent);
        if (const auto *item = guiModel->layerItem(idx); item && plainName(item->name()) == name)
            return item;
        if (const auto *found = findLayer(model, idx, name))
            return found;
    }
    return nullptr;
}

// Writes a copy of effects/src.psd whose gradient overlays use `mode`
// (a four character BlnM key such as "Mltp"); "" keeps the file as is.
static QString patchedCopy(const QTemporaryDir &dir, const QByteArray &mode)
{
    QFile in(effectsPsd());
    if (!in.open(QIODevice::ReadOnly))
        return {};
    QByteArray data = in.readAll();
    if (!mode.isEmpty()) {
        qsizetype pos = 0;
        while ((pos = data.indexOf("GrFl", pos)) >= 0) {
            const qsizetype md = data.indexOf("Md  ", pos);
            if (md < 0 || md - pos > 64)
                break;
            const qsizetype v = data.indexOf("Nrml", md);
            if (v >= 0 && v - md < 24)
                data.replace(v, 4, mode);
            pos = md;
        }
    }
    const QString path = dir.filePath(u"effects.psd"_s);
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly))
        return {};
    out.write(data);
    return path;
}

// Applies the "other2" gradient overlay (opacity 0.9) to a mid-gray opaque
// image and returns the centre pixel.
static QRgb overlayCenter(const QByteArray &mode, QPsdBlend::Mode *reported = nullptr)
{
    QTemporaryDir dir;
    const QString path = patchedCopy(dir, mode);
    if (path.isEmpty())
        return 0;
    QPsdParser parser;
    parser.load(path);
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    const auto *item = findLayer(&model, QModelIndex(), u"other2"_s);
    if (!item || !item->hasGradientOverlay())
        return 0;
    if (reported)
        *reported = item->gradientOverlayBlendMode();
    QImage gray(item->rect().size(), QImage::Format_ARGB32_Premultiplied);
    gray.fill(qRgb(128, 128, 128));
    const QImage out = item->applyGradient(gray);
    return out.pixel(out.width() / 2, out.height() / 2);
}

void tst_GradientOverlayBlend::normalIsDefault()
{
    QPsdBlend::Mode mode = QPsdBlend::Invalid;
    QVERIFY(overlayCenter({}, &mode) != 0);
    QCOMPARE(mode, QPsdBlend::Normal);
}

// Multiply never brightens the backdrop; Normal replaces it with the gradient.
void tst_GradientOverlayBlend::multiplyDarkens()
{
    QPsdBlend::Mode mode = QPsdBlend::Invalid;
    const QRgb normal = overlayCenter({});
    const QRgb multiply = overlayCenter("Mltp", &mode);
    QVERIFY(normal != 0 && multiply != 0);
    QCOMPARE(mode, QPsdBlend::Multiply);
    QVERIFY2(qRed(multiply) <= 129 && qGreen(multiply) <= 129 && qBlue(multiply) <= 129,
             qPrintable(u"multiply result %1"_s.arg(multiply, 0, 16)));
    QVERIFY2(multiply != normal, "multiply overlay rendered like normal");
}

// Screen never darkens the backdrop.
void tst_GradientOverlayBlend::screenLightens()
{
    QPsdBlend::Mode mode = QPsdBlend::Invalid;
    const QRgb screen = overlayCenter("Scrn", &mode);
    QVERIFY(screen != 0);
    QCOMPARE(mode, QPsdBlend::Screen);
    QVERIFY2(qRed(screen) >= 127 && qGreen(screen) >= 127 && qBlue(screen) >= 127,
             qPrintable(u"screen result %1"_s.arg(screen, 0, 16)));
}

QTEST_MAIN(tst_GradientOverlayBlend)
#include "tst_gradientoverlayblend.moc"
