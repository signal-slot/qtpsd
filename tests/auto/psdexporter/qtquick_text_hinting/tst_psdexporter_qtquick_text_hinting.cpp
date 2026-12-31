// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdTextLayerItem>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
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

QTEST_MAIN(tst_QtQuickTextHinting)
#include "tst_psdexporter_qtquick_text_hinting.moc"
