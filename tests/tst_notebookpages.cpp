#include "app/NotebookSerializer.h"
#include "app/WorkspaceManager.h"

#include <KLocalizedString>
#include <QAbstractItemModelTester>
#include <QTemporaryDir>
#include <QtTest>

class TestNotebookPages : public QObject
{
    Q_OBJECT

    static QStringList visibleIds(const CellModel *cells)
    {
        const auto *model = cells->pageCells();
        QStringList ids;
        for (int i = 0; i < model->rowCount(); ++i)
            ids << model->index(i, 0).data(CellModel::IdRole).toString();
        return ids;
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        KLocalizedString::setApplicationDomain(QByteArrayLiteral("smaxplus"));
    }

    void pagesAndHistory()
    {
        NotebookDocument doc(nullptr);
        auto *cells = doc.cellModel();
        QAbstractItemModelTester view(cells->pageCells());
        QAbstractItemModelTester outline(cells->outlineModel());
        QCOMPARE(cells->pageTitles(), QStringList{QStringLiteral("Page 1")});
        const QString math = doc.addMathCell();
        doc.setDirty(false);
        doc.removePage(0);
        doc.renamePage(0, QStringLiteral("   "));
        cells->setCurrentPage(2);
        doc.movePage(0, -1);
        QVERIFY(!doc.isDirty());
        QCOMPARE(cells->currentPage(), 0);
        doc.addPage();
        QCOMPARE(cells->currentPage(), 1);
        QVERIFY(visibleIds(cells).isEmpty());
        QVERIFY(doc.isDirty());
        doc.undo();
        QVERIFY(!doc.isDirty());
        QCOMPARE(visibleIds(cells), QStringList{math});
        doc.redo();
        doc.renamePage(1, QStringLiteral("  Prøver α  "));
        QCOMPARE(cells->pageTitles().at(1), QStringLiteral("Prøver α"));
        doc.undo();
        QCOMPARE(cells->pageTitles().at(1), QStringLiteral("Page 2"));
        doc.redo();
        const auto image = doc.addImageCell();
        const auto plot = doc.addPlotCell();
        doc.setDirty(false);
        cells->setCurrentPage(0);
        QCOMPARE(visibleIds(cells), QStringList{math});
        QCOMPARE(cells->findInspectableRow(1), -1);
        cells->togglePage(0);
        QCOMPARE(cells->outlineModel()->rowCount(), 4);
        QVERIFY(!doc.isDirty());
        const auto note = doc.addMarkdownCell();
        QCOMPARE(visibleIds(cells), QStringList({math, note}));
        QCOMPARE(cells->indexOfId(image), 2);
        doc.moveCellDown(1); // The last cell must stay on this page.
        doc.moveCellUp(2);
        QCOMPARE(visibleIds(cells), QStringList({math, note}));
        cells->setCurrentPage(1);
        QCOMPARE(cells->findInspectableRow(0), 2);
        doc.undo(); // Undo a previous page's insertion while viewing this page.
        QCOMPARE(cells->pageStart(), 1);
        QCOMPARE(visibleIds(cells), QStringList({image, plot}));
        doc.redo();
        QCOMPARE(cells->pageStart(), 2);
        QCOMPARE(cells->pageEnd(), 4);
        QCOMPARE(visibleIds(cells), QStringList({image, plot}));
        doc.moveCellUp(3);
        QCOMPARE(visibleIds(cells), QStringList({plot, image}));
        doc.removeCell(2);
        cells->setCurrentPage(0);
        doc.undo();
        QCOMPARE(visibleIds(cells), QStringList({math, note}));
        cells->setCurrentPage(1);
        QCOMPARE(visibleIds(cells), QStringList({plot, image}));
    }

    void outlineKeepsVisibleRows()
    {
        NotebookDocument doc(nullptr);
        auto *cells = doc.cellModel();
        doc.addMathCell();
        doc.addPage();
        doc.addMarkdownCell();
        cells->updateTitle(1, QStringLiteral("Solutions"));
        cells->setCurrentPage(0);
        auto *outline = cells->outlineModel();
        QAbstractItemModelTester tester(outline);
        QPersistentModelIndex item(outline->index(3, 0));
        auto row = [&] { return item.data(outline->roleNames().key("sourceRow")).toInt(); };
        QCOMPARE(item.data().toString(), QStringLiteral("Solutions"));
        doc.addLatexCell();
        QCOMPARE(item.row(), 4);
        QCOMPARE(row(), 2);
        cells->togglePage(0);
        QCOMPARE(item.row(), 2);
        doc.removeCell(0);
        QCOMPARE(item.row(), 2);
        QCOMPARE(row(), 1);
        doc.undo();
        cells->togglePage(0);
        QCOMPARE(item.row(), 4);
        doc.undo();
        QCOMPARE(item.row(), 3);
        QCOMPARE(row(), 1);
        QCOMPARE(item.data().toString(), QStringLiteral("Solutions"));
    }

