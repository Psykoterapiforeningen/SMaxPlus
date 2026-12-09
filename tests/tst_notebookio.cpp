#include "app/AppSettings.h"
#include "app/NotebookDocument.h"
#include "app/NotebookExporter.h"
#include "app/NotebookSerializer.h"
#include "app/WorkspaceManager.h"

#include <QClipboard>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QMimeData>
#include <QStandardPaths>
#include <QTemporaryDir>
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
        md.collapsed = true;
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
        plot.plot.width = 960;
        plot.plot.height = 540;
        plot.plot.style = QStringLiteral("breeze_dark");
        plot.plot.exportStyle = QStringLiteral("gnuplot");
        plot.plotCollapsed = true;
        plot.boundMathCellId = QStringLiteral("c2");
        plot.boundAutoUpdate = false;
        plot.boundPlotScript = QStringLiteral("plot '-' notitle\n0 0\ne");
        plot.plotCustomFields = {QStringLiteral("title"), QStringLiteral("size")};
        cells.append(plot);

        NotebookCell latex;
        latex.id = QStringLiteral("c4");
        latex.type = CellType::Latex;
        latex.input = QStringLiteral("\\int_0^1 x^2\\,dx = \\frac{1}{3}");
        cells.append(latex);

        const QString preamble = QStringLiteral("\\newcommand{\\R}{\\mathbb{R}}");
        const QByteArray json = NotebookSerializer::toJson(QStringLiteral("Physics Lab"), cells, preamble);
        SerializedNotebook loaded;
        QString err;
        QVERIFY2(NotebookSerializer::fromJson(json, &loaded, &err), qPrintable(err));
        QCOMPARE(loaded.title, QStringLiteral("Physics Lab"));
        QCOMPARE(loaded.latexPreamble, preamble);
        QCOMPARE(loaded.cells.size(), 4);
        QCOMPARE(loaded.cells.at(0).collapsed, true);
        QCOMPARE(loaded.cells.at(1).outputLinear, QStringLiteral("x^3/3"));
        QCOMPARE(loaded.cells.at(2).plot.mode, QStringLiteral("parametric"));
        QCOMPARE(loaded.cells.at(2).plot.title, QStringLiteral("Unit Circle"));
        QCOMPARE(loaded.cells.at(2).plot.width, 960);
        QCOMPARE(loaded.cells.at(2).plot.height, 540);
        QCOMPARE(loaded.cells.at(2).plot.style, QStringLiteral("breeze_dark"));
        QCOMPARE(loaded.cells.at(2).plot.exportStyle, QStringLiteral("gnuplot"));
        QCOMPARE(loaded.cells.at(2).plotCollapsed, true);
        QCOMPARE(loaded.cells.at(2).boundMathCellId, QStringLiteral("c2"));
        QCOMPARE(loaded.cells.at(2).boundAutoUpdate, false);
        QCOMPARE(loaded.cells.at(2).boundPlotScript, QStringLiteral("plot '-' notitle\n0 0\ne"));
        QCOMPARE(loaded.cells.at(2).plotCustomFields, QStringList({QStringLiteral("title"), QStringLiteral("size")}));
        QCOMPARE(loaded.cells.at(3).type, CellType::Latex);
        QCOMPARE(loaded.cells.at(3).input, latex.input);

        const QString exportedTex = NotebookExporter::toLatex(QStringLiteral("Physics Lab"), cells, preamble);
        QVERIFY(exportedTex.contains(preamble));
        QVERIFY(exportedTex.contains(QStringLiteral("\\[\n\\int_0^1 x^2\\,dx = \\frac{1}{3}\n\\]")));
        const QString exportedMd = NotebookExporter::toMarkdown(QStringLiteral("Physics Lab"), cells);
        QVERIFY(exportedMd.contains(QStringLiteral("$$\n\\int_0^1 x^2\\,dx = \\frac{1}{3}\n$$")));
    }

    void testMaximaPlotBindingLifecycle()
    {
        QStandardPaths::setTestModeEnabled(true);
        AppSettings settings;
        NotebookDocument doc(&settings);

        const QString mathId = doc.addMathCell();
        QCOMPARE(doc.cellModel()->rowCount(), 1);
        NotebookCell *mathCell = doc.cellModel()->mutableCellAt(0);
        QVERIFY(mathCell != nullptr);
        mathCell->input = QStringLiteral("plot2d(sin(u), [u, -3, 3])");
        mathCell->capturedPlotScript = QStringLiteral(
            "reset\n"
            "set term GNUTERM noenhanced\n"
            "set xlabel \"u\"\n"
            "set ylabel \"sin(u)\"\n"
            "set xrange [-3 : 3]\n"
            "plot [-3 : 3] '-' notitle with lines lt rgb \"#0000ff\"\n"
            "0 0\n"
            "e\n");

        // Extract into a bound Plot cell right below the Math cell
        const QString boundId = doc.extractMaximaPlotToCell(0);
        QVERIFY(!boundId.isEmpty());
        QCOMPARE(doc.cellModel()->rowCount(), 2);

        const QVariantMap mathMap = doc.cellModel()->getCellMap(0);
        QCOMPARE(mathMap.value(QStringLiteral("linkedPlotCellId")).toString(), boundId);

        const NotebookCell *boundCell = doc.cellModel()->cellAt(1);
        QVERIFY(boundCell != nullptr);
        QCOMPARE(boundCell->type, CellType::Plot);
        QCOMPARE(boundCell->boundMathCellId, mathId);
        QCOMPARE(boundCell->boundAutoUpdate, true);
        QCOMPARE(boundCell->plot.mode, QStringLiteral("plot2d"));
        QCOMPARE(boundCell->plot.expressions, QStringLiteral("sin(x)"));
        QCOMPARE(boundCell->plot.xMin, -3.0);
        QCOMPARE(boundCell->plot.xMax, 3.0);

        // Toggle auto-update off and customize styling/size
        doc.cellModel()->updatePlotField(1, QStringLiteral("boundAutoUpdate"), false);
        doc.cellModel()->updatePlotField(1, QStringLiteral("style"), QStringLiteral("gnuplot"));
        doc.cellModel()->updatePlotField(1, QStringLiteral("width"), 920);
        QCOMPARE(doc.cellModel()->cellAt(1)->boundAutoUpdate, false);
        QCOMPARE(doc.cellModel()->cellAt(1)->plot.style, QStringLiteral("gnuplot"));
        QCOMPARE(doc.cellModel()->cellAt(1)->plot.width, 920);

        // Make Independent -> clears binding and unlocks Expressions in structured mode
        doc.unbindPlotCell(1);
        QVERIFY(doc.cellModel()->cellAt(1)->boundMathCellId.isEmpty());
        QCOMPARE(doc.cellModel()->cellAt(1)->plot.mode, QStringLiteral("plot2d"));
        QCOMPARE(doc.cellModel()->cellAt(1)->plot.expressions, QStringLiteral("sin(x)"));
        QVERIFY(doc.cellModel()->cellAt(1)->plot.rawScript.contains(QStringLiteral("plot [-3 : 3]")));
        QVERIFY(doc.cellModel()->getCellMap(0).value(QStringLiteral("linkedPlotCellId")).toString().isEmpty());

        // Discrete Maxima plot -> Make Independent falls back cleanly to raw script mode
        const QString discMathId = doc.addMathCell();
        const int discRow = doc.cellModel()->indexOfId(discMathId);
        NotebookCell *discMath = doc.cellModel()->mutableCellAt(discRow);
        discMath->input = QStringLiteral("plot2d([discrete, [1, 2], [3, 4]])");
        discMath->capturedPlotScript = QStringLiteral("reset\nplot '-' notitle with lines\n1 3\n2 4\ne\n");
        const QString discPlotId = doc.extractMaximaPlotToCell(discRow);
        const int discPlotRow = doc.cellModel()->indexOfId(discPlotId);
        QVERIFY(discPlotRow == discRow + 1);
        doc.unbindPlotCell(discPlotRow);
        QCOMPARE(doc.cellModel()->cellAt(discPlotRow)->plot.mode, QStringLiteral("script"));
        QVERIFY(doc.cellModel()->cellAt(discPlotRow)->plot.rawScript.contains(QStringLiteral("1 3")));

        // Deleting a source Math cell auto-detaches its bound Plot cell without deleting it
        const QString boundAgainId = doc.extractMaximaPlotToCell(0);
        QCOMPARE(doc.cellModel()->indexOfId(boundAgainId), 1);
        doc.removeCell(0);
        const int survivingRow = doc.cellModel()->indexOfId(boundAgainId);
        QVERIFY(survivingRow >= 0);
        QVERIFY(doc.cellModel()->cellAt(survivingRow)->boundMathCellId.isEmpty());
    }

    void testExportPlotUsesExportStyle()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("gnuplot")).isEmpty()) {
            QSKIP("gnuplot binary not found in PATH");
        }
        QStandardPaths::setTestModeEnabled(true);
        AppSettings settings;
        settings.resetToDefaults();
        QCOMPARE(settings.defaultPlotStyle(), QStringLiteral("breeze"));
        QCOMPARE(settings.defaultExportPlotStyle(), QStringLiteral("gnuplot"));

        NotebookDocument doc(&settings);
        doc.applyTheme(GnuplotEngine::breezeDarkTheme());
        doc.addPlotCell();
        doc.cellModel()->updatePlotField(0, QStringLiteral("style"), QStringLiteral("breeze_dark"));
        doc.cellModel()->updatePlotField(0, QStringLiteral("exportStyle"), QStringLiteral("auto"));

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString outSvg = dir.filePath(QStringLiteral("exported.svg"));
        QVERIFY2(doc.exportPlotImage(0, outSvg, QStringLiteral("svg")), qPrintable(doc.lastError()));

        QFile f(outSvg);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QString svg = QString::fromUtf8(f.readAll());
        // Export must use Classic Gnuplot (white background), not Breeze Dark (#232629)
        QVERIFY(svg.contains(QStringLiteral("rgb(255,255,255)")) || svg.contains(QStringLiteral("#ffffff")));
        QVERIFY(!svg.contains(QStringLiteral("rgb( 35, 38, 41)")) && !svg.contains(QStringLiteral("#232629")));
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

        // Editor Assistance & Plotting defaults & validation
        settings.resetToDefaults();
        QCOMPARE(settings.defaultPlotStyle(), QStringLiteral("breeze"));
        QCOMPARE(settings.defaultExportPlotStyle(), QStringLiteral("gnuplot"));
        settings.setDefaultPlotStyle(QStringLiteral("breeze_light"));
        QCOMPARE(settings.defaultPlotStyle(), QStringLiteral("breeze_light"));
        settings.setDefaultPlotStyle(QStringLiteral("breeze_dark"));
        QCOMPARE(settings.defaultPlotStyle(), QStringLiteral("breeze_dark"));
        settings.setDefaultPlotStyle(QStringLiteral("gnuplot"));
        QCOMPARE(settings.defaultPlotStyle(), QStringLiteral("gnuplot"));
        settings.setDefaultPlotStyle(QStringLiteral("invalid_style"));
        QCOMPARE(settings.defaultPlotStyle(), QStringLiteral("breeze"));
        settings.setDefaultExportPlotStyle(QStringLiteral("breeze"));
        QCOMPARE(settings.defaultExportPlotStyle(), QStringLiteral("breeze"));
        settings.setDefaultExportPlotStyle(QStringLiteral("invalid_style"));
        QCOMPARE(settings.defaultExportPlotStyle(), QStringLiteral("gnuplot"));
        QVERIFY(settings.plotConfigAutoUpdate());
        settings.setPlotConfigAutoUpdate(false);
        QVERIFY(!settings.plotConfigAutoUpdate());
        settings.setPlotConfigAutoUpdate(true);
        QVERIFY(settings.plotConfigAutoUpdate());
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

        // UI style & color scheme defaults, validation, and reset
        QCOMPARE(settings.uiStyle(), QStringLiteral("breeze"));
        QCOMPARE(settings.colorScheme(), QStringLiteral("system"));
        settings.setUiStyle(QStringLiteral("fusion"));
        QCOMPARE(settings.uiStyle(), QStringLiteral("fusion"));
        settings.setUiStyle(QStringLiteral("invalid_style"));
        QCOMPARE(settings.uiStyle(), QStringLiteral("breeze"));
        settings.setColorScheme(QStringLiteral("dark"));
        QCOMPARE(settings.colorScheme(), QStringLiteral("dark"));
        settings.setColorScheme(QStringLiteral("light"));
        QCOMPARE(settings.colorScheme(), QStringLiteral("light"));
        settings.setColorScheme(QStringLiteral("invalid_scheme"));
        QCOMPARE(settings.colorScheme(), QStringLiteral("system"));
        settings.setUiStyle(QStringLiteral("fusion"));
        settings.setColorScheme(QStringLiteral("dark"));
        settings.resetToDefaults();
        QCOMPARE(settings.uiStyle(), QStringLiteral("breeze"));
        QCOMPARE(settings.colorScheme(), QStringLiteral("system"));
    }

    void testQuickControlsStyleFallback()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // Without org.kde.desktop present, breeze falls back to Fusion
        const QStringList emptyPaths = {tempDir.path()};
        QVERIFY(!AppSettings::hasQmlModule(QStringLiteral("org.kde.desktop"), emptyPaths));
        QCOMPARE(AppSettings::resolveQuickControlsStyle(emptyPaths, QStringLiteral("breeze")),
                 QStringLiteral("Fusion"));
        QCOMPARE(AppSettings::resolveQuickControlsStyle(emptyPaths, QStringLiteral("fusion")),
                 QStringLiteral("Fusion"));

        // Explicit environment override is always respected
        QCOMPARE(AppSettings::resolveQuickControlsStyle(emptyPaths, QStringLiteral("breeze"), QStringLiteral("Material")),
                 QStringLiteral("Material"));

        // Create a mock org/kde/desktop/qmldir module
        const QString desktopDir = tempDir.filePath(QStringLiteral("org/kde/desktop"));
        QVERIFY(QDir().mkpath(desktopDir));
        QFile qmldir(QDir(desktopDir).filePath(QStringLiteral("qmldir")));
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("module org.kde.desktop\n");
        qmldir.close();

        QVERIFY(AppSettings::hasQmlModule(QStringLiteral("org.kde.desktop"), emptyPaths));
        QCOMPARE(AppSettings::resolveQuickControlsStyle(emptyPaths, QStringLiteral("breeze")),
                 QStringLiteral("org.kde.desktop"));
        QCOMPARE(AppSettings::resolveQuickControlsStyle(emptyPaths, QStringLiteral("fusion")),
                 QStringLiteral("Fusion"));
        QCOMPARE(AppSettings::resolveQuickControlsStyle(emptyPaths, QStringLiteral("breeze"), QStringLiteral("Basic")),
                 QStringLiteral("Basic"));

        // Color scheme palette generation
        QPalette sysPal;
        sysPal.setColor(QPalette::Window, QColor(QStringLiteral("#123456")));
        QCOMPARE(AppSettings::buildPaletteForColorScheme(QStringLiteral("system"), sysPal).color(QPalette::Window),
                 QColor(QStringLiteral("#123456")));

        const QPalette lightPal = AppSettings::buildPaletteForColorScheme(QStringLiteral("light"), sysPal);
        QVERIFY(lightPal.color(QPalette::Window).lightness() > lightPal.color(QPalette::WindowText).lightness());

        const QPalette darkPal = AppSettings::buildPaletteForColorScheme(QStringLiteral("dark"), sysPal);
        QVERIFY(darkPal.color(QPalette::Window).lightness() < darkPal.color(QPalette::WindowText).lightness());

        // Color scheme .colors file materialization for Breeze / KColorScheme
        QVERIFY(AppSettings::ensureColorSchemeFile(QStringLiteral("system")).isEmpty());
        const QString lightSchemeFile = AppSettings::ensureColorSchemeFile(QStringLiteral("light"));
        const QString darkSchemeFile = AppSettings::ensureColorSchemeFile(QStringLiteral("dark"));
        QVERIFY(!lightSchemeFile.isEmpty());
        QVERIFY(!darkSchemeFile.isEmpty());
        QVERIFY(QFileInfo::exists(lightSchemeFile));
        QVERIFY(QFileInfo::exists(darkSchemeFile));
        QVERIFY(lightSchemeFile != darkSchemeFile);
    }

    void testCopyCellPlot()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("gnuplot")).isEmpty()) {
            QSKIP("gnuplot not installed");
        }
        QStandardPaths::setTestModeEnabled(true);
        AppSettings settings;
        WorkspaceManager ws(&settings);
        NotebookDocument *doc = ws.createNotebook();
        QVERIFY(doc != nullptr);

        NotebookCell plotCell;
        plotCell.type = CellType::Plot;
        plotCell.plot.expressions = QStringLiteral("sin(x)");
        doc->cellModel()->insertCell(plotCell, 0);

        QVERIFY(!ws.copyCellPlot(0, QStringLiteral("bmp")));

        QVERIFY(ws.copyCellPlot(0, QStringLiteral("svg")));
        const QClipboard *cb = QGuiApplication::clipboard();
        QVERIFY(cb != nullptr);
        const QMimeData *mime = cb->mimeData();
        QVERIFY(mime != nullptr);
        QVERIFY(mime->hasFormat(QStringLiteral("image/svg+xml")));
        QVERIFY(mime->data(QStringLiteral("image/svg+xml")).contains("<svg"));
        QVERIFY(cb->text().contains(QStringLiteral("<svg")));

        QVERIFY(ws.copyCellPlot(0, QStringLiteral("png")));
        QVERIFY(!cb->image().isNull());
    }
};

QTEST_MAIN(TestNotebookIO)
#include "tst_notebookio.moc"
