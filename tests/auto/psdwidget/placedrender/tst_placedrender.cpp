// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include <QtTest/QtTest>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdWidget/QPsdView>
#include <QtPsdWidget/QPsdWidgetTreeItemModel>

using namespace Qt::Literals::StringLiterals;

// Placed, linked, smart-filtered, warped and gradient-overlay ag-psd files
// must not render blank in QPsdView: the render has to show what Photoshop
// stored.
//
// The reference is the merged Image Data where it is a real composite. Most of
// these files were saved with a single-colour placeholder composite (the
// extracted smart-object documents "Layer 1.psd" have a black one, the
// smart-filter files a white one), so for them the reference is the layer
// pixels Photoshop stored, which already contain the smart filter or warp
// result. The test checks that the placeholder premise still holds, so a
// composite that starts decoding to real content is noticed.
class tst_PlacedRender : public QObject
{
    Q_OBJECT
public:
    enum Reference { ImageData, StoredLayers };
    Q_ENUM(Reference)

private slots:
    void initTestCase();
    void render_data();
    void render();

private:
    QString m_agPsd;
};

static QImage renderPsdView(const QPsdParser &parser)
{
    QPsdWidgetTreeItemModel model;
    model.fromParser(parser);
    const QSize canvasSize = model.size();
    if (canvasSize.isEmpty())
        return QImage();

    QPsdView view;
    view.setAttribute(Qt::WA_TranslucentBackground);
    view.resize(canvasSize.grownBy({1, 1, 1, 1}));
    view.viewport()->resize(canvasSize);
    view.setModel(&model);

    QImage rendered(canvasSize, QImage::Format_ARGB32);
    rendered.fill(Qt::transparent);
    QPainter painter(&rendered);
    view.render(&painter);
    painter.end();
    return rendered;
}

static bool isSingleColour(const QImage &image)
{
    const QImage img = image.convertToFormat(QImage::Format_ARGB32);
    const QRgb first = img.pixel(0, 0);
    for (int y = 0; y < img.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            if (line[x] != first)
                return false;
        }
    }
    return true;
}

// Composite of the stored layer pixels, bottom to top. Only valid for the
// simple layer stacks used here, which the caller verifies first: visible,
// normal blend, no clipping, no user mask.
static QImage storedLayers(const QPsdParser &parser, QString *unsupported)
{
    const auto header = parser.fileHeader();
    QImage out(header.width(), header.height(), QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);
    QPainter painter(&out);
    const auto records = parser.layerAndMaskInformation().layerInfo().records();
    for (const auto &record : records) {
        if (record.rect().isEmpty())
            continue; // group markers
        if (record.isVisible()) // QPsdLayerRecord::isVisible() returns the "hidden" flag
            *unsupported += u"hidden layer %1; "_s.arg(QString::fromUtf8(record.name()));
        if (record.blendMode() != QPsdBlend::Normal)
            *unsupported += u"non-normal blend in %1; "_s.arg(QString::fromUtf8(record.name()));
        if (record.clipping() != QPsdLayerRecord::Base)
            *unsupported += u"clipped layer %1; "_s.arg(QString::fromUtf8(record.name()));
        if (!record.layerMaskAdjustmentLayerData().rect().isEmpty())
            *unsupported += u"masked layer %1; "_s.arg(QString::fromUtf8(record.name()));
        painter.setOpacity(record.opacity() / 255.0);
        painter.drawImage(record.rect().topLeft(),
                          QtPsdGui::imageDataToImage(record.imageData(), header, parser.colorModeData()));
    }
    painter.end();
    return out.convertToFormat(QImage::Format_ARGB32);
}

static QRgb overWhite(QRgb p)
{
    const int a = qAlpha(p);
    auto c = [a](int v) { return (v * a + 255 * (255 - a)) / 255; };
    return qRgb(c(qRed(p)), c(qGreen(p)), c(qBlue(p)));
}

void tst_PlacedRender::initTestCase()
{
    m_agPsd = QFINDTESTDATA("../../3rdparty/ag-psd/test/");
    if (m_agPsd.isEmpty())
        QSKIP("ag-psd submodule not checked out");
}

