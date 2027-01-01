#include "engine/GnuplotEngine.h"

#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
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

    void testDefaultGnuplotVsBreezeStyling()
    {
        QCOMPARE(GnuplotEngine::resolveUseBreezeStyle(QStringLiteral("breeze"), false), true);
        QCOMPARE(GnuplotEngine::resolveUseBreezeStyle(QStringLiteral("breeze_light"), false), true);
        QCOMPARE(GnuplotEngine::resolveUseBreezeStyle(QStringLiteral("breeze_dark"), false), true);
        QCOMPARE(GnuplotEngine::resolveUseBreezeStyle(QStringLiteral("gnuplot"), true), false);
        QCOMPARE(GnuplotEngine::resolveUseBreezeStyle(QStringLiteral("auto"), true), true);
        QCOMPARE(GnuplotEngine::resolveUseBreezeStyle(QStringLiteral("auto"), false), false);

        QCOMPARE(GnuplotEngine::resolvePlotStyle(QStringLiteral("auto"), QStringLiteral("gnuplot")),
                 QStringLiteral("gnuplot"));
        QCOMPARE(GnuplotEngine::resolvePlotStyle(QStringLiteral("auto"), QStringLiteral("breeze_dark")),
                 QStringLiteral("breeze_dark"));
        QCOMPARE(GnuplotEngine::resolvePlotStyle(QStringLiteral("breeze_light"), QStringLiteral("gnuplot")),
                 QStringLiteral("breeze_light"));

        const GnuplotTheme lightT = GnuplotEngine::resolveThemeForStyle(QStringLiteral("breeze_light"), GnuplotTheme{});
        QVERIFY(lightT.useBreezeStyle);
        QCOMPARE(lightT.background.name(), QStringLiteral("#fcfcfc"));
        QCOMPARE(lightT.foreground.name(), QStringLiteral("#232629"));

        const GnuplotTheme darkT = GnuplotEngine::resolveThemeForStyle(QStringLiteral("breeze_dark"), GnuplotTheme{});
        QVERIFY(darkT.useBreezeStyle);
        QCOMPARE(darkT.background.name(), QStringLiteral("#232629"));
        QCOMPARE(darkT.foreground.name(), QStringLiteral("#eff0f1"));

        const GnuplotTheme gpT = GnuplotEngine::resolveThemeForStyle(QStringLiteral("gnuplot"), darkT);
        QVERIFY(!gpT.useBreezeStyle);

        GnuplotTheme customSys;
        customSys.background = QColor(QStringLiteral("#1a1c1e"));
        customSys.foreground = QColor(QStringLiteral("#e2e4e6"));
        const GnuplotTheme sysT = GnuplotEngine::resolveThemeForStyle(QStringLiteral("breeze"), customSys);
        QVERIFY(sysT.useBreezeStyle);
        QCOMPARE(sysT.background.name(), QStringLiteral("#1a1c1e"));
        QCOMPARE(sysT.foreground.name(), QStringLiteral("#e2e4e6"));

        PlotSpec spec;
        spec.mode = QStringLiteral("plot2d");
        spec.expressions = QStringLiteral("sin(x)");
        spec.title = QStringLiteral("Classic");
        spec.xLabel = QStringLiteral("t");
        spec.yLabel = QStringLiteral("y");
        spec.showGrid = true;
        spec.showLegend = true;

        GnuplotTheme classic;
        classic.useBreezeStyle = false;

        const QString script = GnuplotEngine::buildScript(
            spec, classic, QStringLiteral("/tmp/classic.svg"), QStringLiteral("svg"), 900, 500);
        QVERIFY(script.contains(QStringLiteral("set terminal svg size 900,500 dynamic enhanced background rgb \"#ffffff\"")));
        QVERIFY(!script.contains(QStringLiteral("set linetype 1 lc rgb")));
        QVERIFY(!script.contains(QStringLiteral("tc rgb")));
        QVERIFY(script.contains(QStringLiteral("set grid\n")));
        QVERIFY(!script.contains(QStringLiteral("ls 101")));

        spec.mode = QStringLiteral("plot3d");
        spec.expressions = QStringLiteral("x^2 - y^2");
        const QString script3d = GnuplotEngine::buildScript(
            spec, classic, QStringLiteral("/tmp/classic3d.svg"), QStringLiteral("svg"), 900, 500);
        QVERIFY(!script3d.contains(QStringLiteral("set palette defined")));
    }

    void testParseMaximaPlotMetadata()
    {
        const QString gp2d = QStringLiteral(
            "reset\n"
            "set xlabel \"u\"\n"
            "set ylabel \"sin(u)\"\n"
            "set grid front\n"
            "unset grid\n"
            "set xrange [-3. : 3.]\n"
            "set yrange [-1.1 : 1.1]\n"
            "plot [-3. : 3.] '-' notitle with lines lt rgb \"#0000ff\"\n"
            "0 0\n"
            "e\n");

        const MaximaPlotMetadata m2d = GnuplotEngine::parseMaximaPlot(
            QStringLiteral("plot2d(sin(u), [u, -3, 3])"), gp2d);
        QCOMPARE(m2d.mode, QStringLiteral("plot2d"));
        QVERIFY(m2d.hasStructuredExpressions);
        QCOMPARE(m2d.expressions, QStringLiteral("sin(x)"));
        QCOMPARE(m2d.xLabel, QStringLiteral("u"));
        QCOMPARE(m2d.yLabel, QStringLiteral("sin(u)"));
        QCOMPARE(m2d.xMin, -3.0);
        QCOMPARE(m2d.xMax, 3.0);
        QCOMPARE(m2d.showGrid, false);
        QCOMPARE(m2d.showLegend, false);

        const MaximaPlotMetadata mMulti = GnuplotEngine::parseMaximaPlot(
            QStringLiteral("plot2d([sin(x), cos(2*x)], [x, -5, 5])"), gp2d);
        QVERIFY(mMulti.hasStructuredExpressions);
        QCOMPARE(mMulti.expressions, QStringLiteral("sin(x), cos(2*x)"));

        const QString gp3d = QStringLiteral(
            "reset\n"
            "set xlabel \"u\"\n"
            "set ylabel \"v\"\n"
            "set zlabel \"z\"\n"
            "set xrange [-2 : 2]\n"
            "set yrange [-2 : 2]\n"
            "splot \"-\" title \"u^2-v^2\" with pm3d\n"
            "0 0 0\n"
            "e\n");
        const MaximaPlotMetadata m3d = GnuplotEngine::parseMaximaPlot(
            QStringLiteral("plot3d(u^2 - v^2, [u, -2, 2], [v, -2, 2])"), gp3d);
        QCOMPARE(m3d.mode, QStringLiteral("plot3d"));
        QVERIFY(m3d.hasStructuredExpressions);
        QCOMPARE(m3d.expressions, QStringLiteral("x^2 - y^2"));
        QCOMPARE(m3d.showLegend, true);

        const MaximaPlotMetadata mParam = GnuplotEngine::parseMaximaPlot(
            QStringLiteral("plot2d([parametric, cos(s), sin(s), [s, 0, 2*%pi]])"), gp2d);
        QCOMPARE(mParam.mode, QStringLiteral("parametric"));
        QVERIFY(mParam.hasStructuredExpressions);
        QCOMPARE(mParam.expressions, QStringLiteral("cos(t), sin(t)"));
        QVERIFY(mParam.hasTRange);

        const MaximaPlotMetadata mDisc = GnuplotEngine::parseMaximaPlot(
            QStringLiteral("plot2d([discrete, [1, 2, 3], [1, 4, 9]])"), gp2d);
        QVERIFY(!mDisc.hasStructuredExpressions);
        QVERIFY(mDisc.expressions.isEmpty());
    }

    void testExpressionQuotesAndConstantBoundaries()
    {
        QCOMPARE(GnuplotEngine::convertPowersToGnuplot(
                     QStringLiteral(R"(sprintf("%e, \"%pi^2", x) + '%pi' + x%e + x %e + %pi^2 + %e + %pi_2)")),
                 QStringLiteral(R"(sprintf("%e, \"%pi^2", x) + '%pi' + x%e + x %e + pi**2 + exp(1) + %pi_2)"));
        QCOMPARE(GnuplotEngine::splitTopLevelExpressions(QStringLiteral(R"(["\"]", x], '\\', "\",", a)")),
                 QStringList({QStringLiteral(R"(["\"]", x])"), QStringLiteral(R"('\\')"),
                              QStringLiteral(R"("\",")"), QStringLiteral("a")}));
    }

    void testMaximaPlotDomainOptions()
    {
        const MaximaPlotMetadata surface = GnuplotEngine::parseMaximaPlot(
            QStringLiteral(R"(plot3d([x+2*y, f("u\", x", y)], [xtics,0,1], [y,-3,4], [x,1,2]))"), {});
        QCOMPARE(surface.mode, QStringLiteral("plot3d"));
        QCOMPARE(surface.expressions, QStringLiteral(R"(x+2*y, f("u\", x", y))"));
        QVERIFY(surface.hasXRange);
        QCOMPARE(surface.xMin, 1.0);
        QCOMPARE(surface.xMax, 2.0);
        QVERIFY(surface.hasYRange);
        QCOMPARE(surface.yMin, -3.0);
        QCOMPARE(surface.yMax, 4.0);

        const MaximaPlotMetadata renamed = GnuplotEngine::parseMaximaPlot(
            QStringLiteral(R"(plot3d(u+f("v\", u", v), [xtics,0,1], [u,1,2], [v,3,4]))"), {});
        QCOMPARE(renamed.expressions, QStringLiteral(R"(x+f("v\", u", y))"));

        const MaximaPlotMetadata contour = GnuplotEngine::parseMaximaPlot(
            QStringLiteral("plot2d(sin(x),[x,0,1])$ contour_plot(x^2+y,[x,-2,2],[y,-1,1])$"), {});
        QCOMPARE(contour.mode, QStringLiteral("plot2d"));
        QVERIFY(!contour.hasStructuredExpressions);
        QVERIFY(contour.hasXRange);
        QCOMPARE(contour.xMin, -2.0);
        QVERIFY(contour.hasYRange);
        QCOMPARE(contour.yMax, 1.0);
    }

    void testRestyleMaximaPlotWithOverrides()
    {
        const QString maximaGp = QStringLiteral(
            "reset\n"
            "set term GNUTERM noenhanced\n"
            "set obj 1 rectangle behind from screen 0.0,0.0 to screen 1.0,1.0\n"
            "set obj 1 fc rgb \"#ffffff\" fs solid 1.0 noborder\n"
            "set xlabel \"x\"\n"
            "set ylabel \"sin(x)\"\n"
            "set size ratio 0.75\n"
            "set xrange [-3. : 3.]\n"
            "set yrange [-1.1 : 1.1]\n"
            "plot [-3. : 3.] '-' notitle with lines lt rgb \"#0000ff\"\n"
            "0 0\n"
            "e\n");

        PlotSpec overrides;
        overrides.expressions = QStringLiteral("sin(x)");
        overrides.title = QStringLiteral("Custom Sine");
        overrides.xLabel = QStringLiteral("Time (s)");
        overrides.yLabel = QStringLiteral("Signal");
        overrides.xMin = -1.5;
        overrides.xMax = 1.5;
        overrides.autoX = false;
        overrides.autoY = false;
        overrides.yMin = -2.0;
        overrides.yMax = 2.0;
        overrides.showGrid = true;
        overrides.showLegend = true;
        overrides.width = 1000;
        overrides.height = 400;

        GnuplotTheme classic;
        classic.useBreezeStyle = false;

        const QString out = GnuplotEngine::restyleMaximaPlotScript(
            maximaGp, classic, QStringLiteral("/tmp/ov.svg"), QStringLiteral("svg"), 1000, 400, &overrides);
        QVERIFY(out.contains(QStringLiteral("set terminal svg size 1000,400 dynamic enhanced background rgb \"#ffffff\"")));
        QVERIFY(out.contains(QStringLiteral("set title \"Custom Sine\"")));
        QVERIFY(out.contains(QStringLiteral("set xlabel \"Time (s)\"")));
        QVERIFY(out.contains(QStringLiteral("set ylabel \"Signal\"")));
        QVERIFY(out.contains(QStringLiteral("set xrange [-1.5:1.5]")));
        QVERIFY(out.contains(QStringLiteral("set yrange [-2:2]")));
        QVERIFY(out.contains(QStringLiteral("set grid\n")));
        QVERIFY(!out.contains(QStringLiteral("set size ratio 0.75")));
        // Inline [-3. : 3.] range stripped from plot command and notitle replaced for legend
        QVERIFY(out.contains(QStringLiteral("plot '-' title \"sin(x)\" with lines lt rgb \"#0000ff\"")));
        QVERIFY(out.contains(QStringLiteral("0 0")));
    }

    void testRejectsUnsupportedRenderInput()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString output = directory.filePath(QStringLiteral("plot.svg"));
        const GnuplotTheme theme = GnuplotEngine::breezeLightTheme();
        PlotSpec spec;
        spec.expressions = QStringLiteral("sin(x); cos(x)");
        QVERIFY(GnuplotEngine::buildScript(spec, theme, output, QStringLiteral("svg"), 600, 400).isEmpty());
        spec.expressions = QStringLiteral("sin(x)\ncos(x)");
        QVERIFY(GnuplotEngine::buildScript(spec, theme, output, QStringLiteral("svg"), 600, 400).isEmpty());

        spec.mode = QStringLiteral("script");
        spec.rawScript = QStringLiteral("print 1\nplot sin(x)");
        const QString script = GnuplotEngine::buildScript(spec, theme, output, QStringLiteral("svg"), 600, 400);
        GnuplotEngine engine;
        engine.setGnuplotExecutable(QStringLiteral("unused-gnuplot"));
        QString error;
        QVERIFY(!engine.renderScriptSync(script, output, &error));
        QVERIFY(error.contains(QStringLiteral("unsupported"), Qt::CaseInsensitive));
        QSignalSpy finished(&engine, &GnuplotEngine::renderFinished);
        engine.renderScriptAsync(QStringLiteral("plot"), script, output);
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished.front().at(1).toString(), QString());
        QCOMPARE(finished.front().at(3).toString(), error);
    }

    void testRenderDoesNotReusePreviousOutput()
    {
        const QString gnuplot = QStandardPaths::findExecutable(QStringLiteral("gnuplot"));
        if (gnuplot.isEmpty()) {
            QSKIP("gnuplot binary not found in PATH");
        }
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString outputPath = directory.filePath(QStringLiteral("previous.svg"));
        QFile output(outputPath);
        QVERIFY(output.open(QIODevice::WriteOnly));
        QVERIFY(output.write("<svg/>") > 0);
        output.close();

        GnuplotEngine engine;
        engine.setGnuplotExecutable(gnuplot);
        QSignalSpy finished(&engine, &GnuplotEngine::renderFinished);
        engine.renderScriptAsync(QStringLiteral("no-plot"), QStringLiteral("print 1\n"), outputPath);
        QTRY_COMPARE(finished.size(), 1);
        QVERIFY(finished.first().at(1).toString().isEmpty());
        QVERIFY(!finished.first().at(3).toString().isEmpty());
        QVERIFY(!QFileInfo::exists(outputPath));
    }

    void testLiveGnuplotRenderStylesAndOverrides()
    {
        const QString gpBin = QStandardPaths::findExecutable(QStringLiteral("gnuplot"));
        if (gpBin.isEmpty()) {
            QSKIP("gnuplot binary not found in PATH");
        }

        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        GnuplotEngine engine;
        engine.setGnuplotExecutable(gpBin);

        // 1. Default Gnuplot styling 2D render
        PlotSpec spec;
        spec.mode = QStringLiteral("plot2d");
        spec.expressions = QStringLiteral("sin(x), cos(x)");
        spec.title = QStringLiteral("Classic Waves");
        spec.xLabel = QStringLiteral("Angle");
        spec.yLabel = QStringLiteral("Value");
        spec.showGrid = true;
        spec.showLegend = true;

        GnuplotTheme classic;
        classic.useBreezeStyle = false;
        const QString svgClassic = dir.filePath(QStringLiteral("classic.svg"));
        const QString classicScript = GnuplotEngine::buildScript(spec, classic, svgClassic, QStringLiteral("svg"), 840, 420);
        QString err;
        QVERIFY2(engine.renderScriptSync(classicScript, svgClassic, &err), qPrintable(err));
        QVERIFY(QFileInfo(svgClassic).size() > 100);

        // 2. Maxima captured script with overrides in Default Gnuplot and Breeze styles
        const QString maximaGp = QStringLiteral(
            "reset\n"
            "set term GNUTERM noenhanced\n"
            "set obj 1 rectangle behind from screen 0.0,0.0 to screen 1.0,1.0\n"
            "set obj 1 fc rgb \"#ffffff\" fs solid 1.0 noborder\n"
            "set xlabel \"x\"\n"
            "set ylabel \"sin(x)\"\n"
            "set size ratio 0.75\n"
            "set xrange [-3. : 3.]\n"
            "set yrange [-1.1 : 1.1]\n"
            "plot [-3. : 3.] '-' notitle with lines lt rgb \"#0000ff\"\n"
            "-2.0 -0.909\n"
            "0.0 0.0\n"
            "2.0 0.909\n"
            "e\n");

        PlotSpec overrides;
        overrides.expressions = QStringLiteral("sin(x)");
        overrides.title = QStringLiteral("Overridden Maxima Plot");
        overrides.xLabel = QStringLiteral("t");
        overrides.yLabel = QStringLiteral("f(t)");
        overrides.xMin = -2.0;
        overrides.xMax = 2.0;
        overrides.autoX = false;
        overrides.autoY = true;
        overrides.showGrid = true;
        overrides.showLegend = true;
        overrides.width = 900;
        overrides.height = 450;

        const QString svgMaxClassic = dir.filePath(QStringLiteral("max_classic.svg"));
        const QString maxClassicScript = GnuplotEngine::restyleMaximaPlotScript(
            maximaGp, classic, svgMaxClassic, QStringLiteral("svg"), 900, 450, &overrides);
        QVERIFY2(engine.renderScriptSync(maxClassicScript, svgMaxClassic, &err), qPrintable(err));
        QVERIFY(QFileInfo(svgMaxClassic).size() > 100);

        GnuplotTheme breeze;
        breeze.useBreezeStyle = true;
        const QString svgMaxBreeze = dir.filePath(QStringLiteral("max_breeze.svg"));
        const QString maxBreezeScript = GnuplotEngine::restyleMaximaPlotScript(
            maximaGp, breeze, svgMaxBreeze, QStringLiteral("svg"), 900, 450, &overrides);
        QVERIFY2(engine.renderScriptSync(maxBreezeScript, svgMaxBreeze, &err), qPrintable(err));
        QVERIFY(QFileInfo(svgMaxBreeze).size() > 100);
    }

    void testLiveRenderMaximaSurface()
    {
        const QString gpBin = QStandardPaths::findExecutable(QStringLiteral("gnuplot"));
        if (gpBin.isEmpty()) {
            QSKIP("gnuplot binary not found in PATH");
        }
        GnuplotEngine engine;
        engine.setGnuplotExecutable(gpBin);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString output = directory.filePath(QStringLiteral("surface.svg"));
        const QString captured = QStringLiteral(
            "reset\n"
            "unset output\n"
            "unset multiplot\n"
            "set clip two\n"
            "set zero 0.0\n"
            "set term GNUTERM noenhanced\n"
            "set xyplane relative 0\n"
            "if (GPVAL_VERSION >= 6.0) set pm3d hidden3d border lw 0.5 lt rgb \"#000000\"\n"
            "set pm3d depthorder\n"
            "set palette model HSV functions 0.333+0.500*gray, 0.700, 1.000\n"
            "set datafile missing \"NaN\"\n"
            "splot \"-\" title \"x^2-y^2\" with pm3d\n"
            "0 0 0\n0 1 -1\n\n1 0 1\n1 1 0\ne\n");
        const QString script = GnuplotEngine::restyleMaximaPlotScript(
            captured, GnuplotEngine::breezeLightTheme(), output, QStringLiteral("svg"), 600, 400);
        QString error;
        QVERIFY2(engine.renderScriptSync(script, output, &error), qPrintable(error));
        QVERIFY(QFileInfo(output).size() > 0);
    }

    void testRestyleContinuedPlotTitles()
    {
        const QString raw = QStringLiteral(
            "set title \"alpha \\\n"
            "theta\"\n"
            "plot 'pi.dat' using 1:2, \\\n"
            "     '-' title \"%pi\"\n"
            "0 0\n"
            "e\n");
        const QString formatted = GnuplotEngine::restyleMaximaPlotScript(
            raw, GnuplotTheme{}, QStringLiteral("/tmp/alpha.svg"), QStringLiteral("svg"), 700, 420);
        QVERIFY(formatted.contains(QStringLiteral("set title \"α \\\nθ\"")));
        QVERIFY(formatted.contains(QStringLiteral("plot 'pi.dat' using 1:2, \\\n     '-' title \"π\"")));
        QVERIFY(formatted.contains(QStringLiteral("set output \"/tmp/alpha.svg\"")));
    }

    void testMaximaSymbolFormattingInPlots()
    {
        GnuplotTheme theme;
        theme.useBreezeStyle = true;

        // 1. Structured 2D plot: math expression uses Gnuplot pi, visible labels use Unicode π / α / θ
        PlotSpec spec;
        spec.mode = QStringLiteral("plot2d");
        spec.expressions = QStringLiteral("sin(%pi*x), %e^(-x)");
        spec.title = QStringLiteral("Plot of %pi and alpha");
        spec.xLabel = QStringLiteral("theta (%pi)");
        spec.yLabel = QStringLiteral("f(theta)");
        const QString gp = GnuplotEngine::buildScript(
            spec, theme, QStringLiteral("/tmp/sym.svg"), QStringLiteral("svg"), 800, 480);
        QVERIFY(gp.contains(QStringLiteral("set title \"Plot of π and α\"")));
        QVERIFY(gp.contains(QStringLiteral("set xlabel \"θ (π)\"")));
        QVERIFY(gp.contains(QStringLiteral("set ylabel \"f(θ)\"")));
        QVERIFY(gp.contains(QStringLiteral("sin(pi*x) with lines lt 1 title \"sin(π*x)\"")));
        QVERIFY(gp.contains(QStringLiteral("exp(1)**(-x) with lines lt 2 title \"e^(-x)\"")));

        // 2. Raw user script mode formats quoted strings while preserving set format / expressions
        PlotSpec scriptSpec;
        scriptSpec.mode = QStringLiteral("script");
        scriptSpec.rawScript = QStringLiteral(
            "set format y \"%.2e\"\n"
            "set title \"Custom %pi\"\n"
            "plot sin(pi*x) title \"sin(%pi*x)\"\n");
        const QString rawGp = GnuplotEngine::buildScript(
            scriptSpec, theme, QStringLiteral("/tmp/raw.svg"), QStringLiteral("svg"), 800, 480);
        QVERIFY(rawGp.contains(QStringLiteral("set format y \"%.2e\"")));
        QVERIFY(rawGp.contains(QStringLiteral("set title \"Custom π\"")));
        QVERIFY(rawGp.contains(QStringLiteral("title \"sin(π*x)\"")));

        // 3. Restyled Maxima captured plot script formats pass-through titles and legends
        const QString maximaGp = QStringLiteral(
            "reset\n"
            "set term GNUTERM noenhanced\n"
            "set xlabel \"%pi x\"\n"
            "set title \"Test %pi and %e\"\n"
            "plot [-3:3] '-' title \"sin(%pi*x)\" with lines lt rgb \"#0000ff\"\n"
            "0 0\n"
            "e\n");
        const QString restyled = GnuplotEngine::restyleMaximaPlotScript(
            maximaGp, theme, QStringLiteral("/tmp/restyle_sym.svg"), QStringLiteral("svg"), 700, 420);
        QVERIFY(restyled.contains(QStringLiteral("set xlabel \"π x\"")));
        QVERIFY(restyled.contains(QStringLiteral("set title \"Test π and e\"")));
        QVERIFY(restyled.contains(QStringLiteral("'-' title \"sin(π*x)\"")));

        // 4. Disabling formatSymbols preserves raw Maxima symbols in labels and legends
        GnuplotTheme rawTheme = theme;
        rawTheme.formatSymbols = false;
        const QString gpRaw = GnuplotEngine::buildScript(
            spec, rawTheme, QStringLiteral("/tmp/sym_raw.svg"), QStringLiteral("svg"), 800, 480);
        QVERIFY(gpRaw.contains(QStringLiteral("set title \"Plot of %pi and alpha\"")));
        QVERIFY(gpRaw.contains(QStringLiteral("title \"sin(%pi*x)\"")));
        const QString restyledRaw = GnuplotEngine::restyleMaximaPlotScript(
            maximaGp, rawTheme, QStringLiteral("/tmp/restyle_raw.svg"), QStringLiteral("svg"), 700, 420);
        QVERIFY(restyledRaw.contains(QStringLiteral("set xlabel \"%pi x\"")));
        QVERIFY(restyledRaw.contains(QStringLiteral("'-' title \"sin(%pi*x)\"")));
    }

    void testNestedCommentsInMaximaPlotCall()
    {
        const QString cmd = QStringLiteral(
            "plot2d(sin(x), [x, -3, 3]); /* outer /* inner */ plot2d(cos(x), [x, -1, 1]) */");
        const MaximaPlotMetadata meta = GnuplotEngine::parseMaximaPlot(cmd, QString());
        QVERIFY(meta.hasStructuredExpressions);
        QCOMPARE(meta.mode, QStringLiteral("plot2d"));
        QCOMPARE(meta.expressions, QStringLiteral("sin(x)"));
    }

    void testAsyncFailedToStartSingleEmission()
    {
        GnuplotEngine engine;
        engine.setGnuplotExecutable(QStringLiteral("/nonexistent/smaxplus-gnuplot-missing"));
        QSignalSpy spy(&engine, &GnuplotEngine::renderFinished);

        PlotSpec spec;
        spec.expressions = QStringLiteral("sin(x)");
        const QString validScript = GnuplotEngine::buildScript(
            spec, GnuplotTheme{}, QStringLiteral("/tmp/none.svg"), QStringLiteral("svg"));
        engine.renderScriptAsync(QStringLiteral("req-missing"), validScript, QStringLiteral("/tmp/none.svg"));
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 3000);

        // Wait briefly to ensure no duplicate renderFinished emission occurs
        QTest::qWait(100);
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toString(), QStringLiteral("req-missing"));
        QVERIFY(spy.at(0).at(3).toString().contains(QStringLiteral("Failed to launch Gnuplot")));
    }

    void testBoundedPreviewQueue()
    {
        const QString gnuplot = QStandardPaths::findExecutable(QStringLiteral("gnuplot"));
        if (gnuplot.isEmpty()) QSKIP("gnuplot binary not found in PATH");
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        GnuplotEngine engine;
        QSignalSpy finished(&engine, &GnuplotEngine::renderFinished);
        engine.setGnuplotExecutable(gnuplot);
        auto request = [&](const QString &id, const QString &name) {
            const QString path = directory.filePath(name + QStringLiteral(".svg"));
            const QString script = GnuplotEngine::buildScript(PlotSpec{}, GnuplotTheme{}, path, QStringLiteral("svg"));
            engine.renderScriptAsync(id, script, path);
            return script;
        };
        // Fill the queue before the event loop delivers any process completions.
        request(QStringLiteral("a"), QStringLiteral("a"));
        request(QStringLiteral("b"), QStringLiteral("b"));
        request(QStringLiteral("c"), QStringLiteral("old"));
        request(QStringLiteral("d"), QStringLiteral("d"));
        engine.setGnuplotExecutable(directory.filePath(QStringLiteral("missing-gnuplot")));
        const QString replacement = request(QStringLiteral("c"), QStringLiteral("new"));
        engine.setGnuplotExecutable(gnuplot);
        request(QStringLiteral("e"), QStringLiteral("e"));
        engine.cancelRender(QStringLiteral("d"));
        QCOMPARE(engine.findChildren<QProcess *>().size(), 2);
        engine.cancelRender(QStringLiteral("a"));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 3, 10000);
        QStringList ids;
        for (const auto &result : finished) {
            const QString id = result.at(0).toString();
            ids.append(id);
            if (id == QStringLiteral("c")) {
                QCOMPARE(result.at(2).toString(), replacement);
                QVERIFY(result.at(3).toString().contains(QStringLiteral("Failed to launch Gnuplot")));
            } else {
                QVERIFY2(result.at(3).toString().isEmpty(), qPrintable(result.at(3).toString()));
            }
        }
        ids.sort();
        QCOMPARE(ids, QStringList({QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("e")}));
    }

    void testAsyncTimeoutSupersedeAndDestructorCleanup()
    {
#ifdef Q_OS_WIN
        QSKIP("POSIX shell helper script test is Unix-only");
#else
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        const QString hangScript = dir.filePath(QStringLiteral("hang.sh"));
        {
            QFile f(hangScript);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write("#!/bin/sh\nsleep 10\n");
            f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        }

        // 1. Timeout kills hanging process and emits renderFinished once
        {
            GnuplotEngine engine;
            engine.setGnuplotExecutable(hangScript);
            engine.setRenderTimeoutMs(150);
            QSignalSpy spy(&engine, &GnuplotEngine::renderFinished);

            PlotSpec spec;
            spec.expressions = QStringLiteral("sin(x)");
            const QString outPath = dir.filePath(QStringLiteral("out1.svg"));
            const QString validScript = GnuplotEngine::buildScript(spec, GnuplotTheme{}, outPath, QStringLiteral("svg"));
            QElapsedTimer elapsed;
            elapsed.start();
            engine.renderScriptAsync(QStringLiteral("hang-1"), validScript, outPath);
            QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 3000);
            QVERIFY(elapsed.elapsed() < 3000);
            QCOMPARE(spy.at(0).at(0).toString(), QStringLiteral("hang-1"));
            QCOMPARE(spy.at(0).at(3).toString(), QStringLiteral("Gnuplot timed out."));

            QTest::qWait(100);
            QCOMPARE(spy.count(), 1);
        }

        // 2. Superseding an active request reaps the old process without double-emitting
        {
            GnuplotEngine engine;
            engine.setGnuplotExecutable(hangScript);
            engine.setRenderTimeoutMs(5000);
            QSignalSpy spy(&engine, &GnuplotEngine::renderFinished);

            PlotSpec spec;
            spec.expressions = QStringLiteral("sin(x)");
            const QString dup1Path = dir.filePath(QStringLiteral("dup1.svg"));
            const QString dup2Path = dir.filePath(QStringLiteral("dup2.svg"));
            engine.renderScriptAsync(QStringLiteral("dup"),
                                     GnuplotEngine::buildScript(spec, GnuplotTheme{}, dup1Path, QStringLiteral("svg")),
                                     dup1Path);
            engine.setGnuplotExecutable(QStringLiteral("/nonexistent/smaxplus-gnuplot-missing"));
            engine.renderScriptAsync(QStringLiteral("dup"),
                                     GnuplotEngine::buildScript(spec, GnuplotTheme{}, dup2Path, QStringLiteral("svg")),
                                     dup2Path);

            QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 3000);
            QTest::qWait(100);
            QCOMPARE(spy.count(), 1);
            QVERIFY(spy.at(0).at(3).toString().contains(QStringLiteral("Failed to launch Gnuplot")));
        }

        // 3. Destroying GnuplotEngine with multiple active processes does not crash or emit signals
        {
            int signalCount = 0;
            QElapsedTimer elapsed;
            {
                GnuplotEngine engine;
                engine.setGnuplotExecutable(hangScript);
                engine.setRenderTimeoutMs(10000);
                QObject::connect(&engine, &GnuplotEngine::renderFinished, [&signalCount]() {
                    ++signalCount;
                });
                PlotSpec spec;
                spec.expressions = QStringLiteral("sin(x)");
                const QString aPath = dir.filePath(QStringLiteral("a.svg"));
                const QString bPath = dir.filePath(QStringLiteral("b.svg"));
                const QString cPath = dir.filePath(QStringLiteral("c.svg"));
                engine.renderScriptAsync(QStringLiteral("a"), GnuplotEngine::buildScript(spec, GnuplotTheme{}, aPath, QStringLiteral("svg")), aPath);
                engine.renderScriptAsync(QStringLiteral("b"), GnuplotEngine::buildScript(spec, GnuplotTheme{}, bPath, QStringLiteral("svg")), bPath);
                engine.renderScriptAsync(QStringLiteral("c"), GnuplotEngine::buildScript(spec, GnuplotTheme{}, cPath, QStringLiteral("svg")), cPath);
                elapsed.start();
            }
            QVERIFY(elapsed.elapsed() < 3000);
            QCOMPARE(signalCount, 0);
        }
