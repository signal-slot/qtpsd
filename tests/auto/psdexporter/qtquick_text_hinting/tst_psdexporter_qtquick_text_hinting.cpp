// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QProcess>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QFontMetricsF>
#include <QtGui/QImage>
#include <QtQuick/QQuickView>
#include <QtTest/QtTest>

#include "../../shared/textface.h"
#include "../shared/renderdiff.h"

using namespace Qt::Literals::StringLiterals;

// How the QtQuick exporter has the glyphs of text rasterized: without
// hinting, as Photoshop does, and with a report of the layer's anti-aliasing
// method where a Text does not draw it (None and Strong).
//
// The expected values are the methods decoded from the Photoshop-authored
// files of psd-zoo and the Photoshop-merged Image Data in them.
class tst_QtQuickTextHinting : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void noHinting_data();
    void noHinting();
    void antiAliasMethod_data();
    void antiAliasMethod();
    void ink_data();
    void ink();
    void hintingOfTheMachine();
    void hintingOfTheMachineChild();

private:
    QString m_zoo;
};

namespace {

struct Export {
    QTemporaryDir dir;
    QPsdGuiLayerTreeItemModel guiModel;
    QSize size;
    QString qml; // every exported QML file
    QStringList reported; // "layer: attribute"

    bool run(const QString &psd)
    {
        auto exporter = QPsdExporterPlugin::plugin("QtQuick");
        if (!exporter || !dir.isValid())
            return false;
        QPsdExporterTreeItemModel model;
        model.setSourceModel(&guiModel);
        model.load(psd);
        size = model.size();
        QPsdExporterPlugin::ExportConfig config;
        config.targetSize = size;
        if (!exporter->exportTo(&model, dir.path(), config))
            return false;
        for (const auto &u : exporter->unsupportedAttributes())
            reported.append(u.layerName + ": "_L1 + u.attribute);
        const QDir out(dir.path());
        for (const QString &name : out.entryList({ u"*.qml"_s }, QDir::Files)) {
            QFile file(out.filePath(name));
            if (!file.open(QIODevice::ReadOnly))
                return false;
            qml += QString::fromUtf8(file.readAll());
        }
        return true;
    }

    QImage render() const
    {
        QQuickView view;
        view.setSource(QUrl::fromLocalFile(dir.filePath("MainWindow.ui.qml")));
        if (view.status() != QQuickView::Ready)
            return {};
        view.setColor(Qt::white);
        view.resize(size);
        view.show();
        if (!QTest::qWaitFor([&] { return view.isExposed(); }, 5000))
            return {};
        return view.grabWindow();
    }
};

qsizetype lineCount(const QString &qml, const QString &line)
{
    const QRegularExpression re(u"^\\s*%1$"_s.arg(line), QRegularExpression::MultilineOption);
    return qml.count(re);
}

} // namespace

void tst_QtQuickTextHinting::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/text/anti_alias_none.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

void tst_QtQuickTextHinting::noHinting_data()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("point text") << "text/single_text_layer.psd";
    QTest::newRow("several runs") << "text/mixed_styles.psd";
    QTest::newRow("faux bold") << "text/faux_bold.psd"; // has a style of its own
    QTest::newRow("rotated") << "text/rotated.psd";
    QTest::newRow("numbered list") << "text/list_numbered.psd"; // Texts as markers
    QTest::newRow("paragraph") << "text/paragraph_box.psd";
    QTest::newRow("paragraph list") << "text/list_numbered_paragraph_box.psd";
}

// Every exported Text asks for no hinting
void tst_QtQuickTextHinting::noHinting()
{
    QFETCH(QString, file);
    Export e;
    QVERIFY(e.run(m_zoo + "/" + file));
    const qsizetype texts = lineCount(e.qml, u"(?:[\\w.]+: )?Text \\{"_s);
    QVERIFY(texts > 0);
    QCOMPARE(lineCount(e.qml, u"font\\.hintingPreference: Font\\.PreferNoHinting"_s), texts);
}

void tst_QtQuickTextHinting::antiAliasMethod_data()
{
    using Method = QPsdTextLayerItem::AntiAliasMethod;
    QTest::addColumn<QString>("file");
    QTest::addColumn<QPsdTextLayerItem::AntiAliasMethod>("method");
    QTest::newRow("none") << "text/anti_alias_none.psd" << Method::None;
    QTest::newRow("sharp") << "text/anti_alias_sharp.psd" << Method::Sharp;
    QTest::newRow("crisp") << "text/anti_alias_crisp.psd" << Method::Crisp;
    QTest::newRow("strong") << "text/anti_alias_strong.psd" << Method::Strong;
    QTest::newRow("smooth") << "text/anti_alias_smooth.psd" << Method::Smooth;
}

