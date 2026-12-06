// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

// Crash-only smoke test: every layer of every ag-psd read/<case>/src.psd must
// decode through QtPsdGui::imageDataToImage without crashing. The third-party
// layer PNGs are not read and no pixel values are compared.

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
    QString m_root;
    QString m_cachedPsd;
    QPsdParser m_parser;
    QList<QPsdLayerRecord> m_leaves;
};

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
    if (m_root.isEmpty())
        return;
    const auto cases = QDir(m_root).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const auto &c : cases) {
        const QDir dir(m_root + u'/' + c);
        if (!dir.exists(u"src.psd"_s))
            continue;
        QTest::newRow(qPrintable(c)) << dir.filePath(u"src.psd"_s);
    }
}

void tst_AgPsdLayerImages::layerImage()
{
    QFETCH(QString, psd);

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

    // Smoke check: decoding any layer must not crash or assert.
    for (const auto &layer : std::as_const(m_leaves)) {
        const auto imageData = layer.imageData();
        if (imageData.width() <= 0 || imageData.height() <= 0)
            continue;
        (void)QtPsdGui::imageDataToImage(imageData, m_parser.fileHeader(), m_parser.colorModeData());
    }
    QVERIFY(true);
}

QTEST_MAIN(tst_AgPsdLayerImages)
#include "tst_agpsdlayerimages.moc"
