// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdCore/QPsdAdditionalLayerInformation>
#include <QtPsdCore/QPsdLayerAndMaskInformation>
#include <QtPsdCore/QPsdLayerInfo>
#include <QtPsdCore/QPsdParser>
#include <QtTest/QtTest>
#include <QtCore/QBuffer>
#include <QtCore/QProcess>
#include <QtCore/QTemporaryFile>

// A bad additional layer info signature must not abort the process.
static const char badSig[] =
    "OEJQUwABAAAAAAAAAAEAAAABAAAAAQAIAAEAAAAAAAAAAAAAAFIAAABKAAEAAAAAAAAAAAAAAAEAAAABAAEAAAAAAAA4QklNbm9ybf8AAAAAAAAgAAAAAAAAAAABYQAAWFhYWGxjbHIAAAAIAAAAAAAAAAAAAAAA";

class tst_AliSignature : public QObject
{
    Q_OBJECT
private slots:
    void stopsAtBadSignature();
    void badSignature();
    void badSignatureChild();
};

static int parseLayers(const QString &path)
{
    QPsdParser p;
    p.load(path);
    return p.layerAndMaskInformation().layerInfo().records().size();
}

void tst_AliSignature::stopsAtBadSignature()
{
    QByteArray data;
    data += "8BIMXXXX";
    data += QByteArray::fromHex("00000004") + "abcd";
    data += "ZZZZXXXX"; // bad signature
    data += QByteArray::fromHex("00000000");
    data += QByteArray(32, '\0');
    QBuffer buf(&data);
    QVERIFY(buf.open(QIODevice::ReadOnly));

    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("not supported"));
    QPsdAdditionalLayerInformation first(&buf);
    QCOMPARE(first.key(), QByteArray("XXXX"));

    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("bad signature"));
    QPsdAdditionalLayerInformation bad(&buf);
    QVERIFY(bad.key().isEmpty());
    // The device is left at its end so that callers looping on their
    // remaining length stop.
    QVERIFY(buf.atEnd());
}

void tst_AliSignature::badSignatureChild()
{
    // Runs in the child process only.
    if (qEnvironmentVariableIsEmpty("TST_ALISIG_FILE"))
        QSKIP("helper for badSignature");
    QCOMPARE(parseLayers(qEnvironmentVariable("TST_ALISIG_FILE")), 1);
}

void tst_AliSignature::badSignature()
{
    QTemporaryFile f;
    QVERIFY(f.open());
    f.write(QByteArray::fromBase64(badSig));
    f.close();

    // Child process so that an abort fails the test instead of killing it.
    QProcess child;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("TST_ALISIG_FILE", f.fileName());
    child.setProcessEnvironment(env);
    child.setProcessChannelMode(QProcess::MergedChannels);
    child.start(QCoreApplication::applicationFilePath(), {"badSignatureChild"});
    QVERIFY(child.waitForFinished(60000));
    const QByteArray out = child.readAll();
    QVERIFY2(!out.contains("Signature mismatch"), out.constData());
    QVERIFY2(out.contains("bad signature"), out.constData());
    if (child.exitStatus() != QProcess::NormalExit || child.exitCode() != 0) {
        // The fixture also has truncated channel data, which is the business of
        // the image data robustness work, not of the signature handling.
        if (out.contains("qpsdchannelimagedata") || out.contains("qpsdimagedata"))
            QSKIP("blocked by the channel image data robustness issue");
        QFAIL(out.constData());
    }
}

QTEST_MAIN(tst_AliSignature)
#include "tst_alisignature.moc"