void tst_PlacedRender::render_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<Reference>("reference");

    QTest::newRow("read/mesh-transform/Layer 1.psd") << u"read/mesh-transform/Layer 1.psd"_s << StoredLayers;
    QTest::newRow("read/placed-transform/Layer 1.psd") << u"read/placed-transform/Layer 1.psd"_s << StoredLayers;
    QTest::newRow("read/linked-layers/src.psd") << u"read/linked-layers/src.psd"_s << StoredLayers;
    QTest::newRow("read/smart-filter/src.psd") << u"read/smart-filter/src.psd"_s << StoredLayers;
    QTest::newRow("read-write/smart-filters/src.psd") << u"read-write/smart-filters/src.psd"_s << StoredLayers;
    QTest::newRow("read-write/smart-filters/expected.psd") << u"read-write/smart-filters/expected.psd"_s << StoredLayers;
    QTest::newRow("read/gradient-overlay/src.psd") << u"read/gradient-overlay/src.psd"_s << ImageData;
}

void tst_PlacedRender::render()
{
    QFETCH(QString, file);
    QFETCH(Reference, reference);

    const QString path = QDir(m_agPsd).filePath(file);
    QVERIFY2(QFileInfo::exists(path), qPrintable(path));

    QPsdParser parser;
    parser.load(path);
    const auto header = parser.fileHeader();
    const QSize canvas(header.width(), header.height());
    QVERIFY(!canvas.isEmpty());

    const QImage composite = QtPsdGui::imageDataToImage(parser.imageData(), header,
                                                        parser.colorModeData(), parser.iccProfile());
    QCOMPARE(composite.size(), canvas);

    QImage expected;
    if (reference == ImageData) {
        QVERIFY2(!isSingleColour(composite), "Image Data is expected to be a real composite");
        expected = composite.convertToFormat(QImage::Format_ARGB32);
    } else {
        QVERIFY2(isSingleColour(composite),
                 "Image Data is no longer a single-colour placeholder; compare against it instead");
        QString unsupported;
        expected = storedLayers(parser, &unsupported);
        QVERIFY2(unsupported.isEmpty(), qPrintable(unsupported));
    }

    const QImage rendered = renderPsdView(parser);
    QCOMPARE(rendered.size(), canvas);

    // Sample on a grid of at most ~512 x 512 points so the 3508 x 4960
    // gradient-overlay canvas stays cheap.
    const int step = qMax(1, qMax(canvas.width(), canvas.height()) / 512);
    constexpr int tolerance = 24; // per channel, out of 255
    qint64 samples = 0;
    qint64 visible = 0;
    qint64 mismatched = 0;
    for (int y = step / 2; y < canvas.height(); y += step) {
        const QRgb *r = reinterpret_cast<const QRgb *>(rendered.constScanLine(y));
        const QRgb *e = reinterpret_cast<const QRgb *>(expected.constScanLine(y));
        for (int x = step / 2; x < canvas.width(); x += step) {
            ++samples;
            if (qAlpha(r[x]) > 16)
                ++visible;
            const QRgb rw = overWhite(r[x]);
            const QRgb ew = overWhite(e[x]);
            int diff = qMax(qAbs(qRed(rw) - qRed(ew)),
                            qMax(qAbs(qGreen(rw) - qGreen(ew)), qAbs(qBlue(rw) - qBlue(ew))));
            // Image Data has no alpha (flattened); stored layers do, so a
            // transparent render of an opaque white layer must fail too.
            if (reference == StoredLayers)
                diff = qMax(diff, qAbs(qAlpha(r[x]) - qAlpha(e[x])));
            if (diff > tolerance)
                ++mismatched;
        }
    }

    const double mismatchPercent = 100.0 * mismatched / samples;
    qInfo().noquote() << file << "samples" << samples << "visible" << visible
                      << "mismatched" << mismatched << u"(%1%)"_s.arg(mismatchPercent, 0, 'f', 2);
    QVERIFY2(visible > 0, "QPsdView rendered nothing");
    QVERIFY2(mismatchPercent <= 2.0,
             qPrintable(u"%1% of sampled pixels differ by more than %2"_s
                            .arg(mismatchPercent, 0, 'f', 2).arg(tolerance)));
}

QTEST_MAIN(tst_PlacedRender)
#include "tst_placedrender.moc"
