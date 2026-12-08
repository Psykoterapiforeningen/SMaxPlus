#include "app/AppSettings.h"
#include "app/NotebookExporter.h"
#include "app/NotebookSerializer.h"

#include <QStandardPaths>
#include <QtTest>

class TestNotebookIO : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testJsonRoundTrip()
    {
        QVector<NotebookCell> cells;

        NotebookCell md;
        md.id = QStringLiteral("c1");
        md.type = CellType::Markdown;
        md.input = QStringLiteral("# Calculus Notes");
        cells.append(md);

        NotebookCell math;
        math.id = QStringLiteral("c2");
        math.type = CellType::Math;
        math.input = QStringLiteral("integrate(x^2, x)");
        math.executionCount = 1;
        math.outputLatex = QStringLiteral("{{x^3}\\over{3}}");
        math.outputLinear = QStringLiteral("x^3/3");
        cells.append(math);

        NotebookCell plot;
        plot.id = QStringLiteral("c3");
        plot.type = CellType::Plot;
        plot.plot.mode = QStringLiteral("parametric");
        plot.plot.expressions = QStringLiteral("cos(t), sin(t)");
        plot.plot.title = QStringLiteral("Unit Circle");
        plot.plot.showGrid = true;
        cells.append(plot);

        const QByteArray json = NotebookSerializer::toJson(QStringLiteral("Physics Lab"), cells);
        SerializedNotebook loaded;
        QString err;
        QVERIFY2(NotebookSerializer::fromJson(json, &loaded, &err), qPrintable(err));
        QCOMPARE(loaded.title, QStringLiteral("Physics Lab"));
        QCOMPARE(loaded.cells.size(), 3);
        QCOMPARE(loaded.cells.at(1).outputLinear, QStringLiteral("x^3/3"));
        QCOMPARE(loaded.cells.at(2).plot.mode, QStringLiteral("parametric"));
        QCOMPARE(loaded.cells.at(2).plot.title, QStringLiteral("Unit Circle"));
    }

    void testExports()
    {
        QVector<NotebookCell> cells;
        NotebookCell math;
        math.id = QStringLiteral("m1");
        math.type = CellType::Math;
        math.input = QStringLiteral("diff(sin(x), x)");
        math.outputLatex = QStringLiteral("\\cos x");
        math.outputLinear = QStringLiteral("cos(x)");
        cells.append(math);

        const QString md = NotebookExporter::toMarkdown(QStringLiteral("Export Test"), cells);
        QVERIFY(md.contains(QStringLiteral("# Export Test")));
        QVERIFY(md.contains(QStringLiteral("```maxima")));
        QVERIFY(md.contains(QStringLiteral("\\cos x")));

        const QString tex = NotebookExporter::toLatex(QStringLiteral("Export Test"), cells);
        QVERIFY(tex.contains(QStringLiteral("\\documentclass")));
        QVERIFY(tex.contains(QStringLiteral("\\cos x")));

        const QString mac = NotebookExporter::toMaximaScript(QStringLiteral("Export Test"), cells);
        QVERIFY(mac.contains(QStringLiteral("diff(sin(x), x);")));
    }

    void testDockPanelLayoutOperations()
    {
        QStandardPaths::setTestModeEnabled(true);
        AppSettings settings;
        settings.resetPanelLayout();

        QCOMPARE(settings.visibleLeftPanelViews(), QStringList({QStringLiteral("palette"), QStringLiteral("outline")}));
        QCOMPARE(settings.visibleRightPanelViews(), QStringList({QStringLiteral("plot"), QStringLiteral("symbols")}));
        QVERIFY(settings.isViewShown(QStringLiteral("palette")));
        QVERIFY(settings.isViewShown(QStringLiteral("plot")));

        // Reorder tabs within the same left panel
        settings.moveViewToPanel(QStringLiteral("palette"), QStringLiteral("left"), 1);
        QCOMPARE(settings.visibleLeftPanelViews(), QStringList({QStringLiteral("outline"), QStringLiteral("palette")}));
        QCOMPARE(settings.activeLeftView(), QStringLiteral("palette"));

        settings.moveViewToPanel(QStringLiteral("palette"), QStringLiteral("left"), 0);
        QCOMPARE(settings.visibleLeftPanelViews(), QStringList({QStringLiteral("palette"), QStringLiteral("outline")}));

        // Reorder tabs within the right panel while "reference" is hidden
        settings.moveViewToPanel(QStringLiteral("plot"), QStringLiteral("right"), 1);
        QCOMPARE(settings.visibleRightPanelViews(), QStringList({QStringLiteral("symbols"), QStringLiteral("plot")}));
        settings.moveViewToPanel(QStringLiteral("plot"), QStringLiteral("right"), 0);
        QCOMPARE(settings.visibleRightPanelViews(), QStringList({QStringLiteral("plot"), QStringLiteral("symbols")}));

        // Move "plot" tab from right panel to left panel at visible index 1 (between palette and outline)
        settings.moveViewToPanel(QStringLiteral("plot"), QStringLiteral("left"), 1);
        QCOMPARE(settings.panelForView(QStringLiteral("plot")), QStringLiteral("left"));
        QCOMPARE(settings.visibleLeftPanelViews(), QStringList({QStringLiteral("palette"), QStringLiteral("plot"), QStringLiteral("outline")}));
        QVERIFY(!settings.visibleRightPanelViews().contains(QStringLiteral("plot")));
        QCOMPARE(settings.activeLeftView(), QStringLiteral("plot"));

        // Reorder a 3-tab panel: move first to last and last to middle
        settings.moveViewToPanel(QStringLiteral("palette"), QStringLiteral("left"), 2);
        QCOMPARE(settings.visibleLeftPanelViews(), QStringList({QStringLiteral("plot"), QStringLiteral("outline"), QStringLiteral("palette")}));
        settings.moveViewToPanel(QStringLiteral("palette"), QStringLiteral("left"), 1);
        QCOMPARE(settings.visibleLeftPanelViews(), QStringList({QStringLiteral("plot"), QStringLiteral("palette"), QStringLiteral("outline")}));

        // Toggle "symbols" off -> right panel becomes empty and auto-hides
        settings.toggleView(QStringLiteral("symbols"));
        QVERIFY(!settings.isViewShown(QStringLiteral("symbols")));
        QVERIFY(!settings.rightPanelVisible());

        // Show and focus "symbols" -> re-opens right panel
        settings.showAndFocusView(QStringLiteral("symbols"));
        QVERIFY(settings.isViewShown(QStringLiteral("symbols")));
        QVERIFY(settings.rightPanelVisible());

        settings.resetPanelLayout();
        QCOMPARE(settings.panelForView(QStringLiteral("plot")), QStringLiteral("right"));

        // Reference panel is hidden by default until explicitly opened
        QCOMPARE(settings.panelForView(QStringLiteral("reference")), QStringLiteral("right"));
        QVERIFY(!settings.isViewShown(QStringLiteral("reference")));
        settings.showAndFocusView(QStringLiteral("reference"));
        QVERIFY(settings.isViewShown(QStringLiteral("reference")));
        QCOMPARE(settings.activeRightView(), QStringLiteral("reference"));

        // Editor Assistance defaults & insertion mode validation
        settings.resetToDefaults();
        QVERIFY(settings.inlineCompletionEnabled());
        QVERIFY(settings.parameterHintsEnabled());
        QCOMPARE(settings.completionMinPrefixLength(), 2);
        QCOMPARE(settings.completionInsertMode(), QStringLiteral("parens"));

        settings.setCompletionInsertMode(QStringLiteral("params"));
        QCOMPARE(settings.completionInsertMode(), QStringLiteral("params"));
        settings.setCompletionInsertMode(QStringLiteral("name"));
        QCOMPARE(settings.completionInsertMode(), QStringLiteral("name"));
        settings.setCompletionInsertMode(QStringLiteral("invalid_mode"));
        QCOMPARE(settings.completionInsertMode(), QStringLiteral("parens"));
    }
};

QTEST_MAIN(TestNotebookIO)
#include "tst_notebookio.moc"