    void reorderTransferAndDelete()
    {
        NotebookDocument doc(nullptr);
        auto *cells = doc.cellModel();
        QAbstractItemModelTester view(cells->pageCells());
        QAbstractItemModelTester outline(cells->outlineModel());
        const auto a = doc.addMathCell();
        const auto b = doc.addMarkdownCell();
        doc.addPage();
        doc.addPage();
        const auto c = doc.addLatexCell();
        doc.movePage(0, 2);
        QCOMPARE(cells->currentPage(), 1);
        QCOMPARE(visibleIds(cells), QStringList{c});
        QCOMPARE(cells->indexOfId(a), 1);
        doc.undo();
        QCOMPARE(cells->currentPage(), 2);
        QCOMPARE(cells->indexOfId(c), 2);
        doc.moveCellToPage(1, 1); // Empty page, same absolute row.
        QCOMPARE(cells->pageForRow(1), 1);
        doc.undo();
        QCOMPARE(cells->pageForRow(1), 0);
        doc.redo();
        doc.moveCellToPage(2, 0);
        QCOMPARE(cells->indexOfId(c), 1);
        QCOMPARE(cells->indexOfId(b), 2);
        doc.moveCell(0, 2); // Absolute moves from MCP transfer page ownership.
        QCOMPARE(cells->pageForRow(cells->indexOfId(a)), 1);
        doc.undo();
        cells->setCurrentPage(0);
        QCOMPARE(visibleIds(cells), QStringList({a, c}));
        doc.setDirty(false);
        doc.removePage(0);
        QCOMPARE(cells->pageTitles().size(), 2);
        QCOMPARE(visibleIds(cells), QStringList{b});
        QCOMPARE(cells->rowCount(), 1);
        doc.undo();
        QVERIFY(!doc.isDirty());
        QCOMPARE(visibleIds(cells), QStringList({a, c}));
        QCOMPARE(cells->indexOfId(b), 2);
        doc.redo();
        doc.addPage();
        QCOMPARE(cells->pageTitles().removeDuplicates(), 0);
        QCOMPARE(cells->rowCount(), 1);
    }

    void crossPageLinks()
    {
        NotebookDocument doc(nullptr);
        auto *cells = doc.cellModel();
        const auto a = doc.addMathCell();
        doc.addPage();
        NotebookCell plot = CellModel::createDefaultCell(CellType::Plot);
        plot.boundMathCellId = a;
        const auto id = cells->insertCell(plot);
        QCOMPARE(cells->findBoundPlotRow(a), 1);
        doc.removePage(0);
        QCOMPARE(cells->indexOfId(id), 0);
        QVERIFY(cells->cellAt(0)->boundMathCellId.isEmpty());
        doc.undo();
        QCOMPARE(cells->findBoundPlotRow(a), 1);
        QCOMPARE(cells->cellAt(1)->boundMathCellId, a);
        QCOMPARE(cells->pageForRow(1), 1);
    }

    void inspectorTracksPage()
    {
        WorkspaceManager ws(nullptr);
        auto *doc = ws.createNotebook();
        const auto id = doc->addPlotCell();
        ws.setInspectorCellId(id);
        doc->addPage();
        QVERIFY(ws.inspectorCellId().isEmpty());
        doc->cellModel()->setCurrentPage(0);
        ws.setInspectorCellId(id);
        doc->movePage(0, 1);
        QCOMPARE(ws.inspectorCellId(), id);
        doc->moveCellToPage(1, 0);
        QVERIFY(ws.inspectorCellId().isEmpty());
        QCOMPARE(doc->cellModel()->findInspectableRow(0), -1);
    }

