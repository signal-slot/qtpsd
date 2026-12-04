// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtTest/QtTest>
#include <QtPsdCore/QPsdParser>
#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdUnitFloat>
#include <QtPsdGui/QPsdBorder>

using namespace Qt::StringLiterals;

namespace {

QPsdEnum makeEnum(const QByteArray &type, const QByteArray &value)
{
    QPsdEnum e;
    e.setType(type);
    e.setValue(value);
    return e;
}

QPsdDescriptor makeDescriptor(const QByteArray &styl = "CtrF", const QByteArray &pntT = "SClr",
                              const QByteArray &sizeUnit = "#Pxl", const QByteArray &opacityUnit = "#Prc",
                              const QByteArray &stylType = "FStl", const QByteArray &blendType = "BlnM")
{
    QHash<QByteArray, QVariant> h;
    h.insert("enab", true);
    h.insert("Sz  ", QVariant::fromValue(QPsdUnitFloat(sizeUnit, 4.0)));
    h.insert("Styl", QVariant::fromValue(makeEnum(stylType, styl)));
    h.insert("Md  ", QVariant::fromValue(makeEnum(blendType, "Nrml")));
    h.insert("Opct", QVariant::fromValue(QPsdUnitFloat(opacityUnit, 50.0)));
    h.insert("PntT", QVariant::fromValue(makeEnum("FrFl", pntT)));
    QPsdDescriptor d;
    d.setData(h);
    return d;
}

struct Case {
    const char *name;
    QPsdDescriptor (*make)();
    QPsdBorder::Position position;
    QPsdBorder::FillType fillType;
};

const Case cases[] = {
    { "unknownStyle", [] { return makeDescriptor("XxXx"); }, QPsdBorder::Center, QPsdBorder::Solid },
    { "unknownStyleType", [] { return makeDescriptor("OutF", "SClr", "#Pxl", "#Prc", "Bogu"); }, QPsdBorder::Outer, QPsdBorder::Solid },
    { "unknownFillType", [] { return makeDescriptor("InsF", "XxXx"); }, QPsdBorder::Inner, QPsdBorder::Solid },
    { "sizeNotPixels", [] { return makeDescriptor("CtrF", "SClr", "#Prc"); }, QPsdBorder::Center, QPsdBorder::Solid },
    { "opacityNotPercent", [] { return makeDescriptor("CtrF", "SClr", "#Pxl", "#Pxl"); }, QPsdBorder::Center, QPsdBorder::Solid },
    { "unknownBlendType", [] { return makeDescriptor("CtrF", "SClr", "#Pxl", "#Prc", "FStl", "Bogu"); }, QPsdBorder::Center, QPsdBorder::Solid },
    { "emptyDescriptor", [] { return QPsdDescriptor(); }, QPsdBorder::Center, QPsdBorder::Solid },
    { "gradientNoDetails", [] { return makeDescriptor("CtrF", "GrFl"); }, QPsdBorder::Center, QPsdBorder::Gradient },
};

} // namespace

class tst_BorderRobustness : public QObject
{
    Q_OBJECT
private slots:
    void fallbacks_data();
    void fallbacks();
    void noAbortInChildProcess_data();
    void noAbortInChildProcess();
    void corpora();
};

void tst_BorderRobustness::fallbacks_data()
{
    QTest::addColumn<int>("index");
    for (int i = 0; i < int(std::size(cases)); ++i)
        QTest::newRow(cases[i].name) << i;
}

void tst_BorderRobustness::fallbacks()
{
    QFETCH(int, index);
    const Case &c = cases[index];
    // Warnings are expected for every malformed descriptor.
    if (QByteArray(c.name) != "gradientNoDetails")
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"QPsdBorder"_s));
    QPsdBorder border(c.make());
    QCOMPARE(border.position(), c.position);
    QCOMPARE(border.fillType(), c.fillType);
    QVERIFY(border.opacity() >= 0.0);
}

// Each case is built in a child process: a failed assertion/qFatal would abort it.
void tst_BorderRobustness::noAbortInChildProcess_data()
{
    fallbacks_data();
}

void tst_BorderRobustness::noAbortInChildProcess()
{
    QFETCH(int, index);
    QProcess p;
    p.setProcessEnvironment([] {
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("TST_BORDER_CHILD_CASE", "1");
        return env;
    }());
    p.start(QCoreApplication::applicationFilePath(), { u"fallbacks"_s + u":"_s + QString::fromLatin1(cases[index].name) });
    QVERIFY(p.waitForFinished(30000));
    QCOMPARE(p.exitStatus(), QProcess::NormalExit);
    QCOMPARE(p.exitCode(), 0);
}

static void collectBorders(const QString &root, int &built, int &failed)
{
    QDirIterator it(root, { u"*.psd"_s, u"*.psb"_s }, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QPsdParser parser;
        parser.load(it.next());
        const auto records = parser.layerAndMaskInformation().layerInfo().records();
        for (const auto &record : records) {
            const auto ali = record.additionalLayerInformation();
            for (const char *key : { "lfx2", "lmfx" }) {
                if (!ali.contains(key))
                    continue;
                const auto fx = ali.value(key).value<QPsdDescriptor>().data();
                if (!fx.contains("FrFX"))
                    continue;
                const auto frFX = fx.value("FrFX").value<QPsdDescriptor>();
                QPsdBorder border(frFX);
                ++built;
                if (border.opacity() < 0 || border.size() < 0)
                    ++failed;
            }
        }
    }
}

void tst_BorderRobustness::corpora()
{
    int built = 0, failed = 0;
    int dirs = 0;
    for (const QString &rel : { u"../../3rdparty/ag-psd/test"_s, u"../../3rdparty/psd-tools/tests/psd_files"_s }) {
        const QString root = QFINDTESTDATA(rel);
        if (root.isEmpty() || !QDir(root).exists())
            continue;
        ++dirs;
        collectBorders(root, built, failed);
    }
    if (dirs == 0)
        QSKIP("corpus submodules not initialised");
    qInfo() << "strokes built:" << built;
    QCOMPARE(failed, 0);
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (qEnvironmentVariableIsSet("TST_BORDER_CHILD_CASE")) {
        const QString arg = QCoreApplication::arguments().value(1);
        const QString name = arg.mid(arg.indexOf(u':') + 1);
        for (const auto &c : cases) {
            if (name == QLatin1String(c.name)) {
                QPsdBorder border(c.make());
                return border.position() == c.position ? 0 : 2;
            }
        }
        return 3;
    }
    tst_BorderRobustness tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "tst_borderrobustness.moc"