// None and Strong are reported with the layer's name, the other methods are
// not. No method turns anti-aliasing off: 1-bit glyphs of Qt Quick's GPU
// renderer are off by a pixel for some letters only, which no position of the
// Text corrects (see QPsdQmlExporterPlugin::outputText()).
void tst_QtQuickTextHinting::antiAliasMethod()
{
    using Method = QPsdTextLayerItem::AntiAliasMethod;
    QFETCH(QString, file);
    QFETCH(QPsdTextLayerItem::AntiAliasMethod, method);
    Export e;
    QVERIFY(e.run(m_zoo + "/" + file));

    // What the file says
    QStringList names;
    for (int row = 0; row < e.guiModel.rowCount(); ++row) {
        const auto *item = e.guiModel.layerItem(e.guiModel.index(row, 0));
        if (!item || item->type() != QPsdAbstractLayerItem::Text)
            continue;
        QCOMPARE(static_cast<const QPsdTextLayerItem *>(item)->antiAliasMethod(), method);
        names.append(item->name());
    }
    QCOMPARE(names.size(), 1);

    QCOMPARE(lineCount(e.qml, u"antialiasing: false"_s), 0);
    QCOMPARE(lineCount(e.qml, u"style: Text\\.Raised"_s), 1);
    QStringList expected;
    if (method == Method::None)
        expected.append(names.first() + ": anti-aliasing None"_L1);
    else if (method == Method::Strong)
        expected.append(names.first() + ": anti-aliasing Strong"_L1);
    QCOMPARE(e.reported, expected);
}

void tst_QtQuickTextHinting::ink_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<double>("minimum"); // RenderDiff::inkOverlap, percent
    QTest::newRow("anti_alias_sharp") << "text/anti_alias_sharp.psd" << 93.8;
    QTest::newRow("anti_alias_crisp") << "text/anti_alias_crisp.psd" << 92.1;
    QTest::newRow("anti_alias_strong") << "text/anti_alias_strong.psd" << 96.1;
    QTest::newRow("anti_alias_smooth") << "text/anti_alias_smooth.psd" << 93.9;
    QTest::newRow("tracking") << "text/tracking.psd" << 93.7;
    QTest::newRow("single_text_layer") << "text/single_text_layer.psd" << 93.6;
    QTest::newRow("align_left") << "text/align_left.psd" << 91.5;
    QTest::newRow("align_right") << "text/align_right.psd" << 90.3;
    QTest::newRow("align_center") << "text/align_center.psd" << 90.8;
    QTest::newRow("leading") << "text/leading.psd" << 92.1;
    QTest::newRow("multiline") << "text/multiline.psd" << 91.6;
    QTest::newRow("mixed_styles") << "text/mixed_styles.psd" << 91.5;
    QTest::newRow("all_caps") << "text/all_caps.psd" << 92.2;
    QTest::newRow("list_numbered") << "text/list_numbered.psd" << 92.5;
    QTest::newRow("with_color") << "text/with_color.psd" << 92.2;
}

// The ink falls where Photoshop's does. The one-pixel tolerance of the
// similarity score hides the difference hinting makes; the ink overlap has
// none. Each minimum is the overlap measured without hinting (the same with
// the software scene graph and OpenGL) minus half a point, which is above the
// overlap measured with hinting. QTPSD_TEXT_HINTING_REPORT=1 prints the
// overlaps instead of asserting.
void tst_QtQuickTextHinting::ink()
{
    QFETCH(QString, file);
    QFETCH(double, minimum);
    Export e;
    QVERIFY(e.run(m_zoo + "/" + file));
    QPSD_REQUIRE_FACES(TextFace::qmlMismatch(e.dir.path(), e.guiModel, TextFace::measuredFaces(true)));
    const QImage truth = e.guiModel.mergedImage();
    QVERIFY(!truth.isNull());
    const QImage rendered = e.render();
    QCOMPARE(rendered.size(), truth.size());
    const double overlap = RenderDiff::inkOverlap(truth, rendered);
    if (qEnvironmentVariableIsSet("QTPSD_TEXT_HINTING_REPORT")) {
        qInfo().noquote() << "INK" << file << QString::number(overlap, 'f', 2);
        return;
    }
    QVERIFY2(overlap >= minimum, qPrintable(u"%1: %2 < %3"_s.arg(file).arg(overlap).arg(minimum)));
}

// Files whose text the exporter places by measuring it: paragraph boxes, with
// one run and with several, and the decoration lines of point text
static const char *const measuredFiles[] = {
    "text/align_justify.psd",
    "text/hyphenation.psd",
    "text/justify_all.psd",
    "text/paragraph_box.psd",
    "text/paragraph_indent.psd",
    "text/paragraph_spacing.psd",
    "text/underline.psd",
    "text/strikethrough.psd",
};

