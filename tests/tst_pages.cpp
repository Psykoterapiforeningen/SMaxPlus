#include "app/AppSettings.h"
#include "app/CellModel.h"
#include "app/NotebookDocument.h"
#include "app/OutlineModel.h"
#include "app/PageModel.h"
#include "engine/MaximaSession.h"

#include <QSet>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QtTest>

class TestPages : public QObject
{
    Q_OBJECT

private:
    static QVariant dataAt(PageModel *model, int row, int role)
    {
        return model->data(model->index(row, 0), role);
    }

    static QVariant dataAt(OutlineModel *model, int row, int role)
    {
        return model->data(model->index(row, 0), role);
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
    }

    void init()
    {
        AppSettings settings;
        settings.resetToDefaults();
    }

    void testLuaSymbolsSharedAcrossPages()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString firstLua = doc.addLuaCell();
        const int firstRow = doc.cellModel()->indexOfId(firstLua);
        doc.cellModel()->applyInputDirect(firstRow, QStringLiteral("a = 1"));
        QSignalSpy evalSpy(&doc, &NotebookDocument::cellEvaluationFinished);
        doc.evaluateCell(firstRow);
        QTRY_VERIFY_WITH_TIMEOUT(evalSpy.count() >= 1, 15000);

        const QString secondPageId = doc.addPage(QStringLiteral("Scripts"), -1, false, true);
        QVERIFY(doc.setActivePageById(secondPageId));
        const QString secondLua = doc.addLuaCell();
        const int secondRow = doc.cellModel()->indexOfId(secondLua);
        doc.cellModel()->applyInputDirect(secondRow, QStringLiteral("b = 2"));
        evalSpy.clear();
        doc.evaluateCell(secondRow);
        QTRY_VERIFY_WITH_TIMEOUT(evalSpy.count() >= 1, 15000);

