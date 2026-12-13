#include "app/AppSettings.h"
#include "app/NotebookDocument.h"
#include "app/WorkspaceManager.h"

#include <QStandardPaths>
#include <QSignalSpy>
#include <QtTest>

class TestUndo : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
    }

    void testLuaCellDeleteUndoRestoresSymbols()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString luaId = doc.addLuaCell();
        const int row = doc.cellModel()->indexOfId(luaId);
        doc.cellModel()->applyInputDirect(row, QStringLiteral("shared = 11"));
        QSignalSpy evalSpy(&doc, &NotebookDocument::cellEvaluationFinished);
        doc.evaluateCell(row);
        QTRY_VERIFY_WITH_TIMEOUT(evalSpy.count() >= 1, 15000);
        QCOMPARE(doc.symbolsForCell(luaId).size(), 1);

        doc.removeCell(row);
        QVERIFY(doc.symbolsForCell(luaId).isEmpty());
        QVERIFY(doc.sharedSymbols().isEmpty());

        doc.undo();
        const int restoredRow = doc.cellModel()->indexOfId(luaId);
        QVERIFY(restoredRow >= 0);
        QCOMPARE(doc.symbolsForCell(luaId).size(), 1);
        QCOMPARE(doc.sharedSymbols().first().toMap().value(QStringLiteral("value")).toString(),
                 QStringLiteral("11"));

        doc.redo();
        QVERIFY(doc.symbolsForCell(luaId).isEmpty());
        QVERIFY(doc.sharedSymbols().isEmpty());
    }

    void testLuaPageDeleteUndoRestoresSymbols()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString luaId = doc.addLuaCell();
        const int row = doc.cellModel()->indexOfId(luaId);
        doc.cellModel()->applyInputDirect(row, QStringLiteral("a = 1"));
        QSignalSpy evalSpy(&doc, &NotebookDocument::cellEvaluationFinished);
        doc.evaluateCell(row);
        QTRY_VERIFY_WITH_TIMEOUT(evalSpy.count() >= 1, 15000);

        const QString secondPageId = doc.addPage(QStringLiteral("Scripts"), -1, false, true);
        QVERIFY(doc.setActivePageById(secondPageId));
        const QString secondLuaId = doc.addLuaCell();
        const int secondRow = doc.cellModel()->indexOfId(secondLuaId);
        doc.cellModel()->applyInputDirect(secondRow, QStringLiteral("b = 2"));
        evalSpy.clear();
        doc.evaluateCell(secondRow);
        QTRY_VERIFY_WITH_TIMEOUT(evalSpy.count() >= 1, 15000);
        QCOMPARE(doc.sharedSymbols().size(), 2);

        QVERIFY(doc.removePage(0));
        QVERIFY(doc.symbolsForCell(luaId).isEmpty());
        QCOMPARE(doc.symbolsForCell(secondLuaId).size(), 1);

        doc.undo();
        QCOMPARE(doc.symbolsForCell(luaId).size(), 1);
        QCOMPARE(doc.symbolsForCell(secondLuaId).size(), 1);

        doc.redo();
        QVERIFY(doc.symbolsForCell(luaId).isEmpty());
        QCOMPARE(doc.symbolsForCell(secondLuaId).size(), 1);
    }

    void testMoveCellToUndoRedo()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString a = doc.addMathCell();
        const QString b = doc.addPlotCell();
        const QString c = doc.addMarkdownCell();

        // Drag first cell to the end
        doc.moveCellTo(0, 2);
        QCOMPARE(doc.cellModel()->cellAt(0)->id, b);
        QCOMPARE(doc.cellModel()->cellAt(1)->id, c);
        QCOMPARE(doc.cellModel()->cellAt(2)->id, a);

        doc.undo();
        QCOMPARE(doc.cellModel()->cellAt(0)->id, a);
        QCOMPARE(doc.cellModel()->cellAt(2)->id, c);

        // Drag last cell to the start
        doc.moveCellTo(2, 0);
        QCOMPARE(doc.cellModel()->cellAt(0)->id, c);
        QCOMPARE(doc.cellModel()->cellAt(1)->id, a);

        // Invalid / no-op moves do not change anything or add undo steps
        doc.moveCellTo(1, 1);
        doc.moveCellTo(-1, 0);
        doc.moveCellTo(0, 7);
        QCOMPARE(doc.cellModel()->cellAt(0)->id, c);
        doc.undo();
        QCOMPARE(doc.cellModel()->cellAt(0)->id, a);
    }

    void testAddRemoveMoveCellUndoRedo()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        QVERIFY(!doc.canUndo());
        QVERIFY(!doc.canRedo());

        const QString mathId = doc.addMathCell();
        const QString plotId = doc.addPlotCell();
        const QString mdId = doc.addMarkdownCell();
        QCOMPARE(doc.cellModel()->rowCount(), 3);
        QVERIFY(doc.canUndo());

        // Move markdown cell up from row 2 to row 1
        doc.moveCellUp(2);
        QCOMPARE(doc.cellModel()->cellAt(1)->id, mdId);
        QCOMPARE(doc.cellModel()->cellAt(2)->id, plotId);

        // Undo move
        doc.undo();
        QCOMPARE(doc.cellModel()->cellAt(1)->id, plotId);
        QCOMPARE(doc.cellModel()->cellAt(2)->id, mdId);
        QVERIFY(doc.canRedo());

        // Redo move
        doc.redo();
        QCOMPARE(doc.cellModel()->cellAt(1)->id, mdId);

        // Edit math cell input, then delete it, then undo delete
        doc.cellModel()->updateInput(0, QStringLiteral("integrate(sin(x), x)"));
        doc.removeCell(0);
        QCOMPARE(doc.cellModel()->rowCount(), 2);
        QCOMPARE(doc.cellModel()->indexOfId(mathId), -1);

        doc.undo();
        QCOMPARE(doc.cellModel()->rowCount(), 3);
        QCOMPARE(doc.cellModel()->cellAt(0)->id, mathId);
        QCOMPARE(doc.cellModel()->cellAt(0)->input, QStringLiteral("integrate(sin(x), x)"));

        // Redo delete
        doc.redo();
        QCOMPARE(doc.cellModel()->rowCount(), 2);
        QCOMPARE(doc.cellModel()->indexOfId(mathId), -1);
    }

    void testTextEditAndCoalescing()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        doc.addMathCell();
        doc.clearUndoStack();
        QVERIFY(!doc.canUndo());

        // Rapid single-character typing should coalesce into one undo step
        doc.cellModel()->updateInput(0, QStringLiteral("x"));
        doc.cellModel()->updateInput(0, QStringLiteral("x^"));
        doc.cellModel()->updateInput(0, QStringLiteral("x^2"));
        QCOMPARE(doc.cellModel()->cellAt(0)->input, QStringLiteral("x^2"));

        // Newline should start a separate undo step
        doc.cellModel()->updateInput(0, QStringLiteral("x^2\n"));
        doc.cellModel()->updateInput(0, QStringLiteral("x^2\ny"));

        // Multi-character paste should be its own undo step
        doc.cellModel()->updateInput(0, QStringLiteral("x^2\ny + integrate(x, x)"));

        doc.undo();
        QCOMPARE(doc.cellModel()->cellAt(0)->input, QStringLiteral("x^2\ny"));

        doc.undo();
        QCOMPARE(doc.cellModel()->cellAt(0)->input, QStringLiteral("x^2\n"));

        doc.undo();
        QCOMPARE(doc.cellModel()->cellAt(0)->input, QStringLiteral("x^2"));

        doc.undo();
        QCOMPARE(doc.cellModel()->cellAt(0)->input, QString());
        QVERIFY(!doc.canUndo());

        doc.redo();
        QCOMPARE(doc.cellModel()->cellAt(0)->input, QStringLiteral("x^2"));
    }

    void testCellTitleUndoRedoAndCoalescing()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        doc.addMathCell();
        doc.addPlotCell();
        doc.clearUndoStack();
        QVERIFY(!doc.canUndo());

        CellModel *model = doc.cellModel();

        // A title edit is one undoable step with a user-facing label.
        model->updateTitle(0, QStringLiteral("Integral Example"));
        QCOMPARE(model->cellAt(0)->title, QStringLiteral("Integral Example"));
        QCOMPARE(model->data(model->index(0), CellModel::SummaryRole).toString(), QStringLiteral("Integral Example"));
        QVERIFY(doc.canUndo());
        QCOMPARE(doc.undoText(), QStringLiteral("Edit Cell Title"));

        doc.undo();
        QCOMPARE(model->cellAt(0)->title, QString());
        QCOMPARE(model->data(model->index(0), CellModel::SummaryRole).toString(), QStringLiteral("Empty Math Cell"));
        doc.redo();
        QCOMPARE(model->cellAt(0)->title, QStringLiteral("Integral Example"));

        // Single-character edits coalesce into one undo step.
        doc.clearUndoStack();
        model->updateTitle(0, QStringLiteral("Integral Example!"));
        model->updateTitle(0, QStringLiteral("Integral Example!!"));
        QCOMPARE(model->cellAt(0)->title, QStringLiteral("Integral Example!!"));
        doc.undo();
        QCOMPARE(model->cellAt(0)->title, QStringLiteral("Integral Example"));
        QVERIFY(!doc.canUndo());

        // Typing back to the original title restores the clean state.
        doc.clearUndoStack();
        model->updateTitle(0, QStringLiteral("Integral Example!"));
        model->updateTitle(0, QStringLiteral("Integral Example"));
        QCOMPARE(model->cellAt(0)->title, QStringLiteral("Integral Example"));
        QVERIFY(!doc.canUndo());

        // Clearing a title is undoable and redoable.
        model->updateTitle(0, QStringLiteral("To Clear"));
        model->updateTitle(0, QString());
        QCOMPARE(model->cellAt(0)->title, QString());
        doc.undo();
        QCOMPARE(model->cellAt(0)->title, QStringLiteral("To Clear"));
        doc.undo();
        QCOMPARE(model->cellAt(0)->title, QStringLiteral("Integral Example"));
        doc.redo();
        QCOMPARE(model->cellAt(0)->title, QStringLiteral("To Clear"));
        doc.redo();
        QCOMPARE(model->cellAt(0)->title, QString());

        // Deleting a titled cell and undoing restores its title.
        const QString mathId = model->cellAt(0)->id;
        model->updateTitle(0, QStringLiteral("Keep Me"));
        doc.removeCell(0);
        QCOMPARE(model->indexOfId(mathId), -1);
        doc.undo();
        QCOMPARE(model->cellAt(0)->id, mathId);
        QCOMPARE(model->cellAt(0)->title, QStringLiteral("Keep Me"));

        // Moving a titled cell preserves its title through undo and redo.
        doc.moveCellDown(0);
        QCOMPARE(model->cellAt(1)->id, mathId);
        QCOMPARE(model->cellAt(1)->title, QStringLiteral("Keep Me"));
        doc.undo();
        QCOMPARE(model->cellAt(0)->title, QStringLiteral("Keep Me"));
        doc.redo();
        QCOMPARE(model->cellAt(1)->title, QStringLiteral("Keep Me"));

        // clearOutputs() never touches cell titles.
        model->updateTitle(0, QStringLiteral("Plot Title Cell"));
        NotebookCell *plotCell = model->mutableCellAt(0);
        QVERIFY(plotCell);
        plotCell->executionCount = 1;
        plotCell->outputLatex = QStringLiteral("x^2");
        doc.clearOutputs();
        QCOMPARE(plotCell->executionCount, 0);
        QCOMPARE(model->cellAt(0)->title, QStringLiteral("Plot Title Cell"));
        doc.undo();
        QCOMPARE(model->cellAt(0)->executionCount, 1);
        QCOMPARE(model->cellAt(0)->title, QStringLiteral("Plot Title Cell"));
    }

    void testPlotFieldAndViewUndoRedo()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        doc.addPlotCell();
        doc.clearUndoStack();

        const QString origTitle = doc.cellModel()->cellAt(0)->plot.title;
        const double origXMin = doc.cellModel()->cellAt(0)->plot.xMin;
        const double origXMax = doc.cellModel()->cellAt(0)->plot.xMax;

        // UI-only plot collapse toggle should NOT push onto undo stack
        doc.cellModel()->updatePlotField(0, QStringLiteral("collapsed"), true);
        QVERIFY(doc.cellModel()->cellAt(0)->plotCollapsed);
        QVERIFY(!doc.canUndo());

        // Plot title edit
        doc.cellModel()->updatePlotField(0, QStringLiteral("title"), QStringLiteral("My Wave"));
        QCOMPARE(doc.cellModel()->cellAt(0)->plot.title, QStringLiteral("My Wave"));
        QVERIFY(doc.cellModel()->cellAt(0)->plotCustomFields.contains(QStringLiteral("title")));

        // Zoom plot
        doc.zoomPlotCell(0, 0.5);
        QVERIFY(doc.cellModel()->cellAt(0)->plot.xMin > origXMin);
        QVERIFY(doc.cellModel()->cellAt(0)->plot.xMax < origXMax);

        // Undo zoom
        doc.undo();
        QCOMPARE(doc.cellModel()->cellAt(0)->plot.xMin, origXMin);
        QCOMPARE(doc.cellModel()->cellAt(0)->plot.xMax, origXMax);

        // Undo title edit
        doc.undo();
        QCOMPARE(doc.cellModel()->cellAt(0)->plot.title, origTitle);
        QVERIFY(!doc.cellModel()->cellAt(0)->plotCustomFields.contains(QStringLiteral("title")));

        // Redo both
        doc.redo();
        QCOMPARE(doc.cellModel()->cellAt(0)->plot.title, QStringLiteral("My Wave"));
        doc.redo();
        QVERIFY(doc.cellModel()->cellAt(0)->plot.xMin > origXMin);
    }

    void testBoundPlotExtractUnbindAndDeleteUndoRedo()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);

        NotebookCell mathCell;
        mathCell.id = QStringLiteral("math-plot-src");
        mathCell.type = CellType::Math;
        mathCell.input = QStringLiteral("plot2d(sin(x), [x, -3, 3])");
        mathCell.capturedPlotScript = QStringLiteral(
            "set term GNUTERM\n"
            "plot [-3.0:3.0] '-' notitle with lines\n"
            "0 0\n"
            "e\n");
        doc.cellModel()->setCells({mathCell});
        doc.clearUndoStack();

        // Extract to bound Plot cell
        const QString plotId = doc.extractMaximaPlotToCell(0);
        QVERIFY(!plotId.isEmpty());
        QCOMPARE(doc.cellModel()->rowCount(), 2);
        QCOMPARE(doc.cellModel()->cellAt(1)->boundMathCellId, mathCell.id);
        QCOMPARE(doc.cellModel()->data(doc.cellModel()->index(0), CellModel::LinkedPlotCellIdRole).toString(), plotId);

        // Undo extract removes the plot cell
        doc.undo();
        QCOMPARE(doc.cellModel()->rowCount(), 1);
        QCOMPARE(doc.cellModel()->data(doc.cellModel()->index(0), CellModel::LinkedPlotCellIdRole).toString(), QString());

        // Redo extract restores the bound plot cell
        doc.redo();
        QCOMPARE(doc.cellModel()->rowCount(), 2);
        QCOMPARE(doc.cellModel()->cellAt(1)->boundMathCellId, mathCell.id);

        // Unbind plot cell, then undo unbind
        doc.unbindPlotCell(1);
        QVERIFY(doc.cellModel()->cellAt(1)->boundMathCellId.isEmpty());
        doc.undo();
        QCOMPARE(doc.cellModel()->cellAt(1)->boundMathCellId, mathCell.id);
        QVERIFY(!doc.cellModel()->cellAt(1)->boundPlotScript.isEmpty());

        // Delete the source Math cell (auto-detaches bound plot cell), then undo delete
        doc.removeCell(0);
        QCOMPARE(doc.cellModel()->rowCount(), 1);
        QVERIFY(doc.cellModel()->cellAt(0)->boundMathCellId.isEmpty());

        doc.undo();
        QCOMPARE(doc.cellModel()->rowCount(), 2);
        QCOMPARE(doc.cellModel()->cellAt(0)->id, mathCell.id);
        QCOMPARE(doc.cellModel()->cellAt(1)->boundMathCellId, mathCell.id);
        QCOMPARE(doc.cellModel()->data(doc.cellModel()->index(0), CellModel::LinkedPlotCellIdRole).toString(), plotId);
    }

    void testCellIndicesAcrossEdits()
    {
        CellModel model;
        const QString source = model.addCell(CellType::Math);
        auto first = CellModel::createDefaultCell(CellType::Plot);
        first.boundMathCellId = source;
        model.insertCell(first);
        auto second = CellModel::createDefaultCell(CellType::Plot);
        second.boundMathCellId = source;
        model.insertCell(second);
        QCOMPARE(model.indexOfId(second.id), 2);
        QCOMPARE(model.findBoundPlotRow(source), 1);

        model.insertCell(CellModel::createDefaultCell(CellType::Markdown), 1);
        QCOMPARE(model.findBoundPlotRow(source), 2);
        QVERIFY(model.moveCell(3, 1));
        QCOMPARE(model.indexOfId(first.id), 3);
        QCOMPARE(model.findBoundPlotRow(source), 1);
        QVERIFY(model.removeCell(0));
        QCOMPARE(model.findBoundPlotRow(source), -1);
        QVERIFY(model.cellAt(model.indexOfId(first.id))->boundMathCellId.isEmpty());
        QVERIFY(model.cellAt(model.indexOfId(second.id))->boundMathCellId.isEmpty());
    }

    void testClearOutputsBatchesNotifications()
    {
        NotebookDocument doc(nullptr);
        auto *model = doc.cellModel();
        const QString math = model->addCell(CellType::Math);
        model->addCell(CellType::Markdown);
        auto plot = CellModel::createDefaultCell(CellType::Plot);
        plot.boundMathCellId = math;
        plot.plotSvgPath = QStringLiteral("test.svg");
        model->insertCell(plot);
        model->mutableCellAt(0)->outputLinear = QStringLiteral("42");
        model->mutableCellAt(0)->capturedPlotScript = QStringLiteral("plot x");
        QSignalSpy changes(model, &CellModel::dataChanged);
        doc.clearOutputs();
        QCOMPARE(changes.size(), 1);
        QCOMPARE(changes.at(0).at(0).toModelIndex().row(), 0);
        QCOMPARE(changes.at(0).at(1).toModelIndex().row(), 2);
        const auto roles = changes.at(0).at(2).value<QList<int>>();
        QVERIFY(roles.contains(CellModel::OutputLinearRole));
        QVERIFY(roles.contains(CellModel::CapturedPlotScriptRole));
        QVERIFY(roles.contains(CellModel::PlotSvgPathRole));
        QVERIFY(!roles.contains(CellModel::InputRole));
        QVERIFY(model->cellAt(2)->plotSvgPath.isEmpty());
        doc.undo();
        QCOMPARE(changes.size(), 2);
        QCOMPARE(model->cellAt(0)->outputLinear, QStringLiteral("42"));
        QCOMPARE(model->cellAt(2)->plotSvgPath, plot.plotSvgPath);
        QCOMPARE(model->findBoundPlotRow(math), 2);
        doc.redo();
        QCOMPARE(changes.size(), 3);
        QVERIFY(model->cellAt(0)->capturedPlotScript.isEmpty());
    }

    void testClearOutputsUndoRedo()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);

        NotebookCell mathCell;
        mathCell.id = QStringLiteral("math-out-1");
        mathCell.type = CellType::Math;
        mathCell.input = QStringLiteral("2+2");
        mathCell.executionCount = 1;
        mathCell.outputLatex = QStringLiteral("4");
        mathCell.outputLinear = QStringLiteral("4");
        mathCell.output2D = QStringLiteral("4");
        doc.cellModel()->setCells({mathCell});
        doc.clearUndoStack();

        doc.clearOutputs();
        QCOMPARE(doc.cellModel()->cellAt(0)->executionCount, 0);
        QVERIFY(doc.cellModel()->cellAt(0)->outputLatex.isEmpty());
        QVERIFY(doc.canUndo());

        doc.undo();
        QCOMPARE(doc.cellModel()->cellAt(0)->executionCount, 1);
        QCOMPARE(doc.cellModel()->cellAt(0)->outputLatex, QStringLiteral("4"));
        QCOMPARE(doc.cellModel()->cellAt(0)->outputLinear, QStringLiteral("4"));

        doc.redo();
        QCOMPARE(doc.cellModel()->cellAt(0)->executionCount, 0);
        QVERIFY(doc.cellModel()->cellAt(0)->outputLatex.isEmpty());
    }

    void testCleanDirtySyncAndMacros()
    {
        AppSettings settings;
        WorkspaceManager ws(&settings);
        ws.newNotebook();

        NotebookDocument *doc = ws.currentDocument();
        QVERIFY(doc != nullptr);
        QVERIFY(!doc->canUndo());
        QVERIFY(!doc->isDirty());

        // Macro groups add + edit into a single undo step
        doc->beginUndoMacro(QStringLiteral("Insert Example"));
        doc->addMathCell();
        doc->cellModel()->updateInput(1, QStringLiteral("diff(sin(x), x)"));
        doc->endUndoMacro();

        QCOMPARE(doc->cellModel()->rowCount(), 2);
        QVERIFY(doc->isDirty());
        QVERIFY(doc->canUndo());

        // Undoing back to clean state clears dirty flag
        doc->undo();
        QCOMPARE(doc->cellModel()->rowCount(), 1);
        QVERIFY(!doc->isDirty());
        QVERIFY(!doc->canUndo());
        QVERIFY(doc->canRedo());

        // Redoing marks dirty again; saving marks clean
        doc->redo();
        QCOMPARE(doc->cellModel()->rowCount(), 2);
        QVERIFY(doc->isDirty());
        doc->setDirty(false);
        QVERIFY(!doc->isDirty());

        // Undoing past the saved state marks dirty again
        doc->undo();
        QVERIFY(doc->isDirty());
        doc->redo();
        QVERIFY(!doc->isDirty());
    }

    void testImageCellUndoRedo()
    {
        QStandardPaths::setTestModeEnabled(true);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString pngPath = dir.filePath(QStringLiteral("tiny.png"));
        QImage img(16, 16, QImage::Format_ARGB32);
        img.fill(Qt::red);
        QVERIFY(img.save(pngPath, "PNG"));

        AppSettings settings;
        WorkspaceManager ws(&settings);
        NotebookDocument *doc = ws.createNotebook();

        const QString id = doc->addImageCell();
        const int row = doc->cellModel()->indexOfId(id);
        QVERIFY(row >= 0);

        QVERIFY(doc->setImageFromFile(row, pngPath, true));
        QVERIFY(!doc->cellModel()->cellAt(row)->image.data.isEmpty());

        doc->setImageCaption(row, QStringLiteral("Fig 1"));
        doc->setImageWidthPercent(row, 50);
        doc->setImageAlignment(row, QStringLiteral("right"));

        QCOMPARE(doc->cellModel()->cellAt(row)->image.caption, QStringLiteral("Fig 1"));
        QCOMPARE(doc->cellModel()->cellAt(row)->image.widthPercent, 50);
        QCOMPARE(doc->cellModel()->cellAt(row)->image.alignment, QStringLiteral("right"));

        // Undo alignment -> width -> caption -> setImage -> addImageCell
        doc->undo();
        QCOMPARE(doc->cellModel()->cellAt(row)->image.alignment, QStringLiteral("center"));
        doc->undo();
        QCOMPARE(doc->cellModel()->cellAt(row)->image.widthPercent, 0);
        doc->undo();
        QCOMPARE(doc->cellModel()->cellAt(row)->image.caption, QString());
        doc->undo();
        QVERIFY(doc->cellModel()->cellAt(row)->image.data.isEmpty());
        doc->undo();
        QCOMPARE(doc->cellModel()->indexOfId(id), -1);

        // Redo all back
        for (int i = 0; i < 5; ++i) {
            doc->redo();
        }
        const int restoredRow = doc->cellModel()->indexOfId(id);
        QVERIFY(restoredRow >= 0);
        QVERIFY(!doc->cellModel()->cellAt(restoredRow)->image.data.isEmpty());
        QVERIFY(QFileInfo::exists(doc->cellModel()->cellAt(restoredRow)->imagePreviewPath));
        QCOMPARE(doc->cellModel()->cellAt(restoredRow)->image.caption, QStringLiteral("Fig 1"));
        QCOMPARE(doc->cellModel()->cellAt(restoredRow)->image.widthPercent, 50);
        QCOMPARE(doc->cellModel()->cellAt(restoredRow)->image.alignment, QStringLiteral("right"));
    }

    void testInspectorCellRowTracksStructuralChanges()
    {
        AppSettings settings;
        WorkspaceManager ws(&settings);
        NotebookDocument *doc1 = ws.createNotebook();
        NotebookDocument *doc2 = ws.createNotebook();
        QCOMPARE(ws.currentDocument(), doc2);

        const QString plotA = doc2->addPlotCell(); // row 1
        const QString plotB = doc2->addPlotCell(); // row 2
        QCOMPARE(doc2->cellModel()->rowCount(), 3);

        QSignalSpy spy(&ws, &WorkspaceManager::inspectorCellChanged);
        ws.setInspectorCellId(plotB);
        QCOMPARE(spy.count(), 1);
        QCOMPARE(ws.inspectorCellRow(), 2);

        // Moving the inspected cell updates inspectorCellRow and re-emits inspectorCellChanged
        doc2->moveCellUp(2);
        QCOMPARE(ws.inspectorCellRow(), 1);
        QCOMPARE(spy.count(), 2);

        // Undo/redo move keeps inspectorCellRow synchronized
        doc2->undo();
        QCOMPARE(ws.inspectorCellRow(), 2);
        QCOMPARE(spy.count(), 3);

        doc2->redo();
        QCOMPARE(ws.inspectorCellRow(), 1);
        QCOMPARE(spy.count(), 4);

        // Inserting/removing a cell before the inspected cell shifts inspectorCellRow
        doc2->addMathCell(0);
        QCOMPARE(ws.inspectorCellRow(), 2);
        QCOMPARE(spy.count(), 5);

        doc2->removeCell(0);
        QCOMPARE(ws.inspectorCellRow(), 1);
        QCOMPARE(spy.count(), 6);

        // Model reset (setCells) also re-emits inspectorCellChanged
        QVector<NotebookCell> reordered;
        reordered.append(*doc2->cellModel()->cellAt(1)); // plotB -> row 0
        reordered.append(*doc2->cellModel()->cellAt(2)); // plotA -> row 1
        reordered.append(*doc2->cellModel()->cellAt(0)); // math  -> row 2
        doc2->cellModel()->setCells(std::move(reordered));
        QCOMPARE(ws.inspectorCellRow(), 0);
        QCOMPARE(spy.count(), 7);

        // Structural changes in an inactive document must not emit inspectorCellChanged
        doc1->addPlotCell();
        doc1->moveCellUp(1);
        QCOMPARE(spy.count(), 7);

        // Zero 3D view rotation angles persist accurately without snapping back to defaults
        doc2->cellModel()->updatePlotField(0, QStringLiteral("mode"), QStringLiteral("plot3d"));
        doc2->cellModel()->updatePlotField(0, QStringLiteral("viewRotX"), 0.0);
        doc2->cellModel()->updatePlotField(0, QStringLiteral("viewRotZ"), 0.0);
        const QVariantMap cellMap = doc2->cellModel()->getCellMap(0);
        QCOMPARE(cellMap.value(QStringLiteral("plotViewRotX")).toDouble(), 0.0);
        QCOMPARE(cellMap.value(QStringLiteral("plotViewRotZ")).toDouble(), 0.0);
    }

    void testNonUndoableMetadataKeepsDirtyAcrossUndo()
    {
        AppSettings settings;
        WorkspaceManager ws(&settings);
        ws.newNotebook();
        NotebookDocument *doc = ws.currentDocument();
        QVERIFY(doc != nullptr);
        doc->addPlotCell();
        doc->setDirty(false);
        doc->clearUndoStack();
        QVERIFY(!doc->isDirty());

        auto verifySurvivesEditUndo = [&](auto mutateFn) {
            doc->setDirty(false);
            QVERIFY(!doc->isDirty());
            mutateFn();
            QVERIFY(doc->isDirty());
            // Push an undoable cell edit and undo it; dirty must stay true!
            doc->cellModel()->updateInput(0, QStringLiteral("1 + 1"));
            QVERIFY(doc->canUndo());
            doc->undo();
            QVERIFY(doc->isDirty());
        };

        verifySurvivesEditUndo([&]() {
            doc->setLatexPreamble(QStringLiteral("\\newcommand{\\R}{\\mathbb{R}}"));
        });
        verifySurvivesEditUndo([&]() {
            doc->setExportMath2dAsLatex(!doc->exportMath2dAsLatex());
        });
        verifySurvivesEditUndo([&]() {
            doc->setExportPdfCellFrames(!doc->exportPdfCellFrames());
        });
        verifySurvivesEditUndo([&]() {
            doc->setExportTexNumberedHeadings(!doc->exportTexNumberedHeadings());
        });
        verifySurvivesEditUndo([&]() {
            doc->setTitle(QStringLiteral("Renamed Notebook"));
        });
        verifySurvivesEditUndo([&]() {
            doc->cellModel()->updateOutputViewMode(0, QStringLiteral("linear"));
        });
        verifySurvivesEditUndo([&]() {
            doc->cellModel()->setCollapsed(0, true);
        });
        verifySurvivesEditUndo([&]() {
            doc->cellModel()->updatePlotField(1, QStringLiteral("collapsed"), true);
        });
    }

    void testImageMetadataUndoAfterSaveAsAndEmbeddedRebase()
    {
        QTemporaryDir rootDir;
        QVERIFY(rootDir.isValid());
        QVERIFY(QDir(rootDir.path()).mkpath(QStringLiteral("dirA")));
        QVERIFY(QDir(rootDir.path()).mkpath(QStringLiteral("dirB")));

        const QString pngPath = rootDir.filePath(QStringLiteral("dirA/pic.png"));
        QImage img(12, 12, QImage::Format_ARGB32);
        img.fill(Qt::blue);
        QVERIFY(img.save(pngPath, "PNG"));

        const QString nbA = rootDir.filePath(QStringLiteral("dirA/nb.smax"));
        const QString nbB = rootDir.filePath(QStringLiteral("dirB/nb2.smax"));

        AppSettings settings;
        WorkspaceManager ws(&settings);
        NotebookDocument *doc = ws.createNotebook();

        // Save initial notebook in dirA
        QVERIFY(ws.saveDocumentAs(doc, QUrl::fromLocalFile(nbA)));

        // Add a linked image and an embedded image from dirA/pic.png
        const QString linkedId = doc->addImageCell();
        const int linkedRow = doc->cellModel()->indexOfId(linkedId);
        QVERIFY(doc->setImageFromFile(linkedRow, pngPath, false));
        QCOMPARE(doc->cellModel()->cellAt(linkedRow)->image.filePath, QStringLiteral("pic.png"));

        const QString embeddedId = doc->addImageCell();
        const int embeddedRow = doc->cellModel()->indexOfId(embeddedId);
        QVERIFY(doc->setImageFromFile(embeddedRow, pngPath, true));
        QCOMPARE(doc->cellModel()->cellAt(embeddedRow)->image.filePath, QStringLiteral("pic.png"));

        // Edit metadata on the linked image before Save As
        doc->setImageCaption(linkedRow, QStringLiteral("Before Save As"));
        doc->setImageWidthPercent(linkedRow, 60);
        doc->setImageAlignment(linkedRow, QStringLiteral("left"));

        // Save As to dirB/nb2.smax
        QVERIFY(ws.saveDocumentAs(doc, QUrl::fromLocalFile(nbB)));

        const QString expectedRebased = QStringLiteral("../dirA/pic.png");
        QCOMPARE(doc->cellModel()->cellAt(linkedRow)->image.filePath, expectedRebased);
        QCOMPARE(doc->cellModel()->cellAt(embeddedRow)->image.filePath, expectedRebased);

        // Undoing metadata edits after Save As must NOT revert the rebased linked filePath
        doc->undo(); // alignment
        QCOMPARE(doc->cellModel()->cellAt(linkedRow)->image.alignment, QStringLiteral("center"));
        QCOMPARE(doc->cellModel()->cellAt(linkedRow)->image.filePath, expectedRebased);

        doc->undo(); // width
        QCOMPARE(doc->cellModel()->cellAt(linkedRow)->image.widthPercent, 0);
        QCOMPARE(doc->cellModel()->cellAt(linkedRow)->image.filePath, expectedRebased);

        doc->undo(); // caption
        QCOMPARE(doc->cellModel()->cellAt(linkedRow)->image.caption, QString());
        QCOMPARE(doc->cellModel()->cellAt(linkedRow)->image.filePath, expectedRebased);
        QCOMPARE(NotebookDocument::resolveImagePath(doc->cellModel()->cellAt(linkedRow)->image.filePath, doc->filePath()),
                 QDir::cleanPath(pngPath));

        // Converting the embedded image to linked without specifying a new path must succeed
        // because Save As rebased its remembered filePath
        QVERIFY(doc->convertImageToLinked(embeddedRow, QString()));
        QVERIFY(!doc->cellModel()->cellAt(embeddedRow)->image.embedded);
        QCOMPARE(doc->cellModel()->cellAt(embeddedRow)->image.filePath, expectedRebased);
    }

    void testRemoveCellRedoRefreshesSnapshot()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);

        NotebookCell mathCell;
        mathCell.id = QStringLiteral("math-refresh-1");
        mathCell.type = CellType::Math;
        mathCell.input = QStringLiteral("1+1");
        mathCell.executionCount = 1;
        mathCell.outputLatex = QStringLiteral("2");
        mathCell.outputLinear = QStringLiteral("2");
        mathCell.output2D = QStringLiteral("2");
        doc.cellModel()->setCells({mathCell});
        doc.clearUndoStack();

        // Delete, then undo
        doc.removeCell(0);
        QCOMPARE(doc.cellModel()->rowCount(), 0);
        doc.undo();
        QCOMPARE(doc.cellModel()->rowCount(), 1);
        QCOMPARE(doc.cellModel()->cellAt(0)->outputLinear, QStringLiteral("2"));

        // Simulate re-evaluation with new outputs while redo is still on the stack
        NotebookCell *restored = doc.cellModel()->mutableCellAt(0);
        QVERIFY(restored != nullptr);
        restored->executionCount = 2;
        restored->outputLatex = QStringLiteral("42");
        restored->outputLinear = QStringLiteral("42");
        restored->output2D = QStringLiteral("42");

        // Redo delete, then undo a second time: new outputs must be preserved
        doc.redo();
        QCOMPARE(doc.cellModel()->rowCount(), 0);
        doc.undo();
        QCOMPARE(doc.cellModel()->rowCount(), 1);
        QCOMPARE(doc.cellModel()->cellAt(0)->executionCount, 2);
        QCOMPARE(doc.cellModel()->cellAt(0)->outputLatex, QStringLiteral("42"));
        QCOMPARE(doc.cellModel()->cellAt(0)->outputLinear, QStringLiteral("42"));
        QCOMPARE(doc.cellModel()->cellAt(0)->output2D, QStringLiteral("42"));
    }

    void testImageMetadataEditsDoNotRewriteTempFile()
    {
        QStandardPaths::setTestModeEnabled(true);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString pngPath1 = dir.filePath(QStringLiteral("img1.png"));
        const QString pngPath2 = dir.filePath(QStringLiteral("img2.png"));
        QImage img(16, 16, QImage::Format_ARGB32);
        img.fill(Qt::blue);
        QVERIFY(img.save(pngPath1, "PNG"));
        img.fill(Qt::green);
        QVERIFY(img.save(pngPath2, "PNG"));

        AppSettings settings;
        WorkspaceManager ws(&settings);
        NotebookDocument *doc = ws.createNotebook();

        const QString id = doc->addImageCell();
        const int row = doc->cellModel()->indexOfId(id);
        QVERIFY(row >= 0);

        QVERIFY(doc->setImageFromFile(row, pngPath1, true));
        const int rev1 = doc->cellModel()->cellAt(row)->imageRevision;
        const QString preview1 = doc->cellModel()->cellAt(row)->imagePreviewPath;
        QVERIFY(!preview1.isEmpty());
        QVERIFY(QFileInfo::exists(preview1));

        // Caption, width, and alignment edits (plus undo/redo) must not rewrite the temp file
        doc->setImageCaption(row, QStringLiteral("A"));
        doc->setImageCaption(row, QStringLiteral("AB"));
        doc->setImageWidthPercent(row, 40);
        doc->setImageWidthPercent(row, 65);
        doc->setImageAlignment(row, QStringLiteral("left"));

        QCOMPARE(doc->cellModel()->cellAt(row)->imageRevision, rev1);
        QCOMPARE(doc->cellModel()->cellAt(row)->imagePreviewPath, preview1);
        QVERIFY(QFileInfo::exists(preview1));

        doc->undo();
        doc->undo();
        doc->undo();
        QCOMPARE(doc->cellModel()->cellAt(row)->imageRevision, rev1);
        QCOMPARE(doc->cellModel()->cellAt(row)->imagePreviewPath, preview1);
        QVERIFY(QFileInfo::exists(preview1));

        doc->redo();
        QCOMPARE(doc->cellModel()->cellAt(row)->imageRevision, rev1);
        QCOMPARE(doc->cellModel()->cellAt(row)->imagePreviewPath, preview1);

        // Replacing the embedded image writes a new temp file and deletes the old one
        QVERIFY(doc->setImageFromFile(row, pngPath2, true));
        const int rev2 = doc->cellModel()->cellAt(row)->imageRevision;
        const QString preview2 = doc->cellModel()->cellAt(row)->imagePreviewPath;
        QVERIFY(rev2 > rev1);
        QVERIFY(preview2 != preview1);
        QVERIFY(QFileInfo::exists(preview2));
        QVERIFY(!QFileInfo::exists(preview1));

        // Converting embedded -> linked deletes temp file; linked -> embedded keeps user's linked file
        const QString linkedOut = dir.filePath(QStringLiteral("linked.png"));
        QVERIFY(doc->convertImageToLinked(row, linkedOut));
        QVERIFY(!QFileInfo::exists(preview2));
        QVERIFY(QFileInfo::exists(linkedOut));

        QVERIFY(doc->convertImageToEmbedded(row));
        QVERIFY(QFileInfo::exists(linkedOut));
        QVERIFY(QFileInfo::exists(doc->cellModel()->cellAt(row)->imagePreviewPath));
    }

    void testDeleteAndInsertUndoResetsRuntimeBusyFlags()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);

        const QString mathId = doc.addMathCell();
        const QString plotId = doc.addPlotCell();
        const QString latexId = doc.addLatexCell();

        const int mathRow = doc.cellModel()->indexOfId(mathId);
        const int plotRow = doc.cellModel()->indexOfId(plotId);
        const int latexRow = doc.cellModel()->indexOfId(latexId);
        QVERIFY(mathRow >= 0 && plotRow >= 0 && latexRow >= 0);

        // Simulate in-flight async operations when deleting cells
        doc.cellModel()->mutableCellAt(mathRow)->busy = true;
        doc.cellModel()->mutableCellAt(mathRow)->plotBusy = true;
        doc.cellModel()->mutableCellAt(plotRow)->plotBusy = true;
        doc.cellModel()->mutableCellAt(latexRow)->latexBusy = true;

        // RemoveCellCommand: deleting while busy and undoing must clear busy flags
        doc.removeCell(latexRow);
        doc.undo();
        const int restoredLatexRow = doc.cellModel()->indexOfId(latexId);
        QVERIFY(restoredLatexRow >= 0);
        QVERIFY(!doc.cellModel()->cellAt(restoredLatexRow)->latexBusy);

        doc.removeCell(doc.cellModel()->indexOfId(plotId));
        doc.undo();
        const int restoredPlotRow = doc.cellModel()->indexOfId(plotId);
        QVERIFY(restoredPlotRow >= 0);
        QVERIFY(!doc.cellModel()->cellAt(restoredPlotRow)->plotBusy);

        doc.removeCell(doc.cellModel()->indexOfId(mathId));
        doc.undo();
        const int restoredMathRow = doc.cellModel()->indexOfId(mathId);
        QVERIFY(restoredMathRow >= 0);
        QVERIFY(!doc.cellModel()->cellAt(restoredMathRow)->busy);
        QVERIFY(!doc.cellModel()->cellAt(restoredMathRow)->plotBusy);

        // InsertCellCommand: undoing an insert while busy and redoing must clear busy flags
        const QString insertedMathId = doc.addMathCell();
        const int insertedMathRow = doc.cellModel()->indexOfId(insertedMathId);
        QVERIFY(insertedMathRow >= 0);
        doc.cellModel()->mutableCellAt(insertedMathRow)->busy = true;
        doc.cellModel()->mutableCellAt(insertedMathRow)->plotBusy = true;

        doc.undo();
        QCOMPARE(doc.cellModel()->indexOfId(insertedMathId), -1);
        doc.redo();
        const int redoneMathRow = doc.cellModel()->indexOfId(insertedMathId);
        QVERIFY(redoneMathRow >= 0);
        QVERIFY(!doc.cellModel()->cellAt(redoneMathRow)->busy);
        QVERIFY(!doc.cellModel()->cellAt(redoneMathRow)->plotBusy);

        const QString insertedLatexId = doc.addLatexCell();
        const int insertedLatexRow = doc.cellModel()->indexOfId(insertedLatexId);
        QVERIFY(insertedLatexRow >= 0);
        doc.cellModel()->mutableCellAt(insertedLatexRow)->latexBusy = true;

        doc.undo();
        QCOMPARE(doc.cellModel()->indexOfId(insertedLatexId), -1);
        doc.redo();
        const int redoneLatexRow = doc.cellModel()->indexOfId(insertedLatexId);
        QVERIFY(redoneLatexRow >= 0);
        QVERIFY(!doc.cellModel()->cellAt(redoneLatexRow)->latexBusy);
    }
};

QTEST_MAIN(TestUndo)
#include "tst_undo.moc"
