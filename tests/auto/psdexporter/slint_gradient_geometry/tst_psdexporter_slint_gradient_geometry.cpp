// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include "figmasynthetic.h"
#include "slintcapture.h"

using namespace Qt::StringLiterals;

// Where the Slint export places the gradient of a fill layer. The scored file
// is psd-zoo's radial fill at 50% scale, offset by (20%, -15%) on 200x200.
// Its conic and linear variants are copies with the gradient type changed;
// they have no Photoshop render, so only the written geometry is checked.
// A Figma radial fill lies in the transform of its brush and keeps the short
// form.
class tst_SlintGradientGeometry : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void geometry_data();
    void geometry();
    void figmaTransformedRadial();
    void score();

private:
    QString m_zoo;
    QTemporaryDir m_out;
};

static const auto scaleOffset = "fill/gradient_interp_perceptual_scale_offset.psd"_L1;

void tst_SlintGradientGeometry::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/"_L1 + scaleOffset))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(m_out.isValid());
}

void tst_SlintGradientGeometry::geometry_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QByteArray>("type"); // replaces "Rdl " unless empty
    QTest::addColumn<QString>("pattern");

    QTest::newRow("radial, scaled and offset")
        << QString(scaleOffset) << QByteArray()
        << uR"(@radial-gradient\(circle 50px at 140px 70px, #[0-9a-f]+ 0%,)"_s;
    // The centred gradients keep the short form
    QTest::newRow("radial, centred")
        << u"fill/gradient_interp_perceptual_radial.psd"_s << QByteArray()
        << uR"(@radial-gradient\(circle, )"_s;
    QTest::newRow("linear, centred")
        << u"fill/gradient_interp_perceptual.psd"_s << QByteArray()
        << uR"(@linear-gradient\([0-9.]+deg, #[0-9a-f]+ 0%, .*#[0-9a-f]+ 100%\))"_s;
    QTest::newRow("angle, offset")
        << QString(scaleOffset) << QByteArray("Angl")
        << uR"(@conic-gradient\(from [0-9.]+deg at 140px 70px, )"_s;
    // The gradient line is 100px around x = 140: 45% to 95% of the width
    QTest::newRow("linear, scaled and offset")
        << QString(scaleOffset) << QByteArray("Lnr ")
        << uR"(@linear-gradient\(90\.000deg, #[0-9a-f]+ 45%, .*#[0-9a-f]+ 95%\))"_s;
}

void tst_SlintGradientGeometry::geometry()
{
    QFETCH(QString, file);
    QFETCH(QByteArray, type);
    QFETCH(QString, pattern);

    QString psd = m_zoo + "/"_L1 + file;
    if (!type.isEmpty()) {
        QFile source(psd);
        QVERIFY(source.open(QIODevice::ReadOnly));
        QByteArray data = source.readAll();
        const QByteArray radial("Typeenum\0\0\0\0GrdT\0\0\0\0Rdl ", 24);
        QCOMPARE(data.count(radial), 1);
        data.replace(radial, radial.chopped(4) + type);
        psd = m_out.filePath(QString::fromLatin1(type).trimmed() + ".psd"_L1);
        QFile copy(psd);
        QVERIFY(copy.open(QIODevice::WriteOnly));
        QCOMPARE(copy.write(data), data.size());
    }

    const QString work = m_out.filePath(QString::fromLatin1(QTest::currentDataTag()));
    const auto s = SlintCapture::exportScore(psd, work);
    QVERIFY2(s.exported, qPrintable(s.log));
    QFile main(work + "/export/MainWindow.slint"_L1);
    QVERIFY(main.open(QIODevice::ReadOnly));
    const QString slint = QString::fromUtf8(main.readAll());
    QVERIFY2(QRegularExpression(pattern).match(slint).hasMatch(), qPrintable(slint));

    // The viewer accepts what is written
    const QString skip = SlintCapture::skipReason(QStringLiteral(PROJECT_ROOT));
    if (!skip.isEmpty())
        QSKIP(qPrintable(skip));
    const auto r = SlintCapture::render(work + "/export"_L1, work + "/render.png"_L1,
                                        QStringLiteral(PROJECT_ROOT), s.exportInfo.size);
    QVERIFY2(r.ok, qPrintable(r.log.right(2000)));
}

// A Figma radial fill with three handles is a unit circle gradient that the
// brush transforms to its ellipse
void tst_SlintGradientGeometry::figmaTransformedRadial()
{
    const QByteArray document = R"({"document":{"id":"0:0","type":"DOCUMENT","children":[
        {"id":"0:1","type":"CANVAS","name":"Page","children":[
        {"id":"1:1","type":"FRAME","name":"Frame",
         "absoluteBoundingBox":{"x":0,"y":0,"width":160,"height":160},
         "children":[{"id":"1:2","type":"RECTANGLE","name":"Radial",
          "absoluteBoundingBox":{"x":0,"y":0,"width":160,"height":160},
          "fills":[{"type":"GRADIENT_RADIAL",
           "gradientHandlePositions":[{"x":0.5,"y":0.5},{"x":1,"y":0.5},{"x":0.5,"y":1}],
           "gradientStops":[{"position":0,"color":{"r":1,"g":0,"b":0,"a":1}},
                            {"position":1,"color":{"r":0,"g":0,"b":1,"a":1}}]}]}]}]}]}})";
    const QString json = m_out.filePath(u"figma.json"_s);
    QFile file(json);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(document), document.size());
    file.close();

    QPsdExporterTreeItemModel model;
    QVERIFY(FigmaSynthetic::importDocument(&model, json, m_out.path()));
    const QString out = m_out.filePath(u"figma"_s);
    QVERIFY(FigmaSynthetic::exportWith("Slint", &model, out));
    QFile main(out + "/MainWindow.slint"_L1);
    QVERIFY(main.open(QIODevice::ReadOnly));
    const QString slint = QString::fromUtf8(main.readAll());
    QVERIFY2(slint.contains(u"@radial-gradient(circle, #ff0000 0%, #0000ff 100%)"_s),
             qPrintable(slint));
}

void tst_SlintGradientGeometry::score()
{
    const QString skip = SlintCapture::skipReason(QStringLiteral(PROJECT_ROOT));
    if (!skip.isEmpty())
        QSKIP(qPrintable(skip));
    const auto s = SlintCapture::score(m_zoo + "/"_L1 + scaleOffset, m_out.filePath(u"score"_s),
                                       QStringLiteral(PROJECT_ROOT));
    QVERIFY2(s.rendered, qPrintable(s.log.right(2000)));
    QVERIFY2(s.report.isEmpty(), qPrintable(s.report.join(u", "_s)));
    // measured 100.00 (86.77 with the gradient centred and unscaled)
    QVERIFY2(s.score >= 99.5, qPrintable(QString::number(s.score)));
}

QTEST_MAIN(tst_SlintGradientGeometry)
#include "tst_psdexporter_slint_gradient_geometry.moc"