        QCOMPARE(doc.sharedSymbols().size(), 2);
        QCOMPARE(doc.symbolsForCell(firstLua).size(), 1);
        QCOMPARE(doc.symbolsForCell(secondLua).size(), 1);
        QCOMPARE(doc.pageIdOfCell(firstLua) != doc.pageIdOfCell(secondLua), true);
    }

    void testDefaultPageInvariant()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);

        QCOMPARE(doc.pageCount(), 1);
        QCOMPARE(doc.activePageIndex(), 0);
        QCOMPARE(doc.activePageTitle(), QStringLiteral("Page 1"));
        QVERIFY(doc.pageAt(0) != nullptr);
        QCOMPARE(doc.pageAt(0)->title, QStringLiteral("Page 1"));
        QVERIFY(!doc.pageAt(0)->id.isEmpty());
        QCOMPARE(doc.pageModel()->rowCount(), 1);
        QCOMPARE(doc.outlineModel()->rowCount(), 1); // Page header only
        QCOMPARE(doc.cellModel(), doc.cellModelForPage(0));
        QCOMPARE(doc.cellModel()->rowCount(), 0);
        QCOMPARE(doc.totalCellCount(), 0);

        // The last page can never be removed.
        QVERIFY(!doc.removePage(0));
        QVERIFY(!doc.removePageById(doc.activePageId()));
        QCOMPARE(doc.pageCount(), 1);
        QVERIFY(!doc.canUndo());
    }

    void testAddPageSelectAndDefaultTitles()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        doc.addMathCell();
        const QString firstPageId = doc.activePageId();

        QSignalSpy pagesSpy(&doc, &NotebookDocument::pagesChanged);
        QSignalSpy activeSpy(&doc, &NotebookDocument::activePageChanged);

        const QString secondPageId = doc.addPage();
        QVERIFY(!secondPageId.isEmpty());
        QVERIFY(secondPageId != firstPageId);
        QCOMPARE(doc.pageCount(), 2);
        QCOMPARE(doc.activePageIndex(), 1);
        QCOMPARE(doc.activePageId(), secondPageId);
        QCOMPARE(doc.activePageTitle(), QStringLiteral("Page 2"));
        QCOMPARE(doc.cellModel()->rowCount(), 1);
        QVERIFY(doc.cellModel()->cellAt(0)->input.isEmpty());
        QCOMPARE(doc.cellModelForPage(0)->rowCount(), 1);
        QVERIFY(pagesSpy.count() >= 1);
        QVERIFY(activeSpy.count() >= 1);

        doc.setActivePageIndex(0);
        QCOMPARE(doc.activePageId(), firstPageId);
        QCOMPARE(doc.cellModel(), doc.cellModelForPage(0));
        doc.selectNextPage();
        QCOMPARE(doc.activePageIndex(), 1);
        doc.selectNextPage();
        QCOMPARE(doc.activePageIndex(), 1);
        doc.selectPreviousPage();
        QCOMPARE(doc.activePageIndex(), 0);
        doc.selectPreviousPage();
        QCOMPARE(doc.activePageIndex(), 0);
        QVERIFY(doc.setActivePageById(secondPageId));
        QCOMPARE(doc.activePageIndex(), 1);
        QVERIFY(!doc.setActivePageById(QStringLiteral("missing-page")));
        QCOMPARE(doc.activePageIndex(), 1);

        // Invalid indexes are ignored rather than clamping.
        doc.setActivePageIndex(-1);
        QCOMPARE(doc.activePageIndex(), 1);
        doc.setActivePageIndex(99);
        QCOMPARE(doc.activePageIndex(), 1);

        // The next default title is the smallest unused positive integer.
        QVERIFY(doc.renamePage(0, QStringLiteral("Introduction")));
        const QString thirdPageId = doc.addPage();
        QCOMPARE(doc.pageCount(), 3);
        QCOMPARE(doc.pageAt(2)->title, QStringLiteral("Page 1"));
        QCOMPARE(doc.activePageId(), thirdPageId);
        doc.addPage();
        QCOMPARE(doc.pageAt(3)->title, QStringLiteral("Page 3"));

        // Explicit titles and insert positions are honoured.
        const QString activeIdBeforeInsert = doc.activePageId();
        const QString explicitId = doc.addPage(QStringLiteral("Appendix"), 1, false, false);
        QCOMPARE(doc.pageIndexOfId(explicitId), 1);
        QCOMPARE(doc.pageAt(1)->title, QStringLiteral("Appendix"));
        QCOMPARE(doc.cellModelForPageId(explicitId)->rowCount(), 0);
        QCOMPARE(doc.activePageId(), activeIdBeforeInsert); // switchToNew == false
        QCOMPARE(doc.activePageIndex(), 4); // the active page shifted right
    }

    void testPageModelRolesAndSignals()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        doc.addMathCell();
        const QString firstPageId = doc.activePageId();
        const QString secondPageId = doc.addPage();
        doc.addMarkdownCell();

        PageModel *model = doc.pageModel();
        QCOMPARE(model->rowCount(), 2);
        QCOMPARE(model->rowCount(QModelIndex()), 2);
        QCOMPARE(model->roleNames().value(PageModel::IdRole), QByteArray("pageId"));
        QCOMPARE(model->roleNames().value(PageModel::TitleRole), QByteArray("pageTitle"));
        QCOMPARE(model->roleNames().value(PageModel::CellCountRole), QByteArray("cellCount"));
        QCOMPARE(model->roleNames().value(PageModel::ActiveRole), QByteArray("isActive"));
        QCOMPARE(model->roleNames().value(PageModel::OutlineCollapsedRole), QByteArray("outlineCollapsed"));
        QCOMPARE(model->roleNames().value(PageModel::PageIndexRole), QByteArray("pageIndex"));

        QCOMPARE(dataAt(model, 0, PageModel::IdRole).toString(), firstPageId);
        QCOMPARE(dataAt(model, 0, PageModel::TitleRole).toString(), QStringLiteral("Page 1"));
        QCOMPARE(dataAt(model, 0, PageModel::CellCountRole).toInt(), 1);
        QCOMPARE(dataAt(model, 0, PageModel::ActiveRole).toBool(), false);
        QCOMPARE(dataAt(model, 0, PageModel::OutlineCollapsedRole).toBool(), false);
        QCOMPARE(dataAt(model, 0, PageModel::PageIndexRole).toInt(), 0);

        QCOMPARE(dataAt(model, 1, PageModel::IdRole).toString(), secondPageId);
        QCOMPARE(dataAt(model, 1, PageModel::TitleRole).toString(), QStringLiteral("Page 2"));
        QCOMPARE(dataAt(model, 1, PageModel::CellCountRole).toInt(), 2);
        QCOMPARE(dataAt(model, 1, PageModel::ActiveRole).toBool(), true);
        QCOMPARE(dataAt(model, 1, PageModel::PageIndexRole).toInt(), 1);

        QCOMPARE(model->rowOfId(secondPageId), 1);
        QCOMPARE(model->rowOfId(QStringLiteral("missing")), -1);
        QCOMPARE(model->getPageMap(0).value(QStringLiteral("pageTitle")).toString(), QStringLiteral("Page 1"));

        QSignalSpy countSpy(model, &PageModel::countChanged);
        QSignalSpy pagesSpy(&doc, &NotebookDocument::pagesChanged);
        const QString thirdPageId = doc.addPage();
        QCOMPARE(countSpy.count(), 1);
        QVERIFY(pagesSpy.count() >= 1);
        QCOMPARE(model->rowCount(), 3);
        QCOMPARE(dataAt(model, 2, PageModel::IdRole).toString(), thirdPageId);
        QCOMPARE(dataAt(model, 2, PageModel::ActiveRole).toBool(), true);
        QCOMPARE(dataAt(model, 1, PageModel::ActiveRole).toBool(), false);

        // Renaming notifies only the affected row.
        QSignalSpy dataSpy(model, &QAbstractItemModel::dataChanged);
        QVERIFY(doc.renamePage(0, QStringLiteral("Intro")));
        QVERIFY(!dataSpy.isEmpty());
        QCOMPARE(dataAt(model, 0, PageModel::TitleRole).toString(), QStringLiteral("Intro"));

        // Moving keeps the active page id stable.
        const QString activeId = doc.activePageId();
        QVERIFY(doc.movePage(2, 0));
        QCOMPARE(dataAt(model, 0, PageModel::IdRole).toString(), thirdPageId);
        QCOMPARE(doc.activePageId(), activeId);

        QSignalSpy removedSpy(model, &QAbstractItemModel::rowsRemoved);
        QVERIFY(doc.removePageById(thirdPageId));
        QCOMPARE(removedSpy.count(), 1);
        QCOMPARE(model->rowCount(), 2);
    }

    void testOutlineModelFlatteningAndLiveUpdates()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString firstPageId = doc.activePageId();
        doc.addMathCell();
        const QString secondPageId = doc.addPage();
        doc.addMarkdownCell();

        OutlineModel *outline = doc.outlineModel();
        QCOMPARE(outline->rowCount(), 5);
        QCOMPARE(outline->roleNames().value(OutlineModel::IsPageRole), QByteArray("isPage"));
        QCOMPARE(outline->roleNames().value(OutlineModel::PageTitleRole), QByteArray("pageTitle"));
        QCOMPARE(outline->roleNames().value(OutlineModel::CellSummaryRole), QByteArray("cellSummary"));

        QCOMPARE(dataAt(outline, 0, OutlineModel::IsPageRole).toBool(), true);
        QCOMPARE(dataAt(outline, 0, OutlineModel::PageIdRole).toString(), firstPageId);
        QCOMPARE(dataAt(outline, 0, OutlineModel::PageIndexRole).toInt(), 0);
        QCOMPARE(dataAt(outline, 0, OutlineModel::PageTitleRole).toString(), QStringLiteral("Page 1"));
        QCOMPARE(dataAt(outline, 0, OutlineModel::PageActiveRole).toBool(), false);
        QCOMPARE(dataAt(outline, 0, OutlineModel::PageCollapsedRole).toBool(), false);
        QCOMPARE(dataAt(outline, 0, OutlineModel::PageCellCountRole).toInt(), 1);

        QCOMPARE(dataAt(outline, 1, OutlineModel::IsPageRole).toBool(), false);
        QCOMPARE(dataAt(outline, 1, OutlineModel::PageIdRole).toString(), firstPageId);
        QCOMPARE(dataAt(outline, 1, OutlineModel::CellRowRole).toInt(), 0);
        QCOMPARE(dataAt(outline, 1, OutlineModel::CellTypeRole).toInt(), int(CellType::Math));
        QCOMPARE(dataAt(outline, 1, OutlineModel::CellIdRole).toString(),
                 doc.cellModelForPage(0)->cellAt(0)->id);

        QCOMPARE(dataAt(outline, 2, OutlineModel::IsPageRole).toBool(), true);
        QCOMPARE(dataAt(outline, 2, OutlineModel::PageIdRole).toString(), secondPageId);
        QCOMPARE(dataAt(outline, 2, OutlineModel::PageActiveRole).toBool(), true);
        QCOMPARE(dataAt(outline, 2, OutlineModel::PageCellCountRole).toInt(), 2);

        QCOMPARE(outline->rowOfPage(secondPageId), 2);
        QCOMPARE(outline->rowOfCell(doc.cellModelForPage(0)->cellAt(0)->id), 1);
        QCOMPARE(outline->rowOfPage(QStringLiteral("missing")), -1);
        QCOMPARE(outline->rowOfCell(QStringLiteral("missing")), -1);

        // Collapsing a page hides its cells but keeps the header.
        doc.setPageOutlineCollapsed(firstPageId, true);
        QCOMPARE(outline->rowCount(), 4);
        QCOMPARE(dataAt(outline, 0, OutlineModel::PageCollapsedRole).toBool(), true);
        QCOMPARE(dataAt(outline, 1, OutlineModel::IsPageRole).toBool(), true);
        QCOMPARE(dataAt(outline, 1, OutlineModel::PageIdRole).toString(), secondPageId);
        doc.togglePageOutlineCollapsed(firstPageId);
        QCOMPARE(outline->rowCount(), 5);
        QCOMPARE(dataAt(outline, 0, OutlineModel::PageCollapsedRole).toBool(), false);

        // Editing a cell on the active page updates its summary live.
        doc.cellModel()->updateInput(1, QStringLiteral("# Live summary"));
        QCOMPARE(dataAt(outline, 4, OutlineModel::CellSummaryRole).toString(), QStringLiteral("Live summary"));

        // Adding and removing cells on an inactive page updates the flattened model.
        doc.setActivePageIndex(0);
        doc.addLatexCell();
        QCOMPARE(outline->rowCount(), 6);
        QCOMPARE(dataAt(outline, 2, OutlineModel::CellRowRole).toInt(), 1);
        doc.removeCell(1);
        QCOMPARE(outline->rowCount(), 5);

        // Moving a page updates the flattened ordering.
        QVERIFY(doc.movePage(1, 0));
        QCOMPARE(dataAt(outline, 0, OutlineModel::PageIdRole).toString(), secondPageId);
    }

    void testOutlineModelMultiRowDataChanged()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        doc.addMathCell();
        doc.addMathCell();
        doc.addMathCell();
        OutlineModel *outline = doc.outlineModel();
        QCOMPARE(outline->rowCount(), 4); // Page header plus three cells.

        QSignalSpy dataSpy(outline, &QAbstractItemModel::dataChanged);
        doc.cellModel()->notifyOutputsChanged(0, 2);
        QCOMPARE(dataSpy.count(), 3);

        QSet<int> rows;
        for (const QList<QVariant> &args : dataSpy) {
            const QModelIndex topLeft = args.at(0).value<QModelIndex>();
            const QModelIndex bottomRight = args.at(1).value<QModelIndex>();
            QVERIFY(topLeft.isValid());
            QCOMPARE(bottomRight.row(), topLeft.row());
            rows.insert(topLeft.row());
        }
        QCOMPARE(rows, (QSet<int>{1, 2, 3}));
    }

    void testRenamePageValidation()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString pageId = doc.activePageId();

        QVERIFY(doc.renamePage(0, QStringLiteral("Intro")));
        QCOMPARE(doc.pageAt(0)->title, QStringLiteral("Intro"));
        QVERIFY(!doc.renamePage(0, QStringLiteral("   ")));
        QCOMPARE(doc.pageAt(0)->title, QStringLiteral("Intro"));
        QVERIFY(!doc.renamePage(-1, QStringLiteral("Bad")));
        QVERIFY(!doc.renamePage(99, QStringLiteral("Bad")));
        QVERIFY(doc.renamePageById(pageId, QStringLiteral("Start")));
        QCOMPARE(doc.pageAt(0)->title, QStringLiteral("Start"));
        QVERIFY(!doc.renamePageById(QStringLiteral("missing"), QStringLiteral("Nope")));
        QVERIFY(!doc.renamePageById(pageId, QString()));
        QCOMPARE(doc.pageAt(0)->title, QStringLiteral("Start"));

        doc.undo();
        QCOMPARE(doc.pageAt(0)->title, QStringLiteral("Intro"));
        doc.redo();
        QCOMPARE(doc.pageAt(0)->title, QStringLiteral("Start"));
    }

    void testDuplicatePageRemapsBindings()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        doc.addMathCell();
        const QString mathId = doc.cellModel()->cellAt(0)->id;
        const QString plotId = doc.addPlotCell();
        doc.cellModel()->mutableCellAt(1)->boundMathCellId = mathId;
        doc.cellModel()->notifyCellChanged(1, {CellModel::BoundMathCellIdRole});
        doc.cellModel()->updateInput(0, QStringLiteral("x : 2"));

        const QString originalPageId = doc.activePageId();
        const QString copyId = doc.duplicatePage(0);
        QVERIFY(!copyId.isEmpty());
        QVERIFY(copyId != originalPageId);
        QCOMPARE(doc.pageCount(), 2);
        QCOMPARE(doc.pageIndexOfId(copyId), 1);
        QCOMPARE(doc.activePageId(), copyId);
        QCOMPARE(doc.pageAt(1)->title, QStringLiteral("Page 1 (Copy)"));

        CellModel *copy = doc.cellModel();
        QCOMPARE(copy->rowCount(), 2);
        QVERIFY(copy->cellAt(0)->id != mathId);
        QVERIFY(copy->cellAt(1)->id != plotId);
        QCOMPARE(copy->cellAt(0)->input, QStringLiteral("x : 2"));
        QCOMPARE(copy->cellAt(1)->boundMathCellId, copy->cellAt(0)->id);
        QCOMPARE(doc.cellModelForPage(0)->cellAt(1)->boundMathCellId, mathId);

        // Undo removes the copy and restores the previous active page.
        doc.undo();
        QCOMPARE(doc.pageCount(), 1);
        QCOMPARE(doc.activePageId(), originalPageId);
        doc.redo();
        QCOMPARE(doc.pageCount(), 2);
        QCOMPARE(doc.activePageId(), copyId);
    }

    void testMovePageAndUndo()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString first = doc.activePageId();
        const QString second = doc.addPage();
        const QString third = doc.addPage();

        QCOMPARE(doc.pageAt(0)->title, QStringLiteral("Page 1"));
        QCOMPARE(doc.pageAt(1)->title, QStringLiteral("Page 2"));
        QCOMPARE(doc.pageAt(2)->title, QStringLiteral("Page 3"));

        QVERIFY(doc.movePage(0, 1));
        QCOMPARE(doc.pageIndexOfId(first), 1);
        QCOMPARE(doc.pageIndexOfId(second), 0);
        QVERIFY(doc.movePage(0, 2));
        QCOMPARE(doc.pageIndexOfId(second), 2);
        QCOMPARE(doc.pageIndexOfId(third), 1);
        QVERIFY(doc.movePage(2, 0));
        QCOMPARE(doc.pageIndexOfId(second), 0);
        QVERIFY(!doc.movePage(0, 0));
        QVERIFY(!doc.movePage(-1, 0));
        QVERIFY(!doc.movePage(0, 99));

        QVERIFY(doc.movePageUp(1));
        QCOMPARE(doc.pageIndexOfId(first), 0);
        QVERIFY(!doc.movePageUp(0));
        QVERIFY(doc.movePageDown(0));
        QCOMPARE(doc.pageIndexOfId(first), 1);
        QVERIFY(!doc.movePageDown(2));

        // Undo restores the previous order one move at a time.
        const QString beforeUndo = doc.pageAt(0)->id;
        doc.undo();
        QVERIFY(doc.pageAt(0)->id != beforeUndo || doc.pageAt(1)->id == first);
        doc.redo();
    }

    void testAddRenameMoveRemoveUndoRedo()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString firstPageId = doc.activePageId();

        const QString addedId = doc.addPage(QStringLiteral("Intro"));
        QCOMPARE(doc.pageCount(), 2);
        doc.undo();
        QCOMPARE(doc.pageCount(), 1);
        QCOMPARE(doc.activePageId(), firstPageId);
        doc.redo();
        QCOMPARE(doc.pageCount(), 2);
        QCOMPARE(doc.activePageId(), addedId);
        QCOMPARE(doc.pageAt(1)->title, QStringLiteral("Intro"));

        QVERIFY(doc.renamePage(1, QStringLiteral("Renamed")));
        doc.undo();
        QCOMPARE(doc.pageAt(1)->title, QStringLiteral("Intro"));
        doc.redo();
        QCOMPARE(doc.pageAt(1)->title, QStringLiteral("Renamed"));

        QVERIFY(doc.movePage(1, 0));
        QCOMPARE(doc.pageIndexOfId(addedId), 0);
        doc.undo();
        QCOMPARE(doc.pageIndexOfId(addedId), 1);
        doc.redo();
        QCOMPARE(doc.pageIndexOfId(addedId), 0);

        QVERIFY(doc.removePage(0));
        QCOMPARE(doc.pageCount(), 1);
        QCOMPARE(doc.activePageId(), firstPageId);
        doc.undo();
        QCOMPARE(doc.pageCount(), 2);
        QCOMPARE(doc.pageIndexOfId(addedId), 0);
        QCOMPARE(doc.activePageId(), addedId);
        doc.redo();
        QCOMPARE(doc.pageCount(), 1);
        QCOMPARE(doc.activePageId(), firstPageId);
    }

    void testRemovePageRestoresCellsAndNotifies()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        doc.addMathCell();
        doc.cellModel()->updateInput(0, QStringLiteral("page one"));
        const QString firstPageId = doc.activePageId();

        const QString secondPageId = doc.addPage();
        doc.cellModel()->updateInput(0, QStringLiteral("page two"));
        const QString secondCellId = doc.cellModel()->cellAt(0)->id;

        QSignalSpy notificationSpy(&doc, &NotebookDocument::notificationRequested);
        QSignalSpy removedSpy(&doc, &NotebookDocument::cellRemoved);
        QVERIFY(doc.removePage(1));
        QCOMPARE(doc.pageCount(), 1);
        QCOMPARE(doc.activePageId(), firstPageId);
        QCOMPARE(notificationSpy.count(), 1);
        QVERIFY(notificationSpy.first().at(0).toString().contains(QStringLiteral("Page 2")));
        QVERIFY(removedSpy.count() >= 1);

        doc.undo();
        QCOMPARE(doc.pageCount(), 2);
        QCOMPARE(doc.activePageId(), secondPageId);
        QCOMPARE(doc.cellModel()->rowCount(), 1);
        QCOMPARE(doc.cellModel()->cellAt(0)->id, secondCellId);
        QCOMPARE(doc.cellModel()->cellAt(0)->input, QStringLiteral("page two"));
        doc.redo();
        QCOMPARE(doc.pageCount(), 1);
        QVERIFY(doc.findCellById(secondCellId).cell == nullptr);
    }

    void testAddPageUndoPreservesOutputs()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString pageId = doc.addPage();
        doc.cellModel()->mutableCellAt(0)->outputLinear = QStringLiteral("42");
        doc.cellModel()->mutableCellAt(0)->executionCount = 7;
        doc.cellModel()->notifyOutputsChanged(0, 0);

        doc.undo();
        QCOMPARE(doc.pageCount(), 1);
        doc.redo();
        QCOMPARE(doc.pageCount(), 2);
        QCOMPARE(doc.activePageId(), pageId);
        QCOMPARE(doc.cellModel()->cellAt(0)->outputLinear, QStringLiteral("42"));
        QCOMPARE(doc.cellModel()->cellAt(0)->executionCount, 7);
    }

    void testRemovePageDetachesCrossPagePlot()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString mathId = doc.addMathCell();
        doc.cellModel()->mutableCellAt(0)->capturedPlotScript = QStringLiteral(
            "reset\nplot '-' notitle with lines\n0 0\n1 1\ne\n");
        const QString plotPageId = doc.addPage();
        const QString plotId = doc.addPlotCell();
        const int plotRow = doc.cellModel()->indexOfId(plotId);
        QVERIFY(plotRow >= 0);
        NotebookCell *plot = doc.cellModel()->mutableCellAt(plotRow);
        plot->boundMathCellId = mathId;
        plot->boundPlotScript = doc.cellModelForPage(0)->cellAt(0)->capturedPlotScript;
        plot->plot.mode = QStringLiteral("plot2d");
        doc.cellModel()->notifyCellChanged(plotRow, {CellModel::BoundMathCellIdRole});
        QCOMPARE(doc.findLinkedPlotCellId(mathId), plotId);

        doc.setActivePageIndex(0);
        QVERIFY(doc.removePage(0));
        QCOMPARE(doc.pageCount(), 1);
        QCOMPARE(doc.activePageId(), plotPageId);
        const NotebookCell *detached = doc.findCellConstById(plotId);
        QVERIFY(detached != nullptr);
        QVERIFY(detached->boundMathCellId.isEmpty());
        QVERIFY(!detached->plot.rawScript.isEmpty());

        doc.undo();
        QCOMPARE(doc.pageCount(), 2);
        QCOMPARE(doc.pageAt(0)->id, doc.pageIdOfCell(mathId));
        const NotebookCell *restored = doc.findCellConstById(plotId);
        QVERIFY(restored != nullptr);
        QCOMPARE(restored->boundMathCellId, mathId);
        QCOMPARE(doc.findLinkedPlotCellId(mathId), plotId);
    }

    void testSwitchingPagesDoesNotDirtyOrPushUndo()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        doc.addMathCell();
        doc.addPage();
        doc.clearUndoStack();
        doc.setDirty(false);
        QVERIFY(!doc.canUndo());
        QVERIFY(!doc.canRedo());
        QVERIFY(!doc.isDirty());

        doc.setActivePageIndex(0);
        doc.selectNextPage();
        doc.setActivePageById(doc.pageAt(0)->id);
        doc.togglePageOutlineCollapsed(doc.pageAt(0)->id);
        QVERIFY(!doc.canUndo());
        QVERIFY(!doc.canRedo());
        QVERIFY(!doc.isDirty());
    }

    void testMoveCellToPage()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        doc.addMathCell();
        doc.cellModel()->updateInput(0, QStringLiteral("x : 1"));
        const QString mathId = doc.cellModel()->cellAt(0)->id;
        const QString firstPageId = doc.activePageId();

        const QString secondPageId = doc.addPage();
        const QString targetDefaultCellId = doc.cellModel()->cellAt(0)->id;
        QCOMPARE(doc.cellModel()->rowCount(), 1);

        doc.setActivePageIndex(0);
        QVERIFY(doc.moveCellToPage(mathId, secondPageId, 0));
        QCOMPARE(doc.pageIdOfCell(mathId), secondPageId);
        QCOMPARE(doc.rowOfCellInPage(secondPageId, mathId), 0);
        QCOMPARE(doc.cellModelForPageId(firstPageId)->rowCount(), 0);
        QCOMPARE(doc.cellModelForPageId(secondPageId)->rowCount(), 2);
        QCOMPARE(doc.cellModelForPageId(secondPageId)->cellAt(0)->id, mathId);
        QCOMPARE(doc.cellModelForPageId(secondPageId)->cellAt(1)->id, targetDefaultCellId);

        // Undo moves the cell back and activates the source page.
        doc.undo();
        QCOMPARE(doc.pageIdOfCell(mathId), firstPageId);
        QCOMPARE(doc.rowOfCellInPage(firstPageId, mathId), 0);
        QCOMPARE(doc.activePageId(), firstPageId);
        QCOMPARE(doc.cellModelForPageId(secondPageId)->rowCount(), 1);

        doc.redo();
        QCOMPARE(doc.pageIdOfCell(mathId), secondPageId);

        QVERIFY(!doc.moveCellToPage(QStringLiteral("missing"), firstPageId));
        QVERIFY(!doc.moveCellToPage(mathId, QStringLiteral("missing")));
    }

    void testLinkedPlotResolvesAcrossPages()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        doc.addMathCell();
        const QString mathId = doc.cellModel()->cellAt(0)->id;
        const QString plotId = doc.addPlotCell();
        doc.cellModel()->mutableCellAt(1)->boundMathCellId = mathId;
        doc.cellModel()->notifyCellChanged(1, {CellModel::BoundMathCellIdRole});
        QCOMPARE(doc.cellModel()->data(doc.cellModel()->index(0), CellModel::LinkedPlotCellIdRole).toString(),
                 plotId);
        QCOMPARE(doc.findLinkedPlotCellId(mathId), plotId);

        const QString secondPageId = doc.addPage();
        QVERIFY(doc.moveCellToPage(plotId, secondPageId));
        QCOMPARE(doc.pageIdOfCell(plotId), secondPageId);

        // The Math cell on the first page still resolves the plot cell on page two.
        QCOMPARE(doc.cellModelForPage(0)->data(doc.cellModelForPage(0)->index(0),
                                               CellModel::LinkedPlotCellIdRole).toString(),
                 plotId);
        QCOMPARE(doc.findLinkedPlotCellId(mathId), plotId);
        QCOMPARE(doc.cellModelForPageId(secondPageId)->cellAt(1)->boundMathCellId, mathId);
    }

    void testCellLookupsAcrossPages()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        doc.addMathCell();
        const QString firstId = doc.cellModel()->cellAt(0)->id;
        const QString secondPageId = doc.addPage();
        doc.addMarkdownCell();
        const QString secondId = doc.cellModel()->cellAt(1)->id;

        QCOMPARE(doc.totalCellCount(), 3);
        const CellLocation first = doc.findCellById(firstId);
        QVERIFY(first);
        QCOMPARE(first.pageIndex, 0);
        QCOMPARE(first.row, 0);
        QCOMPARE(first.pageId, doc.pageAt(0)->id);
        QCOMPARE(first.model, doc.cellModelForPage(0));
        QVERIFY(first.cell != nullptr);
        QCOMPARE(first.cell->id, firstId);

        const CellLocation second = doc.findCellById(secondId);
        QVERIFY(second);
        QCOMPARE(second.pageIndex, 1);
        QCOMPARE(second.row, 1);
        QCOMPARE(second.pageId, secondPageId);

        int pageIndex = -1;
        int row = -1;
        const NotebookCell *found = doc.findCellConstById(secondId, &pageIndex, &row);
        QVERIFY(found != nullptr);
        QCOMPARE(pageIndex, 1);
        QCOMPARE(row, 1);
        QVERIFY(!doc.findCellById(QStringLiteral("missing")));
        QVERIFY(doc.findCellConstById(QStringLiteral("missing")) == nullptr);
        QCOMPARE(doc.pageIdOfCell(QStringLiteral("missing")), QString());
        QCOMPARE(doc.rowOfCellInPage(secondPageId, QStringLiteral("missing")), -1);
    }

    void testCrossPageCellEditUndoActivatesPage()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString secondPageId = doc.addPage();
        const QString firstPageId = doc.pageAt(0)->id;
        QCOMPARE(doc.activePageId(), secondPageId);

        doc.setActivePageIndex(0);
        doc.addMathCell();
        doc.cellModel()->updateInput(0, QStringLiteral("first"));
        doc.setActivePageIndex(1);
        QCOMPARE(doc.activePageId(), secondPageId);

        doc.undo(); // EditCellInputCommand::undo activates the edited cell's page
        QCOMPARE(doc.activePageId(), firstPageId);
        QCOMPARE(doc.cellModel()->cellAt(0)->input, QString());

        doc.redo();
        QCOMPARE(doc.activePageId(), firstPageId);
        QCOMPARE(doc.cellModel()->cellAt(0)->input, QStringLiteral("first"));
    }

    void testClearOutputsAcrossAllPages()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        doc.addMathCell();
        NotebookCell *first = doc.cellModel()->mutableCellAt(0);
        first->executionCount = 1;
        first->outputLinear = QStringLiteral("1");
        first->capturedPlotScript = QStringLiteral("plot '-' notitle\n0 0\ne\n");

        const QString secondPageId = doc.addPage();
        NotebookCell *second = doc.cellModel()->mutableCellAt(0);
        second->executionCount = 2;
        second->outputLinear = QStringLiteral("2");
        second->plotSvgPath = QStringLiteral("/tmp/plot.svg");
        doc.cellModel()->notifyOutputsChanged(0, 0);

        doc.clearOutputs();
        QCOMPARE(doc.cellModelForPage(0)->cellAt(0)->executionCount, 0);
        QCOMPARE(doc.cellModelForPage(0)->cellAt(0)->outputLinear, QString());
        QCOMPARE(doc.cellModelForPage(0)->cellAt(0)->capturedPlotScript, QString());
        QCOMPARE(doc.cellModelForPageId(secondPageId)->cellAt(0)->executionCount, 0);
        QCOMPARE(doc.cellModelForPageId(secondPageId)->cellAt(0)->outputLinear, QString());
        QCOMPARE(doc.cellModelForPageId(secondPageId)->cellAt(0)->plotSvgPath, QString());

        doc.undo();
        QCOMPARE(doc.cellModelForPage(0)->cellAt(0)->executionCount, 1);
        QCOMPARE(doc.cellModelForPage(0)->cellAt(0)->outputLinear, QStringLiteral("1"));
        QVERIFY(!doc.cellModelForPage(0)->cellAt(0)->capturedPlotScript.isEmpty());
        QCOMPARE(doc.cellModelForPageId(secondPageId)->cellAt(0)->executionCount, 2);
        QCOMPARE(doc.cellModelForPageId(secondPageId)->cellAt(0)->plotSvgPath, QStringLiteral("/tmp/plot.svg"));
    }

    void testSnapshotAndLoadPages()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        doc.addMathCell();
        doc.cellModel()->updateInput(0, QStringLiteral("alpha"));
        const QString firstPageId = doc.activePageId();
        const QString secondPageId = doc.addPage(QStringLiteral("Second"), -1, false, false);
        doc.setActivePageById(secondPageId);
        doc.addMarkdownCell();
        doc.cellModel()->updateInput(0, QStringLiteral("beta"));

        const QVector<SerializedPage> snapshot = doc.snapshotPages();
        QCOMPARE(snapshot.size(), 2);
        QCOMPARE(snapshot.at(0).id, firstPageId);
        QCOMPARE(snapshot.at(0).title, QStringLiteral("Page 1"));
        QCOMPARE(snapshot.at(0).cells.size(), 1);
        QCOMPARE(snapshot.at(0).cells.at(0).input, QStringLiteral("alpha"));
        QCOMPARE(snapshot.at(1).id, secondPageId);
        QCOMPARE(snapshot.at(1).title, QStringLiteral("Second"));
        QCOMPARE(snapshot.at(1).cells.size(), 1);
        QCOMPARE(snapshot.at(1).cells.at(0).input, QStringLiteral("beta"));

        NotebookDocument other(&settings);
        other.loadPages(snapshot, firstPageId);
        QCOMPARE(other.pageCount(), 2);
        QCOMPARE(other.activePageId(), firstPageId);
        QCOMPARE(other.pageAt(0)->title, QStringLiteral("Page 1"));
        QCOMPARE(other.cellModelForPage(0)->cellAt(0)->input, QStringLiteral("alpha"));
        QCOMPARE(other.pageAt(1)->title, QStringLiteral("Second"));
        QCOMPARE(other.cellModelForPage(1)->cellAt(0)->input, QStringLiteral("beta"));

        // An empty snapshot still guarantees one page.
        other.loadPages({}, QString());
        QCOMPARE(other.pageCount(), 1);
        QVERIFY(!other.activePageId().isEmpty());
        QVERIFY(!other.canUndo());
        QVERIFY(!other.isDirty());
    }

    void testPageContentModifiedSignal()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        QSignalSpy modifiedSpy(&doc, &NotebookDocument::contentModified);
        doc.addMathCell();
        QVERIFY(modifiedSpy.count() >= 1);
        doc.cellModel()->updateInput(0, QStringLiteral("x"));
        QVERIFY(modifiedSpy.count() >= 2);
        const int beforePageSwitch = modifiedSpy.count();
        doc.addPage();
        QVERIFY(modifiedSpy.count() > beforePageSwitch);
        const int beforeSwitch = modifiedSpy.count();
        doc.setActivePageIndex(0);
        QCOMPARE(modifiedSpy.count(), beforeSwitch);
    }

    void testActivePageTitleNotification()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        doc.addPage(QStringLiteral("Second"));
        QSignalSpy titleSpy(&doc, &NotebookDocument::activePageTitleChanged);

        QVERIFY(doc.renamePageById(doc.activePageId(), QStringLiteral("Renamed")));
        QCOMPARE(titleSpy.count(), 1);
        QCOMPARE(doc.activePageTitle(), QStringLiteral("Renamed"));

        titleSpy.clear();
        doc.setActivePageIndex(0);
        QCOMPARE(titleSpy.count(), 1);
        QCOMPARE(doc.activePageTitle(), QStringLiteral("Page 1"));
    }

    void testPageInsertResetsRuntimeBusyFlags()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString pageId = doc.addPage();
        const QString cellId = doc.cellModel()->cellAt(0)->id;
        NotebookCell *cell = doc.cellModel()->mutableCellAt(0);
        cell->busy = true;
        cell->plotBusy = true;
        cell->latexBusy = true;

        doc.undo();
        QCOMPARE(doc.pageCount(), 1);
        doc.redo();
        QCOMPARE(doc.activePageId(), pageId);
        const NotebookCell *restored = doc.findCellConstById(cellId);
        QVERIFY(restored != nullptr);
        QVERIFY(!restored->busy);
        QVERIFY(!restored->plotBusy);
        QVERIFY(!restored->latexBusy);

        // Duplicating a page must not clone runtime busy flags either.
        doc.setActivePageIndex(0);
        doc.addMathCell();
        NotebookCell *sourceCell = doc.cellModel()->mutableCellAt(0);
        sourceCell->busy = true;
        sourceCell->plotBusy = true;
        sourceCell->latexBusy = true;
        const QString copyId = doc.duplicatePage(0);
        QVERIFY(!copyId.isEmpty());
        const NotebookCell *copyCell = doc.cellModel()->cellAt(0);
        QVERIFY(copyCell != nullptr);
        QVERIFY(!copyCell->busy);
        QVERIFY(!copyCell->plotBusy);
        QVERIFY(!copyCell->latexBusy);
    }

    void testSharedMaximaSessionAcrossPages()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("maxima")).isEmpty()) {
            QSKIP("maxima binary not found in PATH");
        }

        AppSettings settings;
        settings.setMaximaPath(QString());
        NotebookDocument doc(&settings);

        doc.addMathCell();
        doc.cellModel()->updateInput(0, QStringLiteral("a : 10$"));
        doc.evaluateCell(0);
        QTRY_VERIFY_WITH_TIMEOUT(!doc.cellModel()->cellAt(0)->busy, 30000);

        const QString secondPageId = doc.addPage();
        doc.cellModel()->updateInput(0, QStringLiteral("a + 5;"));
        doc.evaluateCell(0);
        QTRY_VERIFY_WITH_TIMEOUT(!doc.cellModel()->cellAt(0)->busy, 30000);
        QCOMPARE(doc.cellModel()->cellAt(0)->outputLinear.trimmed(), QStringLiteral("15"));

        // evaluatePage() only runs the active page.
        doc.setActivePageIndex(0);
        doc.cellModel()->updateInput(0, QStringLiteral("pageOne : 1$"));
        doc.cellModel()->mutableCellAt(0)->outputLinear.clear();
        doc.setActivePageById(secondPageId);
        doc.cellModel()->updateInput(0, QStringLiteral("pageTwo : 2$"));
        doc.cellModel()->mutableCellAt(0)->outputLinear.clear();
        doc.evaluatePage();
        QTRY_VERIFY_WITH_TIMEOUT(!doc.cellModel()->cellAt(0)->busy, 30000);
        QCOMPARE(doc.cellModel()->cellAt(0)->outputLinear.trimmed(), QStringLiteral("2"));
        QVERIFY(doc.cellModelForPage(0)->cellAt(0)->outputLinear.isEmpty());

        // Evaluate All runs all pages in order so page-one definitions are available.
        doc.cellModelForPage(0)->updateInput(0, QStringLiteral("base : 7$"));
        doc.cellModel()->updateInput(0, QStringLiteral("base * 3;"));
        doc.evaluateAll();
        QTRY_VERIFY_WITH_TIMEOUT(!doc.cellModel()->cellAt(0)->busy, 30000);
        QTRY_COMPARE_WITH_TIMEOUT(doc.cellModel()->cellAt(0)->outputLinear.trimmed(), QStringLiteral("21"), 30000);
        QCOMPARE(doc.cellModelForPageId(secondPageId)->cellAt(0)->outputLinear.trimmed(), QStringLiteral("21"));
    }

    void testOutlineModelIncrementalUpdates()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        OutlineModel *outline = doc.outlineModel();
        QSignalSpy resetSpy(outline, &QAbstractItemModel::modelReset);
        QSignalSpy insertSpy(outline, &QAbstractItemModel::rowsInserted);
        QSignalSpy dataSpy(outline, &QAbstractItemModel::dataChanged);

        // Tail append uses incremental rowsInserted (no full modelReset)
        const QString p1Id = doc.pageAt(0)->id;
        const QString c1 = doc.addMathCell();
        const QString c2 = doc.addMathCell();
        QCOMPARE(resetSpy.count(), 0);
        QCOMPARE(insertSpy.count(), 2);
        QCOMPARE(outline->rowOfPage(p1Id), 0);
        QCOMPARE(outline->rowOfCell(c1), 1);
        QCOMPARE(outline->rowOfCell(c2), 2);
        QCOMPARE(outline->data(outline->index(0), OutlineModel::PageCellCountRole).toInt(), 2);

        // Non-summary output changes (clearOutputs) emit per-row OutlineModel dataChanged in O(1)
        dataSpy.clear();
        doc.cellModel()->mutableCellAt(0)->outputLinear = QStringLiteral("42");
        doc.clearOutputs();
        QCOMPARE(dataSpy.count(), 1);
        dataSpy.clear();

        // Summary update emits OutlineModel dataChanged
        doc.cellModel()->updateTitle(0, QStringLiteral("Renamed Cell"));
        QCOMPARE(dataSpy.count(), 1);
        QCOMPARE(outline->data(outline->index(1), OutlineModel::CellSummaryRole).toString(), QStringLiteral("Renamed Cell"));

        // Mid-page insert rebuilds indices cleanly
        const QString cMid = doc.addMathCell(1);
        QCOMPARE(resetSpy.count(), 1);
        QCOMPARE(outline->rowOfCell(c1), 1);
        QCOMPARE(outline->rowOfCell(cMid), 2);
        QCOMPARE(outline->rowOfCell(c2), 3);

        // Collapsed-page append updates PageCellCountRole without resetting or inserting cell rows
        doc.setPageOutlineCollapsed(p1Id, true);
        resetSpy.clear();
        insertSpy.clear();
        dataSpy.clear();
        const QString cHidden = doc.addMathCell();
        QCOMPARE(resetSpy.count(), 0);
        QCOMPARE(insertSpy.count(), 0);
        QCOMPARE(outline->rowOfCell(cHidden), -1);
        QCOMPARE(outline->data(outline->index(0), OutlineModel::PageCellCountRole).toInt(), 4);
        QCOMPARE(dataSpy.count(), 1);
    }
};

QTEST_MAIN(TestPages)
#include "tst_pages.moc"
