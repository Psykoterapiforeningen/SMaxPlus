#include "app/AppSettings.h"
#include "app/NotebookDocument.h"
#include "app/NotebookExporter.h"
#include "app/NotebookSerializer.h"
#include "app/WorkspaceManager.h"
#include "math/MathFormulaRenderer.h"

#include <KConfigGroup>
#include <KSharedConfig>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeData>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>
#include <cmath>

class TestNotebookIO : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testBackgroundExportUsesNotebookSnapshot()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        WorkspaceManager workspace(nullptr);
        auto *doc = workspace.createNotebook();
        doc->setTitle(QStringLiteral("Background snapshot"));
        const int row = doc->cellModel()->indexOfId(doc->addMarkdownCell());
        doc->cellModel()->updateInput(row, QStringLiteral("Original paragraph."));

        bool markdownFinished = false;
        bool pdfFinished = false;
        QString markdownError;
        QString pdfError;
        const QString markdownPath = directory.filePath(QStringLiteral("report.md"));
        const QString pdfPath = directory.filePath(QStringLiteral("report.pdf"));
        QVERIFY(workspace.exportNotebookAsync(doc, markdownPath, QStringLiteral("md"), [&](const QString &error) {
            markdownError = error;
            markdownFinished = true;
        }));
        QVERIFY(workspace.exportNotebookAsync(doc, pdfPath, QStringLiteral("pdf"), [&](const QString &error) {
            pdfError = error;
            pdfFinished = true;
        }));
        QVERIFY(!markdownFinished);
        QVERIFY(!pdfFinished);
        doc->cellModel()->updateInput(row, QStringLiteral("Later edit."));
        workspace.closeDocument(doc);

        QTRY_VERIFY(markdownFinished && pdfFinished);
        QVERIFY2(markdownError.isEmpty(), qPrintable(markdownError));
        QVERIFY2(pdfError.isEmpty(), qPrintable(pdfError));
        QFile markdown(markdownPath);
        QVERIFY(markdown.open(QIODevice::ReadOnly));
        const auto text = markdown.readAll();
        QVERIFY(text.contains("Original paragraph."));
        QVERIFY(!text.contains("Later edit."));
        QFile pdf(pdfPath);
        QVERIFY(pdf.open(QIODevice::ReadOnly));
        QCOMPARE(pdf.peek(4), QByteArray("%PDF"));
    }

    void testBackgroundPdfWithRenderedPlot()
    {
        const auto gnuplot = QStandardPaths::findExecutable(QStringLiteral("gnuplot"));
        if (gnuplot.isEmpty()) {
            QSKIP("gnuplot not installed");
        }
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QStandardPaths::setTestModeEnabled(true);
        AppSettings settings;
        settings.setGnuplotPath(gnuplot);
        WorkspaceManager workspace(&settings);
        auto *doc = workspace.createNotebook();
        doc->setTitle(QStringLiteral("Plot Report"));
        doc->addPlotCell();
        doc->addLatexCell();

        const QString path = directory.filePath(QStringLiteral("report.pdf"));
        QVERIFY(workspace.exportCurrentNotebook(QUrl::fromLocalFile(path), QStringLiteral("pdf")));
        QCOMPARE(workspace.notificationType(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(workspace.notificationType(), 1, 15000);
        QFile pdf(path);
        QVERIFY(pdf.open(QIODevice::ReadOnly));
        QCOMPARE(pdf.peek(4), QByteArray("%PDF"));
        QVERIFY(pdf.size() > 4096);
    }

    void testLatexTrustIsPerOpenNotebook()
    {
        QStandardPaths::setTestModeEnabled(true);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        NotebookDocument *source = workspace.createNotebook();
        QVERIFY(source->externalLatexAllowed());
        const int row = source->cellModel()->indexOfId(source->addLatexCell());
        source->cellModel()->updateInput(row, QStringLiteral("x^2"));

        const QString path = directory.filePath(QStringLiteral("notes.smax"));
        QString error;
        QVERIFY2(workspace.saveNotebook(source, path, &error), qPrintable(error));
        auto *opened = workspace.openNotebookFile(path, &error);
        QVERIFY2(opened, qPrintable(error));
        QVERIFY(!opened->externalLatexAllowed());
        QVERIFY(opened->cellModel()->cellAt(row)->latexFallback);

        opened->trustExternalLatex();
        QVERIFY(opened->externalLatexAllowed());
        auto *reopened = workspace.openNotebookFile(path, &error);
        QVERIFY2(reopened, qPrintable(error));
        QVERIFY(!reopened->externalLatexAllowed());
        QVERIFY(reopened->cellModel()->cellAt(row)->latexFallback);
    }

    void testStreamedSaveMatchesJson()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("stream.smax"));
        const QString title = QStringLiteral("Δ\n\"cells\": [");
        const QString preamble = QStringLiteral("\\newcommand{\\R}{\\mathbb{R}}");
        NotebookExportOptions options;
        options.pdfCellFrames = true;

        QVector<NotebookCell> cells;
        auto checkSave = [&] {
            QString error;
            QVERIFY2(NotebookSerializer::saveToFile(path, title, cells, &error, preamble, options), qPrintable(error));
            QFile file(path);
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(file.readAll(), NotebookSerializer::toJson(title, cells, preamble, options));
        };
        checkSave();
        auto math = CellModel::createDefaultCell(CellType::Math);
        math.input = QStringLiteral("x: 2;\nplot2d(x, [x,0,1]);");
        math.capturedPlotScript = QStringLiteral("plot '-'\n") + QStringLiteral("1 2\n").repeated(20000);
        cells.append(math);
        auto plot = CellModel::createDefaultCell(CellType::Plot);
        plot.boundMathCellId = math.id;
        plot.plotCustomFields = {QStringLiteral("title"), QStringLiteral("size")};
        cells.append(plot);
        for (const int size : {0, 1, 2, 49152, 49153, 98306}) {
            auto image = CellModel::createDefaultCell(CellType::Image);
            image.image.caption = QStringLiteral("æøå\n\"dataBase64\": null,");
            image.image.data = QByteArray(size, char(0xff));
            cells.append(image);
        }
        cells.append(CellModel::createDefaultCell(CellType::Markdown));
        checkSave();

        SerializedNotebook loaded;
        QVERIFY(NotebookSerializer::loadFromFile(path, &loaded));
        QCOMPARE(loaded.allCells().size(), cells.size());
        for (qsizetype i = 0; i < cells.size(); ++i) {
            QCOMPARE(loaded.allCells().at(i).image.data, cells.at(i).image.data);
        }
    }

    void testMultiPageJsonRoundTrip()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("pages.smax"));

        SerializedPage first;
        first.id = QStringLiteral("page-a");
        first.title = QStringLiteral("Introduction");
        NotebookCell intro = CellModel::createDefaultCell(CellType::Math);
        intro.input = QStringLiteral("x : 2");
        intro.outputLinear = QStringLiteral("2");
        first.cells.append(intro);
        auto introImage = CellModel::createDefaultCell(CellType::Image);
        introImage.image.data = QByteArray(49153, char(0x7f));
        introImage.image.mimeType = QStringLiteral("image/png");
        introImage.image.caption = QStringLiteral("æøå\n\"dataBase64\": null,");
        first.cells.append(introImage);

        SerializedPage second;
        second.id = QStringLiteral("page-b");
        second.title = QStringLiteral("Results");
        NotebookCell results = CellModel::createDefaultCell(CellType::Math);
        results.input = QStringLiteral("x^2");
        results.outputLatex = QStringLiteral("4");
        second.cells.append(results);
        auto emptyImage = CellModel::createDefaultCell(CellType::Image);
        emptyImage.image.data.clear();
        second.cells.append(emptyImage);

        SerializedNotebook notebook;
        notebook.title = QStringLiteral("Multi Page");
        notebook.latexPreamble = QStringLiteral("\\newcommand{\\R}{\\mathbb{R}}");
        notebook.exportOptions.pdfCellFrames = true;
        notebook.activePageId = second.id;
        notebook.pages = {first, second};

        const QByteArray json = NotebookSerializer::toJson(notebook);
        QVERIFY(json.contains("\"version\": 2"));
        QVERIFY(json.contains("\"activePageId\": \"page-b\""));
        QVERIFY(json.contains("\"pages\""));
        QVERIFY(json.contains("\"title\": \"Introduction\""));

        QString error;
        QVERIFY2(NotebookSerializer::saveToFile(path, notebook, &error), qPrintable(error));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), json);

        SerializedNotebook loaded;
        QVERIFY2(NotebookSerializer::loadFromFile(path, &loaded), qPrintable(error));
        QCOMPARE(loaded.pages.size(), 2);
        QCOMPARE(loaded.activePageId, QStringLiteral("page-b"));
        QCOMPARE(loaded.pages.at(0).id, QStringLiteral("page-a"));
        QCOMPARE(loaded.pages.at(0).title, QStringLiteral("Introduction"));
        QCOMPARE(loaded.pages.at(0).cells.size(), 2);
        QCOMPARE(loaded.pages.at(0).cells.at(0).input, QStringLiteral("x : 2"));
        QCOMPARE(loaded.pages.at(0).cells.at(1).image.data, introImage.image.data);
        QCOMPARE(loaded.pages.at(1).id, QStringLiteral("page-b"));
        QCOMPARE(loaded.pages.at(1).title, QStringLiteral("Results"));
        QCOMPARE(loaded.pages.at(1).cells.at(0).outputLatex, QStringLiteral("4"));
        QCOMPARE(loaded.allCells().size(), 4);

        // Empty cells arrays and empty page lists keep the streamed output byte-identical.
        SerializedNotebook empties;
        empties.title = QStringLiteral("Empty Pages");
        empties.pages = {{QStringLiteral("p1"), QStringLiteral("Page 1"), {}},
                         {QStringLiteral("p2"), QStringLiteral("Page 2"), {}}};
        const QByteArray emptyJson = NotebookSerializer::toJson(empties);
        QVERIFY(emptyJson.contains("\"cells\": []"));
        const QString emptyPath = directory.filePath(QStringLiteral("empty.smax"));
        QVERIFY(NotebookSerializer::saveToFile(emptyPath, empties, &error));
        QFile emptyFile(emptyPath);
        QVERIFY(emptyFile.open(QIODevice::ReadOnly));
        QCOMPARE(emptyFile.readAll(), emptyJson);
    }

    void testLegacyV1NotebookLoadsAsSinglePage()
    {
        const QByteArray legacy = QByteArrayLiteral(
            "{\n"
            "    \"format\": \"dk.insanitysmp.smaxplus.notebook\",\n"
            "    \"title\": \"Legacy\",\n"
            "    \"version\": 1,\n"
            "    \"cells\": [\n"
            "        {\"id\": \"c1\", \"type\": \"math\", \"input\": \"2+2\"}\n"
            "    ]\n"
            "}\n");
        SerializedNotebook loaded;
        QString error;
        QVERIFY2(NotebookSerializer::fromJson(legacy, &loaded, &error), qPrintable(error));
        QCOMPARE(loaded.title, QStringLiteral("Legacy"));
        QCOMPARE(loaded.pages.size(), 1);
        QCOMPARE(loaded.pages.at(0).title, QStringLiteral("Page 1"));
        QVERIFY(!loaded.pages.at(0).id.isEmpty());
        QCOMPARE(loaded.activePageId, loaded.pages.at(0).id);
        QCOMPARE(loaded.allCells().size(), 1);
        QCOMPARE(loaded.allCells().at(0).input, QStringLiteral("2+2"));

        // Missing both "pages" and "cells" is rejected.
        error.clear();
        QVERIFY(!NotebookSerializer::fromJson("{\"title\":\"Broken\"}", &loaded, &error));
        QVERIFY(!error.isEmpty());

        // A non-array "pages" value is rejected.
        error.clear();
        QVERIFY(!NotebookSerializer::fromJson("{\"pages\":\"nope\"}", &loaded, &error));
        QVERIFY(!error.isEmpty());

        // Empty "pages" still guarantees one page.
        QVERIFY2(NotebookSerializer::fromJson("{\"title\":\"Empty\",\"pages\":[]}", &loaded, &error), qPrintable(error));
        QCOMPARE(loaded.pages.size(), 1);
        QCOMPARE(loaded.pages.at(0).title, QStringLiteral("Page 1"));
        QCOMPARE(loaded.activePageId, loaded.pages.at(0).id);
    }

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
        NotebookExportOptions exportOpts;
        exportOpts.math2dAsLatex = false;
        exportOpts.pdfCellFrames = true;
        exportOpts.texNumberedHeadings = false;
        const QByteArray json = NotebookSerializer::toJson(QStringLiteral("Physics Lab"), cells, preamble, exportOpts);
        SerializedNotebook loaded;
        QString err;
        QVERIFY2(NotebookSerializer::fromJson(json, &loaded, &err), qPrintable(err));
        QCOMPARE(loaded.title, QStringLiteral("Physics Lab"));
        QCOMPARE(loaded.latexPreamble, preamble);
        QCOMPARE(loaded.exportOptions.math2dAsLatex, false);
        QCOMPARE(loaded.exportOptions.pdfCellFrames, true);
        QCOMPARE(loaded.exportOptions.texNumberedHeadings, false);
        QCOMPARE(loaded.allCells().size(), 4);
        QCOMPARE(loaded.pages.size(), 1);
        QCOMPARE(loaded.pages.at(0).title, QStringLiteral("Page 1"));
        QCOMPARE(loaded.allCells().at(0).collapsed, true);
        QCOMPARE(loaded.allCells().at(1).outputLinear, QStringLiteral("x^3/3"));
        QCOMPARE(loaded.allCells().at(2).plot.mode, QStringLiteral("parametric"));
        QCOMPARE(loaded.allCells().at(2).plot.title, QStringLiteral("Unit Circle"));
        QCOMPARE(loaded.allCells().at(2).plot.width, 960);
        QCOMPARE(loaded.allCells().at(2).plot.height, 540);
        QCOMPARE(loaded.allCells().at(2).plot.style, QStringLiteral("breeze_dark"));
        QCOMPARE(loaded.allCells().at(2).plot.exportStyle, QStringLiteral("gnuplot"));
        QCOMPARE(loaded.allCells().at(2).plotCollapsed, true);
        QCOMPARE(loaded.allCells().at(2).boundMathCellId, QStringLiteral("c2"));
        QCOMPARE(loaded.allCells().at(2).boundAutoUpdate, false);
        QCOMPARE(loaded.allCells().at(2).boundPlotScript, QStringLiteral("plot '-' notitle\n0 0\ne"));
        QCOMPARE(loaded.allCells().at(2).plotCustomFields, QStringList({QStringLiteral("title"), QStringLiteral("size")}));
        QCOMPARE(loaded.allCells().at(3).type, CellType::Latex);
        QCOMPARE(loaded.allCells().at(3).input, latex.input);

        const QString exportedTex = NotebookExporter::toLatex(QStringLiteral("Physics Lab"), cells, preamble, exportOpts);
        QVERIFY(exportedTex.contains(preamble));
        QVERIFY(exportedTex.contains(QStringLiteral("\\section*{Calculus Notes}")));
        QVERIFY(exportedTex.contains(QStringLiteral("\\[\n\\int_0^1 x^2\\,dx = \\frac{1}{3}\n\\]")));
        const QString exportedMd = NotebookExporter::toMarkdown(QStringLiteral("Physics Lab"), cells);
        QVERIFY(exportedMd.contains(QStringLiteral("$$\n\\int_0^1 x^2\\,dx = \\frac{1}{3}\n$$")));
    }

    void testLuaCellSerializationRoundTrip()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("lua.smax"));

        SerializedPage first;
        first.id = QStringLiteral("page-a");
        first.title = QStringLiteral("Scripts");
        NotebookCell lua = CellModel::createDefaultCell(CellType::Lua);
        lua.id = QStringLiteral("lua-1");
        lua.title = QStringLiteral("Shared setup");
        lua.input = QStringLiteral("radius = 2.5\nsmax.set(\"label\", \"circle\")");
        lua.executionCount = 3;
        lua.luaOutput = QStringLiteral("2.5\n");
        lua.luaHasValue = true;
        lua.collapsed = true;
        first.cells.append(lua);

        SerializedPage second;
        second.id = QStringLiteral("page-b");
        second.title = QStringLiteral("Errors");
        NotebookCell failing = CellModel::createDefaultCell(CellType::Lua);
        failing.id = QStringLiteral("lua-2");
        failing.input = QStringLiteral("error(\"boom\")");
        failing.executionCount = 1;
        failing.errorMessage = QStringLiteral("line 1: boom");
        second.cells.append(failing);

        SerializedNotebook notebook;
        notebook.title = QStringLiteral("Lua Notebook");
        notebook.activePageId = first.id;
        notebook.pages = {first, second};

        const QByteArray json = NotebookSerializer::toJson(notebook);
        QVERIFY(json.contains("\"type\": \"lua\""));
        QVERIFY(json.contains("\"luaOutput\": \"2.5\\n\""));
        QVERIFY(json.contains("\"luaHasValue\": true"));

        SerializedNotebook loaded;
        QString error;
        QVERIFY2(NotebookSerializer::fromJson(json, &loaded, &error), qPrintable(error));
        QCOMPARE(loaded.pages.size(), 2);
        const QVector<NotebookCell> cells = loaded.allCells();
        QCOMPARE(cells.size(), 2);
        QCOMPARE(cells.at(0).type, CellType::Lua);
        QCOMPARE(cells.at(0).id, QStringLiteral("lua-1"));
        QCOMPARE(cells.at(0).title, QStringLiteral("Shared setup"));
        QCOMPARE(cells.at(0).input, lua.input);
        QCOMPARE(cells.at(0).executionCount, 3);
        QCOMPARE(cells.at(0).luaOutput, QStringLiteral("2.5\n"));
        QCOMPARE(cells.at(0).luaHasValue, true);
        QCOMPARE(cells.at(0).collapsed, true);
        QCOMPARE(cells.at(1).type, CellType::Lua);
        QCOMPARE(cells.at(1).errorMessage, QStringLiteral("line 1: boom"));

        QVERIFY2(NotebookSerializer::saveToFile(path, notebook, &error), qPrintable(error));
        SerializedNotebook fromFile;
        QVERIFY2(NotebookSerializer::loadFromFile(path, &fromFile, &error), qPrintable(error));
        QCOMPARE(fromFile.allCells().size(), 2);
        QCOMPARE(fromFile.allCells().at(0).luaOutput, QStringLiteral("2.5\n"));

        // Older builds that do not know "lua" fall back to Math while preserving
        // the shared cell fields (id, title, input, executionCount, errorMessage, collapsed).
        QByteArray legacy = json;
        legacy.replace("\"type\": \"lua\"", "\"type\": \"future-lua\"");
        SerializedNotebook fallback;
        QVERIFY2(NotebookSerializer::fromJson(legacy, &fallback, &error), qPrintable(error));
        const QVector<NotebookCell> fallbackCells = fallback.allCells();
        QCOMPARE(fallbackCells.size(), 2);
        QCOMPARE(fallbackCells.at(0).type, CellType::Math);
        QCOMPARE(fallbackCells.at(0).id, QStringLiteral("lua-1"));
        QCOMPARE(fallbackCells.at(0).title, QStringLiteral("Shared setup"));
        QCOMPARE(fallbackCells.at(0).input, lua.input);
        QCOMPARE(fallbackCells.at(0).executionCount, 3);
        QCOMPARE(fallbackCells.at(0).collapsed, true);
        QCOMPARE(fallbackCells.at(1).errorMessage, QStringLiteral("line 1: boom"));
    }

    void testCellTitleSerializationRoundTrip()
    {
        QVector<NotebookCell> cells;
        const QStringList titles = {
            QStringLiteral("Math Title"),
            QStringLiteral("Plot Title"),
            QStringLiteral("Markdown Title"),
            QStringLiteral("LaTeX Title"),
            QStringLiteral("Lua Title"),
            QStringLiteral("Image Title"),
        };
        const QVector<CellType> types = {
            CellType::Math, CellType::Plot, CellType::Markdown, CellType::Latex, CellType::Lua, CellType::Image,
        };
        for (const CellType type : types) {
            auto cell = CellModel::createDefaultCell(type);
            cell.title = titles.at(cells.size());
            cells.append(cell);
        }

        QString err;
        const QByteArray json = NotebookSerializer::toJson(QStringLiteral("Titled"), cells);
        SerializedNotebook loaded;
        QVERIFY2(NotebookSerializer::fromJson(json, &loaded, &err), qPrintable(err));
        const QVector<NotebookCell> loadedCells = loaded.allCells();
        QCOMPARE(loadedCells.size(), cells.size());
        for (qsizetype i = 0; i < cells.size(); ++i) {
            QCOMPARE(loadedCells.at(i).title, titles.at(i));
        }

        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("titled.smax"));
        QVERIFY2(NotebookSerializer::saveToFile(path, QStringLiteral("Titled"), cells, &err), qPrintable(err));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), json);
        file.close();

        SerializedNotebook fromFile;
        QVERIFY2(NotebookSerializer::loadFromFile(path, &fromFile, &err), qPrintable(err));
        const QVector<NotebookCell> fileCells = fromFile.allCells();
        QCOMPARE(fileCells.size(), cells.size());
        for (qsizetype i = 0; i < cells.size(); ++i) {
            QCOMPARE(fileCells.at(i).title, titles.at(i));
        }

        // Recovery copies stream through the same serializer and keep titles.
        const QString recoveryPath = directory.filePath(QStringLiteral("titled.recovery.smax"));
        SerializedNotebook recovery;
        recovery.title = QStringLiteral("Titled");
        recovery.activePageId = QStringLiteral("page-1");
        recovery.pages.append(SerializedPage{QStringLiteral("page-1"), QStringLiteral("Page 1"), cells});
        QVERIFY2(NotebookSerializer::saveRecovery(recoveryPath, recovery, QStringLiteral("original.smax"), &err),
                 qPrintable(err));
        SerializedNotebook fromRecovery;
        QVERIFY2(NotebookSerializer::loadFromFile(recoveryPath, &fromRecovery, &err), qPrintable(err));
        const QVector<NotebookCell> recoveryCells = fromRecovery.allCells();
        QCOMPARE(recoveryCells.size(), cells.size());
        for (qsizetype i = 0; i < cells.size(); ++i) {
            QCOMPARE(recoveryCells.at(i).title, titles.at(i));
        }

        // Untitled cells omit the "title" key entirely.
        const QVector<NotebookCell> untitled = {CellModel::createDefaultCell(CellType::Math)};
        const QJsonDocument untitledDoc = QJsonDocument::fromJson(NotebookSerializer::toJson(QStringLiteral("Untitled"), untitled));
        const QJsonArray untitledPages = untitledDoc.object().value(QStringLiteral("pages")).toArray();
        QCOMPARE(untitledPages.size(), 1);
        const QJsonArray untitledCells = untitledPages.first().toObject().value(QStringLiteral("cells")).toArray();
        QCOMPARE(untitledCells.size(), 1);
        QVERIFY(!untitledCells.first().toObject().contains(QStringLiteral("title")));

        // Legacy notebooks without a "title" key load with an empty cell title.
        const QByteArray legacy = R"({
            "title": "Legacy",
            "cells": [
                {"id": "legacy-1", "type": "math", "input": "1+1"},
                {"id": "legacy-2", "type": "image", "image": {"embedded": true}}
            ]
        })";
        SerializedNotebook legacyLoaded;
        QVERIFY2(NotebookSerializer::fromJson(legacy, &legacyLoaded, &err), qPrintable(err));
        const QVector<NotebookCell> legacyCells = legacyLoaded.allCells();
        QCOMPARE(legacyCells.size(), 2);
        QVERIFY(legacyCells.at(0).title.isEmpty());
        QVERIFY(legacyCells.at(1).title.isEmpty());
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

    void testWorkspaceExportsCapturedPlotAsPng()
    {
        const QString gnuplot = QStandardPaths::findExecutable(QStringLiteral("gnuplot"));
        if (gnuplot.isEmpty()) {
            QSKIP("gnuplot binary not found in PATH");
        }
        QStandardPaths::setTestModeEnabled(true);
        AppSettings settings;
        settings.setGnuplotPath(gnuplot);
        WorkspaceManager workspace(&settings);
        NotebookDocument *doc = workspace.createNotebook();
        const int row = doc->cellModel()->indexOfId(doc->addMathCell());
        NotebookCell *mathCell = doc->cellModel()->mutableCellAt(row);
        QVERIFY(mathCell);
        mathCell->capturedPlotScript = QStringLiteral(
            "reset\n"
            "set term GNUTERM noenhanced\n"
            "plot '-' notitle with lines\n"
            "-1 -1\n"
            "0 0\n"
            "1 1\n"
            "e\n");

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString pngPath = dir.filePath(QStringLiteral("captured.png"));
        QVERIFY(workspace.exportCellPlotUrl(row, QUrl::fromLocalFile(pngPath), QStringLiteral("png")));
        QTRY_COMPARE_WITH_TIMEOUT(workspace.notificationType(), 1, 15000);

        QFile png(pngPath);
        QVERIFY(png.open(QIODevice::ReadOnly));
        QCOMPARE(png.peek(8), QByteArray::fromHex("89504e470d0a1a0a"));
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
        math.outputViewMode = QStringLiteral("math2d");
        cells.append(math);

        const QString md = NotebookExporter::toMarkdown(QStringLiteral("Export Test"), cells);
        QVERIFY(md.contains(QStringLiteral("# Export Test")));
        QVERIFY(!md.contains(QStringLiteral("```maxima")));
        QVERIFY(md.contains(QStringLiteral("$$\n\\cos x\n$$")));

        const QString tex = NotebookExporter::toLatex(QStringLiteral("Export Test"), cells);
        QVERIFY(tex.contains(QStringLiteral("\\documentclass")));
        QVERIFY(!tex.contains(QStringLiteral("\\usepackage{minted}")));
        QVERIFY(tex.contains(QStringLiteral("\\[\n\\cos x\n\\]")));
        QVERIFY(!tex.contains(QStringLiteral("diff(sin(x), x)")));

        const QString mac = NotebookExporter::toMaximaScript(QStringLiteral("Export Test"), cells);
        QVERIFY(mac.contains(QStringLiteral("diff(sin(x), x);")));
    }

    void testMultiPageExports()
    {
        ExportPage first;
        first.title = QStringLiteral("Introduction");
        NotebookCell math;
        math.id = QStringLiteral("m1");
        math.type = CellType::Math;
        math.input = QStringLiteral("diff(sin(x), x)");
        math.outputLatex = QStringLiteral("\\cos x");
        math.outputLinear = QStringLiteral("cos(x)");
        math.outputViewMode = QStringLiteral("math2d");
        first.cells.append(math);

        ExportPage second;
        second.title = QStringLiteral("Results");
        NotebookCell markdown;
        markdown.id = QStringLiteral("md1");
        markdown.type = CellType::Markdown;
        markdown.input = QStringLiteral("## Findings\n\nAll good.");
        second.cells.append(markdown);
        NotebookCell unevaluated;
        unevaluated.id = QStringLiteral("m2");
        unevaluated.type = CellType::Math;
        unevaluated.input = QStringLiteral("integrate(x, x)");
        second.cells.append(unevaluated);

        const QVector<ExportPage> pages{first, second};
        QCOMPARE(NotebookExporter::countUnevaluatedMathCells(pages), 1);

        const QString md = NotebookExporter::toMarkdown(QStringLiteral("Book"), pages);
        QVERIFY(md.contains(QStringLiteral("## Introduction")));
        QVERIFY(md.contains(QStringLiteral("## Results")));
        QVERIFY(md.contains(QStringLiteral("---\n\n## Results")));

        const QString tex = NotebookExporter::toLatex(QStringLiteral("Book"), pages);
        QVERIFY(tex.contains(QStringLiteral("\\section{Introduction}")));
        QVERIFY(tex.contains(QStringLiteral("\\clearpage")));
        QVERIFY(tex.contains(QStringLiteral("\\section{Results}")));
        QVERIFY(tex.indexOf(QStringLiteral("\\section{Introduction}")) < tex.indexOf(QStringLiteral("\\clearpage")));
        QVERIFY(tex.indexOf(QStringLiteral("\\clearpage")) < tex.indexOf(QStringLiteral("\\section{Results}")));

        const QString mac = NotebookExporter::toMaximaScript(QStringLiteral("Book"), pages);
        QVERIFY(mac.contains(QStringLiteral("/* ===== Page: Introduction ===== */")));
        QVERIFY(mac.contains(QStringLiteral("/* ===== Page: Results ===== */")));

        const QString html = NotebookExporter::buildPdfHtml(QStringLiteral("Book"), pages);
        QVERIFY(html.contains(QStringLiteral("page-heading")));
        QVERIFY(html.contains(QStringLiteral("page-break")));
        QVERIFY(html.contains(QStringLiteral("Introduction")));
        QVERIFY(html.contains(QStringLiteral("Results")));

        // A single page exports exactly as before: no page headings or breaks.
        const QVector<ExportPage> single{first};
        const QString mdSingle = NotebookExporter::toMarkdown(QStringLiteral("Book"), single);
        QVERIFY(!mdSingle.contains(QStringLiteral("## Introduction")));
        QVERIFY(!mdSingle.contains(QStringLiteral("\n---\n")));
        const QString texSingle = NotebookExporter::toLatex(QStringLiteral("Book"), single);
        QVERIFY(!texSingle.contains(QStringLiteral("\\clearpage")));
        QVERIFY(!texSingle.contains(QStringLiteral("\\section{Introduction}")));
        const QString macSingle = NotebookExporter::toMaximaScript(QStringLiteral("Book"), single);
        QVERIFY(!macSingle.contains(QStringLiteral("===== Page:")));
        const QString htmlSingle = NotebookExporter::buildPdfHtml(QStringLiteral("Book"), single);
        QVERIFY(!htmlSingle.contains(QStringLiteral("page-heading")));
        QVERIFY(!htmlSingle.contains(QStringLiteral("page-break")));

        // File exports write the page-aware content.
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QString error;
        const QString mdPath = directory.filePath(QStringLiteral("book.md"));
        const QString texPath = directory.filePath(QStringLiteral("book.tex"));
        const QString macPath = directory.filePath(QStringLiteral("book.mac"));
        const QString pdfPath = directory.filePath(QStringLiteral("book.pdf"));
        QVERIFY2(NotebookExporter::exportMarkdown(mdPath, QStringLiteral("Book"), pages, &error), qPrintable(error));
        QVERIFY2(NotebookExporter::exportLatex(texPath, QStringLiteral("Book"), pages, &error), qPrintable(error));
        QVERIFY2(NotebookExporter::exportMaximaScript(macPath, QStringLiteral("Book"), pages, &error), qPrintable(error));
        QVERIFY2(NotebookExporter::exportPdf(pdfPath, QStringLiteral("Book"), pages, &error), qPrintable(error));
        for (const QString &path : {mdPath, texPath, macPath, pdfPath}) {
            QVERIFY2(QFileInfo::exists(path), qPrintable(path));
            QVERIFY(QFileInfo(path).size() > 0);
        }
        QFile mdFile(mdPath);
        QVERIFY(mdFile.open(QIODevice::ReadOnly));
        QVERIFY(QString::fromUtf8(mdFile.readAll()).contains(QStringLiteral("## Results")));
    }

    void testMarkdownToLatexConversion()
    {
        const QString md = QStringLiteral(
            "# Main Section\n"
            "## Sub Section\n"
            "### Deep *Heading*\n\n"
            "Text with **bold**, *italic*, ***both***, `code_var`, and [Docs](https://example.org/a#b).\n"
            "Inline math $\\int_0^1 x^2\\,dx = 1/3$ stays untouched, while 50% and foo_bar escape.\n\n"
            "$$\n\\sum_{n=1}^{\\infty} \\frac{1}{n^2} = \\frac{\\pi^2}{6}\n$$\n\n"
            "- First item\n"
            "- Second **bold** item\n\n"
            "1. Step one\n"
            "2. Step two\n\n"
            "> A quoted derivation.\n\n"
            "```maxima\n"
            "integrate(x^2, x);\n"
            "```\n\n"
            "---\n");

        const QString numbered = NotebookExporter::markdownToLatex(md, true);
        QVERIFY(numbered.contains(QStringLiteral("\\section{Main Section}")));
        QVERIFY(numbered.contains(QStringLiteral("\\subsection{Sub Section}")));
        QVERIFY(numbered.contains(QStringLiteral("\\subsubsection{Deep \\textit{Heading}}")));
        QVERIFY(numbered.contains(QStringLiteral("\\textbf{bold}")));
        QVERIFY(numbered.contains(QStringLiteral("\\textit{italic}")));
        QVERIFY(numbered.contains(QStringLiteral("\\textbf{\\textit{both}}")));
        QVERIFY(numbered.contains(QStringLiteral("\\texttt{code\\_var}")));
        QVERIFY(numbered.contains(QStringLiteral("\\href{https://example.org/a\\#b}{Docs}")));
        QVERIFY(numbered.contains(QStringLiteral("$\\int_0^1 x^2\\,dx = 1/3$")));
        QVERIFY(numbered.contains(QStringLiteral("50\\%")));
        QVERIFY(numbered.contains(QStringLiteral("foo\\_bar")));
        QVERIFY(numbered.contains(QStringLiteral("\\[\n\\sum_{n=1}^{\\infty} \\frac{1}{n^2} = \\frac{\\pi^2}{6}\n\\]")));
        QVERIFY(numbered.contains(QStringLiteral("\\begin{itemize}\n\\item First item\n\\item Second \\textbf{bold} item\n\\end{itemize}")));
        QVERIFY(numbered.contains(QStringLiteral("\\begin{enumerate}\n\\item Step one\n\\item Step two\n\\end{enumerate}")));
        QVERIFY(numbered.contains(QStringLiteral("\\begin{quote}\nA quoted derivation.\n\\end{quote}")));
        QVERIFY(numbered.contains(QStringLiteral("\\begin{verbatim}\nintegrate(x^2, x);\n\\end{verbatim}")));
        QVERIFY(numbered.contains(QStringLiteral("\\noindent\\rule{\\linewidth}{0.4pt}")));

        const QString unnumbered = NotebookExporter::markdownToLatex(md, false);
        QVERIFY(unnumbered.contains(QStringLiteral("\\section*{Main Section}")));
        QVERIFY(unnumbered.contains(QStringLiteral("\\subsection*{Sub Section}")));
        QVERIFY(unnumbered.contains(QStringLiteral("\\subsubsection*{Deep \\textit{Heading}}")));
    }

    void testReportExportsByOutputViewMode()
    {
        QVector<NotebookCell> cells;

        NotebookCell cMath2d;
        cMath2d.id = QStringLiteral("c1");
        cMath2d.type = CellType::Math;
        cMath2d.input = QStringLiteral("integrate(x^2, x)");
        cMath2d.outputLatex = QStringLiteral("{{x^3}\\over{3}}");
        cMath2d.outputLinear = QStringLiteral("x^3/3");
        cMath2d.output2D = QStringLiteral(" 3\nx\n--\n3");
        cMath2d.outputViewMode = QStringLiteral("math2d");
        cells.append(cMath2d);

        NotebookCell cText2d;
        cText2d.id = QStringLiteral("c2");
        cText2d.type = CellType::Math;
        cText2d.input = QStringLiteral("diff(sin(x), x)");
        cText2d.outputLatex = QStringLiteral("\\cos x");
        cText2d.outputLinear = QStringLiteral("cos(x)");
        cText2d.output2D = QStringLiteral("  2\n x\n---\n 2");
        cText2d.outputViewMode = QStringLiteral("unicode2d");
        cells.append(cText2d);

        NotebookCell cLinear;
        cLinear.id = QStringLiteral("c3");
        cLinear.type = CellType::Math;
        cLinear.input = QStringLiteral("factor(x^2 - 1)");
        cLinear.outputLatex = QStringLiteral("\\left(x-1\\right)\\,\\left(x+1\\right)");
        cLinear.outputLinear = QStringLiteral("(x-1)*(x+1)");
        cLinear.outputViewMode = QStringLiteral("linear");
        cells.append(cLinear);

        NotebookCell cLatex;
        cLatex.id = QStringLiteral("c4");
        cLatex.type = CellType::Math;
        cLatex.input = QStringLiteral("sqrt(2)");
        cLatex.outputLatex = QStringLiteral("\\sqrt{2}");
        cLatex.outputLinear = QStringLiteral("sqrt(2)");
        cLatex.outputViewMode = QStringLiteral("latex");
        cells.append(cLatex);

        NotebookCell cMaxima;
        cMaxima.id = QStringLiteral("c5");
        cMaxima.type = CellType::Math;
        cMaxima.input = QStringLiteral("f(x) := x^2 + 1;");
        cMaxima.outputViewMode = QStringLiteral("maxima");
        cells.append(cMaxima);

        NotebookCell cUneval;
        cUneval.id = QStringLiteral("c6");
        cUneval.type = CellType::Math;
        cUneval.input = QStringLiteral("never_evaluated_secret_expr");
        cUneval.outputViewMode = QStringLiteral("math2d");
        cells.append(cUneval);

        NotebookCell cPlotArtifact;
        cPlotArtifact.id = QStringLiteral("c7");
        cPlotArtifact.type = CellType::Math;
        cPlotArtifact.input = QStringLiteral("plot2d([sin(x), cos(x)], [x, -%pi, %pi])");
        cPlotArtifact.outputLatex = QStringLiteral("\\left[ \\mbox{ \"/tmp/smaxplus-QuFbeB/maxima\\_plot.gp\" } \\right]");
        cPlotArtifact.outputLinear = QStringLiteral("[\"/tmp/smaxplus-QuFbeB/maxima_plot.gp\"]");
        cPlotArtifact.output2D = QStringLiteral("[ /tmp/smaxplus-QuFbeB/maxima_plot.gp ]");
        cPlotArtifact.capturedPlotScript = QStringLiteral("plot sin(x)\n");
        cPlotArtifact.outputViewMode = QStringLiteral("math2d");
        cells.append(cPlotArtifact);

        QVERIFY(NotebookExporter::isCapturedPlotArtifactOutput(cPlotArtifact));
        QVERIFY(!NotebookExporter::isCapturedPlotArtifactOutput(cMath2d));
        // Only cUneval (non-Maxima, non-empty input, no output) counts as unevaluated
        QCOMPARE(NotebookExporter::countUnevaluatedMathCells(cells), 1);

        // Verify native MathFormulaRenderer produces crisp high-DPI image
        QSizeF logicalSize;
        const QImage rendered = MathFormulaRenderer::renderToImage(cMath2d.outputLatex, 18.0, QColor(QStringLiteral("#232629")), 5.0, &logicalSize);
        QVERIFY(!rendered.isNull());
        QVERIFY(logicalSize.width() > 10.0);
        QVERIFY(rendered.width() >= qFloor(logicalSize.width() * 5.0));

        // Default export option has math2dAsLatex = true
        QVERIFY(NotebookExportOptions{}.math2dAsLatex);

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QString err;

        // 1. TeX export with default options (math2dAsLatex = true): 2D Math -> proper LaTeX, no PNGs created, plot artifact hidden
        const QString texDefaultPath = dir.filePath(QStringLiteral("report_default.tex"));
        QVERIFY2(NotebookExporter::exportLatex(texDefaultPath, QStringLiteral("Lab Report"), cells, &err), qPrintable(err));
        QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("report_default_assets"))));

        QFile texDefaultFile(texDefaultPath);
        QVERIFY(texDefaultFile.open(QIODevice::ReadOnly | QIODevice::Text));
        const QString texDefault = QString::fromUtf8(texDefaultFile.readAll());
        QVERIFY(texDefault.contains(QStringLiteral("\\[\n{{x^3}\\over{3}}\n\\]")));
        QVERIFY(!texDefault.contains(QStringLiteral("maxima_plot.gp")));
        QVERIFY(!texDefault.contains(QStringLiteral("maxima\\_plot.gp")));
        // Maxima inputs hidden for non-Maxima cells
        QVERIFY(!texDefault.contains(QStringLiteral("integrate(x^2, x)")));
        QVERIFY(!texDefault.contains(QStringLiteral("diff(sin(x), x)")));
        QVERIFY(!texDefault.contains(QStringLiteral("factor(x^2 - 1)")));
        QVERIFY(!texDefault.contains(QStringLiteral("never_evaluated_secret_expr")));
        // 2D Text -> preformatted 2D ASCII/Unicode plaintext (preserving leading alignment spaces)
        QVERIFY(texDefault.contains(QStringLiteral("\\begin{verbatim}\n  2\n x\n---\n 2\n\\end{verbatim}")));
        // Linear -> normal plaintext
        QVERIFY(texDefault.contains(QStringLiteral("(x-1)*(x+1)")));
        // LaTeX -> raw TeX code in verbatim
        QVERIFY(texDefault.contains(QStringLiteral("\\begin{verbatim}\n\\sqrt{2}\n\\end{verbatim}")));
        // Maxima -> plain Maxima code in verbatim (even when unevaluated)
        QVERIFY(texDefault.contains(QStringLiteral("\\begin{verbatim}\nf(x) := x^2 + 1;\n\\end{verbatim}")));

        // 2. TeX export with math2dAsLatex = false: 2D Math -> companion PNG graphic in report_assets/math_1.png
        NotebookExportOptions graphicMathOpts;
        graphicMathOpts.math2dAsLatex = false;
        const QString texPath = dir.filePath(QStringLiteral("report.tex"));
        QVERIFY2(NotebookExporter::exportLatex(texPath, QStringLiteral("Lab Report"), cells, &err, QString(), graphicMathOpts), qPrintable(err));

        QFile texFile(texPath);
        QVERIFY(texFile.open(QIODevice::ReadOnly | QIODevice::Text));
        const QString tex = QString::fromUtf8(texFile.readAll());
        QVERIFY(QFileInfo::exists(dir.filePath(QStringLiteral("report_assets/math_1.png"))));
        QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("report_assets/math_7.png"))));
        QVERIFY(tex.contains(QStringLiteral("report_assets/math_1.png")));
        QVERIFY(tex.contains(QStringLiteral("\\includegraphics[")));
        QVERIFY(!tex.contains(QStringLiteral("maxima_plot.gp")));

        // 3. PDF export HTML (clean document style vs notebook cell frames, suppressing maxima_plot.gp artifact)
        NotebookExportAssets pdfAssets;
        pdfAssets.mathGraphics.insert(0, {dir.filePath(QStringLiteral("report_assets/math_1.png")), logicalSize.width(), logicalSize.height()});
        pdfAssets.mathGraphics.insert(1, {dir.filePath(QStringLiteral("report_assets/math_1.png")), logicalSize.width(), logicalSize.height()});

        const QString cleanHtml = NotebookExporter::buildPdfHtml(QStringLiteral("Lab Report"), cells, NotebookExportOptions{}, pdfAssets);
        QVERIFY(!cleanHtml.contains(QStringLiteral("class='badge'")));
        QVERIFY(!cleanHtml.contains(QStringLiteral("class='cell'")));
        QVERIFY(!cleanHtml.contains(QStringLiteral("integrate(x^2, x)")));
        QVERIFY(!cleanHtml.contains(QStringLiteral("never_evaluated_secret_expr")));
        QVERIFY(!cleanHtml.contains(QStringLiteral("maxima_plot.gp")));
        QVERIFY(!cleanHtml.contains(QStringLiteral("maxima\\_plot.gp")));
        QVERIFY(cleanHtml.contains(QStringLiteral("<div class='math-graphic'>")));
        QVERIFY(cleanHtml.contains(QStringLiteral("<pre class='code-out'>  2\n x\n---\n 2</pre>")));
        QVERIFY(cleanHtml.contains(QStringLiteral("<p class='linear-out'>(x-1)*(x+1)</p>")));
        QVERIFY(cleanHtml.contains(QStringLiteral("<pre class='code-out'>\\sqrt{2}</pre>")));
        QVERIFY(cleanHtml.contains(QStringLiteral("<pre class='code-out'>f(x) := x^2 + 1;</pre>")));

        NotebookExportOptions framedOpts;
        framedOpts.pdfCellFrames = true;
        const QString framedHtml = NotebookExporter::buildPdfHtml(QStringLiteral("Lab Report"), cells, framedOpts, pdfAssets);
        QVERIFY(framedHtml.contains(QStringLiteral("class='badge'")));
        QVERIFY(framedHtml.contains(QStringLiteral("class='cell'")));

        // 4. Actual PDF file generation (with both vector SVG and high-DPI PNG images)
        const QString sampleSvgPath = dir.filePath(QStringLiteral("sample_plot.svg"));
        QFile svgFile(sampleSvgPath);
        QVERIFY(svgFile.open(QIODevice::WriteOnly));
        svgFile.write("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 200 100\" width=\"200\" height=\"100\"><line x1=\"0\" y1=\"50\" x2=\"200\" y2=\"50\" stroke=\"#1d6fa5\" stroke-width=\"2\"/></svg>");
        svgFile.close();
        pdfAssets.capturedPlotGraphics.insert(6, {sampleSvgPath, 0.0, 0.0});

        // 5. Markdown export follows the same per-cell output formats and hides maxima_plot.gp
        const QString mdPath = dir.filePath(QStringLiteral("report.md"));
        QVERIFY2(NotebookExporter::exportMarkdown(mdPath, QStringLiteral("Lab Report"), cells, &err), qPrintable(err));
        QFile mdFile(mdPath);
        QVERIFY(mdFile.open(QIODevice::ReadOnly | QIODevice::Text));
        const QString mdOut = QString::fromUtf8(mdFile.readAll());
        QVERIFY(mdOut.contains(QStringLiteral("$$\n{{x^3}\\over{3}}\n$$")));
        QVERIFY(mdOut.contains(QStringLiteral("```\n  2\n x\n---\n 2\n```")));
        QVERIFY(mdOut.contains(QStringLiteral("(x-1)*(x+1)")));
        QVERIFY(mdOut.contains(QStringLiteral("```latex\n\\sqrt{2}\n```")));
        QVERIFY(mdOut.contains(QStringLiteral("```maxima\nf(x) := x^2 + 1;\n```")));
        QVERIFY(!mdOut.contains(QStringLiteral("integrate(x^2, x)")));
        QVERIFY(!mdOut.contains(QStringLiteral("maxima_plot.gp")));
        QVERIFY(!mdOut.contains(QStringLiteral("never_evaluated_secret_expr")));

        const QString pdfPath = dir.filePath(QStringLiteral("report.pdf"));
        QVERIFY2(NotebookExporter::exportPdf(pdfPath, QStringLiteral("Lab Report"), cells, &err, NotebookExportOptions{}, &pdfAssets), qPrintable(err));
        QVERIFY(QFileInfo(pdfPath).size() > 500);
    }

    void testClosingOtherTabsKeepsActiveNotebookAndInspector()
    {
        QStandardPaths::setTestModeEnabled(true);
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        auto *left = workspace.createNotebook();
        auto *active = workspace.createNotebook();
        auto *right = workspace.createNotebook();
        workspace.setCurrentIndex(workspace.indexOfDocument(active));
        const QString cellId = active->cellModel()->cellAt(0)->id;
        workspace.setInspectorCellId(cellId);

        workspace.closeDocument(left);
        QCOMPARE(workspace.currentIndex(), 0);
        QCOMPARE(workspace.currentDocument(), active);
        QCOMPARE(workspace.inspectorCellId(), cellId);
        QCOMPARE(workspace.inspectorCellRow(), 0);

        workspace.closeDocument(right);
        QCOMPARE(workspace.currentDocument(), active);
        QCOMPARE(workspace.inspectorCellId(), cellId);

        auto *next = workspace.createNotebook();
        workspace.setCurrentIndex(workspace.indexOfDocument(active));
        workspace.setInspectorCellId(cellId);
        workspace.closeDocument(active);
        QCOMPARE(workspace.currentDocument(), next);
        QVERIFY(workspace.inspectorCellId().isEmpty());
    }

    void testReferenceRequestsAreConsumedOnce()
    {
        QStandardPaths::setTestModeEnabled(true);
        AppSettings settings;
        WorkspaceManager workspace(&settings);

        QVERIFY(!workspace.consumeReferenceRequest());
        workspace.openReference(QStringLiteral(" integrate "), true);
        QVERIFY(workspace.consumeReferenceRequest());
        QCOMPARE(workspace.referenceQuery(), QStringLiteral("integrate"));
        QVERIFY(workspace.referenceExact());
        QVERIFY(!workspace.consumeReferenceRequest());

        workspace.openReference(QStringLiteral("solve"), false);
        QVERIFY(workspace.consumeReferenceRequest());
        QCOMPARE(workspace.referenceQuery(), QStringLiteral("solve"));
        QVERIFY(!workspace.referenceExact());
    }

    void testExportUnevaluatedMathWarning()
    {
        QStandardPaths::setTestModeEnabled(true);
        AppSettings settings;
        WorkspaceManager ws(&settings);
        NotebookDocument *doc = ws.createNotebook();
        QVERIFY(doc != nullptr);

        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        // Blank math cell + unevaluated Maxima-mode cell -> no warning (type 1 = success)
        QVector<NotebookCell> noWarnCells;
        NotebookCell blank;
        blank.id = QStringLiteral("b1");
        blank.type = CellType::Math;
        blank.input = QStringLiteral("   ");
        noWarnCells.append(blank);

        NotebookCell maximaCode;
        maximaCode.id = QStringLiteral("m1");
        maximaCode.type = CellType::Math;
        maximaCode.input = QStringLiteral("f(x) := x^2;");
        maximaCode.outputViewMode = QStringLiteral("maxima");
        noWarnCells.append(maximaCode);

        NotebookCell evaluated;
        evaluated.id = QStringLiteral("e1");
        evaluated.type = CellType::Math;
        evaluated.input = QStringLiteral("1 + 1");
        evaluated.outputLinear = QStringLiteral("2");
        evaluated.outputLatex = QStringLiteral("2");
        noWarnCells.append(evaluated);

        QCOMPARE(NotebookExporter::countUnevaluatedMathCells(noWarnCells), 0);
        doc->cellModel()->setCells(noWarnCells);
        QVERIFY(ws.exportNotebook(doc, dir.filePath(QStringLiteral("clean.tex")), QStringLiteral("tex")));
        QCOMPARE(ws.notificationType(), 1);
        QVERIFY(ws.exportNotebook(doc, dir.filePath(QStringLiteral("clean.pdf")), QStringLiteral("pdf")));
        QCOMPARE(ws.notificationType(), 1);

        // Add 1 unevaluated Math cell -> warning banner (type 2) on both TeX and PDF
        NotebookCell uneval1;
        uneval1.id = QStringLiteral("u1");
        uneval1.type = CellType::Math;
        uneval1.input = QStringLiteral("integrate(sin(x), x)");
        uneval1.outputViewMode = QStringLiteral("math2d");
        doc->cellModel()->insertCell(uneval1);

        QCOMPARE(NotebookExporter::countUnevaluatedMathCells(doc->cellModel()->cells()), 1);
        QVERIFY(ws.exportNotebook(doc, dir.filePath(QStringLiteral("warn1.tex")), QStringLiteral("tex")));
        QCOMPARE(ws.notificationType(), 2);
        QVERIFY(ws.notificationText().contains(QStringLiteral("1 unevaluated")));

        // Add a 2nd unevaluated Math cell -> plural warning banner on PDF
        NotebookCell uneval2;
        uneval2.id = QStringLiteral("u2");
        uneval2.type = CellType::Math;
        uneval2.input = QStringLiteral("diff(cos(x), x)");
        uneval2.outputViewMode = QStringLiteral("linear");
        doc->cellModel()->insertCell(uneval2);

        QCOMPARE(NotebookExporter::countUnevaluatedMathCells(doc->cellModel()->cells()), 2);
        QVERIFY(ws.exportNotebook(doc, dir.filePath(QStringLiteral("warn2.pdf")), QStringLiteral("pdf")));
        QCOMPARE(ws.notificationType(), 2);
        QVERIFY(ws.notificationText().contains(QStringLiteral("2 unevaluated")));
        QVERIFY(ws.exportNotebook(doc, dir.filePath(QStringLiteral("warn2.md")), QStringLiteral("md")));
        QCOMPARE(ws.notificationType(), 2);
        QVERIFY(ws.notificationText().contains(QStringLiteral("2 unevaluated")));

        // Unevaluated Lua cells contribute their own warning.
        NotebookCell unevalLua;
        unevalLua.id = QStringLiteral("l1");
        unevalLua.type = CellType::Lua;
        unevalLua.input = QStringLiteral("a = 1");
        doc->cellModel()->insertCell(unevalLua);
        QCOMPARE(NotebookExporter::countUnevaluatedLuaCells(doc->cellModel()->cells()), 1);
        QVERIFY(ws.exportNotebook(doc, dir.filePath(QStringLiteral("warn3.md")), QStringLiteral("md")));
        QCOMPARE(ws.notificationType(), 2);
        QVERIFY(ws.notificationText().contains(QStringLiteral("2 unevaluated Math")));
        QVERIFY(ws.notificationText().contains(QStringLiteral("1 unevaluated Lua")));
    }

    void testDockPanelLayoutOperations()
    {
        QStandardPaths::setTestModeEnabled(true);
        AppSettings settings;
        settings.resetPanelLayout();

        QCOMPARE(settings.visibleLeftPanelViews(),
                 QStringList({QStringLiteral("palette"), QStringLiteral("outline"), QStringLiteral("pages")}));
        QCOMPARE(settings.visibleRightPanelViews(), QStringList({QStringLiteral("inspector"), QStringLiteral("symbols")}));
        QVERIFY(settings.isViewShown(QStringLiteral("palette")));
        QVERIFY(settings.isViewShown(QStringLiteral("pages")));
        QVERIFY(settings.isViewShown(QStringLiteral("inspector")));

        // Reorder tabs within the same left panel
        settings.moveViewToPanel(QStringLiteral("palette"), QStringLiteral("left"), 1);
        QCOMPARE(settings.visibleLeftPanelViews(),
                 QStringList({QStringLiteral("outline"), QStringLiteral("palette"), QStringLiteral("pages")}));
        QCOMPARE(settings.activeLeftView(), QStringLiteral("palette"));

        settings.moveViewToPanel(QStringLiteral("palette"), QStringLiteral("left"), 0);
        QCOMPARE(settings.visibleLeftPanelViews(),
                 QStringList({QStringLiteral("palette"), QStringLiteral("outline"), QStringLiteral("pages")}));

        // Reorder tabs within the right panel while "reference" is hidden
        settings.moveViewToPanel(QStringLiteral("inspector"), QStringLiteral("right"), 1);
        QCOMPARE(settings.visibleRightPanelViews(), QStringList({QStringLiteral("symbols"), QStringLiteral("inspector")}));
        settings.moveViewToPanel(QStringLiteral("inspector"), QStringLiteral("right"), 0);
        QCOMPARE(settings.visibleRightPanelViews(), QStringList({QStringLiteral("inspector"), QStringLiteral("symbols")}));

        // Move "inspector" tab from right panel to left panel at visible index 1 (between palette and outline)
        settings.moveViewToPanel(QStringLiteral("inspector"), QStringLiteral("left"), 1);
        QCOMPARE(settings.panelForView(QStringLiteral("inspector")), QStringLiteral("left"));
        QCOMPARE(settings.visibleLeftPanelViews(),
                 QStringList({QStringLiteral("palette"), QStringLiteral("inspector"), QStringLiteral("outline"), QStringLiteral("pages")}));
        QVERIFY(!settings.visibleRightPanelViews().contains(QStringLiteral("inspector")));
        QCOMPARE(settings.activeLeftView(), QStringLiteral("inspector"));

        // Reorder a multi-tab panel: move first to last and last to middle
        settings.moveViewToPanel(QStringLiteral("palette"), QStringLiteral("left"), 2);
        QCOMPARE(settings.visibleLeftPanelViews(),
                 QStringList({QStringLiteral("inspector"), QStringLiteral("outline"), QStringLiteral("palette"), QStringLiteral("pages")}));
        settings.moveViewToPanel(QStringLiteral("palette"), QStringLiteral("left"), 1);
        QCOMPARE(settings.visibleLeftPanelViews(),
                 QStringList({QStringLiteral("inspector"), QStringLiteral("palette"), QStringLiteral("outline"), QStringLiteral("pages")}));

        // Toggle "symbols" off -> right panel becomes empty and auto-hides
        settings.toggleView(QStringLiteral("symbols"));
        QVERIFY(!settings.isViewShown(QStringLiteral("symbols")));
        QVERIFY(!settings.rightPanelVisible());

        // Show and focus "symbols" -> re-opens right panel
        settings.showAndFocusView(QStringLiteral("symbols"));
        QVERIFY(settings.isViewShown(QStringLiteral("symbols")));
        QVERIFY(settings.rightPanelVisible());

        settings.resetPanelLayout();
        QCOMPARE(settings.panelForView(QStringLiteral("inspector")), QStringLiteral("right"));

        // Legacy "plot" dock view ID migrates cleanly to "inspector" on load
        {
            auto cfg = KSharedConfig::openConfig();
            KConfigGroup layout = cfg->group(QStringLiteral("PanelLayout"));
            layout.writeEntry(QStringLiteral("LeftPanelViews"),
                              QStringList{QStringLiteral("palette"), QStringLiteral("plot"), QStringLiteral("outline")});
            layout.writeEntry(QStringLiteral("RightPanelViews"),
                              QStringList{QStringLiteral("symbols"), QStringLiteral("reference")});
            layout.writeEntry(QStringLiteral("ActiveLeftView"), QStringLiteral("plot"));
            cfg->sync();

            AppSettings migrated;
            QCOMPARE(migrated.panelForView(QStringLiteral("inspector")), QStringLiteral("left"));
            QCOMPARE(migrated.visibleLeftPanelViews(),
                     QStringList({QStringLiteral("palette"), QStringLiteral("inspector"), QStringLiteral("outline"), QStringLiteral("pages")}));
            QCOMPARE(migrated.activeLeftView(), QStringLiteral("inspector"));
            migrated.resetPanelLayout();
        }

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

        settings.setDefaultOutputView(QStringLiteral("maxima"));
        QCOMPARE(settings.defaultOutputView(), QStringLiteral("maxima"));
        settings.setDefaultOutputView(QStringLiteral("invalid_view"));
        QCOMPARE(settings.defaultOutputView(), QStringLiteral("math2d"));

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

    void testReopenPanelWithOnlyHiddenViews()
    {
        QStandardPaths::setTestModeEnabled(true);
        AppSettings reset;
        reset.resetPanelLayout();
        const auto config = KSharedConfig::openConfig();
        KConfigGroup layout = config->group(QStringLiteral("PanelLayout"));
        layout.writeEntry(QStringLiteral("HiddenViews"), reset.leftPanelViews() + reset.rightPanelViews());
        config->sync();

        AppSettings settings;
        const auto resetLayout = qScopeGuard([&settings] { settings.resetPanelLayout(); });
        QSignalSpy changed(&settings, &AppSettings::panelViewsChanged);
        QVERIFY(settings.leftPanelVisible());
        QVERIFY(settings.rightPanelVisible());
        QVERIFY(settings.visibleLeftPanelViews().isEmpty());
        QVERIFY(settings.visibleRightPanelViews().isEmpty());
        settings.setLeftPanelVisible(true);
        settings.setRightPanelVisible(true);
        QCOMPARE(changed.size(), 2);

        AppSettings reloaded;
        QCOMPARE(reloaded.visibleLeftPanelViews(), settings.leftPanelViews());
        QCOMPARE(reloaded.visibleRightPanelViews(), settings.rightPanelViews());
    }

    void testDirectoryIsNotAnExecutable()
    {
        QStandardPaths::setTestModeEnabled(true);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        AppSettings settings;
        const QString original = settings.maximaPath();
        settings.setMaximaPath(directory.path());
        const QString resolved = settings.resolvedMaximaPath();
        settings.setMaximaPath(original);
        QVERIFY(resolved.isEmpty());
    }

    void testQuickControlsStyleFallback()
    {
        QStandardPaths::setTestModeEnabled(true);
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
        QTRY_VERIFY(cb->mimeData() && cb->mimeData()->hasFormat(QStringLiteral("image/svg+xml")));
        const QMimeData *mime = cb->mimeData();
        QVERIFY(mime->data(QStringLiteral("image/svg+xml")).contains("<svg"));
        QVERIFY(cb->text().contains(QStringLiteral("<svg")));
        const QByteArray svg = mime->data(QStringLiteral("image/svg+xml"));
        const int imageRow = doc->cellModel()->indexOfId(doc->addImageCell());
        QVERIFY(doc->pasteImageFromClipboard(imageRow));
        const auto &image = doc->cellModel()->cellAt(imageRow)->image;
        QCOMPARE(image.mimeType, QStringLiteral("image/svg+xml"));
        QCOMPARE(image.data, svg);
        QVERIFY(image.embedded);
        QVERIFY(image.filePath.isEmpty());

        QVERIFY(ws.copyCellPlot(0, QStringLiteral("png")));
        QTRY_VERIFY(!cb->image().isNull());
    }

    void testCopyCellOutput()
    {
        QStandardPaths::setTestModeEnabled(true);
        AppSettings settings;
        WorkspaceManager ws(&settings);
        NotebookDocument *doc = ws.createNotebook();
        QVERIFY(doc != nullptr);

        NotebookCell cell;
        cell.id = QStringLiteral("m1");
        cell.type = CellType::Math;
        cell.input = QStringLiteral("integrate(x^2, x)");
        cell.outputLatex = QStringLiteral("{{x^3}\\over{3}}");
        cell.outputLinear = QStringLiteral("x^3/3");
        cell.output2D = QStringLiteral("  3\n x\n---\n 3");
        cell.outputViewMode = QStringLiteral("math2d");
        doc->cellModel()->setCells({cell});

        const QClipboard *cb = QGuiApplication::clipboard();
        QVERIFY(cb != nullptr);

        // 2D Math -> copies tightly cropped rendered image (ink reaches past the center, not stuck in top-left 1/3)
        QVERIFY(ws.copyCellOutput(0));
        const QImage copiedImg = cb->image();
        QVERIFY(!copiedImg.isNull());
        bool hasInkRightHalf = false;
        for (int y = 0; y < copiedImg.height() && !hasInkRightHalf; ++y) {
            for (int x = copiedImg.width() / 2; x < copiedImg.width(); ++x) {
                if (qGray(copiedImg.pixel(x, y)) < 200) {
                    hasInkRightHalf = true;
                    break;
                }
            }
        }
        QVERIFY(hasInkRightHalf);

        // 2D Text -> copies 2D ASCII/Unicode text
        doc->cellModel()->updateOutputViewMode(0, QStringLiteral("unicode2d"));
        QVERIFY(ws.copyCellOutput(0));
        QCOMPARE(cb->text(), cell.output2D);

        // Linear -> copies linear text
        doc->cellModel()->updateOutputViewMode(0, QStringLiteral("linear"));
        QVERIFY(ws.copyCellOutput(0));
        QCOMPARE(cb->text(), cell.outputLinear);

        // LaTeX -> copies raw LaTeX
        doc->cellModel()->updateOutputViewMode(0, QStringLiteral("latex"));
        QVERIFY(ws.copyCellOutput(0));
        QCOMPARE(cb->text(), cell.outputLatex);

        // Maxima -> copies Maxima input code
        doc->cellModel()->updateOutputViewMode(0, QStringLiteral("maxima"));
        QVERIFY(ws.copyCellOutput(0));
        QCOMPARE(cb->text(), cell.input);

        // Lua -> copies plain-text Lua output
        NotebookCell lua;
        lua.id = QStringLiteral("l1");
        lua.type = CellType::Lua;
        lua.input = QStringLiteral("print(\"hello\")");
        lua.luaOutput = QStringLiteral("hello\n");
        lua.luaHasValue = true;
        doc->cellModel()->setCells({lua});
        QVERIFY(ws.copyCellOutput(0));
        QCOMPARE(cb->text(), QStringLiteral("hello\n"));

        // Lua with no output does nothing.
        doc->cellModel()->mutableCellAt(0)->luaOutput.clear();
        doc->cellModel()->mutableCellAt(0)->luaHasValue = false;
        QVERIFY(!ws.copyCellOutput(0));
    }

    void testLuaCellExports()
    {
        QVector<NotebookCell> cells;
        NotebookCell lua;
        lua.id = QStringLiteral("lua-1");
        lua.type = CellType::Lua;
        lua.input = QStringLiteral("a = 1\nprint(a)");
        lua.executionCount = 1;
        lua.luaOutput = QStringLiteral("1\n");
        lua.luaHasValue = true;
        cells.append(lua);

        NotebookCell unevaluated;
        unevaluated.id = QStringLiteral("lua-2");
        unevaluated.type = CellType::Lua;
        unevaluated.input = QStringLiteral("b = 2");
        cells.append(unevaluated);

        NotebookCell failing;
        failing.id = QStringLiteral("lua-3");
        failing.type = CellType::Lua;
        failing.input = QStringLiteral("error(\"boom\")");
        failing.errorMessage = QStringLiteral("line 1: boom");
        cells.append(failing);

        QCOMPARE(NotebookExporter::countUnevaluatedLuaCells(cells), 1);
        const QVector<ExportPage> pages{
            {QStringLiteral("One"), {lua}},
            {QStringLiteral("Two"), {unevaluated, failing}},
        };
        QCOMPARE(NotebookExporter::countUnevaluatedLuaCells(pages), 1);

        const QString markdown = NotebookExporter::toMarkdown(QStringLiteral("Lua"), cells);
        QVERIFY(markdown.contains(QStringLiteral("```lua\na = 1\nprint(a)\n```")));
        QVERIFY(markdown.contains(QStringLiteral("```text\n1\n```")));
        QVERIFY(markdown.contains(QStringLiteral("> **Error:** `line 1: boom`")));

        const QString latex = NotebookExporter::toLatex(QStringLiteral("Lua"), cells);
        QVERIFY(latex.contains(QStringLiteral("\\usepackage{minted}")));
        QVERIFY(latex.contains(QStringLiteral("\\begin{minted}{lua}\na = 1\nprint(a)\n\\end{minted}")));
        QVERIFY(!latex.contains(QStringLiteral("\\begin{verbatim}\na = 1\nprint(a)\n\\end{verbatim}")));
        QVERIFY(latex.contains(QStringLiteral("\\begin{verbatim}\n1\n\\end{verbatim}")));
        QVERIFY(latex.contains(QStringLiteral("\\textcolor{red}{\\texttt{line 1: boom}}")));

        // A user preamble that already loads minted with options is not duplicated.
        const QString configuredLatex = NotebookExporter::toLatex(
            QStringLiteral("Lua"), cells, QStringLiteral("\\usepackage[breaklines]{minted}"));
        QCOMPARE(configuredLatex.count(QStringLiteral("\\usepackage[breaklines]{minted}")), 1);
        QVERIFY(!configuredLatex.contains(QStringLiteral("\\usepackage{minted}")));

        // Minted code containing an end marker stays inside the highlighted block.
        NotebookCell endMarker;
        endMarker.id = QStringLiteral("lua-end-marker");
        endMarker.type = CellType::Lua;
        endMarker.input = QStringLiteral("-- \\end{minted}\nreturn 1");
        const QString escapedLatex = NotebookExporter::toLatex(
            QStringLiteral("Lua"), {endMarker});
        QCOMPARE(escapedLatex.count(QStringLiteral("\\end{minted}")), 1);
        QVERIFY(escapedLatex.contains(QStringLiteral("-- \\end {minted}")));

        // Markdown fenced Lua blocks also use minted.
        NotebookCell luaNote;
        luaNote.id = QStringLiteral("md-lua");
        luaNote.type = CellType::Markdown;
        luaNote.input = QStringLiteral("```lua\nlocal x = 1\nprint(x)\n```");
        const QString markdownLuaLatex = NotebookExporter::toLatex(
            QStringLiteral("Notes"), {luaNote});
        QVERIFY(markdownLuaLatex.contains(QStringLiteral("\\usepackage{minted}")));
        QVERIFY(markdownLuaLatex.contains(QStringLiteral("\\begin{minted}{lua}\nlocal x = 1\nprint(x)\n\\end{minted}")));

        // Fenced Lua blocks inside Markdown blockquotes also request minted.
        NotebookCell quotedLuaNote;
        quotedLuaNote.id = QStringLiteral("md-lua-quote");
        quotedLuaNote.type = CellType::Markdown;
        quotedLuaNote.input = QStringLiteral("> ```lua\n> local y = 2\n> print(y)\n> ```");
        const QString quotedLuaLatex = NotebookExporter::toLatex(
            QStringLiteral("Quoted Notes"), {quotedLuaNote});
        QVERIFY(quotedLuaLatex.contains(QStringLiteral("\\usepackage{minted}")));
        QVERIFY(quotedLuaLatex.contains(QStringLiteral("\\begin{minted}{lua}\nlocal y = 2\nprint(y)\n\\end{minted}")));

        // A commented-out package line in the preamble does not suppress minted.
        const QString commentedPreambleLatex = NotebookExporter::toLatex(
            QStringLiteral("Lua"), {lua}, QStringLiteral("% \\usepackage{minted}"));
        QVERIFY(commentedPreambleLatex.contains(QStringLiteral("\n\\usepackage{minted}\n")));

        const QString html = NotebookExporter::buildPdfHtml(
            QStringLiteral("Lua"), cells, NotebookExportOptions{});
        const int luaPreStart = html.indexOf(QStringLiteral("<pre class='code-out lua-out'>"));
        QVERIFY(luaPreStart >= 0);
        const int luaPreEnd = html.indexOf(QStringLiteral("</pre>"), luaPreStart);
        QVERIFY(luaPreEnd > luaPreStart);
        const QString luaPreHtml = html.mid(luaPreStart, luaPreEnd - luaPreStart);
        QVERIFY(luaPreHtml.contains(QStringLiteral("style=\"color:")));
        QString luaPlain = luaPreHtml;
        int tagStart = -1;
        while ((tagStart = luaPlain.indexOf(QLatin1Char('<'))) >= 0) {
            const int tagEnd = luaPlain.indexOf(QLatin1Char('>'), tagStart);
            QVERIFY(tagEnd > tagStart);
            luaPlain.remove(tagStart, tagEnd - tagStart + 1);
        }
        QCOMPARE(luaPlain, QStringLiteral("a = 1\nprint(a)"));
        QVERIFY(html.contains(QStringLiteral("<pre class='code-out lua-out'>1</pre>")));
        QVERIFY(html.contains(QStringLiteral("<div class='err'>line 1: boom</div>")));

        NotebookCell markupLua;
        markupLua.id = QStringLiteral("lua-markup");
        markupLua.type = CellType::Lua;
        markupLua.input = QStringLiteral("local s = \"<tag>&\"\nreturn s");
        const QString markupHtml = NotebookExporter::buildPdfHtml(
            QStringLiteral("Lua Markup"), {markupLua}, NotebookExportOptions{});
        QVERIFY(!markupHtml.contains(QStringLiteral("<tag>")));
        QVERIFY(markupHtml.contains(QStringLiteral("&lt;")));
        QVERIFY(markupHtml.contains(QStringLiteral("&gt;")));
        QVERIFY(markupHtml.contains(QStringLiteral("&amp;")));

        const QString maxima = NotebookExporter::toMaximaScript(QStringLiteral("Lua"), cells);
        QVERIFY(maxima.contains(QStringLiteral("3 Lua cells omitted")));
        QVERIFY(!maxima.contains(QStringLiteral("a = 1")));

        const QString singular = NotebookExporter::toMaximaScript(QStringLiteral("Lua"), {lua});
        QVERIFY(singular.contains(QStringLiteral("1 Lua cell omitted")));

        // Plain-text output keeps leading indentation on the first line.
        NotebookCell indented;
        indented.id = QStringLiteral("lua-indent");
        indented.type = CellType::Lua;
        indented.input = QStringLiteral("print(\"  indented\")");
        indented.executionCount = 1;
        indented.luaOutput = QStringLiteral("  indented\n    nested\n");
        indented.luaHasValue = true;
        const QVector<NotebookCell> indentedCells{indented};

        const QString indentedMarkdown = NotebookExporter::toMarkdown(
            QStringLiteral("Lua"), indentedCells);
        QVERIFY(indentedMarkdown.contains(QStringLiteral("```text\n  indented\n    nested\n```")));

        const QString indentedLatex = NotebookExporter::toLatex(
            QStringLiteral("Lua"), indentedCells);
        QVERIFY(indentedLatex.contains(QStringLiteral("\\begin{verbatim}\n  indented\n    nested\n\\end{verbatim}")));

        const QString indentedHtml = NotebookExporter::buildPdfHtml(
            QStringLiteral("Lua"), indentedCells, NotebookExportOptions{});
        QVERIFY(indentedHtml.contains(QStringLiteral("<pre class='code-out lua-out'>  indented\n    nested</pre>")));
    }

    void testImageCellSerializationAndExports()
    {
        QStandardPaths::setTestModeEnabled(true);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        // Create a real PNG and SVG file on disk
        const QString pngPath = dir.filePath(QStringLiteral("sample.png"));
        QImage pngImg(64, 48, QImage::Format_ARGB32);
        pngImg.fill(QColor(QStringLiteral("#3daee9")));
        QVERIFY(pngImg.save(pngPath, "PNG"));

        const QString svgPath = dir.filePath(QStringLiteral("diagram.svg"));
        const QByteArray svgBytes =
            "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"120\" height=\"80\" viewBox=\"0 0 120 80\">"
            "<rect width=\"120\" height=\"80\" fill=\"#3daee9\"/></svg>";
        {
            QFile sf(svgPath);
            QVERIFY(sf.open(QIODevice::WriteOnly));
            QCOMPARE(sf.write(svgBytes), svgBytes.size());
        }

        // Build a notebook with an embedded PNG cell and a linked SVG cell
        AppSettings settings;
        WorkspaceManager ws(&settings);
        NotebookDocument *doc = ws.createNotebook();
        doc->setTitle(QStringLiteral("Image Report"));
        const QString nbPath = dir.filePath(QStringLiteral("report.smax"));
        doc->setFilePath(nbPath);

        const QString img1Id = doc->addImageCell();
        const int row1 = doc->cellModel()->indexOfId(img1Id);
        QVERIFY(doc->setImageFromFile(row1, pngPath, true));
        doc->setImageCaption(row1, QStringLiteral("Blue Sample"));
        doc->setImageWidthPercent(row1, 60);
        doc->setImageAlignment(row1, QStringLiteral("left"));

        const QString img2Id = doc->addImageCell();
        const int row2 = doc->cellModel()->indexOfId(img2Id);
        QVERIFY(doc->setImageFromFile(row2, svgPath, false));
        doc->setImageCaption(row2, QStringLiteral("Vector Diagram"));
        doc->setImageWidthPercent(row2, 75);
        doc->setImageAlignment(row2, QStringLiteral("right"));

        const NotebookCell *c1 = doc->cellModel()->cellAt(row1);
        const NotebookCell *c2 = doc->cellModel()->cellAt(row2);
        QVERIFY(c1 && c2);
        QVERIFY(c1->image.embedded);
        QCOMPARE(c1->image.mimeType, QStringLiteral("image/png"));
        QVERIFY(!c1->image.data.isEmpty());
        QVERIFY(QFileInfo::exists(c1->imagePreviewPath));
        QCOMPARE(c1->imageNaturalWidth, 64);
        QCOMPARE(c1->imageNaturalHeight, 48);

        QVERIFY(!c2->image.embedded);
        QCOMPARE(c2->image.mimeType, QStringLiteral("image/svg+xml"));
        QCOMPARE(c2->image.filePath, QStringLiteral("diagram.svg")); // relative to report.smax
        QCOMPARE(c2->imageNaturalWidth, 120);
        QCOMPARE(c2->imageNaturalHeight, 80);

        // Save and reload .smax round-trip
        QString err;
        QVERIFY2(ws.saveNotebook(doc, nbPath, &err), qPrintable(err));

        NotebookDocument *reloaded = ws.openNotebookFile(nbPath, &err);
        QVERIFY2(reloaded != nullptr, qPrintable(err));
        const int r1 = reloaded->cellModel()->indexOfId(img1Id);
        const int r2 = reloaded->cellModel()->indexOfId(img2Id);
        QVERIFY(r1 >= 0 && r2 >= 0);
        const NotebookCell *rc1 = reloaded->cellModel()->cellAt(r1);
        const NotebookCell *rc2 = reloaded->cellModel()->cellAt(r2);
        QCOMPARE(rc1->type, CellType::Image);
        QVERIFY(rc1->image.embedded);
        QCOMPARE(rc1->image.data, c1->image.data);
        QCOMPARE(rc1->image.caption, QStringLiteral("Blue Sample"));
        QCOMPARE(rc1->image.widthPercent, 60);
        QCOMPARE(rc1->image.alignment, QStringLiteral("left"));
        QVERIFY(QFileInfo::exists(rc1->imagePreviewPath));

        QCOMPARE(rc2->type, CellType::Image);
        QVERIFY(!rc2->image.embedded);
        QCOMPARE(rc2->image.filePath, QStringLiteral("diagram.svg"));
        QCOMPARE(rc2->image.caption, QStringLiteral("Vector Diagram"));
        QCOMPARE(rc2->image.widthPercent, 75);
        QCOMPARE(rc2->image.alignment, QStringLiteral("right"));
        QVERIFY(rc2->imageError.isEmpty());
        QVERIFY(QFileInfo::exists(rc2->imagePreviewPath));

        // Linked -> Embedded -> Linked conversion
        QVERIFY(reloaded->convertImageToEmbedded(r2));
        QVERIFY(reloaded->cellModel()->cellAt(r2)->image.embedded);
        QCOMPARE(reloaded->cellModel()->cellAt(r2)->image.data, svgBytes);
        const QString exportedSvg = dir.filePath(QStringLiteral("linked_copy.svg"));
        QVERIFY(reloaded->convertImageToLinked(r2, exportedSvg));
        QVERIFY(!reloaded->cellModel()->cellAt(r2)->image.embedded);
        QCOMPARE(reloaded->cellModel()->cellAt(r2)->image.filePath, QStringLiteral("linked_copy.svg"));
        QVERIFY(QFileInfo::exists(exportedSvg));

        // Rebase relative linked path on Save As to a subdirectory
        QDir(dir.path()).mkpath(QStringLiteral("sub"));
        const QString subNbPath = dir.filePath(QStringLiteral("sub/moved.smax"));
        reloaded->setFilePath(subNbPath);
        QCOMPARE(reloaded->cellModel()->cellAt(r2)->image.filePath, QStringLiteral("../linked_copy.svg"));

        // Missing linked file sets imageError cleanly
        QVERIFY(QFile::remove(exportedSvg));
        reloaded->refreshImageCell(r2);
        QVERIFY(!reloaded->cellModel()->cellAt(r2)->imageError.isEmpty());
        QVERIFY(reloaded->cellModel()->cellAt(r2)->imagePreviewPath.isEmpty());

        // Exports: Markdown, LaTeX, Maxima, PDF (using original doc with both valid images)
        const QString mdPath = dir.filePath(QStringLiteral("out.md"));
        QVERIFY2(NotebookExporter::exportMarkdown(mdPath, doc->title(), doc->cellModel()->cells(), &err), qPrintable(err));
        {
            QFile f(mdPath);
            QVERIFY(f.open(QIODevice::ReadOnly));
            const QString mdText = QString::fromUtf8(f.readAll());
            QVERIFY(mdText.contains(QStringLiteral("![Blue Sample](out_assets/image_2.png)")));
            QVERIFY(mdText.contains(QStringLiteral("![Vector Diagram](out_assets/image_3.svg)")));
            QVERIFY(QFileInfo::exists(dir.filePath(QStringLiteral("out_assets/image_2.png"))));
            QVERIFY(QFileInfo::exists(dir.filePath(QStringLiteral("out_assets/image_3.svg"))));
        }

        const QString texPath = dir.filePath(QStringLiteral("out.tex"));
        QVERIFY2(NotebookExporter::exportLatex(texPath, doc->title(), doc->cellModel()->cells(), &err), qPrintable(err));
        {
            QFile f(texPath);
            QVERIFY(f.open(QIODevice::ReadOnly));
            const QString texText = QString::fromUtf8(f.readAll());
            QVERIFY(texText.contains(QStringLiteral("\\begin{figure}[htbp]")));
            QVERIFY(texText.contains(QStringLiteral("\\raggedright")));
            QVERIFY(texText.contains(QStringLiteral("\\includegraphics[width=0.60\\linewidth]{out_assets/image_2.png}")));
            QVERIFY(texText.contains(QStringLiteral("\\caption{Blue Sample}")));
            // SVG must be converted to PNG for pdflatex compatibility
            QVERIFY(texText.contains(QStringLiteral("\\raggedleft")));
            QVERIFY(texText.contains(QStringLiteral("\\includegraphics[width=0.75\\linewidth]{out_assets/image_3.png}")));
            QVERIFY(texText.contains(QStringLiteral("\\caption{Vector Diagram}")));
            QVERIFY(QFileInfo::exists(dir.filePath(QStringLiteral("out_assets/image_3.png"))));
        }

        const QString macText = NotebookExporter::toMaximaScript(doc->title(), doc->cellModel()->cells());
        QVERIFY(macText.contains(QStringLiteral("/* Image: Blue Sample */")));
        QVERIFY(macText.contains(QStringLiteral("/* Image: Vector Diagram */")));

        const QString pdfPath = dir.filePath(QStringLiteral("out.pdf"));
        QVERIFY2(NotebookExporter::exportPdf(pdfPath, doc->title(), doc->cellModel()->cells(), &err), qPrintable(err));
        QVERIFY(QFileInfo(pdfPath).size() > 500);
    }

    void testExportPathsAndEscaping()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        // 1. PDF image tags: paths with spaces, '#', '?', '&', and '%' must use QUrl::fromLocalFile
        //    and single-pass .arg() so %20/%23/%3F are not corrupted by width/height substitution.
        const QString trickySubDir = dir.filePath(QStringLiteral("my dir #1"));
        QVERIFY(QDir().mkpath(trickySubDir));
#ifdef Q_OS_WIN
        const QString trickyPng = QDir(trickySubDir).filePath(QStringLiteral("plot & 50% test.png"));
#else
        const QString trickyPng = QDir(trickySubDir).filePath(QStringLiteral("plot?v=2&x=50% test.png"));
#endif
        {
            QImage img(120, 80, QImage::Format_ARGB32);
            img.fill(Qt::red);
            QVERIFY(img.save(trickyPng, "PNG"));
        }

        QVector<NotebookCell> pdfCells;
        NotebookCell mathCell;
        mathCell.id = QStringLiteral("m1");
        mathCell.type = CellType::Math;
        mathCell.input = QStringLiteral("x^2");
        mathCell.outputLatex = QStringLiteral("x^2");
        mathCell.outputLinear = QStringLiteral("x^2");
        mathCell.outputViewMode = QStringLiteral("math2d");
        pdfCells.append(mathCell);

        NotebookExportAssets pdfAssets;
        pdfAssets.mathGraphics.insert(0, {trickyPng, 120.0, 80.0});

        const QString pdfHtml = NotebookExporter::buildPdfHtml(
            QStringLiteral("Path Test"), pdfCells, NotebookExportOptions{}, pdfAssets);
        const QString expectedUrl = QUrl::fromLocalFile(trickyPng).toString(QUrl::FullyEncoded).toHtmlEscaped();
        QVERIFY2(pdfHtml.contains(QStringLiteral("<img src=\"%1\" width=\"120\" height=\"80\"/>").arg(expectedUrl)),
                 qPrintable(pdfHtml));
        // Specifically verify %20 was not corrupted into "1200" or "800"
        QVERIFY(pdfHtml.contains(QStringLiteral("%20")));
        QVERIFY(pdfHtml.contains(QStringLiteral("%23")));
#ifndef Q_OS_WIN
        QVERIFY(pdfHtml.contains(QStringLiteral("%3F")));
#endif
        QVERIFY(pdfHtml.contains(QStringLiteral("%25")));

        QString err;
        const QString pdfPath = dir.filePath(QStringLiteral("Welcome to SMaxPlus #1.pdf"));
        QVERIFY2(NotebookExporter::exportPdf(pdfPath, QStringLiteral("Path Test"), pdfCells, &err, NotebookExportOptions{}, &pdfAssets),
                 qPrintable(err));
        QVERIFY(QFileInfo(pdfPath).size() > 500);

        // 2. Markdown export: destinations with spaces or parentheses must be wrapped in <...>
        QVector<NotebookCell> mdCells;
        NotebookCell mdMath;
        mdMath.id = QStringLiteral("mdm1");
        mdMath.type = CellType::Math;
        mdMath.input = QStringLiteral("x^2");
        mdMath.outputLatex = QStringLiteral("x^2");
        mdMath.outputLinear = QStringLiteral("x^2");
        mdMath.outputViewMode = QStringLiteral("math2d");
        mdMath.capturedPlotScript = QStringLiteral("plot sin(x)\n");
        mdCells.append(mdMath);

        NotebookCell mdPlot;
        mdPlot.id = QStringLiteral("mdp1");
        mdPlot.type = CellType::Plot;
        mdPlot.plot.title = QStringLiteral("Wave [1]");
        mdCells.append(mdPlot);

        NotebookCell mdImg;
        mdImg.id = QStringLiteral("mdi1");
        mdImg.type = CellType::Image;
        mdImg.image.embedded = true;
        mdImg.image.mimeType = QStringLiteral("image/png");
        mdImg.image.caption = QStringLiteral("Sample");
        {
            QFile pngFile(trickyPng);
            QVERIFY(pngFile.open(QIODevice::ReadOnly));
            mdImg.image.data = pngFile.readAll();
        }
        mdCells.append(mdImg);

        NotebookExportAssets mdAssets;
        mdAssets.mathGraphics.insert(0, {QStringLiteral("Welcome to SMaxPlus_assets/math_1.png"), 0.0, 0.0});
        mdAssets.capturedPlotGraphics.insert(0, {QStringLiteral("Welcome to SMaxPlus_assets/captured_plot_1.png"), 0.0, 0.0});
        mdAssets.plotGraphics.insert(1, {QStringLiteral("Welcome to SMaxPlus_assets/plot_2.png"), 0.0, 0.0});
        mdAssets.imageGraphics.insert(2, {QStringLiteral("lab (1)_assets/image_3.png"), 0.0, 0.0});

        NotebookExportOptions graphicOpts;
        graphicOpts.math2dAsLatex = false;
        const QString mdOut = NotebookExporter::toMarkdown(QStringLiteral("Welcome"), mdCells, graphicOpts, mdAssets);
        QVERIFY(mdOut.contains(QStringLiteral("![Math Result](<Welcome to SMaxPlus_assets/math_1.png>)")));
        QVERIFY(mdOut.contains(QStringLiteral("![Plot](<Welcome to SMaxPlus_assets/captured_plot_1.png>)")));
        QVERIFY(mdOut.contains(QStringLiteral("![Wave \\[1\\]](<Welcome to SMaxPlus_assets/plot_2.png>)")));
        QVERIFY(mdOut.contains(QStringLiteral("![Sample](<lab (1)_assets/image_3.png>)")));

        const QString spacedMdPath = dir.filePath(QStringLiteral("Welcome to SMaxPlus.md"));
        QVERIFY2(NotebookExporter::exportMarkdown(spacedMdPath, QStringLiteral("Welcome"), mdCells, &err, graphicOpts), qPrintable(err));
        {
            QFile f(spacedMdPath);
            QVERIFY(f.open(QIODevice::ReadOnly | QIODevice::Text));
            const QString text = QString::fromUtf8(f.readAll());
            QVERIFY(text.contains(QStringLiteral("![Math Result](<Welcome to SMaxPlus_assets/math_1.png>)")));
            QVERIFY(text.contains(QStringLiteral("![Sample](<Welcome to SMaxPlus_assets/image_3.png>)")));
        }

        // 3. LaTeX export: asset directory name is sanitized for TeX-special characters
        QCOMPARE(NotebookExporter::latexAssetDirName(QStringLiteral("/tmp/report.tex")),
                 QStringLiteral("report_assets"));
        QCOMPARE(NotebookExporter::latexAssetDirName(QStringLiteral("/tmp/50% Lab #1 & {Notes} ~v2.tex")),
                 QStringLiteral("50_Lab_1_Notes_v2_assets"));
        QCOMPARE(NotebookExporter::latexAssetDirName(QStringLiteral("/tmp/%%%###.tex")),
                 QStringLiteral("notebook_assets"));

        const QString specialTexPath = dir.filePath(QStringLiteral("50% Lab #1 & {Notes} ~v2.tex"));
        QVERIFY2(NotebookExporter::exportLatex(specialTexPath, QStringLiteral("Special"), mdCells, &err, QString(), graphicOpts), qPrintable(err));
        QVERIFY(QFileInfo::exists(dir.filePath(QStringLiteral("50_Lab_1_Notes_v2_assets/math_1.png"))));
        QVERIFY(QFileInfo::exists(dir.filePath(QStringLiteral("50_Lab_1_Notes_v2_assets/image_3.png"))));
        {
            QFile f(specialTexPath);
            QVERIFY(f.open(QIODevice::ReadOnly | QIODevice::Text));
            const QString tex = QString::fromUtf8(f.readAll());
            QVERIFY(tex.contains(QStringLiteral("50_Lab_1_Notes_v2_assets/math_1.png")));
            QVERIFY(tex.contains(QStringLiteral("50_Lab_1_Notes_v2_assets/image_3.png")));
            QVERIFY(!tex.contains(QStringLiteral("50% Lab #1")));
        }

        // 3b. markdownToLatex: single-line $$...$$ followed by text must not swallow the rest of the cell
        const QString inlineDisplayMd = QStringLiteral(
            "$$x^2 + 1$$ is a polynomial.\n\n"
            "Following paragraph stays intact.\n\n"
            "$$a$$ and $$b$$ on one line.\n\n"
            "$$E = mc^2$$\n");
        const QString inlineDisplayTex = NotebookExporter::markdownToLatex(inlineDisplayMd, true);
        QVERIFY2(inlineDisplayTex.contains(QStringLiteral("\\[x^2 + 1\\] is a polynomial.")), qPrintable(inlineDisplayTex));
        QVERIFY2(inlineDisplayTex.contains(QStringLiteral("Following paragraph stays intact.")), qPrintable(inlineDisplayTex));
        QVERIFY2(inlineDisplayTex.contains(QStringLiteral("\\[a\\] and \\[b\\] on one line.")), qPrintable(inlineDisplayTex));
        QVERIFY2(inlineDisplayTex.contains(QStringLiteral("\\[\nE = mc^2\n\\]")), qPrintable(inlineDisplayTex));

        // 4. Maxima script export: plot3d uses yMin/yMax, and */ in title/expressions is escaped
        QVector<NotebookCell> macCells;
        NotebookCell plot3dCell;
        plot3dCell.id = QStringLiteral("p3d");
        plot3dCell.type = CellType::Plot;
        plot3dCell.plot.mode = QStringLiteral("plot3d");
        plot3dCell.plot.expressions = QStringLiteral("sin(x)*cos(y)");
        plot3dCell.plot.xMin = -3.0;
        plot3dCell.plot.xMax = 3.0;
        plot3dCell.plot.yMin = -5.0;
        plot3dCell.plot.yMax = 7.0;
        macCells.append(plot3dCell);

        const QString macOut = NotebookExporter::toMaximaScript(QStringLiteral("Lab */ /* Test"), macCells);
        QVERIFY2(macOut.contains(QStringLiteral("/* SMaxPlus Maxima Export: Lab * / / * Test */")), qPrintable(macOut));
        QVERIFY2(macOut.contains(QStringLiteral("plot3d(sin(x)*cos(y), [x, -3, 3], [y, -5, 7]);")), qPrintable(macOut));
    }

    void testCustomTitlePreservationAndDirty()
    {
        QStandardPaths::setTestModeEnabled(true);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        // Placeholder title detection
        QVERIFY(NotebookDocument::isPlaceholderTitle(QString()));
        QVERIFY(NotebookDocument::isPlaceholderTitle(QStringLiteral("   ")));
        QVERIFY(NotebookDocument::isPlaceholderTitle(QStringLiteral("Untitled Notebook")));
        QVERIFY(NotebookDocument::isPlaceholderTitle(QStringLiteral("Notebook 1")));
        QVERIFY(NotebookDocument::isPlaceholderTitle(QStringLiteral("Notebook 42")));
        QVERIFY(!NotebookDocument::isPlaceholderTitle(QStringLiteral("Physics Lab")));
        QVERIFY(!NotebookDocument::isPlaceholderTitle(QStringLiteral("Notebook")));
        QVERIFY(!NotebookDocument::isPlaceholderTitle(QStringLiteral("Notebook A")));
        QVERIFY(!NotebookDocument::isPlaceholderTitle(QStringLiteral("Notebook 1b")));
        QVERIFY(!NotebookDocument::isPlaceholderTitle(QStringLiteral("Welcome to SMaxPlus")));

        AppSettings settings;
        WorkspaceManager ws(&settings);

        // 1. Placeholder title derives from filename on Save As
        NotebookDocument *placeholderDoc = ws.createNotebook();
        QVERIFY(NotebookDocument::isPlaceholderTitle(placeholderDoc->title()));
        QVERIFY(!placeholderDoc->isDirty());

        const QString calcPath = dir.filePath(QStringLiteral("calculus.smax"));
        QString err;
        QVERIFY2(ws.saveNotebook(placeholderDoc, calcPath, &err), qPrintable(err));
        QCOMPARE(placeholderDoc->title(), QStringLiteral("calculus"));
        QCOMPARE(placeholderDoc->filePath(), calcPath);
        QVERIFY(!placeholderDoc->isDirty());

        // 2. Editing title marks notebook dirty
        placeholderDoc->setTitle(QStringLiteral("Physics Lab"));
        QCOMPARE(placeholderDoc->title(), QStringLiteral("Physics Lab"));
        QVERIFY(placeholderDoc->isDirty());

        // 3. Save As preserves custom title (does not overwrite with filename stem)
        const QString reportPath = dir.filePath(QStringLiteral("report.smax"));
        QVERIFY2(ws.saveNotebook(placeholderDoc, reportPath, &err), qPrintable(err));
        QCOMPARE(placeholderDoc->title(), QStringLiteral("Physics Lab"));
        QCOMPARE(placeholderDoc->filePath(), reportPath);
        QVERIFY(!placeholderDoc->isDirty());

        // 4. Open preserves custom title and stays clean
        NotebookDocument *reopened = ws.openNotebookFile(reportPath, &err);
        QVERIFY2(reopened != nullptr, qPrintable(err));
        QCOMPARE(reopened->title(), QStringLiteral("Physics Lab"));
        QCOMPARE(reopened->filePath(), reportPath);
        QVERIFY(!reopened->isDirty());

        // 5. Opening a file with empty/placeholder title derives filename stem
        const QString minimalPath = dir.filePath(QStringLiteral("homework_03.smax"));
        {
            QFile f(minimalPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            QVERIFY(f.write("{\"title\":\"\",\"cells\":[]}") > 0);
        }
        NotebookDocument *minimalDoc = ws.openNotebookFile(minimalPath, &err);
        QVERIFY2(minimalDoc != nullptr, qPrintable(err));
        QCOMPARE(minimalDoc->title(), QStringLiteral("homework_03"));
        QVERIFY(!minimalDoc->isDirty());
    }

    void testSuggestedSaveUrl()
    {
        NotebookDocument document(nullptr);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QUrl folder = QUrl::fromLocalFile(directory.path());

        document.loadTitle(QStringLiteral("Linear Algebra"));
        QUrl suggestion = document.suggestedSaveUrl(folder);
        QVERIFY(suggestion.isLocalFile());
        QCOMPARE(suggestion.toLocalFile(), directory.filePath(QStringLiteral("Linear Algebra.smax")));
        QCOMPARE(document.title(), QStringLiteral("Linear Algebra"));

        document.loadTitle(QStringLiteral("Thermodynamics.smax"));
        suggestion = document.suggestedSaveUrl(folder);
        QCOMPARE(suggestion.toLocalFile(), directory.filePath(QStringLiteral("Thermodynamics.smax")));

        document.loadTitle(QStringLiteral("A/B: C? #100%"));
        suggestion = document.suggestedSaveUrl(folder);
        QCOMPARE(suggestion.toLocalFile(), directory.filePath(QStringLiteral("A_B_ C_ #100%.smax")));
        QVERIFY(suggestion.fragment().isEmpty());
        QVERIFY(suggestion.query().isEmpty());

        document.loadTitle(QStringLiteral(" /\\:*? "));
        suggestion = document.suggestedSaveUrl(folder);
        QCOMPARE(suggestion.toLocalFile(), directory.filePath(QStringLiteral("_____.smax")));

        document.loadTitle(QString());
        suggestion = document.suggestedSaveUrl(folder);
        QCOMPARE(suggestion.toLocalFile(), directory.filePath(QStringLiteral("Untitled Notebook.smax")));

        const QString originalPath = directory.filePath(QStringLiteral("original-location/original-name.smax"));
        document.setFilePath(originalPath);
        suggestion = document.suggestedSaveUrl(folder);
        QCOMPARE(suggestion.toLocalFile(), originalPath);
    }

    void testRollbackSafeSaveAsAndAtomicSave()
    {
        QStandardPaths::setTestModeEnabled(true);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        const QString pngPath = dir.filePath(QStringLiteral("fig.png"));
        QImage pngImg(16, 16, QImage::Format_ARGB32);
        pngImg.fill(Qt::blue);
        QVERIFY(pngImg.save(pngPath, "PNG"));

        AppSettings settings;
        WorkspaceManager ws(&settings);

        // Unsaved notebook with placeholder title failing Save As stays untouched
        NotebookDocument *unsaved = ws.createNotebook();
        const QString origPlaceholder = unsaved->title();
        const QString badPath = dir.filePath(QStringLiteral("no_such_dir/nested/fail.smax"));
        QString err;
        QVERIFY(!ws.saveNotebook(unsaved, badPath, &err));
        QVERIFY(!err.isEmpty());
        QVERIFY(unsaved->filePath().isEmpty());
        QCOMPARE(unsaved->title(), origPlaceholder);

        // Saved notebook with custom title and linked image failing Save As stays completely untouched
        NotebookDocument *doc = ws.createNotebook();
        doc->setTitle(QStringLiteral("Custom Research"));
        const QString origPath = dir.filePath(QStringLiteral("orig.smax"));
        QVERIFY2(ws.saveNotebook(doc, origPath, &err), qPrintable(err));

        const QString imgId = doc->addImageCell();
        const int imgRow = doc->cellModel()->indexOfId(imgId);
        QVERIFY(doc->setImageFromFile(imgRow, pngPath, false));
        QCOMPARE(doc->cellModel()->cellAt(imgRow)->image.filePath, QStringLiteral("fig.png"));
        QVERIFY(doc->isDirty());

        err.clear();
        QVERIFY(!ws.saveNotebook(doc, badPath, &err));
        QVERIFY(!err.isEmpty());
        QCOMPARE(doc->filePath(), origPath);
        QCOMPARE(doc->title(), QStringLiteral("Custom Research"));
        QCOMPARE(doc->cellModel()->cellAt(imgRow)->image.filePath, QStringLiteral("fig.png"));
        QVERIFY(doc->isDirty());

        // Atomic overwrite via QSaveFile succeeds and leaves no stray temp files
        QVERIFY2(ws.saveNotebook(doc, QString(), &err), qPrintable(err));
        QVERIFY(!doc->isDirty());

        // Save As to a valid subdirectory rebases linked image in both file and in-memory document
        QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("sub")));
        const QString subPath = dir.filePath(QStringLiteral("sub/copy.smax"));
        QVERIFY2(ws.saveNotebook(doc, subPath, &err), qPrintable(err));
        QCOMPARE(doc->filePath(), subPath);
        QCOMPARE(doc->title(), QStringLiteral("Custom Research"));
        QCOMPARE(doc->cellModel()->cellAt(imgRow)->image.filePath, QStringLiteral("../fig.png"));

        NotebookDocument *reloaded = ws.openNotebookFile(subPath, &err);
        QVERIFY2(reloaded != nullptr, qPrintable(err));
        QCOMPARE(reloaded->title(), QStringLiteral("Custom Research"));
        const int rImg = reloaded->cellModel()->indexOfId(imgId);
        QVERIFY(rImg >= 0);
        QCOMPARE(reloaded->cellModel()->cellAt(rImg)->image.filePath, QStringLiteral("../fig.png"));
    }

    void testFromJsonValidationAndExportWriteErrors()
    {
        SerializedNotebook out;
        QString err;

        // Arbitrary JSON objects without "cells" array must be rejected
        QVERIFY(!NotebookSerializer::fromJson("{\"name\":\"my-app\",\"version\":\"1.0.0\"}", &out, &err));
        QVERIFY(!err.isEmpty());

        err.clear();
        QVERIFY(!NotebookSerializer::fromJson("{}", &out, &err));
        QVERIFY(!err.isEmpty());

        err.clear();
        QVERIFY(!NotebookSerializer::fromJson("{\"cells\":\"not-an-array\"}", &out, &err));
        QVERIFY(!err.isEmpty());

        err.clear();
        QVERIFY(!NotebookSerializer::fromJson("{\"cells\":null}", &out, &err));
        QVERIFY(!err.isEmpty());

        err.clear();
        QVERIFY(!NotebookSerializer::fromJson("[]", &out, &err));
        QVERIFY(!err.isEmpty());

        // Valid 0-cell notebook with "cells" array is accepted
        err.clear();
        QVERIFY2(NotebookSerializer::fromJson("{\"title\":\"Empty\",\"cells\":[]}", &out, &err), qPrintable(err));
        QCOMPARE(out.title, QStringLiteral("Empty"));
        QCOMPARE(out.allCells().size(), 0);
        QCOMPARE(out.pages.size(), 1);
        QCOMPARE(out.pages.at(0).title, QStringLiteral("Page 1"));
        QCOMPARE(out.activePageId, out.pages.at(0).id);

        // Export write error handling (non-existent directory)
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString badExport = dir.filePath(QStringLiteral("missing_dir/out.md"));
        QVector<NotebookCell> emptyCells;
        err.clear();
        QVERIFY(!NotebookExporter::exportMarkdown(badExport, QStringLiteral("Test"), emptyCells, &err));
        QVERIFY(!err.isEmpty());
    }

    void testWorkspaceDirtyCloseAndSaveHelpers()
    {
        QStandardPaths::setTestModeEnabled(true);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        AppSettings settings;
        WorkspaceManager ws(&settings);

        NotebookDocument *doc1 = ws.createNotebook();
        NotebookDocument *doc2 = ws.createNotebook();
        QVERIFY(doc1 != nullptr);
        QVERIFY(doc2 != nullptr);

        QCOMPARE(ws.documentAt(-1), nullptr);
        QCOMPARE(ws.documentAt(0), doc1);
        QCOMPARE(ws.documentAt(1), doc2);
        QCOMPARE(ws.documentAt(2), nullptr);
        QVERIFY(!ws.containsDocument(nullptr));
        QVERIFY(ws.containsDocument(doc1));
        QVERIFY(ws.containsDocument(doc2));

        // Freshly created notebooks are clean
        QVERIFY(!ws.hasDirtyDocuments());
        QVERIFY(ws.dirtyDocuments().isEmpty());

        // Make doc1 dirty while doc2 is active
        QCOMPARE(ws.currentDocument(), doc2);
        doc1->cellModel()->updateInput(0, QStringLiteral("x^2 + 1"));
        QVERIFY(doc1->isDirty());
        QVERIFY(ws.hasDirtyDocuments());
        const QVariantList dirty1 = ws.dirtyDocuments();
        QCOMPARE(dirty1.size(), 1);
        QCOMPARE(dirty1.at(0).value<NotebookDocument *>(), doc1);

        // saveDocument fails without a filePath, succeeds via saveDocumentAs even while inactive
        QVERIFY(!ws.saveDocument(doc1));
        const QString path1 = dir.filePath(QStringLiteral("first_notebook"));
        QVERIFY(ws.saveDocumentAs(doc1, QUrl::fromLocalFile(path1)));
        QVERIFY(doc1->filePath().endsWith(QStringLiteral(".smax")));
        QVERIFY(QFileInfo::exists(doc1->filePath()));
        QVERIFY(!doc1->isDirty());
        QVERIFY(!ws.hasDirtyDocuments());
        QVERIFY(ws.dirtyDocuments().isEmpty());

        // Modify doc1 again and save via saveDocument
        doc1->cellModel()->updateInput(0, QStringLiteral("x^3 + 1"));
        QVERIFY(doc1->isDirty());
        QVERIFY(ws.hasDirtyDocuments());
        QVERIFY(ws.saveDocument(doc1));
        QVERIFY(!doc1->isDirty());
        QVERIFY(!ws.hasDirtyDocuments());

        // activateDocument switches currentIndex to doc1
        ws.activateDocument(doc1);
        QCOMPARE(ws.currentIndex(), 0);
        QCOMPARE(ws.currentDocument(), doc1);

        // Mark both dirty and verify dirtyDocuments() order and count
        doc1->cellModel()->updateInput(0, QStringLiteral("a"));
        doc2->cellModel()->updateInput(0, QStringLiteral("b"));
        QCOMPARE(ws.dirtyDocuments().size(), 2);

        // Closing doc1 leaves only doc2 dirty
        ws.closeDocument(doc1);
        QCOMPARE(ws.documents().size(), 1);
        QCOMPARE(ws.indexOfDocument(doc1), -1);
        QVERIFY(!ws.containsDocument(doc1));
        QCOMPARE(ws.dirtyDocuments().size(), 1);
        QCOMPARE(ws.dirtyDocuments().at(0).value<NotebookDocument *>(), doc2);

        // Closing last document (doc2) auto-creates a fresh clean notebook
        ws.closeDocument(doc2);
        QCOMPARE(ws.documents().size(), 1);
        QVERIFY(!ws.hasDirtyDocuments());
    }

    void testEvaluateImageCellRefreshesWithoutDirtying()
    {
        QStandardPaths::setTestModeEnabled(true);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString pngPath = dir.filePath(QStringLiteral("eval_img.png"));
        {
            QImage img(32, 24, QImage::Format_ARGB32);
            img.fill(Qt::red);
            QVERIFY(img.save(pngPath, "PNG"));
        }

        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString imgId = doc.addImageCell();
        const int imgRow = doc.cellModel()->indexOfId(imgId);
        QVERIFY(imgRow >= 0);
        QVERIFY(doc.setImageFromFile(imgRow, pngPath, false));
        QCOMPARE(doc.cellModel()->cellAt(imgRow)->imageNaturalWidth, 32);
        QCOMPARE(doc.cellModel()->cellAt(imgRow)->imageNaturalHeight, 24);

        // Replace linked image on disk and clear dirty state before evaluating
        {
            QImage img2(48, 16, QImage::Format_ARGB32);
            img2.fill(Qt::green);
            QVERIFY(img2.save(pngPath, "PNG"));
        }
        doc.setDirty(false);

        QSignalSpy evalSpy(&doc, &NotebookDocument::cellEvaluationFinished);
        QSignalSpy symSpy(&doc, &NotebookDocument::symbolsChanged);

        doc.evaluateCell(imgRow);
        QCoreApplication::processEvents();

        QCOMPARE(evalSpy.count(), 0);
        QCOMPARE(symSpy.count(), 0);
        QVERIFY(!doc.maximaBusy());
        QVERIFY(!doc.isDirty());
        QCOMPARE(doc.cellModel()->cellAt(imgRow)->imageNaturalWidth, 48);
        QCOMPARE(doc.cellModel()->cellAt(imgRow)->imageNaturalHeight, 16);
    }

    void testEvaluateImageCellPreservesMaximaSymbols()
    {
        QStandardPaths::setTestModeEnabled(true);
        const QString maximaBin = QStandardPaths::findExecutable(QStringLiteral("maxima"));
        if (maximaBin.isEmpty()) {
            QSKIP("maxima binary not found in PATH");
        }

        AppSettings settings;
        settings.setMaximaPath(maximaBin);
        NotebookDocument doc(&settings);

        const QString mathId = doc.addMathCell();
        const int mathRow = doc.cellModel()->indexOfId(mathId);
        QVERIFY(mathRow >= 0);
        doc.cellModel()->updateInput(mathRow, QStringLiteral("xVal: 42; fTest(t) := t + 1;"));

        QSignalSpy evalSpy(&doc, &NotebookDocument::cellEvaluationFinished);
        doc.evaluateCell(mathRow);
        QTRY_COMPARE_WITH_TIMEOUT(evalSpy.count(), 1, 15000);
        QVERIFY(!doc.variables().isEmpty());
        QVERIFY(!doc.functions().isEmpty());

        const QVariantList savedVars = doc.variables();
        const QVariantList savedFuncs = doc.functions();

        const QString imgId = doc.addImageCell();
        const int imgRow = doc.cellModel()->indexOfId(imgId);
        QVERIFY(imgRow >= 0);
        doc.setDirty(false);
        evalSpy.clear();
        QSignalSpy symSpy(&doc, &NotebookDocument::symbolsChanged);

        doc.evaluateCell(imgRow);
        QCoreApplication::processEvents();

        QCOMPARE(evalSpy.count(), 0);
        QCOMPARE(symSpy.count(), 0);
        QVERIFY(!doc.isDirty());
        QCOMPARE(doc.variables(), savedVars);
        QCOMPARE(doc.functions(), savedFuncs);
    }

    void testPlotPlaceholderExports()
    {
        NotebookCell cell;
        cell.type = CellType::Plot;
        cell.plot.expressions = QStringLiteral("2*${a+b}, ${diff(f(x), x)}");
        cell.plot.xMinExpr = QStringLiteral("-${a+b}");
        cell.plot.xMaxExpr = QStringLiteral("${limitX}");
        const QString mac = NotebookExporter::toMaximaScript(QStringLiteral("Example"), {cell});
        QVERIFY2(mac.contains(QStringLiteral("plot2d([2*(a+b), (diff(f(x), x))], [x, -(a+b), limitX]);")), qPrintable(mac));

        cell.plot.mode = QStringLiteral("plot3d");
        cell.plot.expressions = QStringLiteral("${scale}*x*y");
        cell.plot.yMinExpr = QStringLiteral("-${limitY}");
        cell.plot.yMaxExpr = QStringLiteral("${limitY}");
        const QString mac3d = NotebookExporter::toMaximaScript(QStringLiteral("Surface"), {cell});
        QVERIFY2(mac3d.contains(QStringLiteral("plot3d(scale*x*y, [x, -(a+b), limitX], [y, -limitY, limitY]);")), qPrintable(mac3d));

        // Exporting an unrendered title must not execute Maxima or write an unresolved label.
        NotebookDocument doc(nullptr);
        const int row = doc.cellModel()->indexOfId(doc.addPlotCell());
        doc.cellModel()->updatePlotField(row, QStringLiteral("title"), QStringLiteral("Scale = ${scale}"));
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto file = directory.filePath(QStringLiteral("unresolved.svg"));
        QVERIFY(!doc.exportPlotImage(row, file, QStringLiteral("svg")));
        QVERIFY(doc.lastError().contains(QStringLiteral("scale")));
        QVERIFY(!QFileInfo::exists(file));
        doc.redrawPlotCell(row);
        QVERIFY(!doc.maximaRunning());
        QVERIFY(!doc.cellModel()->cellAt(row)->plotBusy);
        QVERIFY(doc.cellModel()->cellAt(row)->plotError.contains(QStringLiteral("scale")));
    }

    void testPlotExpressionNavigation()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("gnuplot")).isEmpty()) {
            QSKIP("gnuplot binary not found in PATH");
        }
        NotebookDocument doc(nullptr);
        const int row = doc.cellModel()->indexOfId(doc.addPlotCell());
        doc.cellModel()->updatePlotField(row, QStringLiteral("xMinExpr"), QStringLiteral("-pi/2"));
        doc.cellModel()->updatePlotField(row, QStringLiteral("xMaxExpr"), QStringLiteral("pi/2"));
        doc.cellModel()->updatePlotField(row, QStringLiteral("autoY"), false);
        doc.cellModel()->updatePlotField(row, QStringLiteral("yMinExpr"), QStringLiteral("-sqrt(4)"));
        doc.cellModel()->updatePlotField(row, QStringLiteral("yMaxExpr"), QStringLiteral("sqrt(4)"));
        QSignalSpy plotSpy(&doc, &NotebookDocument::plotUpdated);
        doc.renderPlotCell(row);
        QTRY_COMPARE_WITH_TIMEOUT(plotSpy.size(), 1, 15000);
        const NotebookCell *cell = doc.cellModel()->cellAt(row);
        QVERIFY2(cell->plotError.isEmpty(), qPrintable(cell->plotError));

        doc.panPlotCell(row, 0.5, 0.25);
        QVERIFY(cell->plot.xMinExpr.isEmpty());
        QVERIFY(cell->plot.yMaxExpr.isEmpty());
        QVERIFY(qAbs(cell->plot.xMin) < 1e-12);
        QCOMPARE(cell->plot.xMax, std::acos(-1.0));
        QCOMPARE(cell->plot.yMin, -1.0);
        QCOMPARE(cell->plot.yMax, 3.0);
        doc.undo();
        QCOMPARE(cell->plot.xMinExpr, QStringLiteral("-pi/2"));
        QCOMPARE(cell->plot.yMaxExpr, QStringLiteral("sqrt(4)"));
    }

    void testPlotMaximaPlaceholders()
    {
        QStandardPaths::setTestModeEnabled(true);

        const QString maximaBin = QStandardPaths::findExecutable(QStringLiteral("maxima"));
        const QString gnuplotBin = QStandardPaths::findExecutable(QStringLiteral("gnuplot"));
        if (maximaBin.isEmpty() || gnuplotBin.isEmpty()) {
            QSKIP("maxima or gnuplot binary not found in PATH");
        }

        AppSettings settings;
        settings.setMaximaPath(maximaBin);
        settings.setGnuplotPath(gnuplotBin);
        NotebookDocument doc(&settings);

        const QString mathId = doc.addMathCell();
        const int mathRow = doc.cellModel()->indexOfId(mathId);
        QVERIFY(mathRow >= 0);
        doc.cellModel()->updateInput(mathRow, QStringLiteral("a: 2; f(x) := a*x^2;"));

        const QString plotId = doc.addPlotCell();
        const int plotRow = doc.cellModel()->indexOfId(plotId);
        QVERIFY(plotRow >= 0);
        doc.cellModel()->updatePlotField(plotRow, QStringLiteral("expressions"), QStringLiteral("${f(x)}"));
        doc.cellModel()->updatePlotField(plotRow, QStringLiteral("title"), QStringLiteral("Scale = ${a}"));

        QSignalSpy evalSpy(&doc, &NotebookDocument::cellEvaluationFinished);
        QSignalSpy plotSpy(&doc, &NotebookDocument::plotUpdated);

        // Evaluating Math cell must NOT automatically render the standalone Plot cell
        doc.evaluateCell(mathRow);
        QTRY_COMPARE_WITH_TIMEOUT(evalSpy.count(), 1, 15000);
        QTest::qWait(300);
        QCOMPARE(plotSpy.count(), 0);
        QVERIFY(doc.cellModel()->cellAt(plotRow)->plotGeneratedScript.isEmpty());

        // Manual Plot renders with resolved Maxima placeholders and brace-stripped legend
        doc.renderPlotCell(plotRow);
        QTRY_VERIFY_WITH_TIMEOUT(plotSpy.count() >= 1, 15000);

        const NotebookCell *pc = doc.cellModel()->cellAt(plotRow);
        QVERIFY(pc != nullptr);
        QVERIFY2(pc->plotError.isEmpty(), qPrintable(pc->plotError));
        QVERIFY(QFileInfo::exists(pc->plotSvgPath));
        QVERIFY(pc->plotGeneratedScript.contains(QStringLiteral("set title \"Scale = 2\"")));
        QVERIFY(pc->plotGeneratedScript.contains(QStringLiteral("2*x**2")));
        QVERIFY(pc->plotGeneratedScript.contains(QStringLiteral("title \"f(x)\"")));

        doc.clearOutputs();
        QVERIFY(pc->plotResolvedPlaceholders.isEmpty());
        QVERIFY(pc->plotGeneratedScript.isEmpty());
        doc.undo();
        QCOMPARE(pc->plotResolvedPlaceholders.value(QStringLiteral("a")), QStringLiteral("2"));
        QVERIFY(pc->plotGeneratedScript.contains(QStringLiteral("Scale = 2")));

        // Updating a: 5 in Math cell must NOT auto-update the Plot cell; manual Plot updates it
        plotSpy.clear();
        doc.cellModel()->updateInput(mathRow, QStringLiteral("a: 5;"));
        doc.evaluateCell(mathRow);
        QTRY_COMPARE_WITH_TIMEOUT(evalSpy.count(), 2, 15000);
        QTest::qWait(300);
        QCOMPARE(plotSpy.count(), 0);
        QVERIFY(doc.cellModel()->cellAt(plotRow)->plotGeneratedScript.contains(QStringLiteral("2*x**2")));

        // A style change redraws the previous result without rerunning Maxima.
        doc.cellModel()->updatePlotField(plotRow, QStringLiteral("showGrid"), false);
        doc.redrawPlotCell(plotRow);
        QTRY_COMPARE_WITH_TIMEOUT(plotSpy.size(), 1, 15000);
        QVERIFY(pc->plotGeneratedScript.contains(QStringLiteral("Scale = 2")));
        QVERIFY(pc->plotGeneratedScript.contains(QStringLiteral("unset grid")));
        plotSpy.clear();

        doc.renderPlotCell(plotRow);
        QTRY_VERIFY_WITH_TIMEOUT(plotSpy.count() >= 1, 15000);
        pc = doc.cellModel()->cellAt(plotRow);
        QVERIFY2(pc->plotError.isEmpty(), qPrintable(pc->plotError));
        QVERIFY(pc->plotGeneratedScript.contains(QStringLiteral("set title \"Scale = 5\"")));
        QVERIFY(pc->plotGeneratedScript.contains(QStringLiteral("5*x**2")));

        // Variable support in range selector (xMinExpr/xMaxExpr/yMinExpr/yMaxExpr) + JSON round-trip
        doc.cellModel()->updatePlotField(plotRow, QStringLiteral("autoY"), false);
        doc.cellModel()->updatePlotField(plotRow, QStringLiteral("xMinExpr"), QStringLiteral("-${a}"));
        doc.cellModel()->updatePlotField(plotRow, QStringLiteral("xMaxExpr"), QStringLiteral("${a}"));
        doc.cellModel()->updatePlotField(plotRow, QStringLiteral("yMinExpr"), QStringLiteral("-${a}"));
        doc.cellModel()->updatePlotField(plotRow, QStringLiteral("yMaxExpr"), QStringLiteral("${a}"));

        plotSpy.clear();
        doc.renderPlotCell(plotRow);
        QTRY_VERIFY_WITH_TIMEOUT(plotSpy.count() >= 1, 15000);
        pc = doc.cellModel()->cellAt(plotRow);
        QVERIFY2(pc->plotError.isEmpty(), qPrintable(pc->plotError));
        QVERIFY(pc->plotGeneratedScript.contains(QStringLiteral("set xrange [-5:5]")));
        QVERIFY(pc->plotGeneratedScript.contains(QStringLiteral("set yrange [-5:5]")));

        const QByteArray json = NotebookSerializer::toJson(QStringLiteral("Range Expr Test"), {*pc});
        SerializedNotebook loaded;
        QString err;
        QVERIFY2(NotebookSerializer::fromJson(json, &loaded, &err), qPrintable(err));
        QCOMPARE(loaded.allCells().size(), 1);
        QCOMPARE(loaded.allCells().at(0).plot.xMinExpr, QStringLiteral("-${a}"));
        QCOMPARE(loaded.allCells().at(0).plot.xMaxExpr, QStringLiteral("${a}"));
        QCOMPARE(loaded.allCells().at(0).plot.yMinExpr, QStringLiteral("-${a}"));
        QCOMPARE(loaded.allCells().at(0).plot.yMaxExpr, QStringLiteral("${a}"));

        // Zooming clears range expressions and zooms from the resolved numeric range [-5, 5] -> [-2.5, 2.5]
        doc.zoomPlotCell(plotRow, 0.5);
        pc = doc.cellModel()->cellAt(plotRow);
        QVERIFY(pc->plot.xMinExpr.isEmpty());
        QVERIFY(pc->plot.xMaxExpr.isEmpty());
        QCOMPARE(pc->plot.xMin, -2.5);
        QCOMPARE(pc->plot.xMax, 2.5);
        QTRY_VERIFY_WITH_TIMEOUT(!pc->plotBusy, 15000);

        // Run All resolves bounds in notebook order, including negative fractions.
        doc.cellModel()->updateInput(mathRow, QStringLiteral("a: 3/2;"));
        doc.cellModel()->updatePlotField(plotRow, QStringLiteral("xMinExpr"), QStringLiteral("-${a}"));
        doc.cellModel()->updatePlotField(plotRow, QStringLiteral("xMaxExpr"), QStringLiteral("${a}"));
        plotSpy.clear();
        doc.evaluateAll();
        QTRY_COMPARE_WITH_TIMEOUT(plotSpy.size(), 1, 15000);
        QVERIFY2(pc->plotError.isEmpty(), qPrintable(pc->plotError));
        doc.zoomPlotCell(plotRow, 0.5);
        QCOMPARE(pc->plot.xMin, -0.75);
        QCOMPARE(pc->plot.xMax, 0.75);
        QTRY_VERIFY_WITH_TIMEOUT(!pc->plotBusy, 15000);

        // A failed refresh must not leave the old value available for export.
        doc.cellModel()->updateInput(mathRow, QStringLiteral("kill(a);"));
        doc.evaluateCell(mathRow);
        plotSpy.clear();
        doc.renderPlotCell(plotRow);
        QTRY_COMPARE_WITH_TIMEOUT(plotSpy.size(), 1, 15000);
        QVERIFY(!pc->plotBusy);
        QVERIFY(!pc->plotError.isEmpty());
        QVERIFY(pc->plotResolvedPlaceholders.isEmpty());
        QVERIFY(pc->plotSvgPath.isEmpty());
        QVERIFY(pc->plotGeneratedScript.isEmpty());
    }

    void testWorkspaceHelpersNotificationsAndImageActions()
    {
        QStandardPaths::setTestModeEnabled(true);
        for (const QString &format : {QStringLiteral("smax"), QStringLiteral("pdf"), QStringLiteral("tex"),
                                      QStringLiteral("md"), QStringLiteral("mac"), QStringLiteral("svg"),
                                      QStringLiteral("png")}) {
            QCOMPARE(WorkspaceManager::pathWithExtension(QStringLiteral("/tmp/report"), format),
                     QStringLiteral("/tmp/report.") + format);
            QCOMPARE(WorkspaceManager::pathWithExtension(QStringLiteral("/tmp/report.") + format, format),
                     QStringLiteral("/tmp/report.") + format);
            QCOMPARE(WorkspaceManager::pathWithExtension(QStringLiteral("/tmp/report.") + format.toUpper(), format),
                     QStringLiteral("/tmp/report.") + format.toUpper());
        }
        QCOMPARE(WorkspaceManager::pathWithExtension(QString(), QStringLiteral("md")), QString());
        QCOMPARE(WorkspaceManager::notebookExportFormats(),
                 QStringList({QStringLiteral("pdf"), QStringLiteral("tex"), QStringLiteral("md"), QStringLiteral("mac")}));

        AppSettings settings;
        WorkspaceManager workspace(&settings);
        const int beforeWelcome = workspace.documents().size();
        workspace.createWelcomeNotebook();
        QCOMPARE(workspace.documents().size(), beforeWelcome + 1);
        NotebookDocument *welcome = workspace.currentDocument();
        QVERIFY(welcome);
        QVERIFY(welcome->cellModel()->rowCount() > 0);
        QVERIFY(!welcome->isDirty());

        const int beforeNew = workspace.documents().size();
        workspace.newNotebook();
        QCOMPARE(workspace.documents().size(), beforeNew + 1);
        QVERIFY(workspace.currentDocument());
        QCOMPARE(workspace.indexOfDocument(workspace.currentDocument()), workspace.documents().size() - 1);

        // Failed open sets an error notification that can be cleared.
        QVERIFY(!workspace.openNotebookUrl(QUrl::fromLocalFile(QStringLiteral("/nonexistent/notebook.smax"))));
        QCOMPARE(workspace.notificationType(), 3);
        QVERIFY(!workspace.notificationText().isEmpty());
        workspace.clearNotification();
        QVERIFY(workspace.notificationText().isEmpty());

        workspace.copyToClipboard(QStringLiteral("hello"));
        QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("hello"));

        // Inspector and reference request plumbing.
        QSignalSpy inspectorSpy(&workspace, &WorkspaceManager::inspectorRequested);
        NotebookDocument *doc = workspace.currentDocument();
        const QString mathId = doc->addMathCell();
        workspace.openCellInInspector(mathId);
        QCOMPARE(workspace.inspectorCellId(), mathId);
        QCOMPARE(inspectorSpy.count(), 1);
        workspace.openPlotInInspector(mathId);
        QCOMPARE(workspace.inspectorCellId(), mathId);
        QCOMPARE(inspectorSpy.count(), 2);

        QSignalSpy referenceSpy(&workspace, &WorkspaceManager::referenceRequested);
        const int revisionBefore = workspace.referenceRequestRevision();
        workspace.openReference(QStringLiteral("solve"), false);
        QCOMPARE(workspace.referenceQuery(), QStringLiteral("solve"));
        QCOMPARE(workspace.referenceExact(), false);
        QVERIFY(workspace.referenceRequestRevision() > revisionBefore);
        QCOMPARE(referenceSpy.count(), 1);

        workspace.updateBreezeTheme(QColor(QStringLiteral("#202020")), QColor(QStringLiteral("#f0f0f0")),
                                    QColor(QStringLiteral("#808080")), QColor(QStringLiteral("#3daee9")));

        // Image copy/export helpers on a real PNG.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QImage image(3, 4, QImage::Format_ARGB32);
        image.fill(Qt::blue);
        const QString pngPath = dir.filePath(QStringLiteral("cell.png"));
        QVERIFY(image.save(pngPath, "PNG"));
        const QString imageId = doc->addImageCell();
        const int imageRow = doc->cellModel()->indexOfId(imageId);
        QVERIFY(doc->setImageFromFile(imageRow, pngPath, true));
        QVERIFY(workspace.copyCellImage(imageRow));
        QVERIFY(QGuiApplication::clipboard()->mimeData()->hasImage());
        const QString exportPath = dir.filePath(QStringLiteral("exported"));
        QVERIFY(workspace.exportCellImageUrl(imageRow, QUrl::fromLocalFile(exportPath)));
        QVERIFY(QFileInfo::exists(exportPath + QStringLiteral(".png")));
    }

    void testLuaCellFileStoreDestructorAndLocking()
    {
        QStandardPaths::setTestModeEnabled(true);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString dirPath = root.filePath(QStringLiteral("nb-12345678"));
        {
            LuaCellFileStore store;
            QString err;
            QVERIFY2(store.acquireNotebookDirectory(dirPath, &err), qPrintable(err));
            QVERIFY(QDir(dirPath).exists());
            QVERIFY(QFileInfo::exists(QDir(dirPath).filePath(LuaCellFileStore::ownershipMarkerFileName())));
            // While held, sweepStale must NOT remove it.
            QCOMPARE(LuaCellFileStore::sweepStale(root.path()), 0);
        }
        // After destructor unlocks, sweepStale MUST remove it (C-04, L-05).
        QCOMPARE(LuaCellFileStore::sweepStale(root.path()), 1);
        QVERIFY(!QDir(dirPath).exists());
    }

    void testSerializerSanitizesCellIdsAndValidatesHeader()
    {
        QStandardPaths::setTestModeEnabled(true);

        // H-03: invalid/traversal and duplicate cell IDs are sanitized and deduplicated,
        // and boundMathCellId is remapped to the sanitized target ID.
        const QByteArray raw = R"({
            "format": "dk.insanitysmp.smaxplus.notebook",
            "version": 2,
            "pages": [
                {
                    "id": "p1",
                    "title": "Page 1",
                    "cells": [
                        {"id": "../../escape", "type": "math", "input": "x: 1"},
                        {"id": "dup-id", "type": "math", "input": "y: 2"},
                        {"id": "dup-id", "type": "plot", "boundMathCellId": "../../escape", "plot": {"samples": -5, "width": 99999, "height": -1}}
                    ]
                }
            ]
        })";
        SerializedNotebook nb;
        QString err;
        QVERIFY2(NotebookSerializer::fromJson(raw, &nb, &err), qPrintable(err));
        const QVector<NotebookCell> cells = nb.allCells();
        QCOMPARE(cells.size(), 3);
        QVERIFY(LuaCellFileStore::isValidCellId(cells.at(0).id));
        QVERIFY(cells.at(0).id != QStringLiteral("../../escape"));
        QCOMPARE(cells.at(1).id, QStringLiteral("dup-id"));
        QVERIFY(LuaCellFileStore::isValidCellId(cells.at(2).id));
        QVERIFY(cells.at(2).id != QStringLiteral("dup-id"));
        QCOMPARE(cells.at(2).boundMathCellId, cells.at(0).id);
        // Plot spec bounds clamped (M-13/M-14).
        QCOMPARE(cells.at(2).plot.samples, 30);
        QCOMPARE(cells.at(2).plot.width, 3000);
        QCOMPARE(cells.at(2).plot.height, 0);

        // M-14: wrong format or future version must be rejected.
        QVERIFY(!NotebookSerializer::fromJson(
            R"({"format":"other.format","version":2,"pages":[]})", &nb, &err));
        QVERIFY(!NotebookSerializer::fromJson(
            R"({"format":"dk.insanitysmp.smaxplus.notebook","version":99,"pages":[]})", &nb, &err));
        QVERIFY(!NotebookSerializer::fromJson(
            R"({"format":"dk.insanitysmp.smaxplus.notebook","version":0,"pages":[]})", &nb, &err));

        // M-14: dataBase64 is ignored when embedded is false.
        const QByteArray linkedImg = R"({
            "format": "dk.insanitysmp.smaxplus.notebook",
            "version": 2,
            "pages": [
                {
                    "id": "p1",
                    "title": "Page 1",
                    "cells": [
                        {"id": "img1", "type": "image", "image": {"embedded": false, "dataBase64": "AQIDBA=="}}
                    ]
                }
            ]
        })";
        QVERIFY2(NotebookSerializer::fromJson(linkedImg, &nb, &err), qPrintable(err));
        QVERIFY(!nb.allCells().at(0).image.embedded);
        QVERIFY(nb.allCells().at(0).image.data.isEmpty());
    }

    void testPageModelBeginMovePageReturnsBool()
    {
        QStandardPaths::setTestModeEnabled(true);
        AppSettings settings;
        NotebookDocument doc(&settings);
        doc.addPage(QStringLiteral("Page 2"));
        QVERIFY(!doc.pageModel()->beginMovePage(0, 0));
        QVERIFY(!doc.pageModel()->beginMovePage(-1, 1));
        QVERIFY(!doc.pageModel()->beginMovePage(0, 5));
        QVERIFY(doc.pageModel()->beginMovePage(0, 1));
        doc.pageModel()->endMovePage();
    }

    void testEmptyMathCellPreservesMaximaSymbols()
    {
        QStandardPaths::setTestModeEnabled(true);
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString mathId = doc.addMathCell();
        const int row = doc.cellModel()->indexOfId(mathId);
        // Simulate an existing Maxima symbol in the session.
        QVERIFY(doc.symbolRegistry().entries().isEmpty());
        SymbolEntry existing;
        existing.name = QStringLiteral("keptVar");
        existing.value = QStringLiteral("42");
        existing.origin = SymbolOrigin::Maxima;
        existing.ownerCellId = QStringLiteral("other-cell");
        doc.restoreSymbolsForCell(existing.ownerCellId, {existing});
        QCOMPARE(doc.symbolRegistry().entries().size(), 1);

        // H-14: evaluating a comment-only Math cell must NOT wipe keptVar.
        doc.cellModel()->updateInput(row, QStringLiteral("/* just a comment */"));
        QSignalSpy finishedSpy(&doc, &NotebookDocument::cellEvaluationFinished);
        doc.evaluateCell(row);
        QCOMPARE(finishedSpy.count(), 1);
        QCOMPARE(finishedSpy.at(0).at(2).toBool(), true);
        QVERIFY(!doc.cellModel()->cellAt(row)->busy);
        QVERIFY(doc.symbolRegistry().lookup(QStringLiteral("keptVar")).has_value());
    }

    void testDuplicatePageDoesNotDeleteOriginalPreviewFiles()
    {
        QStandardPaths::setTestModeEnabled(true);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QImage image(4, 4, QImage::Format_ARGB32);
        image.fill(Qt::red);
        const QString pngPath = dir.filePath(QStringLiteral("orig.png"));
        QVERIFY(image.save(pngPath, "PNG"));

        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString imgId = doc.addImageCell();
        const int imgRow = doc.cellModel()->indexOfId(imgId);
        QVERIFY(doc.setImageFromFile(imgRow, pngPath, true));
        const QString originalPreview = doc.cellModel()->cellAt(imgRow)->imagePreviewPath;
        QVERIFY(!originalPreview.isEmpty());
        QVERIFY(QFileInfo::exists(originalPreview));

        // H-15: duplicating the page must keep original preview file intact.
        const QString dupPageId = doc.duplicatePage(0);
        QVERIFY(!dupPageId.isEmpty());
        QVERIFY(QFileInfo::exists(originalPreview));
        const CellModel *dupModel = doc.cellModelForPageId(dupPageId);
        QVERIFY(dupModel);
        QString dupPreview;
        for (int r = 0; r < dupModel->rowCount(); ++r) {
            if (dupModel->cellAt(r)->type == CellType::Image) {
                dupPreview = dupModel->cellAt(r)->imagePreviewPath;
            }
        }
        QVERIFY(!dupPreview.isEmpty());
        QVERIFY(dupPreview != originalPreview);
    }

    void testNotebookRecoveryAdoptBoundsAndDestroyedCleanup()
    {
        QStandardPaths::setTestModeEnabled(true);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        AppSettings settings;
        NotebookRecovery recovery;
        recovery.start(dir.path(), &settings);

        // I-05: out-of-range adopt() and nullptr doc must be safe no-ops.
        recovery.adopt(-1, nullptr);
        recovery.adopt(0, nullptr);
        {
            NotebookDocument transient(&settings);
            recovery.track(&transient);
            recovery.adopt(0, &transient);
            recovery.adopt(-1, &transient);
        }
        // After transient is destroyed, recovery must not crash on finish/autosave.
        recovery.autosave();
        recovery.finish();
    }

    void testStreamingJsonEdgeCasesAndHash()
    {
        // 1. Escapes, control chars, Unicode, and emoji surrogate pairs
        NotebookCell special;
        special.id = QStringLiteral("esc-1");
        special.type = CellType::Math;
        special.title = QStringLiteral("Title \"quoted\" \\ \t\n\x01 π");
        special.input = QStringLiteral("x := \"a\\b\nc\rd\te\x08\x0c\"; /* 😀 */");
        special.outputLinear = special.input;
        special.outputLatex = QStringLiteral("\\pi + \\alpha");
        special.output2D = QStringLiteral("π\nline2");

        SerializedNotebook nb;
        nb.title = QStringLiteral("Stream Test 😀");
        nb.activePageId = QStringLiteral("p-1");
        nb.pages.append(SerializedPage{QStringLiteral("p-1"), QStringLiteral("First"), {special}});

        const QByteArray encoded = NotebookSerializer::toJson(nb);
        SerializedNotebook decoded;
        QString err;
        QVERIFY2(NotebookSerializer::fromJson(encoded, &decoded, &err), qPrintable(err));
        QCOMPARE(decoded.title, nb.title);
        QCOMPARE(decoded.pages.size(), 1);
        QCOMPARE(decoded.pages.first().cells.size(), 1);
        const NotebookCell &out = decoded.pages.first().cells.first();
        QCOMPARE(out.title, special.title);
        QCOMPARE(out.input, special.input);
        QCOMPARE(out.outputLinear, special.outputLinear);
        QCOMPARE(out.outputLatex, special.outputLatex);
        QCOMPARE(out.output2D, special.output2D);

        // 2. Arbitrary key order ("type" after "capturedPlotConfig", unknown nested fields, surrogate escape)
        const QByteArray unordered = R"json({
            "activePageId": "p2",
            "unknownObj": { "nested": [1, true, false, null, "str"] },
            "pages": [
                {
                    "id": "p2",
                    "title": "Two \uD83D\uDE00",
                    "cells": [
                        {
                            "capturedPlotConfig": { "title": "After", "xMin": -5, "xMax": 5, "unknown": [1,2] },
                            "capturedPlotScript": "plot sin(x)\n",
                            "executionCount": 7,
                            "id": "c1",
                            "input": "plot2d(sin(x),[x,-5,5])",
                            "type": "math"
                        }
                    ]
                }
            ]
        })json";
        QVERIFY2(NotebookSerializer::fromJson(unordered, &decoded, &err), qPrintable(err));
        QCOMPARE(decoded.activePageId, QStringLiteral("p2"));
        QCOMPARE(decoded.pages.first().title, QStringLiteral("Two 😀"));
        QCOMPARE(decoded.pages.first().cells.first().type, CellType::Math);
        QCOMPARE(decoded.pages.first().cells.first().executionCount, 7);
        QCOMPARE(decoded.pages.first().cells.first().plot.title, QStringLiteral("After"));
        QCOMPARE(decoded.pages.first().cells.first().plot.xMin, -5.0);
        QCOMPARE(decoded.pages.first().cells.first().plot.xMax, 5.0);

        // 3. Invalid inputs: trailing garbage, truncated JSON, excessive nesting depth
        QVERIFY(!NotebookSerializer::fromJson("{\"pages\":[]} trailing", &decoded, &err));
        QVERIFY(!NotebookSerializer::fromJson("{\"pages\":[", &decoded, &err));
        QByteArray deep = "{\"pages\":[],\"x\":";
        deep += QByteArray(200, '[');
        deep += QByteArray(200, ']');
        deep += '}';
        QVERIFY(!NotebookSerializer::fromJson(deep, &decoded, &err));

        // 4. Multi-MiB embedded image save/load round-trip with streaming SHA-256 hash
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString imgPath = dir.filePath(QStringLiteral("big_image.smax"));
        NotebookCell imgCell = CellModel::createDefaultCell(CellType::Image);
        imgCell.image.embedded = true;
        imgCell.image.mimeType = QStringLiteral("application/octet-stream");
        imgCell.image.data.resize(2 * 1024 * 1024 + 17);
        for (qsizetype i = 0; i < imgCell.image.data.size(); ++i) {
            imgCell.image.data[i] = static_cast<char>((i * 31 + 7) & 0xFF);
        }
        QByteArray saveHash;
        QVERIFY2(NotebookSerializer::saveToFile(imgPath, QStringLiteral("Big"), {imgCell}, &err, {}, {}, &saveHash),
                 qPrintable(err));
        QVERIFY(!saveHash.isEmpty());

        SerializedNotebook loaded;
        QByteArray loadHash;
        QVERIFY2(NotebookSerializer::loadFromFile(imgPath, &loaded, &err, &loadHash), qPrintable(err));
        QCOMPARE(loadHash, saveHash);
        QCOMPARE(loaded.allCells().size(), 1);
        QCOMPARE(loaded.allCells().first().image.data, imgCell.image.data);
    }
};

QTEST_MAIN(TestNotebookIO)
#include "tst_notebookio.moc"
