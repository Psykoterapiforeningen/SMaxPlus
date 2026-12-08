#include "engine/GnuplotEngine.h"

#include <QtTest>

class TestGnuplotEngine : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testPowerAndConstantConversion()
    {
        QCOMPARE(GnuplotEngine::convertPowersToGnuplot(QStringLiteral("x^2 + %pi*sin(x) + %e")),
                 QStringLiteral("x**2 + pi*sin(x) + exp(1)"));
        // Caret inside quotes must stay untouched
        QCOMPARE(GnuplotEngine::convertPowersToGnuplot(QStringLiteral("\"x^2\" + x^3")),
                 QStringLiteral("\"x^2\" + x**3"));
    }

    void testSplitTopLevelExpressions()
    {
        const QStringList parts = GnuplotEngine::splitTopLevelExpressions(
            QStringLiteral("sin(x), atan2(y, x), cos(2*x)"));
        QCOMPARE(parts.size(), 3);
        QCOMPARE(parts.at(0), QStringLiteral("sin(x)"));
        QCOMPARE(parts.at(1), QStringLiteral("atan2(y, x)"));
        QCOMPARE(parts.at(2), QStringLiteral("cos(2*x)"));
    }

    void testBuild2DAnd3DScriptsWithBreezeTheme()
    {
        PlotSpec spec;
        spec.mode = QStringLiteral("plot2d");
        spec.expressions = QStringLiteral("x^2, sin(x)");
        spec.title = QStringLiteral("Demo Plot");
        spec.xMin = -5.0;
        spec.xMax = 5.0;

        GnuplotTheme darkBreeze;
        darkBreeze.background = QColor(QStringLiteral("#232629"));
        darkBreeze.foreground = QColor(QStringLiteral("#eff0f1"));
        darkBreeze.accentColor = QColor(QStringLiteral("#3daee9"));

        const QString script2d = GnuplotEngine::buildScript(
            spec, darkBreeze, QStringLiteral("/tmp/out.svg"), QStringLiteral("svg"), 800, 480);
        QVERIFY(script2d.contains(QStringLiteral("set terminal svg size 800,480")));
        QVERIFY(script2d.contains(QStringLiteral("background rgb \"#232629\"")));
        QVERIFY(script2d.contains(QStringLiteral("lc rgb \"#3daee9\"")));
        QVERIFY(script2d.contains(QStringLiteral("x**2 with lines")));

        spec.mode = QStringLiteral("plot3d");
        spec.expressions = QStringLiteral("sin(sqrt(x^2+y^2))");
        const QString script3d = GnuplotEngine::buildScript(
            spec, darkBreeze, QStringLiteral("/tmp/out3d.svg"), QStringLiteral("svg"), 800, 480);
        QVERIFY(script3d.contains(QStringLiteral("splot sin(sqrt(x**2+y**2)) with pm3d")));
    }

    void testRestyleMaximaPlotScript()
    {
        const QString maximaGp = QStringLiteral(
            "reset\n"
            "set term GNUTERM noenhanced\n"
            "set obj 1 rectangle behind from screen 0.0,0.0 to screen 1.0,1.0\n"
            "set obj 1 fc rgb \"#ffffff\" fs solid 1.0 noborder\n"
            "plot [-3:3] '-' notitle with lines lt rgb \"#0000ff\"\n"
            "0 0\n"
            "e\n");

        GnuplotTheme theme;
        theme.background = QColor(QStringLiteral("#1b1e20"));
        theme.foreground = QColor(QStringLiteral("#fcfcfc"));
        theme.accentColor = QColor(QStringLiteral("#3daee9"));

        const QString restyled = GnuplotEngine::restyleMaximaPlotScript(
            maximaGp, theme, QStringLiteral("/tmp/restyle.svg"), QStringLiteral("svg"), 700, 420);
        QVERIFY(!restyled.contains(QStringLiteral("GNUTERM")));
        QVERIFY(restyled.contains(QStringLiteral("set terminal svg size 700,420")));
        QVERIFY(restyled.contains(QStringLiteral("rgb \"#3daee9\"")));
        QVERIFY(restyled.contains(QStringLiteral("0 0")));
    }
};

QTEST_MAIN(TestGnuplotEngine)
#include "tst_gnuplotengine.moc"
