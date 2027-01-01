#include "app/AppSettings.h"
#include "app/NotebookDocument.h"
#include "app/WorkspaceManager.h"
#include "engine/MaximaReference.h"
#include "mcp/McpTools.h"

#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

class TestMcpTools : public QObject
{
    Q_OBJECT

private:
    static QJsonObject callSync(McpTools &tools, const QString &name, const QJsonObject &args = {})
    {
        QJsonObject out;
        bool called = false;
        QEventLoop loop;
        tools.callTool(name, args, [&](const QJsonObject &res) {
            out = res;
            called = true;
            if (loop.isRunning()) {
                loop.quit();
            }
        });
        if (!called) {
            loop.exec();
        }
        return out;
    }

    static QJsonObject payloadOf(const QJsonObject &res)
    {
        if (res.contains(QStringLiteral("structuredContent"))) {
            return res.value(QStringLiteral("structuredContent")).toObject();
        }
        const QJsonArray content = res.value(QStringLiteral("content")).toArray();
        if (!content.isEmpty()) {
            const QByteArray text = content.first().toObject().value(QStringLiteral("text")).toString().toUtf8();
            return QJsonDocument::fromJson(text).object();
        }
        return {};
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
    }

    void testWorkspaceAndCellCrud()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        MaximaReference ref;
        McpTools tools(&workspace, &settings, &ref);

        // Create two notebooks and switch between them
        QJsonObject r1 = callSync(tools, QStringLiteral("new_notebook"), QJsonObject{
            {QStringLiteral("title"), QStringLiteral("Algebra")},
        });
        QVERIFY(!r1.value(QStringLiteral("isError")).toBool());
        const QString nb1 = payloadOf(r1).value(QStringLiteral("notebook_id")).toString();
        QVERIFY(!nb1.isEmpty());

        QJsonObject r2 = callSync(tools, QStringLiteral("new_notebook"), QJsonObject{
            {QStringLiteral("title"), QStringLiteral("Plots")},
        });
        const QString nb2 = payloadOf(r2).value(QStringLiteral("notebook_id")).toString();
        QCOMPARE(workspace.currentDocument()->id(), nb2);

        callSync(tools, QStringLiteral("set_active_notebook"), QJsonObject{
            {QStringLiteral("notebook_id"), nb1},
        });
        QCOMPARE(workspace.currentDocument()->id(), nb1);

        // Add markdown, math, and plot cells using stable IDs
        const QJsonObject mdRes = callSync(tools, QStringLiteral("add_cell"), QJsonObject{
            {QStringLiteral("type"), QStringLiteral("markdown")},
            {QStringLiteral("input"), QStringLiteral("# Intro")},
            {QStringLiteral("position"), 0},
        });
        QVERIFY(!mdRes.value(QStringLiteral("isError")).toBool());
        const QString mdId = payloadOf(mdRes).value(QStringLiteral("cell_id")).toString();
        QCOMPARE(payloadOf(mdRes).value(QStringLiteral("row")).toInt(), 0);
        QCOMPARE(payloadOf(mdRes).value(QStringLiteral("editing")).toBool(), false);

        const QJsonObject plotRes = callSync(tools, QStringLiteral("add_cell"), QJsonObject{
            {QStringLiteral("type"), QStringLiteral("plot")},
            {QStringLiteral("after_cell_id"), mdId},
            {QStringLiteral("plot"), QJsonObject{
                {QStringLiteral("mode"), QStringLiteral("plot2d")},
                {QStringLiteral("expressions"), QStringLiteral("sin(x)")},
                {QStringLiteral("title"), QStringLiteral("Sine Wave")},
                {QStringLiteral("style"), QStringLiteral("gnuplot")},
                {QStringLiteral("exportStyle"), QStringLiteral("breeze_light")},
                {QStringLiteral("width"), 900},
                {QStringLiteral("height"), 500},
            }},
        });
        QVERIFY(!plotRes.value(QStringLiteral("isError")).toBool());
        const QString plotId = payloadOf(plotRes).value(QStringLiteral("cell_id")).toString();
        QCOMPARE(payloadOf(plotRes).value(QStringLiteral("row")).toInt(), 1);
        const QJsonObject plotObj = payloadOf(plotRes).value(QStringLiteral("plot")).toObject();
        QCOMPARE(plotObj.value(QStringLiteral("title")).toString(), QStringLiteral("Sine Wave"));
        QCOMPARE(plotObj.value(QStringLiteral("style")).toString(), QStringLiteral("gnuplot"));
        QCOMPARE(plotObj.value(QStringLiteral("exportStyle")).toString(), QStringLiteral("breeze_light"));
        QCOMPARE(plotObj.value(QStringLiteral("width")).toInt(), 900);
        QCOMPARE(plotObj.value(QStringLiteral("height")).toInt(), 500);

        // Move plot cell to end, then update it
        const QJsonObject moveRes = callSync(tools, QStringLiteral("move_cell"), QJsonObject{
            {QStringLiteral("cell_id"), plotId},
            {QStringLiteral("position"), 2},
        });
        QVERIFY(!moveRes.value(QStringLiteral("isError")).toBool());
        QCOMPARE(payloadOf(moveRes).value(QStringLiteral("row")).toInt(), 2);

        const QJsonObject updRes = callSync(tools, QStringLiteral("update_cell"), QJsonObject{
            {QStringLiteral("cell_id"), mdId},
            {QStringLiteral("input"), QStringLiteral("# Updated Intro")},
        });
        QCOMPARE(payloadOf(updRes).value(QStringLiteral("input")).toString(), QStringLiteral("# Updated Intro"));

        // Undo & redo via MCP
        const QJsonObject undoRes = callSync(tools, QStringLiteral("undo"));
        QVERIFY(!undoRes.value(QStringLiteral("isError")).toBool());
        QCOMPARE(payloadOf(callSync(tools, QStringLiteral("get_cell"), QJsonObject{{QStringLiteral("cell_id"), mdId}}))
                     .value(QStringLiteral("input")).toString(),
                 QStringLiteral("# Intro"));

        const QJsonObject redoRes = callSync(tools, QStringLiteral("redo"));
        QVERIFY(!redoRes.value(QStringLiteral("isError")).toBool());
        QCOMPARE(payloadOf(callSync(tools, QStringLiteral("get_cell"), QJsonObject{{QStringLiteral("cell_id"), mdId}}))
                     .value(QStringLiteral("input")).toString(),
                 QStringLiteral("# Updated Intro"));

        // Save, close, and reopen
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString filePath = dir.filePath(QStringLiteral("algebra.smax"));
        const QJsonObject saveRes = callSync(tools, QStringLiteral("save_notebook_as"), QJsonObject{
            {QStringLiteral("path"), filePath},
        });
        QVERIFY(!saveRes.value(QStringLiteral("isError")).toBool());
        QVERIFY(QFileInfo::exists(filePath));

        const QJsonObject closeRes = callSync(tools, QStringLiteral("close_notebook"), QJsonObject{
            {QStringLiteral("notebook_id"), nb1},
        });
        QVERIFY(!closeRes.value(QStringLiteral("isError")).toBool());
        QVERIFY(workspace.documentById(nb1) == nullptr);

        const QJsonObject openRes = callSync(tools, QStringLiteral("open_notebook"), QJsonObject{
            {QStringLiteral("path"), filePath},
        });
        QVERIFY(!openRes.value(QStringLiteral("isError")).toBool());
        QCOMPARE(payloadOf(openRes).value(QStringLiteral("cells")).toArray().size(), 3);

        // Reference lookup
        const QJsonObject refRes = callSync(tools, QStringLiteral("lookup_reference"), QJsonObject{
            {QStringLiteral("query"), QStringLiteral("integrate")},
            {QStringLiteral("exact"), true},
        });
        QVERIFY(!refRes.value(QStringLiteral("isError")).toBool());
        QVERIFY(payloadOf(refRes).value(QStringLiteral("found")).toBool());