// The export does not depend on how the machine's fontconfig hints: text is
// measured as it is drawn, without hinting. The configuration is read once per
// process, so this binary runs again (hintingOfTheMachineChild()) with full
// and with no hinting, and the exported QML must be the same.
void tst_QtQuickTextHinting::hintingOfTheMachine()
{
#if !defined(Q_OS_LINUX)
    QSKIP("hinting is set through fontconfig");
#else
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString base = qEnvironmentVariable("FONTCONFIG_FILE", u"/etc/fonts/fonts.conf"_s);
    QStringList ascents;
    const QStringList styles { u"hintfull"_s, u"hintnone"_s };
    for (const QString &style : styles) {
        QVERIFY(QDir(dir.path()).mkpath(style));
        QFile conf(dir.filePath(style + ".conf"_L1));
        QVERIFY(conf.open(QIODevice::WriteOnly));
        conf.write(u"<?xml version=\"1.0\"?>\n<fontconfig>\n"
                   "<include ignore_missing=\"yes\">%1</include>\n"
                   "<match target=\"font\">\n"
                   "<edit name=\"hinting\" mode=\"assign\"><bool>true</bool></edit>\n"
                   "<edit name=\"hintstyle\" mode=\"assign\"><const>%2</const></edit>\n"
                   "</match>\n</fontconfig>\n"_s.arg(base.toHtmlEscaped(), style).toUtf8());
        conf.close();
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("FONTCONFIG_FILE", conf.fileName());
        env.insert("QT_QPA_PLATFORM", "offscreen");
        env.insert("QTPSD_TEXT_HINTING_CHILD", dir.filePath(style));
        QProcess child;
        child.setProcessEnvironment(env);
        child.setProcessChannelMode(QProcess::MergedChannels);
        child.start(QCoreApplication::applicationFilePath(), { u"hintingOfTheMachineChild"_s });
        QVERIFY(child.waitForFinished(120000));
        const QString log = QString::fromUtf8(child.readAll());
        QVERIFY2(child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0, qPrintable(log.right(4000)));
        QFile ascent(dir.filePath(style + "/ascent"_L1));
        QVERIFY2(ascent.open(QIODevice::ReadOnly), qPrintable(log.right(4000)));
        ascents.append(QString::fromUtf8(ascent.readAll()));
    }
    if (ascents.first() == ascents.last())
        QSKIP("the fontconfig override does not change the metrics of the text's font here");

    for (const char *file : measuredFiles) {
        const QString name = QFileInfo(QLatin1StringView(file)).completeBaseName();
        QStringList qml;
        for (const QString &style : styles) {
            QFile exported(dir.filePath(style + u'/' + name + ".qml"_L1));
            QVERIFY(exported.open(QIODevice::ReadOnly));
            qml.append(QString::fromUtf8(exported.readAll()));
        }
        QVERIFY(!qml.first().isEmpty());
        const QStringList full = qml.first().split(u'\n');
        const QStringList none = qml.last().split(u'\n');
        for (qsizetype i = 0; i < std::min(full.size(), none.size()); ++i) {
            QVERIFY2(full.at(i) == none.at(i), qPrintable(u"%1: \"%2\" with full hinting, \"%3\" with none"_s
                .arg(name, full.at(i).trimmed(), none.at(i).trimmed())));
        }
        QCOMPARE(full.size(), none.size());
    }
#endif
}

// Writes the QML of measuredFiles and the ascent of their font, with the
// hinting the fontconfig asks for, into $QTPSD_TEXT_HINTING_CHILD
void tst_QtQuickTextHinting::hintingOfTheMachineChild()
{
    const QDir out(qEnvironmentVariable("QTPSD_TEXT_HINTING_CHILD"));
    if (!qEnvironmentVariableIsSet("QTPSD_TEXT_HINTING_CHILD"))
        QSKIP("runs from hintingOfTheMachine");
    QString ascents;
    for (const char *file : measuredFiles) {
        Export e;
        QVERIFY(e.run(m_zoo + u'/' + QLatin1StringView(file)));
        QFile qml(out.filePath(QFileInfo(QLatin1StringView(file)).completeBaseName() + ".qml"_L1));
        QVERIFY(qml.open(QIODevice::WriteOnly));
        qml.write(e.qml.toUtf8());
        for (int row = 0; row < e.guiModel.rowCount(); ++row) {
            const auto *item = e.guiModel.layerItem(e.guiModel.index(row, 0));
            if (!item || item->type() != QPsdAbstractLayerItem::Text)
                continue;
            for (const auto &run : static_cast<const QPsdTextLayerItem *>(item)->runs()) {
                QFont font = run.font;
                font.setPixelSize(std::max(1, qRound(run.font.pointSizeF())));
                ascents += QString::number(QFontMetricsF(font).ascent()) + u'\n';
            }
        }
    }
    QVERIFY(!ascents.isEmpty());
    QFile ascent(out.filePath("ascent"));
    QVERIFY(ascent.open(QIODevice::WriteOnly));
    ascent.write(ascents.toUtf8());
}

QTEST_MAIN(tst_QtQuickTextHinting)
#include "tst_psdexporter_qtquick_text_hinting.moc"
