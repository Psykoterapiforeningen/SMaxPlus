#include "app/NotebookSerializer.h"
#include "app/WorkspaceManager.h"
#include "engine/PlotTrace.h"

#include <KLocalizedString>
#include <QTemporaryDir>
#include <QtTest>
#include <limits>

class TestInteractiveMath : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        KLocalizedString::setApplicationDomain(QByteArrayLiteral("smaxplus"));
    }

    void validateAndSnap()
    {
        NotebookDocument doc(nullptr);
        const auto a = QStringLiteral("a");
        for (const auto &name : {QString(), QStringLiteral("1x"), QStringLiteral("a:2"),
                                 QStringLiteral("a,b"), QStringLiteral("__smax_p"), QStringLiteral("true")}) {
            QVERIFY(!doc.configureSlider(name, -1, 1, 0.1, 0, 5));
        }
        QVERIFY(!doc.configureSlider(a, 2, 1, 0.1, 0, 5));
        QVERIFY(!doc.configureSlider(a, 0, 1, 0, 0, 5));
        QVERIFY(!doc.configureSlider(a, 0, 1, 0.5, 0, 0));
        QVERIFY(!doc.configureSlider(a, 0, 1, 0.5, std::numeric_limits<double>::infinity(), 5));
        QVERIFY(!doc.isDirty());
        QVERIFY(doc.configureSlider(a, -2, 2, 0.25, 1, 10));
        QVERIFY(doc.isDirty());
        doc.setSliderValue(a, -0.62);
        QCOMPARE(doc.sliderSettings().items.first().value, -0.5);
        doc.setSliderValue(a, 42);
        QCOMPARE(doc.sliderSettings().items.first().value, 2.0);
        QVERIFY(doc.configureSlider(a, -2, 2, 0.1, 0.3, 12));
        QCOMPARE(doc.sliders().size(), 1);
        QCOMPARE(doc.sliderSettings().items.first().value, 0.3);
        doc.setSliderValue(a, 0);
        QCOMPARE(doc.sliderSettings().items.first().value, 0.0);
        QVERIFY(doc.configureSlider(a, -0.3, 0.3, 0.1, 0.0, 10));
        QCOMPARE(doc.sliderSettings().items.first().value, 0.0);
        QVERIFY(!doc.configureSlider(a, 0, 5, 1, 10, 5));
        // M-01: when maximum < 0, snapped() must never return 0 (> maximum).
        VariableSlider negative;
        negative.name = QStringLiteral("neg");
        negative.minimum = -1.0;
        negative.maximum = -1e-13;
        negative.step = 0.5 - 1e-13;
        negative.value = -0.5;
        negative.speed = 10;
        QVERIFY(negative.valid());
        const double snappedNeg = negative.snapped(-2e-13);
        QVERIFY(snappedNeg >= negative.minimum && snappedNeg <= negative.maximum);
        doc.removeSlider(a);
        QVERIFY(doc.sliders().isEmpty());
    }

    void dependencies()
    {
        NotebookDocument doc(nullptr);
        auto *cells = doc.cellModel();
        for (const auto &input : {QStringLiteral("f(x) := a*sin(b*x)+c;"), QStringLiteral("d : f(2);"),
                                  QStringLiteral("d^2"), QStringLiteral("ab + aa + /* a */ 4"),
                                  QStringLiteral("g(a) := a^2;"), QStringLiteral("print(\"a\")")}) {
            doc.addMathCell();
            cells->updateInput(cells->rowCount() - 1, input);
        }
        doc.addPlotCell();
        cells->updatePlotField(6, QStringLiteral("expressions"), QStringLiteral("${f(x)}"));
        doc.addPlotCell();
        cells->updatePlotField(7, QStringLiteral("title"), QStringLiteral("value = ${d}"));
        doc.addMarkdownCell();
        cells->updateInput(8, QStringLiteral("a"));
        const auto affected = SliderSettings::dependentCells(cells->cells(), QStringLiteral("a"));
        const QSet<QString> expected{cells->cellAt(0)->id, cells->cellAt(1)->id, cells->cellAt(2)->id,
                                     cells->cellAt(6)->id, cells->cellAt(7)->id};
        QCOMPARE(affected, expected);
    }

    void roundTripAndNoImplicitExecution()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        AppSettings settings;
        WorkspaceManager ws(&settings);
        auto *doc = ws.createNotebook();
        const auto a = QStringLiteral("a");
        QVERIFY(doc->configureSlider(a, -2, 4, 0.25, 1.5, 7));
        doc->setAutoRecalculate(false);
        doc->cellModel()->updateInput(0, QStringLiteral("2*a"));
        auto *cell = doc->cellModel()->mutableCellAt(0);
        QVERIFY(cell);
        cell->executionCount = 1;
        cell->outputLinear = QStringLiteral("3");
        doc->setSliderValue(a, 2);
        QVERIFY(cell->outdated);
        const auto path = tmp.filePath(QStringLiteral("interactive.smax"));
        QVERIFY(ws.saveNotebook(doc, path));
        QVERIFY(!doc->isDirty());
        auto *loaded = ws.openNotebookFile(path);
        QVERIFY(loaded);
        QCOMPARE(loaded->sliderSettings(), doc->sliderSettings());
        QVERIFY(!loaded->autoRecalculate());
        QVERIFY(loaded->cellModel()->cellAt(0)->outdated);
        loaded->setAutoRecalculate(true);
        loaded->setSliderValue(a, 3);
        QTest::qWait(250);
        QVERIFY(!loaded->maximaRunning());
        QVERIFY(loaded->cellModel()->cellAt(0)->outdated);

        SerializedNotebook snapshot;
        QVERIFY(NotebookSerializer::loadFromFile(path, &snapshot));
        const auto recovery = tmp.filePath(QStringLiteral("recovery.smax"));
        QVERIFY(NotebookSerializer::saveRecovery(recovery, snapshot, path, nullptr));
        SerializedNotebook recovered;
        QVERIFY(NotebookSerializer::loadFromFile(recovery, &recovered));
        QCOMPARE(recovered.sliders, snapshot.sliders);
        QVERIFY(NotebookSerializer::fromJson(R"({"cells":[]})", &recovered));
        QVERIFY(recovered.sliders.items.isEmpty());
        QVERIFY(NotebookSerializer::fromJson(R"({"cells":[],"sliders":[{"name":"a:2","minimum":0,"maximum":1,"value":1,"step":1,"speed":5}]})", &recovered));
        QVERIFY(recovered.sliders.items.isEmpty());
    }

    void traceGeometry()
    {
        // The small horizontal legend stroke is not part of the curve.
        const QByteArray svg = R"(<svg viewBox="0 0 100 100">
            <g id="gnuplot_plot_1"><path d="M75,20 L85,20 M10,10 L30,50 L50,90 L70,50 L90,10"/></g>
            <g id="gnuplot_plot_2"><path d="M10,30 L50,30 L90,30"/></g></svg>)";
        const auto trace = PlotTrace::fromSvg(svg, QRectF(-2, -1, 4, 2), QRectF(10, 10, 80, 80));
        const auto point = trace.at(0.5, 0.88);
        QCOMPARE(point.value(QStringLiteral("x")).toDouble(), 0.0);
        QCOMPARE(point.value(QStringLiteral("y")).toDouble(), -1.0);
        QVERIFY(trace.at(0.05, 0.5).isEmpty());
        QStringList kinds;
        for (const auto &marker : trace.markers()) kinds << marker.toMap().value(QStringLiteral("kind")).toString();
        QCOMPARE(kinds.count(QStringLiteral("root")), 2);
        QCOMPARE(kinds.count(QStringLiteral("minimum")), 1);
        QCOMPARE(kinds.count(QStringLiteral("intersection")), 2);
        QCOMPARE(kinds.size(), 5);
    }

    void tangentAndDiscontinuity()
    {
        // y = x^2 sampled either side of x = 0. The two middle samples
        // bracket a minimum touching the axis between the samples.
        const QByteArray svg = R"(<svg viewBox="0 0 100 100">
            <g id="gnuplot_plot_1"><path d="M20,5 L40,45 L60,45 L80,5"/></g></svg>)";
        const QRectF axes(0, 0, 100, 100);
        const QRectF range(-5, -10, 10, 20);
        const auto trace = PlotTrace::fromSvg(svg, range, axes);
        QCOMPARE(trace.markers().size(), 2);
        QSet<QString> kinds;
        for (const auto &point : trace.markers()) {
            const auto marker = point.toMap();
            kinds.insert(marker.value(QStringLiteral("kind")).toString());
            QVERIFY(std::abs(marker.value(QStringLiteral("x")).toDouble()) < 1e-8);
            QVERIFY(std::abs(marker.value(QStringLiteral("y")).toDouble()) < 1e-8);
        }
        QVERIFY(kinds.contains(QStringLiteral("minimum")));
        QVERIFY(kinds.contains(QStringLiteral("root")));

        const QByteArray split = R"(<svg viewBox="0 0 100 100">
            <g id="gnuplot_plot_1"><path d="M0,60 L25,70 L49,100 M51,0 L75,30 L100,40"/></g></svg>)";
        const auto broken = PlotTrace::fromSvg(split, range, axes);
        QVERIFY(broken.markers().isEmpty());
        QVERIFY(broken.at(0.5, 0.5).isEmpty());
        QVERIFY(!broken.at(0.25, 0.5).isEmpty());
    }

    void liveTrace()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("gnuplot")).isEmpty()) QSKIP("Gnuplot unavailable");
        AppSettings settings;
        settings.setGnuplotPath(QStandardPaths::findExecutable(QStringLiteral("gnuplot")));
        NotebookDocument doc(&settings);
        const auto id = doc.addPlotCell();
        doc.cellModel()->updatePlotField(0, QStringLiteral("expressions"), QStringLiteral("sin(x), cos(x)"));
        doc.renderPlotCell(0);
        QTRY_VERIFY_WITH_TIMEOUT(!doc.plotMarkers(id).isEmpty(), 10000);
        QSet<QString> kinds;
        for (const auto &marker : doc.plotMarkers(id)) {
            const auto map = marker.toMap();
            kinds.insert(map.value(QStringLiteral("kind")).toString());
            QVERIFY(!doc.tracePlot(id, map.value(QStringLiteral("u")).toDouble(),
                                   map.value(QStringLiteral("v")).toDouble()).isEmpty());
        }
        QCOMPARE(kinds.size(), 4);
    }

    void changesDuringEvaluation()
    {
        const auto maxima = QStandardPaths::findExecutable(QStringLiteral("maxima"));
        if (maxima.isEmpty()) QSKIP("Maxima unavailable");
        AppSettings settings;
        settings.setMaximaPath(maxima);
        settings.setPreferFloatOutput(false);
        NotebookDocument doc(&settings);
        const auto a = QStringLiteral("a");
        doc.addMathCell();
        doc.cellModel()->updateInput(0, QStringLiteral("a:42;"));
        doc.addMathCell();
        doc.cellModel()->updateInput(1, QStringLiteral("2*a;"));
        QSignalSpy finished(&doc, &NotebookDocument::cellEvaluationFinished);
        doc.evaluateAll();
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 2, 15000);
        const auto result = [&doc]() { return doc.cellModel()->cellAt(1)->outputLinear; };
        QCOMPARE(result(), QStringLiteral("84"));
        QVERIFY(doc.configureSlider(a, 0, 100, 1, 5, 30));
        doc.evaluateCell(1);
        // A whole burst arrives before the first result is delivered.
        for (int i = 0; i < 500; ++i) doc.setSliderValue(a, i % 100);
        QVERIFY(doc.cellModel()->cellAt(1)->outdated);
        QTRY_COMPARE_WITH_TIMEOUT(result(), QStringLiteral("198"), 10000);
        QCOMPARE(finished.size(), 4);
        QVERIFY(!doc.cellModel()->cellAt(1)->outdated);
        doc.removeSlider(a);
        QTRY_COMPARE_WITH_TIMEOUT(result(), QStringLiteral("84"), 10000);
        QCOMPARE(finished.size(), 5);
        doc.clearOutputs();
        QVERIFY(doc.configureSlider(a, 0, 100, 1, 5, 30));
        QTest::qWait(250);
        QCOMPARE(finished.size(), 5);
        QVERIFY(!doc.cellModel()->cellAt(1)->outdated);
        QVERIFY(result().isEmpty());
    }

    void liveInlineAndLinkedPlots()
    {
        const auto maxima = QStandardPaths::findExecutable(QStringLiteral("maxima"));
        const auto gnuplot = QStandardPaths::findExecutable(QStringLiteral("gnuplot"));
        if (maxima.isEmpty() || gnuplot.isEmpty()) QSKIP("Maxima or Gnuplot unavailable");
        AppSettings settings;
        settings.setMaximaPath(maxima);
        settings.setGnuplotPath(gnuplot);
        NotebookDocument doc(&settings);
        const auto a = QStringLiteral("a");
        QVERIFY(doc.configureSlider(a, 0, 5, 0.1, 1, 10));
        auto *cells = doc.cellModel();
        const auto math = doc.addMathCell();
        cells->updateInput(0, QStringLiteral("plot2d(a*sin(x), [x,-5,5]);"));
        doc.evaluateCell(0);
        QTRY_VERIFY_WITH_TIMEOUT(!doc.plotMarkers(math).isEmpty(), 15000);
        const int revision = cells->cellAt(0)->capturedPlotRevision;
        doc.setSliderValue(a, 2.5);
        QTRY_VERIFY_WITH_TIMEOUT(cells->cellAt(0)->capturedPlotRevision > revision, 10000);
        QVERIFY(!cells->cellAt(0)->outdated);
        const auto linked = doc.extractMaximaPlotToCell(0);
        QVERIFY(!linked.isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(!doc.plotMarkers(linked).isEmpty(), 10000);
        const int plotRevision = cells->cellAt(1)->plotRevision;
        doc.setSliderValue(a, 4);
        QVERIFY(cells->cellAt(1)->outdated);
        QTRY_VERIFY_WITH_TIMEOUT(cells->cellAt(1)->plotRevision > plotRevision, 10000);
        QVERIFY(!cells->cellAt(1)->outdated);
        QCOMPARE(cells->cellAt(1)->boundPlotScript, cells->cellAt(0)->capturedPlotScript);
    }

    void liveSliders()
    {
        const auto maxima = QStandardPaths::findExecutable(QStringLiteral("maxima"));
        const auto gnuplot = QStandardPaths::findExecutable(QStringLiteral("gnuplot"));
        if (maxima.isEmpty() || gnuplot.isEmpty()) QSKIP("Maxima or Gnuplot unavailable");
        AppSettings settings;
        settings.setMaximaPath(maxima);
        settings.setGnuplotPath(gnuplot);
        settings.setPreferFloatOutput(false);
        NotebookDocument doc(&settings);
        auto *cells = doc.cellModel();
        for (const auto &name : {QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}) {
            QVERIFY(doc.configureSlider(name, 0, 20, 1, 1, 10));
        }
        for (const auto &input : {QStringLiteral("f(x) := a*sin(b*x)+c;"), QStringLiteral("d: f(%pi/2);"),
                                  QStringLiteral("d+1;"), QStringLiteral("42;")}) {
            doc.addMathCell();
            cells->updateInput(cells->rowCount() - 1, input);
        }
        doc.addPlotCell();
        cells->updatePlotField(4, QStringLiteral("expressions"), QStringLiteral("${f(x)}"));
        cells->updatePlotField(4, QStringLiteral("title"), QStringLiteral("a = ${a}"));
        QSignalSpy plots(&doc, &NotebookDocument::plotUpdated);
        QSignalSpy evals(&doc, &NotebookDocument::cellEvaluationFinished);
        doc.evaluateAll();
        QTRY_COMPARE_WITH_TIMEOUT(plots.size(), 1, 15000);
        QCOMPARE(cells->cellAt(2)->outputLinear, QStringLiteral("3"));
        QVERIFY2(cells->cellAt(4)->plotError.isEmpty(), qPrintable(cells->cellAt(4)->plotError));
        const auto previousImage = cells->cellAt(4)->plotSvgPath;
        doc.setAutoRecalculate(false);
        const auto a = QStringLiteral("a");
        doc.setSliderValue(a, 3);
        QTest::qWait(200);
        QCOMPARE(evals.size(), 4);
        QVERIFY(cells->cellAt(2)->outdated);
        QVERIFY(cells->cellAt(4)->outdated);
        QVERIFY(!cells->cellAt(3)->outdated);
        doc.setAutoRecalculate(true);
        for (int i = 0; i < 1000; ++i) doc.setSliderValue(a, i % 10);
        QTRY_COMPARE_WITH_TIMEOUT(plots.size(), 2, 15000);
        QCOMPARE(evals.size(), 7);
        // Keep the displayed frame readable while the next SVG is produced.
        QVERIFY(previousImage != cells->cellAt(4)->plotSvgPath);
        QVERIFY(QFileInfo::exists(previousImage));
        QCOMPARE(cells->cellAt(2)->outputLinear, QStringLiteral("11"));
        QVERIFY(!cells->cellAt(2)->outdated);
        QVERIFY(!cells->cellAt(4)->outdated);
        QVERIFY(cells->cellAt(4)->plotGeneratedScript.contains(QStringLiteral("a = 9")));
        cells->updateInput(2, QStringLiteral("a+200;"));
        doc.setSliderValue(a, 6);
        QTRY_COMPARE_WITH_TIMEOUT(plots.size(), 3, 15000);
        QCOMPARE(cells->cellAt(2)->outputLinear, QStringLiteral("11"));
        QVERIFY(cells->cellAt(2)->outdated);
        doc.evaluateCell(2);
        QTRY_COMPARE_WITH_TIMEOUT(cells->cellAt(2)->outputLinear, QStringLiteral("206"), 10000);
        QVERIFY(!cells->cellAt(2)->outdated);
    }
};

QTEST_MAIN(TestInteractiveMath)
#include "tst_interactivemath.moc"