        // Settings update when allowed
        settings.setMcpAllowSettingsChanges(true);
        const QJsonObject setRes = callSync(tools, QStringLiteral("update_settings"), QJsonObject{
            {QStringLiteral("numeric_precision"), 24},
            {QStringLiteral("prefer_float_output"), true},
        });
        QVERIFY(!setRes.value(QStringLiteral("isError")).toBool());
        QCOMPARE(settings.numericPrecision(), 24);
        QCOMPARE(settings.preferFloatOutput(), true);
    }

    void testCellTitleMcpTools()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        MaximaReference ref;
        McpTools tools(&workspace, &settings, &ref);

        const QJsonObject nbRes = callSync(tools, QStringLiteral("new_notebook"), QJsonObject{
            {QStringLiteral("title"), QStringLiteral("Titles")},
        });
        QVERIFY(!nbRes.value(QStringLiteral("isError")).toBool());
        const QString nbId = payloadOf(nbRes).value(QStringLiteral("notebook_id")).toString();
        QVERIFY(!nbId.isEmpty());
        NotebookDocument *doc = workspace.documentById(nbId);
        QVERIFY(doc);

        // add_cell accepts and returns a title.
        const QJsonObject mathRes = callSync(tools, QStringLiteral("add_cell"), QJsonObject{
            {QStringLiteral("notebook_id"), nbId},
            {QStringLiteral("type"), QStringLiteral("math")},
            {QStringLiteral("title"), QStringLiteral("Integral")},
        });
        QVERIFY(!mathRes.value(QStringLiteral("isError")).toBool());
        const QString mathId = payloadOf(mathRes).value(QStringLiteral("cell_id")).toString();
        QCOMPARE(payloadOf(mathRes).value(QStringLiteral("title")).toString(), QStringLiteral("Integral"));
        const int mathRow = doc->cellModel()->indexOfId(mathId);
        QCOMPARE(doc->cellModel()->cellAt(mathRow)->title, QStringLiteral("Integral"));

        // A non-string title is rejected before any cell is inserted.
        const int rowsBefore = doc->cellModel()->rowCount();
        const QJsonObject badAdd = callSync(tools, QStringLiteral("add_cell"), QJsonObject{
            {QStringLiteral("notebook_id"), nbId},
            {QStringLiteral("type"), QStringLiteral("math")},
            {QStringLiteral("title"), 42},
        });
        QVERIFY(badAdd.value(QStringLiteral("isError")).toBool());
        QCOMPARE(doc->cellModel()->rowCount(), rowsBefore);

        // update_cell sets titles across cell types.
        const QJsonObject plotRes = callSync(tools, QStringLiteral("add_cell"), QJsonObject{
            {QStringLiteral("notebook_id"), nbId},
            {QStringLiteral("type"), QStringLiteral("plot")},
        });
        const QString plotId = payloadOf(plotRes).value(QStringLiteral("cell_id")).toString();
        const QJsonObject imageRes = callSync(tools, QStringLiteral("add_cell"), QJsonObject{
            {QStringLiteral("notebook_id"), nbId},
            {QStringLiteral("type"), QStringLiteral("image")},
        });
        const QString imageId = payloadOf(imageRes).value(QStringLiteral("cell_id")).toString();
        QVERIFY(!plotId.isEmpty() && !imageId.isEmpty());

        struct UpdateCase {
            QString cellId;
            QString title;
        };
        const QVector<UpdateCase> updates = {
            {mathId, QStringLiteral("Renamed Math")},
            {plotId, QStringLiteral("Renamed Plot")},
            {imageId, QStringLiteral("Renamed Image")},
        };
        for (const UpdateCase &c : updates) {
            const QJsonObject res = callSync(tools, QStringLiteral("update_cell"), QJsonObject{
                {QStringLiteral("notebook_id"), nbId},
                {QStringLiteral("cell_id"), c.cellId},
                {QStringLiteral("title"), c.title},
            });
            QVERIFY(!res.value(QStringLiteral("isError")).toBool());
            QCOMPARE(payloadOf(res).value(QStringLiteral("title")).toString(), c.title);
            QCOMPARE(doc->cellModel()->cellAt(doc->cellModel()->indexOfId(c.cellId))->title, c.title);
        }

        // get_cell and list_cells expose the title.
        const QJsonObject getRes = callSync(tools, QStringLiteral("get_cell"), QJsonObject{
            {QStringLiteral("notebook_id"), nbId},
            {QStringLiteral("cell_id"), plotId},
        });
        QCOMPARE(payloadOf(getRes).value(QStringLiteral("title")).toString(), QStringLiteral("Renamed Plot"));
        const QJsonObject listRes = callSync(tools, QStringLiteral("list_cells"), QJsonObject{
            {QStringLiteral("notebook_id"), nbId},
        });
        const QJsonArray listed = payloadOf(listRes).value(QStringLiteral("cells")).toArray();
        QVERIFY(listed.size() >= 3);
        QString listedMathTitle;
        for (const QJsonValue &value : listed) {
            const QJsonObject cell = value.toObject();
            if (cell.value(QStringLiteral("cell_id")).toString() == mathId) {
                listedMathTitle = cell.value(QStringLiteral("title")).toString();
            }
        }
        QCOMPARE(listedMathTitle, QStringLiteral("Renamed Math"));

        // Clearing the title falls back to the summary.
        const QJsonObject clearRes = callSync(tools, QStringLiteral("update_cell"), QJsonObject{
            {QStringLiteral("notebook_id"), nbId},
            {QStringLiteral("cell_id"), mathId},
            {QStringLiteral("title"), QString()},
        });
        QVERIFY(!clearRes.value(QStringLiteral("isError")).toBool());
        QCOMPARE(payloadOf(clearRes).value(QStringLiteral("title")).toString(), QString());
        QCOMPARE(doc->cellModel()->cellAt(mathRow)->title, QString());

        // A non-string title is rejected without mutating the cell.
        const QJsonObject badUpdate = callSync(tools, QStringLiteral("update_cell"), QJsonObject{
            {QStringLiteral("notebook_id"), nbId},
            {QStringLiteral("cell_id"), plotId},
            {QStringLiteral("title"), true},
        });
        QVERIFY(badUpdate.value(QStringLiteral("isError")).toBool());
        QCOMPARE(doc->cellModel()->cellAt(doc->cellModel()->indexOfId(plotId))->title, QStringLiteral("Renamed Plot"));
    }

    void testPageTools()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        workspace.newNotebook();
        McpTools tools(&workspace, &settings);
        NotebookDocument *doc = workspace.currentDocument();
        QVERIFY(doc != nullptr);

        // The default single page is reported by list_pages.
        QJsonObject list = callSync(tools, QStringLiteral("list_pages"));
        QVERIFY(!list.value(QStringLiteral("isError")).toBool());
        QJsonObject payload = payloadOf(list);
        QCOMPARE(payload.value(QStringLiteral("notebook_id")).toString(), doc->id());
        QCOMPARE(payload.value(QStringLiteral("active_page_id")).toString(), doc->activePageId());
        QJsonArray pages = payload.value(QStringLiteral("pages")).toArray();
        QCOMPARE(pages.size(), 1);
        QCOMPARE(pages.at(0).toObject().value(QStringLiteral("title")).toString(), QStringLiteral("Page 1"));
        QCOMPARE(pages.at(0).toObject().value(QStringLiteral("cell_count")).toInt(), 1);
        QVERIFY(pages.at(0).toObject().value(QStringLiteral("active")).toBool());

        const QString firstPageId = doc->activePageId();
        QJsonObject add = callSync(tools, QStringLiteral("add_page"), QJsonObject{
            {QStringLiteral("title"), QStringLiteral("Results")},
        });
        QVERIFY(!add.value(QStringLiteral("isError")).toBool());
        payload = payloadOf(add);
        const QString secondPageId = payload.value(QStringLiteral("page_id")).toString();
        QVERIFY(!secondPageId.isEmpty());
        QCOMPARE(payload.value(QStringLiteral("index")).toInt(), 1);
        QCOMPARE(payload.value(QStringLiteral("title")).toString(), QStringLiteral("Results"));
        QCOMPARE(payload.value(QStringLiteral("cell_count")).toInt(), 1);
        QVERIFY(payload.value(QStringLiteral("active")).toBool());
        QCOMPARE(doc->activePageId(), secondPageId);

        QJsonObject addEmpty = callSync(tools, QStringLiteral("add_page"), QJsonObject{
            {QStringLiteral("title"), QStringLiteral("Empty")},
            {QStringLiteral("with_math_cell"), false},
            {QStringLiteral("switch_to"), false},
        });
        QVERIFY(!addEmpty.value(QStringLiteral("isError")).toBool());
        payload = payloadOf(addEmpty);
        const QString thirdPageId = payload.value(QStringLiteral("page_id")).toString();
        QCOMPARE(payload.value(QStringLiteral("cell_count")).toInt(), 0);
        QVERIFY(!payload.value(QStringLiteral("active")).toBool());
        QCOMPARE(doc->activePageId(), secondPageId);

        // add_cell and list_cells accept an explicit page_id without changing the active page.
        const QJsonObject addToPage = callSync(tools, QStringLiteral("add_cell"), QJsonObject{
            {QStringLiteral("type"), QStringLiteral("math")},
            {QStringLiteral("page_id"), thirdPageId},
            {QStringLiteral("input"), QStringLiteral("z : 3")},
        });
        QVERIFY(!addToPage.value(QStringLiteral("isError")).toBool());
        QCOMPARE(payloadOf(addToPage).value(QStringLiteral("page_id")).toString(), thirdPageId);
        QCOMPARE(doc->activePageId(), secondPageId);
        const QJsonObject listThird = callSync(tools, QStringLiteral("list_cells"), QJsonObject{
            {QStringLiteral("page_id"), thirdPageId},
        });
        QVERIFY(!listThird.value(QStringLiteral("isError")).toBool());
        QCOMPARE(payloadOf(listThird).value(QStringLiteral("page_id")).toString(), thirdPageId);
        QCOMPARE(payloadOf(listThird).value(QStringLiteral("cells")).toArray().size(), 1);
        QCOMPARE(payloadOf(listThird).value(QStringLiteral("cells")).toArray().at(0).toObject()
                     .value(QStringLiteral("input")).toString(),
                 QStringLiteral("z : 3"));

        QJsonObject rename = callSync(tools, QStringLiteral("rename_page"), QJsonObject{
            {QStringLiteral("page_id"), secondPageId},
            {QStringLiteral("title"), QStringLiteral("Findings")},
        });
        QVERIFY(!rename.value(QStringLiteral("isError")).toBool());
        QCOMPARE(doc->pageAt(doc->pageIndexOfId(secondPageId))->title, QStringLiteral("Findings"));
        QVERIFY(callSync(tools, QStringLiteral("rename_page"), QJsonObject{
            {QStringLiteral("page_id"), secondPageId},
            {QStringLiteral("title"), QStringLiteral("   ")},
        }).value(QStringLiteral("isError")).toBool());
        QCOMPARE(doc->pageAt(doc->pageIndexOfId(secondPageId))->title, QStringLiteral("Findings"));

        const QJsonObject move = callSync(tools, QStringLiteral("move_page"), QJsonObject{
            {QStringLiteral("page_id"), thirdPageId},
            {QStringLiteral("target_index"), 0},
        });
        QVERIFY(!move.value(QStringLiteral("isError")).toBool());
        QCOMPARE(doc->pageAt(0)->id, thirdPageId);
        QCOMPARE(doc->pageIndexOfId(secondPageId), 2);

        const QJsonObject select = callSync(tools, QStringLiteral("select_page"), QJsonObject{
            {QStringLiteral("page_id"), firstPageId},
        });
        QVERIFY(!select.value(QStringLiteral("isError")).toBool());
        QCOMPARE(doc->activePageId(), firstPageId);

        // Move a cell across pages and resolve it from a non-active page.
        const QString cellId = doc->cellModel()->cellAt(0)->id;
        const QJsonObject moveCell = callSync(tools, QStringLiteral("move_cell_to_page"), QJsonObject{
            {QStringLiteral("cell_id"), cellId},
            {QStringLiteral("target_page_id"), secondPageId},
            {QStringLiteral("target_index"), 0},
        });
        QVERIFY(!moveCell.value(QStringLiteral("isError")).toBool());
        QCOMPARE(doc->pageIdOfCell(cellId), secondPageId);
        QCOMPARE(doc->rowOfCellInPage(secondPageId, cellId), 0);
        QCOMPARE(doc->activePageId(), firstPageId);

        const QJsonObject get = callSync(tools, QStringLiteral("get_cell"), QJsonObject{
            {QStringLiteral("cell_id"), cellId},
        });
        QVERIFY(!get.value(QStringLiteral("isError")).toBool());
        QCOMPARE(payloadOf(get).value(QStringLiteral("page_id")).toString(), secondPageId);

        const QJsonObject update = callSync(tools, QStringLiteral("update_cell"), QJsonObject{
            {QStringLiteral("cell_id"), cellId},
            {QStringLiteral("input"), QStringLiteral("x : 5")},
        });
        QVERIFY(!update.value(QStringLiteral("isError")).toBool());
        QCOMPARE(doc->cellModelForPageId(secondPageId)->cellAt(0)->input, QStringLiteral("x : 5"));
        QCOMPARE(doc->activePageId(), firstPageId);

        // Notebook summaries expose page metadata while keeping the active page's cells.
        const QJsonObject notebook = callSync(tools, QStringLiteral("get_notebook"));
        QVERIFY(!notebook.value(QStringLiteral("isError")).toBool());
        payload = payloadOf(notebook);
        QCOMPARE(payload.value(QStringLiteral("page_count")).toInt(), 3);
        QCOMPARE(payload.value(QStringLiteral("active_page_id")).toString(), firstPageId);
        QCOMPARE(payload.value(QStringLiteral("pages")).toArray().size(), 3);
        QCOMPARE(payload.value(QStringLiteral("cells")).toArray().size(),
                 doc->cellModel()->rowCount());
        QCOMPARE(payload.value(QStringLiteral("cell_count")).toInt(), doc->totalCellCount());

        // Export only the active page: no page headings or separators.
        doc->setActivePageById(secondPageId);
        doc->addMarkdownCell();
        const int markdownRow = doc->cellModel()->rowCount() - 1;
        doc->cellModel()->updateInput(markdownRow, QStringLiteral("# Only this page"));
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString mdPath = dir.filePath(QStringLiteral("current-page"));
        const QJsonObject exportRes = callSync(tools, QStringLiteral("export_notebook"), QJsonObject{
            {QStringLiteral("path"), mdPath},
            {QStringLiteral("format"), QStringLiteral("md")},
            {QStringLiteral("current_page_only"), true},
        });
        QVERIFY2(!exportRes.value(QStringLiteral("isError")).toBool(),
                 qPrintable(payloadOf(exportRes).value(QStringLiteral("error")).toString()));
        const QString finalMdPath = WorkspaceManager::pathWithExtension(mdPath, QStringLiteral("md"));
        QVERIFY(QFileInfo::exists(finalMdPath));
        QFile mdFile(finalMdPath);
        QVERIFY(mdFile.open(QIODevice::ReadOnly));
        const QString exported = QString::fromUtf8(mdFile.readAll());
        QVERIFY(exported.contains(QStringLiteral("# Only this page")));
        QVERIFY(!exported.contains(QStringLiteral("## Findings")));
        QVERIFY(!exported.contains(QStringLiteral("## Page 1")));

        // delete_page guards the final page.
        QVERIFY(!callSync(tools, QStringLiteral("delete_page"), QJsonObject{
            {QStringLiteral("page_id"), secondPageId},
        }).value(QStringLiteral("isError")).toBool());
        QCOMPARE(doc->pageCount(), 2);
        QVERIFY(!callSync(tools, QStringLiteral("delete_page"), QJsonObject{
            {QStringLiteral("page_id"), thirdPageId},
        }).value(QStringLiteral("isError")).toBool());
        QCOMPARE(doc->pageCount(), 1);
        QVERIFY(callSync(tools, QStringLiteral("delete_page"), QJsonObject{
            {QStringLiteral("page_id"), firstPageId},
        }).value(QStringLiteral("isError")).toBool());
        QCOMPARE(doc->pageCount(), 1);
    }

    void testUndoCellMoves()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        workspace.newNotebook();
        McpTools tools(&workspace, &settings);
        NotebookDocument *doc = workspace.currentDocument();
        const QString first = doc->cellModel()->cellAt(0)->id;
        const QString second = doc->addMathCell();
        const QString third = doc->addMathCell();
        doc->moveCellUp(1);

        const QJsonObject result = callSync(tools, QStringLiteral("move_cell"), {
            {QStringLiteral("cell_id"), third}, {QStringLiteral("position"), 0},
        });
        QVERIFY(!result.value(QStringLiteral("isError")).toBool());
        QCOMPARE(doc->cellModel()->cellAt(0)->id, third);

        doc->undo();
        QCOMPARE(doc->cellModel()->cellAt(0)->id, second);
        QCOMPARE(doc->cellModel()->cellAt(1)->id, first);
        doc->undo();
        QCOMPARE(doc->cellModel()->cellAt(0)->id, first);
        QCOMPARE(doc->cellModel()->cellAt(1)->id, second);
        doc->redo();
        doc->redo();
        QCOMPARE(doc->cellModel()->cellAt(0)->id, third);
    }

    void testFailedCellEditsAreAtomic()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        workspace.newNotebook();
        McpTools tools(&workspace, &settings);
        NotebookDocument *doc = workspace.currentDocument();
        const QString plotId = doc->addPlotCell();
        const int row = doc->cellModel()->indexOfId(plotId);
        const int count = doc->cellModel()->rowCount();
        const auto initialPlot = doc->cellModel()->cellAt(row)->plot;
        const auto initialUndoText = doc->undoText();
        const QJsonObject plot = {
            {QStringLiteral("title"), QStringLiteral("Changed title")},
            {QStringLiteral("unknown_field"), true},
        };
        const QJsonObject addPlot = callSync(tools, QStringLiteral("add_cell"), {
            {QStringLiteral("type"), QStringLiteral("plot")}, {QStringLiteral("plot"), plot},
        });
        QVERIFY(addPlot.value(QStringLiteral("isError")).toBool());
        const QJsonObject update = callSync(tools, QStringLiteral("update_cell"), {
            {QStringLiteral("cell_id"), plotId}, {QStringLiteral("plot"), plot},
        });
        QVERIFY(update.value(QStringLiteral("isError")).toBool());
        QCOMPARE(doc->cellModel()->cellAt(row)->plot, initialPlot);

        QTemporaryDir images;
        QVERIFY(images.isValid());
        const QJsonObject addImage = callSync(tools, QStringLiteral("add_cell"), {
            {QStringLiteral("type"), QStringLiteral("image")},
            {QStringLiteral("image"), QJsonObject{{QStringLiteral("filePath"), images.filePath(QStringLiteral("missing.png"))}}},
        });
        QVERIFY(addImage.value(QStringLiteral("isError")).toBool());
        QCOMPARE(doc->cellModel()->rowCount(), count);
        QCOMPARE(doc->undoText(), initialUndoText);
        doc->undo();
        QCOMPARE(doc->cellModel()->rowCount(), count - 1);
    }

    void testSettingsSymbolFormatAndRequiredNotebookId()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        workspace.newNotebook();
        McpTools tools(&workspace, &settings);
        const auto switchResult = callSync(tools, QStringLiteral("set_active_notebook"));
        QVERIFY(switchResult.value(QStringLiteral("isError")).toBool());

        const bool allowChanges = settings.mcpAllowSettingsChanges();
        const bool formatSymbols = settings.formatMaximaSymbols();
        settings.setMcpAllowSettingsChanges(true);
        const auto update = callSync(tools, QStringLiteral("update_settings"), {
            {QStringLiteral("format_maxima_symbols"), !formatSymbols},
        });
        const bool updatedFormat = settings.formatMaximaSymbols();
        settings.setFormatMaximaSymbols(formatSymbols);
        settings.setMcpAllowSettingsChanges(allowChanges);
        QVERIFY(!update.value(QStringLiteral("isError")).toBool());
        QCOMPARE(updatedFormat, !formatSymbols);
    }

    void testMaximaEvaluation()
    {
        const QString maximaBin = QStandardPaths::findExecutable(QStringLiteral("maxima"));
        if (maximaBin.isEmpty()) {
            QSKIP("maxima binary not found in PATH");
        }

        AppSettings settings;
        settings.setMaximaPath(maximaBin);
        WorkspaceManager workspace(&settings);
        workspace.newNotebook();
        McpTools tools(&workspace, &settings);

        const QJsonObject cellRes = callSync(tools, QStringLiteral("add_cell"), QJsonObject{
            {QStringLiteral("type"), QStringLiteral("math")},
            {QStringLiteral("input"), QStringLiteral("a: 6 * 7")},
        });
        const QString cellId = payloadOf(cellRes).value(QStringLiteral("cell_id")).toString();

        const QJsonObject evalRes = callSync(tools, QStringLiteral("evaluate_cell"), QJsonObject{
            {QStringLiteral("cell_id"), cellId},
            {QStringLiteral("timeout_ms"), 15000},
        });
        QVERIFY(!evalRes.value(QStringLiteral("isError")).toBool());
        const QJsonObject evalPayload = payloadOf(evalRes);
        QCOMPARE(evalPayload.value(QStringLiteral("timed_out")).toBool(), false);
        QCOMPARE(evalPayload.value(QStringLiteral("output_linear")).toString().trimmed(), QStringLiteral("42"));

        // Ad-hoc evaluate_expression shares session state (a == 42) without creating a cell
        const int beforeCount = workspace.currentDocument()->cellModel()->rowCount();
        const QJsonObject exprRes = callSync(tools, QStringLiteral("evaluate_expression"), QJsonObject{
            {QStringLiteral("code"), QStringLiteral("a + 8")},
            {QStringLiteral("timeout_ms"), 15000},
        });
        QVERIFY(!exprRes.value(QStringLiteral("isError")).toBool());
        QCOMPARE(payloadOf(exprRes).value(QStringLiteral("output_linear")).toString().trimmed(), QStringLiteral("50"));
        QCOMPARE(workspace.currentDocument()->cellModel()->rowCount(), beforeCount);

        // Session symbols include 'a'
        const QJsonObject symRes = callSync(tools, QStringLiteral("get_symbols"));
        const QJsonArray savedVars = payloadOf(symRes).value(QStringLiteral("variables")).toArray();
        QVERIFY(!savedVars.isEmpty());

        // Evaluating an Image cell must not invoke Maxima, mark dirty, or wipe session symbols
        const QJsonObject imgRes = callSync(tools, QStringLiteral("add_cell"), QJsonObject{
            {QStringLiteral("type"), QStringLiteral("image")},
        });
        QVERIFY(!imgRes.value(QStringLiteral("isError")).toBool());
        const QString imgId = payloadOf(imgRes).value(QStringLiteral("cell_id")).toString();
        workspace.currentDocument()->setDirty(false);

        const QJsonObject imgEvalRes = callSync(tools, QStringLiteral("evaluate_cell"), QJsonObject{
            {QStringLiteral("cell_id"), imgId},
            {QStringLiteral("timeout_ms"), 5000},
        });
        QVERIFY(!imgEvalRes.value(QStringLiteral("isError")).toBool());
        QCOMPARE(payloadOf(imgEvalRes).value(QStringLiteral("timed_out")).toBool(), false);
        QCOMPARE(payloadOf(imgEvalRes).value(QStringLiteral("type")).toString(), QStringLiteral("image"));
        QVERIFY(!workspace.currentDocument()->isDirty());

        const QJsonObject symAfter = callSync(tools, QStringLiteral("get_symbols"));
        QCOMPARE(payloadOf(symAfter).value(QStringLiteral("variables")).toArray(), savedVars);
    }

    void testConcurrentEvaluationsAndDeletion()
    {
        const QString maxima = QStandardPaths::findExecutable(QStringLiteral("maxima"));
        if (maxima.isEmpty()) {
            QSKIP("maxima binary not found in PATH");
        }
        AppSettings settings;
        settings.setMaximaPath(maxima);
        WorkspaceManager workspace(&settings);
        workspace.newNotebook();
        McpTools tools(&workspace, &settings);
        NotebookDocument *doc = workspace.currentDocument();
        const QString cellId = doc->cellModel()->cellAt(0)->id;
        const QJsonObject args{{QStringLiteral("cell_id"), cellId}};

        QList<QJsonObject> results;
        const auto appendResult = [&results](const QJsonObject &result) { results.append(result); };
        doc->cellModel()->updateInput(0, QStringLiteral("1 + 1"));
        tools.callTool(QStringLiteral("evaluate_cell"), args, appendResult);
        doc->cellModel()->updateInput(0, QStringLiteral("2 + 3"));
        tools.callTool(QStringLiteral("evaluate_cell"), args, appendResult);
        QTRY_COMPARE(results.size(), 2);
        QCOMPARE(payloadOf(results.at(0)).value(QStringLiteral("output_linear")).toString().trimmed(), QStringLiteral("2"));
        QCOMPARE(payloadOf(results.at(1)).value(QStringLiteral("output_linear")).toString().trimmed(), QStringLiteral("5"));

        results.clear();
        tools.callTool(QStringLiteral("evaluate_cell"), args, appendResult);
        tools.callTool(QStringLiteral("evaluate_all"), {}, appendResult);
        doc->removeCell(0);
        QCOMPARE(results.size(), 2);
        QVERIFY(results.first().value(QStringLiteral("isError")).toBool());
        QVERIFY(!payloadOf(results.last()).value(QStringLiteral("timed_out")).toBool());
        QCOMPARE(payloadOf(results.last()).value(QStringLiteral("cells")).toArray().size(), 0);

        doc->undo();
        QVERIFY(!doc->cellModel()->cellAt(0)->busy);
    }

    void testRestartAndInterruptCompleteQueuedExpressions()
    {
        const QString maxima = QStandardPaths::findExecutable(QStringLiteral("maxima"));
        if (maxima.isEmpty()) {
            QSKIP("maxima binary not found in PATH");
        }
        AppSettings settings;
        settings.setMaximaPath(maxima);
        WorkspaceManager workspace(&settings);
        workspace.newNotebook();
        McpTools tools(&workspace, &settings);
        NotebookDocument *doc = workspace.currentDocument();
        const QJsonObject args{{QStringLiteral("code"), QStringLiteral("1 + 1")}};
        QList<QJsonObject> results;
        const auto appendResult = [&results](const QJsonObject &result) { results.append(result); };
        for (const bool restart : {true, false}) {
            results.clear();
            tools.callTool(QStringLiteral("evaluate_expression"), args, appendResult);
            tools.callTool(QStringLiteral("evaluate_expression"), args, appendResult);
            if (restart) {
                doc->restartMaxima();
            } else {
                doc->interruptMaxima();
            }
            QCOMPARE(results.size(), 2);
            for (const auto &result : std::as_const(results)) {
                const auto payload = payloadOf(result);
                QVERIFY(!payload.value(QStringLiteral("timed_out")).toBool());
                QVERIFY(!payload.value(QStringLiteral("success")).toBool());
                QVERIFY(!payload.value(QStringLiteral("error")).toString().isEmpty());
            }
        }
    }

    void testPlotDeletionFinishesRenderCall()
    {
        const QString gnuplot = QStandardPaths::findExecutable(QStringLiteral("gnuplot"));
        if (gnuplot.isEmpty()) {
            QSKIP("gnuplot binary not found in PATH");
        }
        AppSettings settings;
        settings.setGnuplotPath(gnuplot);
        WorkspaceManager workspace(&settings);
        workspace.newNotebook();
        McpTools tools(&workspace, &settings);
        NotebookDocument *doc = workspace.currentDocument();
        const QString plotId = doc->addPlotCell();
        QJsonObject outcome;
        tools.callTool(QStringLiteral("render_plot"), {{QStringLiteral("cell_id"), plotId}},
                       [&outcome](const QJsonObject &result) { outcome = result; });
        doc->removeCell(doc->cellModel()->indexOfId(plotId));
        QVERIFY(outcome.value(QStringLiteral("isError")).toBool());
    }

    void testGnuplotRender()
    {
        const QString gnuplotBin = QStandardPaths::findExecutable(QStringLiteral("gnuplot"));
        if (gnuplotBin.isEmpty()) {
            QSKIP("gnuplot binary not found in PATH");
        }

        AppSettings settings;
        settings.setGnuplotPath(gnuplotBin);
        WorkspaceManager workspace(&settings);
        workspace.newNotebook();
        McpTools tools(&workspace, &settings);

        const QJsonObject plotRes = callSync(tools, QStringLiteral("add_cell"), QJsonObject{
            {QStringLiteral("type"), QStringLiteral("plot")},
            {QStringLiteral("plot"), QJsonObject{
                {QStringLiteral("mode"), QStringLiteral("plot2d")},
                {QStringLiteral("expressions"), QStringLiteral("sin(x)")},
            }},
        });
        const QString plotId = payloadOf(plotRes).value(QStringLiteral("cell_id")).toString();

        const QJsonObject renderRes = callSync(tools, QStringLiteral("render_plot"), QJsonObject{
            {QStringLiteral("cell_id"), plotId},
            {QStringLiteral("timeout_ms"), 15000},
        });
        QVERIFY(!renderRes.value(QStringLiteral("isError")).toBool());
        const QJsonArray content = renderRes.value(QStringLiteral("content")).toArray();
        QVERIFY(content.size() >= 2);
        QCOMPARE(content.at(1).toObject().value(QStringLiteral("type")).toString(), QStringLiteral("image"));
        QCOMPARE(content.at(1).toObject().value(QStringLiteral("mimeType")).toString(), QStringLiteral("image/png"));
        const QByteArray png = QByteArray::fromBase64(content.at(1).toObject().value(QStringLiteral("data")).toString().toLatin1());
        QVERIFY(png.startsWith("\x89PNG"));
    }

    void testLatexCellAndNotebookConfig()
    {
        AppSettings settings;
        settings.setMcpAllowSettingsChanges(true);
        settings.setUsePdflatex(false); // Force native fallback for deterministic offline testing
        WorkspaceManager workspace(&settings);
        workspace.newNotebook();
        McpTools tools(&workspace, &settings);

        // Update notebook preamble via MCP
        const QJsonObject cfgRes = callSync(tools, QStringLiteral("update_notebook_config"), QJsonObject{
            {QStringLiteral("title"), QStringLiteral("LaTeX Notes")},
            {QStringLiteral("latex_preamble"), QStringLiteral("\\newcommand{\\R}{\\mathbb{R}}")},
        });
        QVERIFY(!cfgRes.value(QStringLiteral("isError")).toBool());
        QCOMPARE(payloadOf(cfgRes).value(QStringLiteral("title")).toString(), QStringLiteral("LaTeX Notes"));
        QCOMPARE(payloadOf(cfgRes).value(QStringLiteral("latex_preamble")).toString(),
                 QStringLiteral("\\newcommand{\\R}{\\mathbb{R}}"));

        // Add a LaTeX cell via MCP
        const QJsonObject addRes = callSync(tools, QStringLiteral("add_cell"), QJsonObject{
            {QStringLiteral("type"), QStringLiteral("latex")},
            {QStringLiteral("input"), QStringLiteral("\\frac{1}{2}")},
        });
        QVERIFY(!addRes.value(QStringLiteral("isError")).toBool());
        const QString cellId = payloadOf(addRes).value(QStringLiteral("cell_id")).toString();
        QCOMPARE(payloadOf(addRes).value(QStringLiteral("type")).toString(), QStringLiteral("latex"));
        QCOMPARE(payloadOf(addRes).value(QStringLiteral("fallback_native")).toBool(), true);
        QCOMPARE(payloadOf(addRes).value(QStringLiteral("editing")).toBool(), false);

        // Evaluate the LaTeX cell via MCP
        const QJsonObject evalRes = callSync(tools, QStringLiteral("evaluate_cell"), QJsonObject{
            {QStringLiteral("cell_id"), cellId},
        });
        QVERIFY(!evalRes.value(QStringLiteral("isError")).toBool());
        QCOMPARE(payloadOf(evalRes).value(QStringLiteral("fallback_native")).toBool(), true);

        // Toggle use_pdflatex via update_settings, and verify pdflatex_path is rejected
        const QJsonObject setRes = callSync(tools, QStringLiteral("update_settings"), QJsonObject{
            {QStringLiteral("use_pdflatex"), true},
        });
        QVERIFY(!setRes.value(QStringLiteral("isError")).toBool());
        QCOMPARE(payloadOf(setRes).value(QStringLiteral("use_pdflatex")).toBool(), true);

        const QJsonObject badPathRes = callSync(tools, QStringLiteral("update_settings"), QJsonObject{
            {QStringLiteral("pdflatex_path"), QStringLiteral("/bin/false")},
        });
        QVERIFY(badPathRes.value(QStringLiteral("isError")).toBool());
    }

    void testImageCellTools()
    {
        QStandardPaths::setTestModeEnabled(true);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString pngPath = dir.filePath(QStringLiteral("mcp_sample.png"));
        QImage img(32, 24, QImage::Format_ARGB32);
        img.fill(Qt::blue);
        QVERIFY(img.save(pngPath, "PNG"));

        AppSettings settings;
        WorkspaceManager workspace(&settings);
        workspace.newNotebook();
        McpTools tools(&workspace, &settings);

        // Add embedded image cell via MCP
        const QJsonObject addRes = callSync(tools, QStringLiteral("add_cell"), QJsonObject{
            {QStringLiteral("type"), QStringLiteral("image")},
            {QStringLiteral("image"), QJsonObject{
                {QStringLiteral("filePath"), pngPath},
                {QStringLiteral("embed"), true},
                {QStringLiteral("caption"), QStringLiteral("MCP Sample")},
                {QStringLiteral("widthPercent"), 80},
                {QStringLiteral("alignment"), QStringLiteral("left")},
            }},
        });
        QVERIFY(!addRes.value(QStringLiteral("isError")).toBool());
        const QJsonObject added = payloadOf(addRes);
        const QString cellId = added.value(QStringLiteral("cell_id")).toString();
        QCOMPARE(added.value(QStringLiteral("type")).toString(), QStringLiteral("image"));
        const QJsonObject imgObj = added.value(QStringLiteral("image")).toObject();
        QCOMPARE(imgObj.value(QStringLiteral("embedded")).toBool(), true);
        QCOMPARE(imgObj.value(QStringLiteral("mimeType")).toString(), QStringLiteral("image/png"));
        QCOMPARE(imgObj.value(QStringLiteral("caption")).toString(), QStringLiteral("MCP Sample"));
        QCOMPARE(imgObj.value(QStringLiteral("widthPercent")).toInt(), 80);
        QCOMPARE(imgObj.value(QStringLiteral("alignment")).toString(), QStringLiteral("left"));
        QCOMPARE(imgObj.value(QStringLiteral("naturalWidth")).toInt(), 32);
        QCOMPARE(imgObj.value(QStringLiteral("naturalHeight")).toInt(), 24);
        QVERIFY(imgObj.value(QStringLiteral("byteSize")).toInteger() > 0);
        QVERIFY(!imgObj.contains(QStringLiteral("dataBase64")));

        // Update caption, width, alignment, and convert to linked
        const QJsonObject updRes = callSync(tools, QStringLiteral("update_cell"), QJsonObject{
            {QStringLiteral("cell_id"), cellId},
            {QStringLiteral("image"), QJsonObject{
                {QStringLiteral("embed"), false},
                {QStringLiteral("caption"), QStringLiteral("Updated Caption")},
                {QStringLiteral("widthPercent"), 0},
                {QStringLiteral("alignment"), QStringLiteral("center")},
            }},
        });
        QVERIFY(!updRes.value(QStringLiteral("isError")).toBool());
        const QJsonObject updImg = payloadOf(updRes).value(QStringLiteral("image")).toObject();
        QCOMPARE(updImg.value(QStringLiteral("embedded")).toBool(), false);
        QCOMPARE(updImg.value(QStringLiteral("caption")).toString(), QStringLiteral("Updated Caption"));
        QCOMPARE(updImg.value(QStringLiteral("widthPercent")).toInt(), 0);
        QCOMPARE(updImg.value(QStringLiteral("alignment")).toString(), QStringLiteral("center"));

        // Reject invalid alignment and 'input' on image cells
        const QJsonObject badAlign = callSync(tools, QStringLiteral("update_cell"), QJsonObject{
            {QStringLiteral("cell_id"), cellId},
            {QStringLiteral("image"), QJsonObject{{QStringLiteral("alignment"), QStringLiteral("justify")}}},
        });
        QVERIFY(badAlign.value(QStringLiteral("isError")).toBool());

        const QJsonObject badInput = callSync(tools, QStringLiteral("update_cell"), QJsonObject{
            {QStringLiteral("cell_id"), cellId},
            {QStringLiteral("input"), QStringLiteral("nope")},
        });
        QVERIFY(badInput.value(QStringLiteral("isError")).toBool());

        // Evaluating a linked Image cell refreshes dimensions without marking dirty
        {
            QImage resized(40, 30, QImage::Format_ARGB32);
            resized.fill(Qt::yellow);
            QVERIFY(resized.save(pngPath, "PNG"));
        }
        workspace.currentDocument()->setDirty(false);
        const QJsonObject evalImgRes = callSync(tools, QStringLiteral("evaluate_cell"), QJsonObject{
            {QStringLiteral("cell_id"), cellId},
            {QStringLiteral("timeout_ms"), 5000},
        });
        QVERIFY(!evalImgRes.value(QStringLiteral("isError")).toBool());
        const QJsonObject evalImgPayload = payloadOf(evalImgRes);
        QCOMPARE(evalImgPayload.value(QStringLiteral("timed_out")).toBool(), false);
        QCOMPARE(evalImgPayload.value(QStringLiteral("type")).toString(), QStringLiteral("image"));
        QCOMPARE(evalImgPayload.value(QStringLiteral("image")).toObject().value(QStringLiteral("naturalWidth")).toInt(), 40);
        QCOMPARE(evalImgPayload.value(QStringLiteral("image")).toObject().value(QStringLiteral("naturalHeight")).toInt(), 30);
        QVERIFY(!workspace.currentDocument()->isDirty());
    }

    void testToolRegistryAndHelpers()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        MaximaReference ref;
        McpTools tools(&workspace, &settings, &ref);

        settings.setMcpAllowSettingsChanges(false);
        const QStringList readOnlyTools = tools.toolNames();
        QVERIFY(readOnlyTools.contains(QStringLiteral("list_notebooks")));
        QVERIFY(readOnlyTools.contains(QStringLiteral("export_plot")));
        QVERIFY(!readOnlyTools.contains(QStringLiteral("update_settings")));
        QCOMPARE(readOnlyTools.size(), 41);
        QVERIFY(tools.hasTool(QStringLiteral("zoom_plot")));
        QVERIFY(!tools.hasTool(QStringLiteral("definitely_not_a_tool")));

        settings.setMcpAllowSettingsChanges(true);
        const QStringList allTools = tools.toolNames();
        QVERIFY(allTools.contains(QStringLiteral("update_settings")));
        QCOMPARE(allTools.size(), 42);
        QCOMPARE(tools.listTools().size(), 42);

        const QJsonObject ok = McpTools::jsonResult(QJsonObject{{QStringLiteral("a"), 1}});
        QCOMPARE(ok.value(QStringLiteral("isError")).toBool(), false);
        QCOMPARE(ok.value(QStringLiteral("structuredContent")).toObject().value(QStringLiteral("a")).toInt(), 1);
        QVERIFY(!ok.value(QStringLiteral("content")).toArray().isEmpty());

        const QJsonObject err = McpTools::errorResult(QStringLiteral("boom"));
        QCOMPARE(err.value(QStringLiteral("isError")).toBool(), true);
        QCOMPARE(err.value(QStringLiteral("content")).toArray().first().toObject().value(QStringLiteral("text")).toString(),
                 QStringLiteral("boom"));
    }

    void testWorkspaceListGetDeleteAndClearOutputs()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        MaximaReference ref;
        McpTools tools(&workspace, &settings, &ref);

        QCOMPARE(payloadOf(callSync(tools, QStringLiteral("new_notebook"),
                                    QJsonObject{{QStringLiteral("title"), QStringLiteral("Audit")}}))
                     .value(QStringLiteral("title")).toString(),
                 QStringLiteral("Audit"));
        NotebookDocument *doc = workspace.currentDocument();
        QVERIFY(doc);
        const QString nbId = doc->id();
        const QString mathId = doc->addMathCell();
        doc->cellModel()->updateInput(doc->cellModel()->indexOfId(mathId), QStringLiteral("x^2"));
        const QString plotId = doc->addPlotCell();
        Q_UNUSED(plotId);

        const QJsonObject list = payloadOf(callSync(tools, QStringLiteral("list_notebooks")));
        QVERIFY(!list.value(QStringLiteral("notebooks")).toArray().isEmpty());
        QCOMPARE(list.value(QStringLiteral("active_notebook_id")).toString(), nbId);

        const QJsonObject notebook = payloadOf(callSync(tools, QStringLiteral("get_notebook"),
                                                        QJsonObject{{QStringLiteral("notebook_id"), nbId}}));
        QCOMPARE(notebook.value(QStringLiteral("notebook_id")).toString(), nbId);
        QCOMPARE(notebook.value(QStringLiteral("cells")).toArray().size(), 3);

        const QJsonObject cellsNoOut = payloadOf(callSync(tools, QStringLiteral("list_cells"), QJsonObject{
            {QStringLiteral("notebook_id"), nbId},
            {QStringLiteral("include_outputs"), false},
        }));
        QJsonObject firstCell = cellsNoOut.value(QStringLiteral("cells")).toArray().first().toObject();
        QVERIFY(!firstCell.contains(QStringLiteral("output_linear")));

        const QJsonObject cellsOut = payloadOf(callSync(tools, QStringLiteral("list_cells"), QJsonObject{
            {QStringLiteral("notebook_id"), nbId},
        }));
        firstCell = cellsOut.value(QStringLiteral("cells")).toArray().first().toObject();
        QVERIFY(firstCell.contains(QStringLiteral("output_linear")));

        const QJsonObject cell = payloadOf(callSync(tools, QStringLiteral("get_cell"), QJsonObject{
            {QStringLiteral("notebook_id"), nbId},
            {QStringLiteral("cell_id"), mathId},
        }));
        QCOMPARE(cell.value(QStringLiteral("cell_id")).toString(), mathId);
        QCOMPARE(cell.value(QStringLiteral("type")).toString(), QStringLiteral("math"));

        const QJsonObject session = payloadOf(callSync(tools, QStringLiteral("get_session_state"),
                                                       QJsonObject{{QStringLiteral("notebook_id"), nbId}}));
        QVERIFY(session.contains(QStringLiteral("maxima_running")));
        QVERIFY(session.contains(QStringLiteral("session_status")));
        QCOMPARE(session.value(QStringLiteral("notebook_id")).toString(), nbId);

        const QJsonObject symbols = payloadOf(callSync(tools, QStringLiteral("get_symbols"),
                                                       QJsonObject{{QStringLiteral("notebook_id"), nbId}}));
        QVERIFY(symbols.value(QStringLiteral("variables")).isArray());
        QVERIFY(symbols.value(QStringLiteral("functions")).isArray());
        QVERIFY(symbols.value(QStringLiteral("session_symbols")).isArray());

        const QJsonObject appSettings = payloadOf(callSync(tools, QStringLiteral("get_settings")));
        QVERIFY(appSettings.contains(QStringLiteral("numeric_precision")));
        QVERIFY(appSettings.contains(QStringLiteral("use_pdflatex")));

        const QJsonObject deleted = callSync(tools, QStringLiteral("delete_cell"), QJsonObject{
            {QStringLiteral("notebook_id"), nbId},
            {QStringLiteral("cell_id"), mathId},
        });
        QVERIFY(!deleted.value(QStringLiteral("isError")).toBool());
        QCOMPARE(doc->cellModel()->rowCount(), 2);
        QCOMPARE(doc->cellModel()->indexOfId(mathId), -1);

        const QJsonObject cleared = payloadOf(callSync(tools, QStringLiteral("clear_outputs"),
                                                       QJsonObject{{QStringLiteral("notebook_id"), nbId}}));
        QCOMPARE(cleared.value(QStringLiteral("cleared")).toBool(), true);
    }

    void testPlotViewToolsAndExportPlot()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        McpTools tools(&workspace, &settings);

        NotebookDocument *doc = workspace.createNotebook();
        QVERIFY(doc);
        const QString nbId = doc->id();
        const QString plotId = doc->addPlotCell();
        const int plotRow = doc->cellModel()->indexOfId(plotId);
        doc->cellModel()->updatePlotField(plotRow, QStringLiteral("autoY"), false);
        const double xSpanBefore = doc->cellModel()->cellAt(plotRow)->plot.xMax
            - doc->cellModel()->cellAt(plotRow)->plot.xMin;

        const QJsonObject zoom = callSync(tools, QStringLiteral("zoom_plot"), QJsonObject{
            {QStringLiteral("notebook_id"), nbId},
            {QStringLiteral("cell_id"), plotId},
            {QStringLiteral("factor"), 0.5},
            {QStringLiteral("timeout_ms"), 5000},
        });
        QVERIFY(!zoom.value(QStringLiteral("isError")).toBool());
        const QJsonObject zoomPayload = payloadOf(zoom);
        const QJsonObject zoomPlot = zoomPayload.value(QStringLiteral("plot")).toObject();
        const double zoomedSpan = zoomPlot.value(QStringLiteral("xMax")).toDouble()
            - zoomPlot.value(QStringLiteral("xMin")).toDouble();
        QVERIFY(zoomedSpan < xSpanBefore);
        QVERIFY(zoomPayload.contains(QStringLiteral("timed_out")));

        const QJsonObject pan = callSync(tools, QStringLiteral("pan_plot"), QJsonObject{
            {QStringLiteral("notebook_id"), nbId},
            {QStringLiteral("cell_id"), plotId},
            {QStringLiteral("dx_fraction"), 0.1},
            {QStringLiteral("dy_fraction"), 0.1},
            {QStringLiteral("timeout_ms"), 5000},
        });
        QVERIFY(!pan.value(QStringLiteral("isError")).toBool());
        QVERIFY(pan.value(QStringLiteral("structuredContent")).isUndefined()
                || !pan.value(QStringLiteral("structuredContent")).toObject().isEmpty());

        doc->cellModel()->updatePlotField(plotRow, QStringLiteral("mode"), QStringLiteral("plot3d"));
        const QJsonObject rotate = callSync(tools, QStringLiteral("rotate_plot"), QJsonObject{
            {QStringLiteral("notebook_id"), nbId},
            {QStringLiteral("cell_id"), plotId},
            {QStringLiteral("d_rot_x"), 5.0},
            {QStringLiteral("d_rot_z"), 15.0},
            {QStringLiteral("timeout_ms"), 5000},
        });
        QVERIFY(!rotate.value(QStringLiteral("isError")).toBool());

        const QJsonObject reset = callSync(tools, QStringLiteral("reset_plot_view"), QJsonObject{
            {QStringLiteral("notebook_id"), nbId},
            {QStringLiteral("cell_id"), plotId},
            {QStringLiteral("timeout_ms"), 5000},
        });
        QVERIFY(!reset.value(QStringLiteral("isError")).toBool());
        QCOMPARE(doc->cellModel()->cellAt(plotRow)->plot.xMin, -10.0);

        // Invalid zoom factor and non-plot cell errors.
        QVERIFY(callSync(tools, QStringLiteral("zoom_plot"), QJsonObject{
            {QStringLiteral("notebook_id"), nbId},
            {QStringLiteral("cell_id"), plotId},
            {QStringLiteral("factor"), 0.0},
        }).value(QStringLiteral("isError")).toBool());
        const QString mathId = doc->addMathCell();
        QVERIFY(callSync(tools, QStringLiteral("zoom_plot"), QJsonObject{
            {QStringLiteral("notebook_id"), nbId},
            {QStringLiteral("cell_id"), mathId},
            {QStringLiteral("factor"), 0.5},
        }).value(QStringLiteral("isError")).toBool());

        // Invalid export format always fails quickly.
        QVERIFY(callSync(tools, QStringLiteral("export_plot"), QJsonObject{
            {QStringLiteral("notebook_id"), nbId},
            {QStringLiteral("cell_id"), plotId},
            {QStringLiteral("path"), QStringLiteral("/tmp/smax-plot-export")},
            {QStringLiteral("format"), QStringLiteral("bmp")},
        }).value(QStringLiteral("isError")).toBool());

        const QString gnuplot = QStandardPaths::findExecutable(QStringLiteral("gnuplot"));
        if (gnuplot.isEmpty()) {
            return;
        }
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const QString &format : {QStringLiteral("svg"), QStringLiteral("png")}) {
            const QString path = dir.filePath(QStringLiteral("plot-") + format);
            const QJsonObject exp = callSync(tools, QStringLiteral("export_plot"), QJsonObject{
                {QStringLiteral("notebook_id"), nbId},
                {QStringLiteral("cell_id"), plotId},
                {QStringLiteral("path"), path},
                {QStringLiteral("format"), format},
                {QStringLiteral("timeout_ms"), 15000},
            });
            QVERIFY2(!exp.value(QStringLiteral("isError")).toBool(),
                     qPrintable(payloadOf(exp).value(QStringLiteral("error")).toString()));
            QVERIFY(QFileInfo::exists(path + QLatin1Char('.') + format));
        }
    }

    void testExportNotebookTool()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        McpTools tools(&workspace, &settings);

        NotebookDocument *doc = workspace.createNotebook();
        QVERIFY(doc);
        doc->setTitle(QStringLiteral("Exported"));
        const QString nbId = doc->id();
        const QString mathId = doc->addMathCell();
        doc->cellModel()->updateInput(doc->cellModel()->indexOfId(mathId), QStringLiteral("x^2"));

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const QString &format : {QStringLiteral("md"), QStringLiteral("tex"), QStringLiteral("mac")}) {
            const QString path = dir.filePath(QStringLiteral("notebook-") + format);
            const QJsonObject res = callSync(tools, QStringLiteral("export_notebook"), QJsonObject{
                {QStringLiteral("notebook_id"), nbId},
                {QStringLiteral("path"), path},
                {QStringLiteral("format"), format},
            });
            QVERIFY2(!res.value(QStringLiteral("isError")).toBool(),
                     qPrintable(payloadOf(res).value(QStringLiteral("error")).toString()));
            const QString finalPath = WorkspaceManager::pathWithExtension(path, format);
            QVERIFY(QFileInfo::exists(finalPath));
            QVERIFY(QFileInfo(finalPath).size() > 0);
        }

        const QString existing = dir.filePath(QStringLiteral("existing.md"));
        {
            QFile f(existing);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("keep me");
        }
        QVERIFY(callSync(tools, QStringLiteral("export_notebook"), QJsonObject{
            {QStringLiteral("notebook_id"), nbId},
            {QStringLiteral("path"), existing},
            {QStringLiteral("format"), QStringLiteral("md")},
        }).value(QStringLiteral("isError")).toBool());
        const QJsonObject overwrite = callSync(tools, QStringLiteral("export_notebook"), QJsonObject{
            {QStringLiteral("notebook_id"), nbId},
            {QStringLiteral("path"), existing},
            {QStringLiteral("format"), QStringLiteral("md")},
            {QStringLiteral("overwrite"), true},
        });
        QVERIFY(!overwrite.value(QStringLiteral("isError")).toBool());

        QVERIFY(callSync(tools, QStringLiteral("export_notebook"), QJsonObject{
            {QStringLiteral("notebook_id"), nbId},
            {QStringLiteral("path"), dir.filePath(QStringLiteral("bad.out"))},
            {QStringLiteral("format"), QStringLiteral("docx")},
        }).value(QStringLiteral("isError")).toBool());

        const QString pdfPath = dir.filePath(QStringLiteral("notebook-pdf"));
        const QJsonObject pdf = callSync(tools, QStringLiteral("export_notebook"), QJsonObject{
            {QStringLiteral("notebook_id"), nbId},
            {QStringLiteral("path"), pdfPath},
            {QStringLiteral("format"), QStringLiteral("pdf")},
        });
        QVERIFY2(!pdf.value(QStringLiteral("isError")).toBool(),
                 qPrintable(payloadOf(pdf).value(QStringLiteral("error")).toString()));
        const QString finalPdfPath = pdfPath + QStringLiteral(".pdf");
        QVERIFY(QFileInfo::exists(finalPdfPath));
        QVERIFY(QFileInfo(finalPdfPath).size() > 0);
        QFile pdfFile(finalPdfPath);
        QVERIFY(pdfFile.open(QIODevice::ReadOnly));
        QCOMPARE(pdfFile.read(4), QByteArrayLiteral("%PDF"));
    }

    void testEvaluateAllTool()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("maxima")).isEmpty()) {
            QSKIP("maxima binary not found in PATH");
        }
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        McpTools tools(&workspace, &settings);

        NotebookDocument *doc = workspace.createNotebook();
        QVERIFY(doc);
        const QString nbId = doc->id();
        const QString aId = doc->addMathCell();
        doc->cellModel()->updateInput(doc->cellModel()->indexOfId(aId), QStringLiteral("a : 5"));
        const QString bId = doc->addMathCell();
        doc->cellModel()->updateInput(doc->cellModel()->indexOfId(bId), QStringLiteral("a + 7"));

        const QJsonObject res = callSync(tools, QStringLiteral("evaluate_all"), QJsonObject{
            {QStringLiteral("notebook_id"), nbId},
            {QStringLiteral("timeout_ms"), 30000},
        });
        QVERIFY(!res.value(QStringLiteral("isError")).toBool());
        const QJsonObject payload = payloadOf(res);
        QCOMPARE(payload.value(QStringLiteral("timed_out")).toBool(), false);
        const QJsonArray cells = payload.value(QStringLiteral("cells")).toArray();
        QCOMPARE(cells.size(), 3);
        QVERIFY2(cells.at(1).toObject().value(QStringLiteral("output_linear")).toString().contains(QStringLiteral("5")),
                 qPrintable(cells.at(1).toObject().value(QStringLiteral("output_linear")).toString()));
        QVERIFY2(cells.at(2).toObject().value(QStringLiteral("output_linear")).toString().contains(QStringLiteral("12")),
                 qPrintable(cells.at(2).toObject().value(QStringLiteral("output_linear")).toString()));
    }

    void testEvaluateAllPageIdStableAcrossReorder()
    {
        const QString maxima = QStandardPaths::findExecutable(QStringLiteral("maxima"));
        if (maxima.isEmpty()) {
            QSKIP("maxima binary not found in PATH");
        }
        AppSettings settings;
        settings.setMaximaPath(maxima);
        WorkspaceManager workspace(&settings);
        McpTools tools(&workspace, &settings);

        NotebookDocument *doc = workspace.createNotebook();
        QVERIFY(doc);
        doc->cellModel()->updateInput(0, QStringLiteral("1 + 1"));
        const QString page2Id = doc->addPage();
        const QString page2CellId = doc->cellModel()->cellAt(0)->id;
        doc->cellModel()->updateInput(0, QStringLiteral("2 + 2"));
        QCOMPARE(doc->activePageId(), page2Id);

        QList<QJsonObject> results;
        const auto appendResult = [&results](const QJsonObject &result) { results.append(result); };
        tools.callTool(QStringLiteral("evaluate_all"), QJsonObject{
            {QStringLiteral("notebook_id"), doc->id()},
            {QStringLiteral("page_id"), page2Id},
            {QStringLiteral("timeout_ms"), 30000},
        }, appendResult);

        // Reorder while the evaluation is in flight: Page 2 is now at index 0.
        QVERIFY(doc->movePage(1, 0));
        QTRY_COMPARE_WITH_TIMEOUT(results.size(), 1, 30000);

        const QJsonObject result = results.first();
        QVERIFY2(!result.value(QStringLiteral("isError")).toBool(),
                 qPrintable(payloadOf(result).value(QStringLiteral("error")).toString()));
        const QJsonObject payload = payloadOf(result);
        QCOMPARE(payload.value(QStringLiteral("page_id")).toString(), page2Id);
        const QJsonArray cells = payload.value(QStringLiteral("cells")).toArray();
        QCOMPARE(cells.size(), 1);
        QCOMPARE(cells.first().toObject().value(QStringLiteral("cell_id")).toString(), page2CellId);
        QVERIFY2(cells.first().toObject().value(QStringLiteral("output_linear")).toString().contains(QStringLiteral("4")),
                 qPrintable(cells.first().toObject().value(QStringLiteral("output_linear")).toString()));
    }

    void testEvaluateAllPageIdSurvivesCellRemoval()
    {
        const QString maxima = QStandardPaths::findExecutable(QStringLiteral("maxima"));
        if (maxima.isEmpty()) {
            QSKIP("maxima binary not found in PATH");
        }
        AppSettings settings;
        settings.setMaximaPath(maxima);
        WorkspaceManager workspace(&settings);
        McpTools tools(&workspace, &settings);

        NotebookDocument *doc = workspace.createNotebook();
        QVERIFY(doc);
        doc->cellModel()->updateInput(0, QStringLiteral("1 + 1"));
        const QString page2Id = doc->addPage();
        doc->cellModel()->updateInput(0, QStringLiteral("2 + 2"));
        const QString remainingCellId = doc->addMathCell();
        doc->cellModel()->updateInput(1, QStringLiteral("3 + 3"));
        QCOMPARE(doc->activePageId(), page2Id);

        QList<QJsonObject> results;
        const auto appendResult = [&results](const QJsonObject &result) { results.append(result); };
        tools.callTool(QStringLiteral("evaluate_all"), QJsonObject{
            {QStringLiteral("notebook_id"), doc->id()},
            {QStringLiteral("page_id"), page2Id},
            {QStringLiteral("timeout_ms"), 30000},
        }, appendResult);

        // Removing one cell from the target page must not be confused with
        // removing the page itself.
        doc->removeCell(0);
        QTRY_COMPARE_WITH_TIMEOUT(results.size(), 1, 30000);

        const QJsonObject result = results.first();
        QVERIFY2(!result.value(QStringLiteral("isError")).toBool(),
                 qPrintable(payloadOf(result).value(QStringLiteral("error")).toString()));
        const QJsonObject payload = payloadOf(result);
        QCOMPARE(payload.value(QStringLiteral("page_id")).toString(), page2Id);
        const QJsonArray cells = payload.value(QStringLiteral("cells")).toArray();
        QCOMPARE(cells.size(), 1);
        QCOMPARE(cells.first().toObject().value(QStringLiteral("cell_id")).toString(), remainingCellId);
        QVERIFY2(cells.first().toObject().value(QStringLiteral("output_linear")).toString().contains(QStringLiteral("6")),
                 qPrintable(cells.first().toObject().value(QStringLiteral("output_linear")).toString()));
    }

    void testEvaluateAllPageIdRemovedDuringRun()
    {
        const QString maxima = QStandardPaths::findExecutable(QStringLiteral("maxima"));
        if (maxima.isEmpty()) {
            QSKIP("maxima binary not found in PATH");
        }
        AppSettings settings;
        settings.setMaximaPath(maxima);
        WorkspaceManager workspace(&settings);
        McpTools tools(&workspace, &settings);

        NotebookDocument *doc = workspace.createNotebook();
        QVERIFY(doc);
        doc->cellModel()->updateInput(0, QStringLiteral("1 + 1"));
        const QString page2Id = doc->addPage();
        doc->cellModel()->updateInput(0, QStringLiteral("2 + 2"));
        QCOMPARE(doc->activePageId(), page2Id);

        QList<QJsonObject> results;
        const auto appendResult = [&results](const QJsonObject &result) { results.append(result); };
        tools.callTool(QStringLiteral("evaluate_all"), QJsonObject{
            {QStringLiteral("notebook_id"), doc->id()},
            {QStringLiteral("page_id"), page2Id},
            {QStringLiteral("timeout_ms"), 30000},
        }, appendResult);

        // Deleting the target page completes the wait through cellRemoved; the
        // result must report the removed page instead of silently returning
        // whatever page now occupies the old index.
        QVERIFY(doc->removePage(1));
        QTRY_COMPARE_WITH_TIMEOUT(results.size(), 1, 30000);

        const QJsonObject result = results.first();
        QVERIFY(result.value(QStringLiteral("isError")).toBool());
        const QJsonArray content = result.value(QStringLiteral("content")).toArray();
        QVERIFY(!content.isEmpty());
        QVERIFY2(content.first().toObject().value(QStringLiteral("text")).toString()
                     .contains(QStringLiteral("Page was removed during evaluate_all.")),
                 qPrintable(content.first().toObject().value(QStringLiteral("text")).toString()));
    }
    void testLuaCellsAndSharedSymbols()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        McpTools tools(&workspace, &settings);

        QJsonObject nb = payloadOf(callSync(tools, QStringLiteral("new_notebook"), QJsonObject{
            {QStringLiteral("title"), QStringLiteral("Lua MCP")},
        }));
        const QString notebookId = nb.value(QStringLiteral("notebook_id")).toString();
        QVERIFY(!notebookId.isEmpty());

        QJsonObject add = callSync(tools, QStringLiteral("add_cell"), QJsonObject{
            {QStringLiteral("notebook_id"), notebookId},
            {QStringLiteral("type"), QStringLiteral("lua")},
            {QStringLiteral("title"), QStringLiteral("Setup")},
            {QStringLiteral("input"), QStringLiteral("k = 7\nsmax.set(\"label\", \"hi\")\nfunction twice(x) return x * 2 end\nprint(\"k=\" .. k)")},
        });
        QVERIFY2(!add.value(QStringLiteral("isError")).toBool(), qPrintable(add.value(QStringLiteral("content")).toArray().first().toObject().value(QStringLiteral("text")).toString()));
        QJsonObject luaCell = payloadOf(add);
        const QString cellId = luaCell.value(QStringLiteral("cell_id")).toString();
        QCOMPARE(luaCell.value(QStringLiteral("type")).toString(), QStringLiteral("lua"));
        QCOMPARE(luaCell.value(QStringLiteral("title")).toString(), QStringLiteral("Setup"));
        QCOMPARE(luaCell.value(QStringLiteral("input")).toString(),
                 QStringLiteral("k = 7\nsmax.set(\"label\", \"hi\")\nfunction twice(x) return x * 2 end\nprint(\"k=\" .. k)"));
        QVERIFY(luaCell.value(QStringLiteral("symbols")).toArray().isEmpty());

        QJsonObject eval = callSync(tools, QStringLiteral("evaluate_cell"), QJsonObject{
            {QStringLiteral("notebook_id"), notebookId},
            {QStringLiteral("cell_id"), cellId},
            {QStringLiteral("timeout_ms"), 15000},
        });
        QVERIFY2(!eval.value(QStringLiteral("isError")).toBool(), qPrintable(QJsonDocument(eval).toJson()));
        QJsonObject evaluated = payloadOf(eval);
        QCOMPARE(evaluated.value(QStringLiteral("output")).toString(), QStringLiteral("k=7\n"));
        QCOMPARE(evaluated.value(QStringLiteral("has_value")).toBool(), true);
        QCOMPARE(evaluated.value(QStringLiteral("execution_count")).toInt(), 1);
        const QJsonArray cellSymbols = evaluated.value(QStringLiteral("symbols")).toArray();
        QCOMPARE(cellSymbols.size(), 3);
        auto symbolValue = [](const QJsonArray &symbols, const QString &name) -> QJsonObject {
            for (const QJsonValue &entry : symbols) {
                const QJsonObject obj = entry.toObject();
                if (obj.value(QStringLiteral("name")).toString() == name) {
                    return obj;
                }
            }
            return {};
        };
        QCOMPARE(symbolValue(cellSymbols, QStringLiteral("k")).value(QStringLiteral("value")).toString(),
                 QStringLiteral("7"));
        QCOMPARE(symbolValue(cellSymbols, QStringLiteral("label")).value(QStringLiteral("origin")).toString(),
                 QStringLiteral("lua"));
        QCOMPARE(symbolValue(cellSymbols, QStringLiteral("label")).value(QStringLiteral("is_function")).toBool(),
                 false);
        QCOMPARE(symbolValue(cellSymbols, QStringLiteral("k")).value(QStringLiteral("owner_cell_id")).toString(),
                 cellId);
        const QJsonObject twice = symbolValue(cellSymbols, QStringLiteral("twice"));
        QCOMPARE(twice.value(QStringLiteral("value")).toString(),
                 QStringLiteral("function(x) return x * 2 end"));
        QCOMPARE(twice.value(QStringLiteral("is_function")).toBool(), true);

        QJsonObject getCell = payloadOf(callSync(tools, QStringLiteral("get_cell"), QJsonObject{
            {QStringLiteral("notebook_id"), notebookId},
            {QStringLiteral("cell_id"), cellId},
        }));
        QCOMPARE(getCell.value(QStringLiteral("symbols")).toArray().size(), 3);

        QJsonObject notebook = payloadOf(callSync(tools, QStringLiteral("get_notebook"), QJsonObject{
            {QStringLiteral("notebook_id"), notebookId},
        }));
        QCOMPARE(notebook.value(QStringLiteral("lua_running")).toBool(), true);
        QCOMPARE(notebook.value(QStringLiteral("lua_busy")).toBool(), false);
        QCOMPARE(notebook.value(QStringLiteral("symbols")).toArray().size(), 3);

        QJsonObject symbols = payloadOf(callSync(tools, QStringLiteral("get_symbols"), QJsonObject{
            {QStringLiteral("notebook_id"), notebookId},
        }));
        const QJsonArray shared = symbols.value(QStringLiteral("shared_symbols")).toArray();
        QCOMPARE(shared.size(), 3);
        QCOMPARE(symbolValue(shared, QStringLiteral("k")).value(QStringLiteral("value")).toString(),
                 QStringLiteral("7"));
        QCOMPARE(symbolValue(shared, QStringLiteral("twice")).value(QStringLiteral("is_function")).toBool(),
                 true);

        QJsonObject session = payloadOf(callSync(tools, QStringLiteral("get_session_state"), QJsonObject{
            {QStringLiteral("notebook_id"), notebookId},
        }));
        QCOMPARE(session.value(QStringLiteral("lua_running")).toBool(), true);
        QCOMPARE(session.value(QStringLiteral("lua_busy")).toBool(), false);

        QJsonObject update = callSync(tools, QStringLiteral("update_cell"), QJsonObject{
            {QStringLiteral("notebook_id"), notebookId},
            {QStringLiteral("cell_id"), cellId},
            {QStringLiteral("input"), QStringLiteral("print(\"updated\")")},
        });
        QVERIFY(!update.value(QStringLiteral("isError")).toBool());
        QCOMPARE(payloadOf(update).value(QStringLiteral("input")).toString(),
                 QStringLiteral("print(\"updated\")"));

        QJsonObject evalAll = callSync(tools, QStringLiteral("evaluate_all"), QJsonObject{
            {QStringLiteral("notebook_id"), notebookId},
            {QStringLiteral("timeout_ms"), 15000},
        });
        QVERIFY2(!evalAll.value(QStringLiteral("isError")).toBool(), qPrintable(QJsonDocument(evalAll).toJson()));
        const QJsonArray allCells = payloadOf(evalAll).value(QStringLiteral("cells")).toArray();
        QCOMPARE(allCells.size(), 2);
        QJsonObject evaluatedLua;
        for (const QJsonValue &entry : allCells) {
            if (entry.toObject().value(QStringLiteral("cell_id")).toString() == cellId) {
                evaluatedLua = entry.toObject();
            }
        }
        QCOMPARE(evaluatedLua.value(QStringLiteral("output")).toString(),
                 QStringLiteral("updated\n"));
    }

    void testUpdateSettingsStrictValidation()
    {
        AppSettings settings;
        settings.setMcpAllowSettingsChanges(true);
        WorkspaceManager workspace(&settings);
        McpTools tools(&workspace, &settings);

        const int origPrecision = settings.numericPrecision();
        const bool origFloat = settings.preferFloatOutput();
        const QString origPlotStyle = settings.defaultPlotStyle();
        const QString origExportStyle = settings.defaultExportPlotStyle();
        const QString origOutputView = settings.defaultOutputView();
        const QString origInsertMode = settings.completionInsertMode();

        const QVector<QJsonObject> invalidCases = {
            {{QStringLiteral("numeric_precision"), QStringLiteral("16")}},
            {{QStringLiteral("numeric_precision"), true}},
            {{QStringLiteral("numeric_precision"), 12.5}},
            {{QStringLiteral("editor_font_size"), QStringLiteral("14")}},
            {{QStringLiteral("plot_width"), false}},
            {{QStringLiteral("plot_height"), 600.5}},
            {{QStringLiteral("completion_min_prefix_length"), QStringLiteral("2")}},
            {{QStringLiteral("prefer_float_output"), QStringLiteral("true")}},
            {{QStringLiteral("prefer_float_output"), 1}},
            {{QStringLiteral("sync_plot_theme_with_breeze"), 1}},
            {{QStringLiteral("plot_config_auto_update"), QStringLiteral("yes")}},
            {{QStringLiteral("format_maxima_symbols"), 0}},
            {{QStringLiteral("inline_completion_enabled"), QStringLiteral("false")}},
            {{QStringLiteral("parameter_hints_enabled"), 1}},
            {{QStringLiteral("use_pdflatex"), QStringLiteral("no")}},
            {{QStringLiteral("default_plot_style"), QStringLiteral("neon")}},
            {{QStringLiteral("default_plot_style"), 42}},
            {{QStringLiteral("default_export_plot_style"), QStringLiteral("invalid")}},
            {{QStringLiteral("default_export_plot_style"), true}},
            {{QStringLiteral("default_output_view"), 123}},
            {{QStringLiteral("default_output_view"), QStringLiteral("unknown")}},
            {{QStringLiteral("completion_insert_mode"), false}},
            {{QStringLiteral("completion_insert_mode"), QStringLiteral("bad")}},
            // Mixed valid + invalid must reject atomically without partial mutation.
            {{QStringLiteral("numeric_precision"), 40}, {QStringLiteral("default_plot_style"), QStringLiteral("bogus")}},
        };

        for (const QJsonObject &args : invalidCases) {
            const QJsonObject res = callSync(tools, QStringLiteral("update_settings"), args);
            QVERIFY2(res.value(QStringLiteral("isError")).toBool(),
                     qPrintable(QStringLiteral("Expected error for %1").arg(QString::fromUtf8(QJsonDocument(args).toJson(QJsonDocument::Compact)))));
            QCOMPARE(settings.numericPrecision(), origPrecision);
            QCOMPARE(settings.preferFloatOutput(), origFloat);
            QCOMPARE(settings.defaultPlotStyle(), origPlotStyle);
            QCOMPARE(settings.defaultExportPlotStyle(), origExportStyle);
            QCOMPARE(settings.defaultOutputView(), origOutputView);
            QCOMPARE(settings.completionInsertMode(), origInsertMode);
        }

        // Valid updates still succeed.
        const QJsonObject ok = callSync(tools, QStringLiteral("update_settings"), QJsonObject{
            {QStringLiteral("default_plot_style"), QStringLiteral("gnuplot")},
            {QStringLiteral("default_export_plot_style"), QStringLiteral("breeze_dark")},
            {QStringLiteral("numeric_precision"), 32},
            {QStringLiteral("prefer_float_output"), !origFloat},
        });
        QVERIFY(!ok.value(QStringLiteral("isError")).toBool());
        QCOMPARE(settings.defaultPlotStyle(), QStringLiteral("gnuplot"));
        QCOMPARE(settings.defaultExportPlotStyle(), QStringLiteral("breeze_dark"));
        QCOMPARE(settings.numericPrecision(), 32);
        QCOMPARE(settings.preferFloatOutput(), !origFloat);

        // Restore defaults for subsequent tests.
        settings.setNumericPrecision(origPrecision);
        settings.setPreferFloatOutput(origFloat);
        settings.setDefaultPlotStyle(origPlotStyle);
        settings.setDefaultExportPlotStyle(origExportStyle);
    }

    void testAsyncPlotAndLatexCrossPageAndPageDeletion()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        McpTools tools(&workspace, &settings);

        NotebookDocument *doc = workspace.createNotebook();
        QVERIFY(doc);
        const QString page1Id = doc->activePageId();
        const QString page2Id = doc->addPage(QStringLiteral("Page 2"), -1, false, true);
        const QString plotCellId = doc->addPlotCell(-1);
        const QString latexCellId = doc->addLatexCell(-1);

        // H-19: plotUpdated after switching away from page 2 still resolves plot cell on page 2.
        {
            QJsonObject result;
            bool done = false;
            tools.callTool(QStringLiteral("render_plot"), QJsonObject{
                {QStringLiteral("notebook_id"), doc->id()},
                {QStringLiteral("cell_id"), plotCellId},
                {QStringLiteral("timeout_ms"), 5000},
            }, [&](const QJsonObject &r) {
                result = r;
                done = true;
            });
            doc->setActivePageById(page1Id);
            Q_EMIT doc->plotUpdated(plotCellId);
            QTRY_VERIFY(done);
            QVERIFY2(!result.value(QStringLiteral("isError")).toBool(), qPrintable(QJsonDocument(result).toJson()));
            const QJsonObject payload = payloadOf(result);
            QCOMPARE(payload.value(QStringLiteral("cell_id")).toString(), plotCellId);
            QCOMPARE(payload.value(QStringLiteral("page_id")).toString(), page2Id);
        }

        // H-19: latexUpdated after switching away from page 2 still resolves LaTeX cell on page 2.
        {
            QJsonObject result;
            bool done = false;
            tools.callTool(QStringLiteral("evaluate_cell"), QJsonObject{
                {QStringLiteral("notebook_id"), doc->id()},
                {QStringLiteral("cell_id"), latexCellId},
                {QStringLiteral("timeout_ms"), 5000},
            }, [&](const QJsonObject &r) {
                result = r;
                done = true;
            });
            doc->setActivePageById(page1Id);
            Q_EMIT doc->latexUpdated(latexCellId, true);
            QTRY_VERIFY(done);
            QVERIFY2(!result.value(QStringLiteral("isError")).toBool(), qPrintable(QJsonDocument(result).toJson()));
            const QJsonObject payload = payloadOf(result);
            QCOMPARE(payload.value(QStringLiteral("cell_id")).toString(), latexCellId);
            QCOMPARE(payload.value(QStringLiteral("page_id")).toString(), page2Id);
        }

        // M-26: deleting the page while render_plot is pending returns an error immediately.
        {
            QJsonObject result;
            bool done = false;
            tools.callTool(QStringLiteral("render_plot"), QJsonObject{
                {QStringLiteral("notebook_id"), doc->id()},
                {QStringLiteral("cell_id"), plotCellId},
                {QStringLiteral("timeout_ms"), 5000},
            }, [&](const QJsonObject &r) {
                result = r;
                done = true;
            });
            QVERIFY(doc->removePageById(page2Id));
            QTRY_VERIFY(done);
            QVERIFY2(result.value(QStringLiteral("isError")).toBool(), qPrintable(QJsonDocument(result).toJson()));
        }
    }
};

QTEST_MAIN(TestMcpTools)
#include "tst_mcptools.moc"