    void evaluateAllPages()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("maxima")).isEmpty()) QSKIP("Maxima unavailable");
        NotebookDocument doc(nullptr);
        auto *cells = doc.cellModel();
        doc.addMathCell();
        cells->updateInput(0, QStringLiteral("a:41;"));
        doc.addPage();
        doc.addMathCell();
        cells->updateInput(1, QStringLiteral("a+1;"));
        cells->setCurrentPage(0);
        doc.evaluateAll();
        QTRY_VERIFY_WITH_TIMEOUT(cells->cellAt(1)->outputLinear.contains(QStringLiteral("42")), 15000);
        QCOMPARE(cells->currentPage(), 0);
    }

    void saveLoadAndRecover()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = tmp.filePath(QStringLiteral("notebook.smax"));
        {
            WorkspaceManager workspace(nullptr);
            workspace.startRecovery(tmp.path());
            auto *doc = workspace.createNotebook();
            doc->renamePage(0, QStringLiteral("Notes"));
            doc->addPage();
            doc->addPage();
            const auto id = doc->addMarkdownCell();
            doc->cellModel()->updateInput(1, QStringLiteral("Some text"));
            doc->cellModel()->setCurrentPage(1);
            QVERIFY(workspace.saveNotebook(doc, path));
            QFile file(path);
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(file.readAll(), NotebookSerializer::toJson(doc->title(), doc->cellModel()->cells(),
                doc->latexPreamble(), doc->exportOptions(), doc->cellModel()->pageLayout()));
            auto *opened = workspace.openNotebookFile(path);
            QVERIFY(opened);
            QCOMPARE(opened->cellModel()->pageTitles(), doc->cellModel()->pageTitles());
            QCOMPARE(opened->cellModel()->currentPage(), 1);
            QVERIFY(visibleIds(opened->cellModel()).isEmpty());
            opened->cellModel()->setCurrentPage(2);
            QCOMPARE(visibleIds(opened->cellModel()), QStringList{id});
            QVERIFY(!opened->isDirty());
            QVERIFY(!opened->canUndo());
            doc->renamePage(1, QStringLiteral("Recovered"));
            workspace.autosave();
        }
        WorkspaceManager next(nullptr);
        next.startRecovery(tmp.path());
        QVERIFY(next.recoverNotebook(0));
        auto *cells = next.currentDocument()->cellModel();
        QCOMPARE(cells->pageTitles().at(1), QStringLiteral("Recovered"));
        QCOMPARE(cells->pageForRow(1), 2);
        QCOMPARE(cells->cellAt(1)->input, QStringLiteral("Some text"));
    }

    void singlePageSerialization()
    {
        NotebookDocument doc(nullptr);
        auto *cells = doc.cellModel();
        auto save = [&] {
            return NotebookSerializer::toJson(doc.title(), cells->cells(), {}, {}, cells->pageLayout());
        };
        QVERIFY(!QJsonDocument::fromJson(save()).object().contains(QStringLiteral("pages")));
        doc.renamePage(0, QStringLiteral("Proof"));
        SerializedNotebook saved;
        QVERIFY(NotebookSerializer::fromJson(save(), &saved));
        cells->setCells(std::move(saved.cells), std::move(saved.pages));
        QCOMPARE(cells->pageTitles(), QStringList{QStringLiteral("Proof")});
        QCOMPARE(cells->pageSize(0), 0);
    }

    void compatibility()
    {
        for (const auto &suffix : {QByteArray(), QByteArray(R"(,"pages":[] )"),
                 QByteArray(R"(,"pages":[{"title":"Bad","cellCount":-1}])"),
                 QByteArray(R"(,"pages":[{"title":"Bad","cellCount":2147483647}])"),
                 QByteArray(R"(,"pages":[{"title":"Short","cellCount":1}],"pageIndex":42)")}) {
            SerializedNotebook saved;
            QVERIFY(NotebookSerializer::fromJson(R"({"cells":[{"id":"a"},{"id":"b"}])" + suffix + "}", &saved));
            CellModel cells;
            cells.setCells(std::move(saved.cells), saved.pages);
            QCOMPARE(cells.currentPage(), 0);
            QCOMPARE(cells.pageTitles().size(), 1);
            QCOMPARE(visibleIds(&cells), QStringList({QStringLiteral("a"), QStringLiteral("b")}));
        }
    }
};

QTEST_MAIN(TestNotebookPages)
#include "tst_notebookpages.moc"
