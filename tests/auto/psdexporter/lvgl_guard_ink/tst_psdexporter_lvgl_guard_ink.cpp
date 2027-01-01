// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtCore/QFileInfo>
#include <QtCore/QTemporaryDir>
#include <QtGui/QPainter>
#include <QtTest/QtTest>

#include "lvglcapture.h"
#include "lvglink.h"

#include <cmath>

using namespace Qt::StringLiterals;

// Ink-error guard (shared/lvglink.h) for the thin-text files of psd-zoo/text/
// whose score (tst_psdexporter_lvgl_guard_text) is no higher for the export
// than for a blank page: a score floor on them would reward missing text.
//
// Per row: export and capture with shared/lvglcapture.h, then the ink error
// against the Photoshop-merged Image Data is at most the ceiling. Without the
// capture harness the rows are skipped. QTPSD_LVGL_REPORT=1 prints every
// score and ink error.
//
// A blank page has ink error 1: a ceiling of 1 or more does not catch missing
// text by itself (tst_psdexporter_lvgl_guard_text checks that the labels are
// there). Lower the ceilings as the placement of the glyphs improves.
class tst_LvglGuardInk : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void metric();
    void ink_data();
    void ink();

private:
    QString m_zoo;
    QString m_root;
};

struct Row { const char *file; double ceiling; double builtinCeiling; };

// The measured ink errors (Linux offscreen, LVGL v9.4.0 lvgl_capture harness)
// are in the comments; a ceiling is the value plus 0.01, rounded up to 0.01.
// - ceiling: the export loads the layer's font file through TinyTTF (Roboto on
//   the measuring host). First value in the comment.
// - builtinCeiling: the host has no file for the font and the text is drawn
//   with the built-in Montserrat (measured with QTPSD_LVGL_TTF_FONTS=0).
//   Second value in the comment.
// The composite of nobreak.psd is one flat colour, without any ink: there the
// ratio is 0 for a capture that is flat as well and infinite for any other, so
// its ceiling of 0 only says that nothing may be drawn.
static const Row rows[] = {
    {"text/align_justify.psd", 1.15, 1.37}, // 1.1373, 1.3523
    {"text/justify_all.psd", 1.13, 1.41}, // 1.1190, 1.3901
    {"text/hyphenation.psd", 1.03, 1.37}, // 1.0126, 1.3535
    {"text/indent_lr.psd", 1.17, 1.44}, // 1.1519, 1.4239
    {"text/long_content.psd", 1.16, 1.47}, // 1.1478, 1.4506
    {"text/small_font.psd", 0.58, 1.30}, // 0.5611, 1.2823
    {"text/nobreak.psd", 0.0, 0.0}, // no ink (see below): 0, 0
    {"text/paragraph_box.psd", 0.98, 1.29}, // 0.9675, 1.2741
    {"text/paragraph_indent.psd", 0.96, 1.42}, // 0.9474, 1.4067
    {"text/paragraph_spacing.psd", 0.89, 1.39}, // 0.8783, 1.3774
    {"text/list_bullet_paragraph_box.psd", 0.99, 1.35}, // 0.9830, 1.3337
    {"text/list_numbered_paragraph_box.psd", 0.89, 1.29}, // 0.8724, 1.2798
};

void tst_LvglGuardInk::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    m_root = QDir::cleanPath(QStringLiteral(PROJECT_ROOT));
}

// The metric on synthetic images: black 1 px strokes on a flat page
void tst_LvglGuardInk::metric()
{
    const auto page = [](const QColor &back, int shift) {
        QImage image(64, 32, QImage::Format_RGB32);
        image.fill(back);
        if (shift >= 0) {
            QPainter painter(&image);
            for (int x = 8; x < 56; x += 8)
                painter.fillRect(x + shift, 8, 1, 16, Qt::black);
        }
        return image;
    };
    for (const QColor &back : { QColor(Qt::white), QColor(40, 90, 200) }) {
        const QImage truth = page(back, 0);
        const QImage blank = page(back, -1);
        const QImage shifted = page(back, 1);
        QCOMPARE(LvglInk::background(truth), back.rgb());
        QCOMPARE(LvglInk::inkError(truth, truth), 0.0);
        QCOMPARE(LvglInk::inkError(truth, blank), 1.0);
        // Every stroke is missed and drawn again beside itself
        QCOMPARE(LvglInk::inkError(truth, shifted), std::sqrt(2.0));
    }
    // What the score of lvglcapture.h forgives
    QCOMPARE(LvglCapture::compareImages(page(Qt::white, 0), page(Qt::white, 1)), 100.0);

    // A transparent composite is read over white
    QImage clear(64, 32, QImage::Format_ARGB32);
    clear.fill(Qt::transparent);
    QCOMPARE(LvglInk::inkError(clear, page(Qt::white, -1)), 0.0);
    QVERIFY(std::isinf(LvglInk::inkError(clear, page(Qt::white, 0))));
    QVERIFY(std::isnan(LvglInk::inkError(page(Qt::white, 0), QImage())));
    QVERIFY(std::isnan(LvglInk::inkError(page(Qt::white, 0), page(Qt::white, 0).copy(0, 0, 32, 32))));
}

void tst_LvglGuardInk::ink_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("ceiling");
    QTest::addColumn<double>("builtinCeiling");
    for (const Row &r : rows)
        QTest::newRow(r.file) << QString::fromLatin1(r.file) << r.ceiling << r.builtinCeiling;
}

void tst_LvglGuardInk::ink()
{
    QFETCH(QString, file);
    QFETCH(double, ceiling);
    QFETCH(double, builtinCeiling);
    const QString psd = m_zoo + u"/"_s + file;
    if (!QFileInfo::exists(psd))
        QSKIP("file is not in this psd-zoo checkout");
    const QString skip = LvglCapture::skipReason(m_root);
    if (!skip.isEmpty())
        QSKIP(qPrintable(skip));

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const LvglCapture::Score s = LvglCapture::score(psd, tmp.path(), m_root);
    QVERIFY2(s.exported && s.rendered, qPrintable(s.log.right(2000)));
    const QImage truth = LvglCapture::decodeImageData(psd);
    const double error = LvglInk::inkError(truth, QImage(tmp.path() + u"/render.png"_s));

    QImage blank(truth.size(), QImage::Format_RGB32);
    blank.fill(LvglInk::background(truth));
    // (0 for nobreak.psd, whose composite has no ink)
    QCOMPARE(LvglInk::inkError(truth, blank), ceiling > 0 ? 1.0 : 0.0);

    if (qEnvironmentVariableIsSet("QTPSD_LVGL_REPORT")) {
        qInfo().noquote() << "INK" << file << "score" << QString::number(s.score, 'f', 2)
                          << "blank score" << QString::number(LvglCapture::compareImages(truth, blank), 'f', 2)
                          << "ink error" << QString::number(error, 'f', 4)
                          << "background" << QColor(LvglInk::background(truth)).name()
                          << "fonts" << s.exportInfo.fonts.join(u","_s);
    }
    if (s.exportInfo.fonts.isEmpty())
        ceiling = builtinCeiling;
    QVERIFY2(error <= ceiling, qPrintable(u"%1: ink error %2 > ceiling %3"_s.arg(file).arg(error).arg(ceiling)));
}

QTEST_MAIN(tst_LvglGuardInk)
#include "tst_psdexporter_lvgl_guard_ink.moc"
