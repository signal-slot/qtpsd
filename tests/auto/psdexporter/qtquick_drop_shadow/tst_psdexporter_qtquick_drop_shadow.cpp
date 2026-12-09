// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/QPsdExporterPlugin>
#include <QtPsdExporter/QPsdExporterTreeItemModel>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <QtCore/QCborMap>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtCore/QtMath>
#include <QtGui/QColor>
#include <QtTest/QtTest>

#include <algorithm>
#include <cmath>

using namespace Qt::Literals::StringLiterals;

// Drop shadows exported to Qt Quick. Expected values are facts decoded by
// qtpsd from the Photoshop-authored psd-zoo files: the effect's opacity,
// angle, distance and "Use Global Light" flag, and the document global
// light angle.
class tst_QtQuickDropShadow : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void multiEffect_data();
    void multiEffect();
    void qt5Effects_data();
    void qt5Effects();

private:
    struct Shadow {
        qreal alpha = 0;
        qreal dx = 0;
        qreal dy = 0;
    };
    using Block = QHash<QString, QString>;

    void addRows();
    bool exportPsd(const QString &file, const char *effectMode, QTemporaryDir &out,
                   QString *qml, QList<Shadow> *expected);
    static QList<Block> blocks(const QString &qml, const QString &type);
    static bool sameShadows(QList<Shadow> actual, QList<Shadow> expected, QString *why);

    QString m_zoo;
};

void tst_QtQuickDropShadow::initTestCase()
{
    m_zoo = QStringLiteral(PSD_ZOO_DIR);
    if (!QFileInfo::exists(m_zoo + "/effect/drop_shadow.psd"))
        QSKIP("psd-zoo submodule is not checked out");
    QVERIFY(QPsdExporterPlugin::keys().contains("QtQuick"));
}

void tst_QtQuickDropShadow::addRows()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("drop_shadow") << u"effect/drop_shadow"_s;
    QTest::newRow("drop_shadow_knockout") << u"effect/drop_shadow_knockout"_s;
    QTest::newRow("scaled") << u"effect/scaled"_s;
    QTest::newRow("global_light") << u"effect/global_light"_s;
    QTest::newRow("list_bullet_with_effect") << u"text/list_bullet_with_effect"_s;
}

// Export `file` with the QtQuick exporter in `effectMode` and collect the
// drop shadows qtpsd decodes from it: alpha = opacity, offset =
// (-cos a * d, sin a * d) with a the global light angle when the effect uses
// it.
bool tst_QtQuickDropShadow::exportPsd(const QString &file, const char *effectMode,
                                      QTemporaryDir &out, QString *qml,
                                      QList<Shadow> *expected)
{
    QPsdGuiLayerTreeItemModel guiModel;
    QPsdExporterTreeItemModel model;
    model.setSourceModel(&guiModel);
    model.load(m_zoo + "/" + file + ".psd");

    std::function<void(const QModelIndex &)> collect = [&](const QModelIndex &parent) {
        for (int row = 0; row < guiModel.rowCount(parent); ++row) {
            const QModelIndex index = guiModel.index(row, 0, parent);
            if (const auto *item = guiModel.layerItem(index)) {
                const QCborMap ds = item->dropShadow();
                if (!ds.isEmpty()) {
                    qreal angle = ds.value("angle"_L1).toDouble();
                    if (ds.value("useGlobalLight"_L1).toBool())
                        angle = guiModel.globalLightAngle();
                    const qreal a = qDegreesToRadians(angle);
                    const qreal d = ds.value("distance"_L1).toDouble();
                    expected->append({ds.value("opacity"_L1).toDouble(),
                                      -std::cos(a) * d, std::sin(a) * d});
                }
            }
            collect(index);
        }
    };
    collect({});

    QPsdExporterPlugin::ExportConfig config;
    config.targetSize = model.size();
    auto exporter = QPsdExporterPlugin::plugin("QtQuick");
    if (!exporter || !exporter->setProperty("effectMode", effectMode))
        return false;
    const QString to = out.filePath(QFileInfo(file).fileName());
    QDir().mkpath(to);
    const bool ok = exporter->exportTo(&model, to, config);
    exporter->setProperty("effectMode", "EffectMaker");
    if (!ok)
        return false;

    QFile f(to + "/MainWindow.ui.qml");
    if (!f.open(QIODevice::ReadOnly))
        return false;
    *qml = QString::fromUtf8(f.readAll());
    return true;
}