#endif
    }

    void testLargeMaximaInlineData()
    {
        const QString data = QStringLiteral("  1.0  2.0  3.0\n").repeated(10000);
        const QString commands = QStringLiteral("set title \"data\"\nplot '-' title \"x\" with lines\n");
        QString script = QStringLiteral("reset\n") + commands + data + QStringLiteral("e\nunset output\n");
        script.replace(QStringLiteral("\n"), QStringLiteral("\r\n"));
        const auto meta = GnuplotEngine::parseMaximaPlot(QStringLiteral("plot2d(x,[x,0,1])"), script);
        QCOMPARE(meta.title, QStringLiteral("data"));
        QCOMPARE(GnuplotEngine::cleanMaximaRawScript(script), commands + data + QStringLiteral("e"));
        const auto styled = GnuplotEngine::restyleMaximaPlotScript(script, GnuplotTheme{}, QStringLiteral("result.svg"));
        QVERIFY(styled.contains(data + QStringLiteral("e\n")));
        QCOMPARE(styled.count(QStringLiteral("unset output")), 1);
        QVERIFY(!styled.contains(u'\r'));
    }

    void testHighSampleResolution()
    {
        PlotSpec spec;
        QVERIFY2(spec.samples >= 1000,
                 qPrintable(QStringLiteral("Expected default PlotSpec::samples >= 1000, got %1").arg(spec.samples)));
        spec.expressions = QStringLiteral("sin(x)");
        spec.xMin = 0.0;
        spec.xMax = 1000.0;

        const QString defaultScript = GnuplotEngine::buildScript(
            spec, GnuplotTheme{}, QStringLiteral("/tmp/s1.svg"), QStringLiteral("svg"));
        QVERIFY(defaultScript.contains(QStringLiteral("set samples %1").arg(spec.samples)));

        spec.samples = 10000;
        const QString highScript = GnuplotEngine::buildScript(
            spec, GnuplotTheme{}, QStringLiteral("/tmp/s2.svg"), QStringLiteral("svg"));
        QVERIFY(highScript.contains(QStringLiteral("set samples 10000")));

        spec.samples = 50000;
        const QString clampedHigh = GnuplotEngine::buildScript(
            spec, GnuplotTheme{}, QStringLiteral("/tmp/s3.svg"), QStringLiteral("svg"));
        QVERIFY(clampedHigh.contains(QStringLiteral("set samples 20000")));

        spec.samples = 5;
        const QString clampedLow = GnuplotEngine::buildScript(
            spec, GnuplotTheme{}, QStringLiteral("/tmp/s4.svg"), QStringLiteral("svg"));
        QVERIFY(clampedLow.contains(QStringLiteral("set samples 30")));
    }

    void testOnlyActiveLabelsUseMaxima()
    {
        PlotSpec spec;
        spec.zLabel = QStringLiteral("hidden ${zScale}");
        spec.title = QStringLiteral("literal \\${name}");
        QVERIFY(!GnuplotEngine::hasMaximaPlaceholders(spec));
        const auto script = GnuplotEngine::buildScript(spec, {}, QStringLiteral("/tmp/plot.svg"));
        QVERIFY(script.contains(QStringLiteral("literal ${name}")));
        QVERIFY(!script.contains(QStringLiteral("hidden")));

        spec.mode = QStringLiteral("plot3d");
        QCOMPARE(GnuplotEngine::extractPlotSpecPlaceholders(spec), QStringList{QStringLiteral("zScale")});
        QString error;
        QVERIFY(GnuplotEngine::buildScript(spec, {}, QStringLiteral("/tmp/plot.svg"),
                                           QStringLiteral("svg"), 760, 440, {}, &error).isEmpty());
        QVERIFY(error.contains(QStringLiteral("zScale")));
    }

    void testMaximaPlaceholderHelpers()
    {
        // 1. Extraction with commas, nested braces, deduplication, and escaped \${
        const QStringList extracted = GnuplotEngine::extractMaximaPlaceholders(
            QStringLiteral("${a}*sin(x) + ${diff(f(x), x)} + ${a} + \\${literal} + ${cardinality({1, 2})}"));
        QCOMPARE(extracted, QStringList({
            QStringLiteral("a"),
            QStringLiteral("diff(f(x), x)"),
            QStringLiteral("cardinality({1, 2})"),
        }));

        // 2. PlotSpec extraction skips raw script mode
        PlotSpec scriptSpec;
        scriptSpec.mode = QStringLiteral("script");
        scriptSpec.rawScript = QStringLiteral("plot ${a}*sin(x)\n");
        scriptSpec.title = QStringLiteral("Title ${a}");
        QVERIFY(!GnuplotEngine::hasMaximaPlaceholders(scriptSpec));

        // 3. Legend delimiter stripping
        QCOMPARE(GnuplotEngine::stripPlaceholderDelimiters(QStringLiteral("${a}*sin(x) + ${f(x)}")),
                 QStringLiteral("a*sin(x) + f(x)"));
        QCOMPARE(GnuplotEngine::stripPlaceholderDelimiters(QStringLiteral("\\${raw}")),
                 QStringLiteral("${raw}"));

        // 4. Maxima-to-Gnuplot expression translation (fractions, powers, constants, functions, bigfloats)
        QCOMPARE(GnuplotEngine::maximaExprToGnuplot(QStringLiteral("1/2*x^2 + %pi")),
                 QStringLiteral("1.0/2*x**2 + pi"));
        QCOMPARE(GnuplotEngine::maximaExprToGnuplot(QStringLiteral("ceiling(x) + signum(x) + 1.5b-3")),
                 QStringLiteral("ceil(x) + sgn(x) + 1.5e-3"));

        QCOMPARE(GnuplotEngine::maximaExprToGnuplot(QStringLiteral("1.2b-3/2")),
                 QStringLiteral("1.2e-3/2"));

        QCOMPARE(GnuplotEngine::splitTopLevelExpressions(QStringLiteral("${'x}, ${f(x)}")),
                 QStringList({QStringLiteral("${'x}"), QStringLiteral("${f(x)}")}));

        // 5. splitTopLevelExpressions preserves commas inside ${...}
        const QStringList split = GnuplotEngine::splitTopLevelExpressions(
            QStringLiteral("${diff(f(x), x)}, ${g(x, y)}, cos(x)"));
        QCOMPARE(split, QStringList({
            QStringLiteral("${diff(f(x), x)}"),
            QStringLiteral("${g(x, y)}"),
            QStringLiteral("cos(x)"),
        }));

        // 6. Substitution preserves operator precedence in expressions and raw text in labels
        const QHash<QString, QString> resolved = {
            {QStringLiteral("a"), QStringLiteral("x+1")},
            {QStringLiteral("k"), QStringLiteral("3.5")},
            {QStringLiteral("f(x)"), QStringLiteral("1/2*x^2 - 1")},
            {QStringLiteral("diff(f(x), x)"), QStringLiteral("x")},
            {QStringLiteral("p"), QStringLiteral("%pi/2")},
        };
        QCOMPARE(GnuplotEngine::substituteMaximaPlaceholders(QStringLiteral("2*${a}"), resolved, true),
                 QStringLiteral("2*(x+1)"));
        QCOMPARE(GnuplotEngine::substituteMaximaPlaceholders(QStringLiteral("${k}*sin(x)"), resolved, true),
                 QStringLiteral("3.5*sin(x)"));
        QCOMPARE(GnuplotEngine::substituteMaximaPlaceholders(QStringLiteral("Phase = ${p}"), resolved, false),
                 QStringLiteral("Phase = %pi/2"));

        // 7. buildScript substitutes expressions & titles/labels while keeping stripped user expressions in legends
        PlotSpec spec;
        spec.mode = QStringLiteral("plot2d");
        spec.expressions = QStringLiteral("${f(x)}, ${diff(f(x), x)}");
        spec.title = QStringLiteral("k = ${k}, phase = ${p}");
        spec.xLabel = QStringLiteral("x (${p})");
        spec.yLabel = QStringLiteral("y = ${k}");

        GnuplotTheme theme;
        theme.useBreezeStyle = true;
        theme.formatSymbols = true;
        const QString gp = GnuplotEngine::buildScript(
            spec, theme, QStringLiteral("/tmp/ph.svg"), QStringLiteral("svg"), 760, 440, resolved);
        QVERIFY(!gp.isEmpty());
        QVERIFY(gp.contains(QStringLiteral("set title \"k = 3.5, phase = π/2\"")));
        QVERIFY(gp.contains(QStringLiteral("set xlabel \"x (π/2)\"")));
        QVERIFY(gp.contains(QStringLiteral("set ylabel \"y = 3.5\"")));
        QVERIFY(gp.contains(QStringLiteral("(1.0/2*x**2 - 1) with lines lt 1 title \"f(x)\"")));
        QVERIFY(gp.contains(QStringLiteral("x with lines lt 2 title \"diff(f(x), x)\"")));

        // 8. Undefined symbol fails buildScript and produces a clear diagnostic
        const QHash<QString, QString> unresolved = {
            {QStringLiteral("missingVar"), QStringLiteral("missingVar")},
        };
        PlotSpec badSpec;
        badSpec.expressions = QStringLiteral("${missingVar}*sin(x)");
        QVERIFY(GnuplotEngine::buildScript(
                    badSpec, theme, QStringLiteral("/tmp/bad.svg"), QStringLiteral("svg"), 760, 440, unresolved)
                    .isEmpty());
        const QString err = GnuplotEngine::validatePlotExpression(
            GnuplotEngine::substituteMaximaPlaceholders(badSpec.expressions, unresolved, true));
        QVERIFY(err.contains(QStringLiteral("missingVar")));

        // 9. Range selector placeholders & validation
        PlotSpec rangeSpec;
        rangeSpec.mode = QStringLiteral("plot2d");
        rangeSpec.expressions = QStringLiteral("sin(x)");
        rangeSpec.xMinExpr = QStringLiteral("-${k}");
        rangeSpec.xMaxExpr = QStringLiteral("${k}");
        rangeSpec.yMinExpr = QStringLiteral("-${p}");
        rangeSpec.yMaxExpr = QStringLiteral("${p}");
        rangeSpec.tMinExpr = QStringLiteral("${ignoredT}");
        rangeSpec.autoY = true;
        QCOMPARE(GnuplotEngine::extractPlotSpecPlaceholders(rangeSpec), QStringList({QStringLiteral("k")}));

        rangeSpec.autoY = false;
        QCOMPARE(GnuplotEngine::extractPlotSpecPlaceholders(rangeSpec),
                 QStringList({QStringLiteral("k"), QStringLiteral("p")}));

        const QString rangeGp = GnuplotEngine::buildScript(
            rangeSpec, theme, QStringLiteral("/tmp/range.svg"), QStringLiteral("svg"), 760, 440, resolved);
        QVERIFY(!rangeGp.isEmpty());
        QVERIFY(rangeGp.contains(QStringLiteral("set xrange [-3.5:3.5]")));
        QVERIFY(rangeGp.contains(QStringLiteral("set yrange [-(pi/2):(pi/2)]")));

        PlotSpec paramRangeSpec;
        paramRangeSpec.mode = QStringLiteral("parametric");
        paramRangeSpec.expressions = QStringLiteral("cos(t), sin(t)");
        paramRangeSpec.tMinExpr = QStringLiteral("0");
        paramRangeSpec.tMaxExpr = QStringLiteral("2*${p}");
        QCOMPARE(GnuplotEngine::extractPlotSpecPlaceholders(paramRangeSpec), QStringList({QStringLiteral("p")}));
        const QString paramGp = GnuplotEngine::buildScript(
            paramRangeSpec, theme, QStringLiteral("/tmp/param.svg"), QStringLiteral("svg"), 760, 440, resolved);
        QVERIFY(!paramGp.isEmpty());
        QVERIFY(paramGp.contains(QStringLiteral("set trange [0:2*(pi/2)]")));

        QVERIFY(!GnuplotEngine::validatePlotRangeBound(QStringLiteral("1:2")).isEmpty());
        PlotSpec badRangeSpec;
        badRangeSpec.expressions = QStringLiteral("sin(x)");
        badRangeSpec.xMinExpr = QStringLiteral("${missingVar}");
        QVERIFY(GnuplotEngine::buildScript(
                    badRangeSpec, theme, QStringLiteral("/tmp/badrange.svg"), QStringLiteral("svg"), 760, 440, unresolved)
                    .isEmpty());
    }

    void testParametricPolarAndScriptModes()
    {
        GnuplotTheme theme;
        theme.useBreezeStyle = true;

        PlotSpec parametric;
        parametric.mode = QStringLiteral("parametric");
        parametric.expressions = QStringLiteral("cos(t), sin(t)");
        parametric.tMin = 0.0;
        parametric.tMax = 6.28;
        const QString paramScript = GnuplotEngine::buildScript(
            parametric, theme, QStringLiteral("/tmp/param.svg"), QStringLiteral("svg"), 800, 480);
        QVERIFY(paramScript.contains(QStringLiteral("set parametric")));
        QVERIFY(paramScript.contains(QStringLiteral("set trange [0:6.28]")));
        QVERIFY(paramScript.contains(QStringLiteral("cos(t), sin(t) with lines")));

        PlotSpec polar;
        polar.mode = QStringLiteral("polar");
        polar.expressions = QStringLiteral("cos(3*t)");
        polar.showGrid = true;
        const QString polarScript = GnuplotEngine::buildScript(
            polar, theme, QStringLiteral("/tmp/polar.svg"), QStringLiteral("svg"), 800, 480);
        QVERIFY(polarScript.contains(QStringLiteral("set polar")));
        QVERIFY(polarScript.contains(QStringLiteral("set grid polar")));
        QVERIFY(polarScript.contains(QStringLiteral("cos(3*t) with lines")));

        PlotSpec script;
        script.mode = QStringLiteral("script");
        script.rawScript = QStringLiteral("set title \"Raw\"\nplot sin(x) with lines\n");
        const QString scriptOut = GnuplotEngine::buildScript(
            script, GnuplotTheme{}, QStringLiteral("/tmp/raw.svg"), QStringLiteral("svg"), 800, 480);
        QVERIFY(scriptOut.contains(QStringLiteral("set terminal svg size 800,480")));
        QVERIFY(scriptOut.contains(QStringLiteral("set title \"Raw\"")));
        QVERIFY(scriptOut.contains(QStringLiteral("plot sin(x) with lines")));
        QVERIFY(scriptOut.contains(QStringLiteral("unset output")));
        QVERIFY(scriptOut.indexOf(QStringLiteral("set terminal")) < scriptOut.indexOf(QStringLiteral("plot sin(x)")));
    }

    void testEscapeCleanAndCancelHelpers()
    {
        QCOMPARE(GnuplotEngine::escapeGnuplotString(QStringLiteral("a\"b")), QStringLiteral("a\\\"b"));
        QCOMPARE(GnuplotEngine::escapeGnuplotString(QStringLiteral("a\\b")), QStringLiteral("a\\\\b"));
        QCOMPARE(GnuplotEngine::escapeGnuplotString(QStringLiteral("line1\nline2")), QStringLiteral("line1\\nline2"));
        QCOMPARE(GnuplotEngine::escapeGnuplotString(QString()), QString());

        const QString raw = QStringLiteral(
            "reset\n"
            "set term GNUTERM noenhanced\n"
            "set output \"/tmp/out.svg\"\n"
            "set title \"Kept\"\n"
            "plot sin(x) title \"sine\"\n"
            "0 0\n"
            "e\n"
            "unset output\n");
        const QString cleaned = GnuplotEngine::cleanMaximaRawScript(raw);
        QVERIFY(!cleaned.contains(QStringLiteral("set term")));
        QVERIFY(!cleaned.contains(QStringLiteral("unset output")));
        QVERIFY(!cleaned.startsWith(QStringLiteral("reset")));
        QVERIFY(cleaned.contains(QStringLiteral("set title \"Kept\"")));
        QVERIFY(cleaned.contains(QStringLiteral("plot sin(x) title \"sine\"")));
        QVERIFY(cleaned.contains(QStringLiteral("0 0")));

        // CRLF, indented unset output, and substring "unset output" inside a comment/data line
        const QString crlfRaw = QStringLiteral(
            "set term GNUTERM noenhanced\r\n"
            "set title \"CRLF\"\r\n"
            "plot '-' with lines\r\n"
            "  1 2\r\n"
            "# keep unset output substring\r\n"
            "  unset output  \r\n"
            "  3 4\r\n"
            "e\r\n"
            "unset output\r\n");
        const QString crlfCleaned = GnuplotEngine::cleanMaximaRawScript(crlfRaw);
        QVERIFY(!crlfCleaned.contains(u'\r'));
        QVERIFY(crlfCleaned.contains(QStringLiteral("set title \"CRLF\"")));
        QVERIFY(crlfCleaned.contains(QStringLiteral("# keep unset output substring")));
        QVERIFY(crlfCleaned.contains(QStringLiteral("  1 2\n")));
        QVERIFY(crlfCleaned.contains(QStringLiteral("  3 4\n")));
        QVERIFY(!crlfCleaned.contains(QStringLiteral("\n  unset output")));
        QVERIFY(!crlfCleaned.endsWith(QStringLiteral("unset output")));

        const QString restyled = GnuplotEngine::restyleMaximaPlotScript(
            crlfRaw, GnuplotTheme{}, QStringLiteral("/tmp/out.svg"));
        QVERIFY(!restyled.contains(u'\r'));
        QVERIFY(restyled.contains(QStringLiteral("# keep unset output substring")));
        QVERIFY(restyled.contains(QStringLiteral("  1 2\n  3 4\n") ) == false); // comment line sits between 1 2 and 3 4
        QVERIFY(restyled.contains(QStringLiteral("  1 2\n# keep unset output substring\n  3 4\ne\n")));
        QVERIFY(restyled.endsWith(QStringLiteral("unset output\n")));

        GnuplotEngine engine;
        QSignalSpy spy(&engine, &GnuplotEngine::renderFinished);
        engine.cancelRender(QStringLiteral("does-not-exist"));
        QCOMPARE(spy.count(), 0);
    }

    void testRestyleOverrideRangePrecision()
    {
        const QString maximaGp = QStringLiteral(
            "reset\n"
            "plot [-3:3] '-' notitle with lines lt rgb \"#0000ff\"\n"
            "0 0\n"
            "e\n");

        PlotSpec spec;
        spec.autoX = false;
        spec.autoY = false;
        spec.xMin = 1.234567890123;
        spec.xMax = 2.345678901234;
        spec.yMin = -0.123456789012;
        spec.yMax = 9.876543210987;

        const QString restyled = GnuplotEngine::restyleMaximaPlotScript(
            maximaGp, GnuplotTheme{}, QStringLiteral("/tmp/prec.svg"), QStringLiteral("svg"), 700, 420, &spec);
        QVERIFY2(restyled.contains(QStringLiteral("set xrange [1.234567890123:2.345678901234]")), qPrintable(restyled));
        QVERIFY2(restyled.contains(QStringLiteral("set yrange [-0.123456789012:9.876543210987]")), qPrintable(restyled));
    }

    void testRenderScriptSyncRemovesStaleOutputAndRejectsEmpty()
    {
#ifdef Q_OS_WIN
        QSKIP("POSIX shell helper script test is Unix-only");
#else
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString outPath = dir.filePath(QStringLiteral("out.svg"));
        const QString noopScript = dir.filePath(QStringLiteral("noop.sh"));
        {
            QFile f(noopScript);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write("#!/bin/sh\ncat >/dev/null\nexit 0\n");
            f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        }

        // Seed a stale output file; noop gnuplot exits 0 without writing anything.
        {
            QFile stale(outPath);
            QVERIFY(stale.open(QIODevice::WriteOnly | QIODevice::Truncate));
            stale.write("<svg/>");
        }

        GnuplotEngine engine;
        engine.setGnuplotExecutable(noopScript);
        const QString script = GnuplotEngine::buildScript(
            PlotSpec{}, GnuplotTheme{}, outPath, QStringLiteral("svg"), 640, 480);
        QString err;
        QVERIFY(!engine.renderScriptSync(script, outPath, &err));
        QVERIFY(!QFileInfo::exists(outPath));
#endif
    }

    void testPlotTraceRejectsInvalidViewBoxAndMissingSvg()
    {
        const QRectF bounds(-1, -1, 2, 2);
        const QRectF terminal(10, 10, 80, 80);

        const QByteArray noSvg = QByteArrayLiteral("<g id=\"gnuplot_plot_1\"><path d=\"M10,10 L50,50 L90,10\"/></g>");
        QVERIFY(PlotTrace::fromSvg(noSvg, bounds, terminal).at(0.5, 0.5).isEmpty());

        const QByteArray nanViewBox = QByteArrayLiteral(
            "<svg viewBox=\"0 0 NaN 100\"><g id=\"gnuplot_plot_1\"><path d=\"M10,10 L50,50 L90,10\"/></g></svg>");
        QVERIFY(PlotTrace::fromSvg(nanViewBox, bounds, terminal).at(0.5, 0.5).isEmpty());

        const QByteArray infViewBox = QByteArrayLiteral(
            "<svg viewBox=\"0 0 100 inf\"><g id=\"gnuplot_plot_1\"><path d=\"M10,10 L50,50 L90,10\"/></g></svg>");
        QVERIFY(PlotTrace::fromSvg(infViewBox, bounds, terminal).at(0.5, 0.5).isEmpty());
    }
};

QTEST_MAIN(TestGnuplotEngine)
#include "tst_gnuplotengine.moc"
