// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Compares every layer image decoded through QtPsdGui::imageDataToImage with
// the layer-N.png files that ag-psd ships next to its read/<case>/src.psd.
//
// The PNGs are numbered by position among the non-group layers in file order.

#include <QtCore/QDir>
#include <QtCore/qendian.h>
#include <QtGui/QImage>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdLayerRecord>
#include <QtPsdCore/QPsdSectionDividerSetting>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtTest/QtTest>

using namespace Qt::Literals::StringLiterals;

class tst_AgPsdLayerImages : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void layerImage_data();
    void layerImage();

private:
    QString compare(const QString &psd, int index) const;

    QString m_root;
    QString m_cachedPsd;
    QPsdParser m_parser;
    QList<QPsdLayerRecord> m_leaves;
};

// Rows that mismatch today: row name -> suspected cause.
static const QHash<QString, QString> &knownFailures()
{
    static const QHash<QString, QString> h = {

        {u"16bits/layer-0"_s, u"16-bit document: layers live in Lr16 additional info, parser yields no layer records"_s},
        {u"32bits/layer-0"_s, u"32-bit document: layers live in Lr32 additional info, parser yields no layer records"_s},
        {u"32bits/layer-1"_s, u"32-bit document: layers live in Lr32 additional info, parser yields no layer records"_s},
        {u"animation-effects/layer-1"_s, u"layer opacity (0.53) appears baked into the decoded alpha; expected PNG ignores opacity"_s},
        {u"fill-opacity/layer-0"_s, u"layer opacity (60%) appears baked into the decoded alpha; expected PNG is opaque"_s},
        {u"fill-opacity/layer-1"_s, u"layer opacity (40%) appears baked into the decoded alpha; expected PNG is opaque"_s},
        {u"grayscale-alpha/layer-0"_s, u"grayscale+alpha layer: alpha channel not applied (alpha 255 vs 251, gray differs)"_s},
        {u"text-bug/layer-1"_s, u"vector shape layer with opacity 0.65: decoded alpha is scaled by opacity, expected PNG is not"_s},
    };
    return h;
}

// Photoshop writes the section divider as "lsct" or "lsdk". Depending on the
// parser the value is a QPsdSectionDividerSetting or the raw block.
static int sectionDividerType(const QPsdLayerRecord &r)
{
    const auto info = r.additionalLayerInformation();
    for (const char *key : {"lsdk", "lsct"}) {
        const auto v = info.value(key);
        if (!v.isValid())
            continue;
        if (v.canConvert<QPsdSectionDividerSetting>())
            return v.value<QPsdSectionDividerSetting>().type();
        const QByteArray ba = v.toByteArray();
        if (ba.size() >= 4)
            return qFromBigEndian<quint32>(ba.constData());
    }
    return 0;
}

void tst_AgPsdLayerImages::initTestCase()
{
    m_root = QFINDTESTDATA("../../3rdparty/ag-psd/test/read");
    if (m_root.isEmpty())
        QSKIP("ag-psd submodule not checked out");
}

void tst_AgPsdLayerImages::layerImage_data()
{
    QTest::addColumn<QString>("psd");
    QTest::addColumn<int>("index");
    if (m_root.isEmpty())
        return;
    const auto cases = QDir(m_root).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const auto &c : cases) {
        const QDir dir(m_root + u'/' + c);
        if (!dir.exists(u"src.psd"_s))
            continue;
        const auto pngs = dir.entryList({u"layer-*.png"_s}, QDir::Files, QDir::Name);
        for (const auto &png : pngs) {
            const QString base = png.chopped(4);
            const QString num = base.mid(6);
            bool ok = false;
            const int index = num.toInt(&ok);
            if (!ok)
                continue; // layer-N-mask.png and similar
            QTest::newRow(qPrintable(c + u'/' + base)) << dir.filePath(u"src.psd"_s) << index;
        }
    }
}

void tst_AgPsdLayerImages::layerImage()
{
    QFETCH(QString, psd);
    QFETCH(int, index);

    if (m_cachedPsd != psd) {
        m_cachedPsd = psd;
        m_leaves.clear();
        m_parser = QPsdParser();
        m_parser.load(psd);
        const auto records = m_parser.layerAndMaskInformation().layerInfo().records();
        // The PNGs are numbered in file order over all non-group layers.
        for (const auto &r : records) {
            if (sectionDividerType(r) == QPsdSectionDividerSetting::AnyOtherTypeOfLayer)
                m_leaves.append(r);
        }
    }

    const QString error = compare(psd, index);
    const QString key = QString::fromUtf8(QTest::currentDataTag());
    const auto it = knownFailures().constFind(key);
    if (it != knownFailures().constEnd())
        QEXPECT_FAIL("", qPrintable(it.value()), Abort);
    QVERIFY2(error.isEmpty(), qPrintable(error));
}

// Returns an empty string when the decoded layer matches ag-psd's PNG.
QString tst_AgPsdLayerImages::compare(const QString &psd, int index) const
{
    if (index < 0 || index >= m_leaves.size())
        return u"layer index out of range (parser found %1 layers)"_s.arg(m_leaves.size());
    const auto &layer = m_leaves.at(index);

    QImage expected(QFileInfo(psd).dir().filePath(u"layer-%1.png"_s.arg(index)));
    if (expected.isNull())
        return u"cannot load expected PNG"_s;
    expected = expected.convertToFormat(QImage::Format_ARGB32_Premultiplied);

    const auto imageData = layer.imageData();
    if (imageData.width() <= 0 || imageData.height() <= 0)
        return u"layer has no decoded image data"_s;
    QImage actual = QtPsdGui::imageDataToImage(imageData, m_parser.fileHeader(), m_parser.colorModeData());
    if (actual.isNull())
        return u"imageDataToImage returned a null image"_s;
    if (actual.size() != expected.size())
        return u"size %1x%2 != expected %3x%4"_s.arg(actual.width()).arg(actual.height())
            .arg(expected.width()).arg(expected.height());
    // ag-psd's PNGs come from a premultiplied canvas, so low-alpha colour is
    // quantised away. Compare premultiplied values.
    actual = actual.convertToFormat(QImage::Format_ARGB32_Premultiplied);

    constexpr int tolerance = 3;
    int bad = 0, maxDiff = 0;
    for (int y = 0; y < actual.height(); ++y) {
        const auto *a = reinterpret_cast<const QRgb *>(actual.constScanLine(y));
        const auto *e = reinterpret_cast<const QRgb *>(expected.constScanLine(y));
        for (int x = 0; x < actual.width(); ++x) {
            int d = qAbs(qAlpha(a[x]) - qAlpha(e[x]));
            d = qMax(d, qAbs(qRed(a[x]) - qRed(e[x])));
            d = qMax(d, qAbs(qGreen(a[x]) - qGreen(e[x])));
            d = qMax(d, qAbs(qBlue(a[x]) - qBlue(e[x])));
            if (d > tolerance)
                ++bad;
            maxDiff = qMax(maxDiff, d);
        }
    }
    if (bad)
        return u"%1 pixels differ by more than %2 (max %3)"_s.arg(bad).arg(tolerance).arg(maxDiff);
    return {};
}

QTEST_MAIN(tst_AgPsdLayerImages)
#include "tst_agpsdlayerimages.moc"