// The top-level properties of every `type { ... }` block in `qml`
QList<tst_QtQuickDropShadow::Block> tst_QtQuickDropShadow::blocks(const QString &qml,
                                                                   const QString &type)
{
    QList<Block> result;
    const QRegularExpression open(u"(?<![\\w.])"_s + QRegularExpression::escape(type)
                                  + u"\\s*\\{"_s);
    const QRegularExpression prop(u"^\\s*([A-Za-z_][\\w.]*)\\s*:\\s*(.*?)\\s*;?\\s*$"_s);
    auto it = open.globalMatch(qml);
    while (it.hasNext()) {
        const auto m = it.next();
        qsizetype pos = m.capturedEnd();
        int depth = 1;
        QString line;
        Block block;
        for (; pos < qml.size() && depth > 0; ++pos) {
            const QChar c = qml.at(pos);
            if (c == u'{' || c == u'[') {
                ++depth;
            } else if (c == u'}' || c == u']') {
                --depth;
            } else if (c == u'\n' || c == u';') {
                if (depth == 1) {
                    const auto pm = prop.match(line);
                    if (pm.hasMatch())
                        block.insert(pm.captured(1), pm.captured(2));
                }
                line.clear();
                continue;
            }
            if (depth == 1 && c != u'{' && c != u'}')
                line += c;
        }
        const auto pm = prop.match(line);
        if (pm.hasMatch())
            block.insert(pm.captured(1), pm.captured(2));
        result.append(block);
    }
    return result;
}

bool tst_QtQuickDropShadow::sameShadows(QList<Shadow> actual, QList<Shadow> expected,
                                        QString *why)
{
    if (actual.size() != expected.size()) {
        *why = u"%1 drop shadows exported, %2 decoded"_s.arg(actual.size()).arg(expected.size());
        return false;
    }
    const auto less = [](const Shadow &a, const Shadow &b) {
        return std::tie(a.alpha, a.dx, a.dy) < std::tie(b.alpha, b.dx, b.dy);
    };
    std::sort(actual.begin(), actual.end(), less);
    std::sort(expected.begin(), expected.end(), less);
    for (qsizetype i = 0; i < actual.size(); ++i) {
        const auto &a = actual.at(i);
        const auto &e = expected.at(i);
        // Colours are stored with 8-bit alpha
        if (std::abs(a.alpha - e.alpha) > 1.0 / 255 + 1e-6
            || std::abs(a.dx - e.dx) > 1e-3 || std::abs(a.dy - e.dy) > 1e-3) {
            *why = u"exported alpha %1 offset (%2, %3), decoded alpha %4 offset (%5, %6)"_s
                       .arg(a.alpha).arg(a.dx).arg(a.dy).arg(e.alpha).arg(e.dx).arg(e.dy);
            return false;
        }
    }
    return true;
}

void tst_QtQuickDropShadow::multiEffect_data()
{
    addRows();
}

void tst_QtQuickDropShadow::multiEffect()
{
    QFETCH(QString, file);
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString qml;
    QList<Shadow> expected;
    QVERIFY(exportPsd(file, "EffectMaker", out, &qml, &expected));
    QVERIFY2(!expected.isEmpty(), "the file decodes no drop shadow");

    QList<Shadow> actual;
    for (const Block &b : blocks(qml, u"MultiEffect"_s)) {
        if (b.value(u"shadowEnabled"_s) != u"true"_s)
            continue;
        // shadowBlur is relative to blurMax; values above 1 erase the shadow
        QVERIFY2(b.contains(u"blurMax"_s), "blurMax is missing");
        bool ok = false;
        const int blurMax = b.value(u"blurMax"_s).toInt(&ok);
        QVERIFY(ok && blurMax >= 64);
        const qreal blur = b.value(u"shadowBlur"_s).toDouble(&ok);
        QVERIFY(ok);
        QVERIFY2(blur >= 0 && blur <= 1, qPrintable(u"shadowBlur %1"_s.arg(blur)));

        QString color = b.value(u"shadowColor"_s);
        color.remove(u'"');
        const QColor c(color);
        QVERIFY2(c.isValid(), qPrintable(color));
        const qreal opacity = b.contains(u"shadowOpacity"_s)
            ? b.value(u"shadowOpacity"_s).toDouble() : 1.0;
        actual.append({c.alphaF() * opacity,
                       b.value(u"shadowHorizontalOffset"_s).toDouble(),
                       b.value(u"shadowVerticalOffset"_s).toDouble()});
    }
    QString why;
    QVERIFY2(sameShadows(actual, expected, &why), qPrintable(why));
}

void tst_QtQuickDropShadow::qt5Effects_data()
{
    addRows();
}

void tst_QtQuickDropShadow::qt5Effects()
{
    QFETCH(QString, file);
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QString qml;
    QList<Shadow> expected;
    QVERIFY(exportPsd(file, "Qt5Effects", out, &qml, &expected));
    QVERIFY2(!expected.isEmpty(), "the file decodes no drop shadow");

    QList<Shadow> actual;
    for (const Block &b : blocks(qml, u"GE.DropShadow"_s)) {
        QString color = b.value(u"color"_s);
        color.remove(u'"');
        const QColor c(color);
        QVERIFY2(c.isValid(), qPrintable(color));
        const qreal opacity = b.contains(u"opacity"_s) ? b.value(u"opacity"_s).toDouble() : 1.0;
        actual.append({c.alphaF() * opacity,
                       b.value(u"horizontalOffset"_s).toDouble(),
                       b.value(u"verticalOffset"_s).toDouble()});
    }
    QString why;
    QVERIFY2(sameShadows(actual, expected, &why), qPrintable(why));
}

QTEST_MAIN(tst_QtQuickDropShadow)
#include "tst_psdexporter_qtquick_drop_shadow.moc"
