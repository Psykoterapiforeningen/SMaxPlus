#include "app/AppSettings.h"
#include "app/CellModel.h"
#include "app/NotebookDocument.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

class TestNotebookDocument : public QObject
{
    Q_OBJECT

private:
    static QString writeTempPng(const QTemporaryDir &dir, const QString &name = QStringLiteral("img.png"))
    {
        QImage image(2, 2, QImage::Format_ARGB32);
        image.fill(Qt::red);
        const QString path = dir.filePath(name);
        if (!image.save(path, "PNG")) {
            return {};
        }
        return path;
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

    void testMathPlaceholderSubstitutionAndVariableSync()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("maxima")).isEmpty()) {
            QSKIP("maxima is not installed");
        }
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString luaId = doc.addLuaCell();
        const int luaRow = doc.cellModel()->indexOfId(luaId);
        doc.cellModel()->applyInputDirect(luaRow, QStringLiteral("a = 4"));
        QSignalSpy evalSpy(&doc, &NotebookDocument::cellEvaluationFinished);
        doc.evaluateCell(luaRow);
        QTRY_VERIFY_WITH_TIMEOUT(evalSpy.count() >= 1, 15000);

        const QString mathId = doc.addMathCell();
        const int mathRow = doc.cellModel()->indexOfId(mathId);
        doc.cellModel()->applyInputDirect(mathRow, QStringLiteral("x : ${a} + 1"));
        evalSpy.clear();
        doc.evaluateCell(mathRow);
        QTRY_VERIFY_WITH_TIMEOUT(evalSpy.count() >= 1, 30000);
        QCOMPARE(evalSpy.last().at(2).toBool(), true);
        QCOMPARE(doc.symbolsForCell(mathId).size(), 1);
        const QVariantMap xSymbol = doc.symbolsForCell(mathId).first().toMap();
        QCOMPARE(xSymbol.value(QStringLiteral("name")).toString(), QStringLiteral("x"));
        QCOMPARE(xSymbol.value(QStringLiteral("value")).toString(), QStringLiteral("5"));
        QCOMPARE(xSymbol.value(QStringLiteral("origin")).toString(), QStringLiteral("maxima"));

        // Multiple assignments in one cell are all staged.
        doc.cellModel()->applyInputDirect(mathRow, QStringLiteral("x : 10; y : 20"));
        evalSpy.clear();
        doc.evaluateCell(mathRow);
        QTRY_VERIFY_WITH_TIMEOUT(evalSpy.count() >= 1, 30000);
        QCOMPARE(doc.symbolsForCell(mathId).size(), 2);

        // kill(x) removes the symbol again.
        doc.cellModel()->applyInputDirect(mathRow, QStringLiteral("kill(x)"));
        evalSpy.clear();
        doc.evaluateCell(mathRow);
        QTRY_VERIFY_WITH_TIMEOUT(evalSpy.count() >= 1, 30000);
        bool hasX = false;
        for (const QVariant &entry : doc.symbolsForCell(mathId)) {
            if (entry.toMap().value(QStringLiteral("name")).toString() == QStringLiteral("x")) {
                hasX = true;
            }
        }
        QVERIFY(!hasX);

        // Restarting Maxima clears Maxima-origin symbols but keeps Lua symbols.
        doc.restartMaxima();
        QCOMPARE(doc.sharedSymbols().size(), 1);
        QCOMPARE(doc.sharedSymbols().first().toMap().value(QStringLiteral("origin")).toString(),
                 QStringLiteral("lua"));
    }

    void testLuaSyntaxDiagnosticsAreScheduled()
    {
        AppSettings settings;
        // This case is about the in-process syntax check. Linting is a separate,
        // tool-dependent layer, so it stays off here or a machine with luacheck
        // would add an unused-variable finding to every valid cell.
        settings.setLuaLintEnabled(false);
        NotebookDocument doc(&settings);
        const QString luaId = doc.addLuaCell();
        const int row = doc.cellModel()->indexOfId(luaId);
        QVERIFY(row >= 0);

        // An edit schedules a debounced, off-thread syntax check.
        doc.cellModel()->applyInputDirect(row, QStringLiteral("local = 1"));
        QTRY_VERIFY_WITH_TIMEOUT(!doc.cellModel()->cellAt(row)->luaDiagnostics.isEmpty(), 10000);
        const QVector<LuaDiagnostic> reported = doc.cellModel()->cellAt(row)->luaDiagnostics;
        QCOMPARE(reported.size(), 1);
        QCOMPARE(reported.first().line, 1);

        // Editing invalidates the old diagnostics: they describe the old text.
        doc.cellModel()->applyInputDirect(row, QStringLiteral("local x = 1"));
        QTRY_VERIFY_WITH_TIMEOUT(doc.cellModel()->cellAt(row)->luaDiagnostics.isEmpty(), 10000);

        // Rapid edits leave only the final text's verdict, never an intermediate
        // result applied over a newer one.
        for (int i = 0; i < 10; ++i) {
            doc.cellModel()->applyInputDirect(
                row, i % 2 == 0 ? QStringLiteral("local = 1") : QStringLiteral("local y = 1"));
        }
        doc.cellModel()->applyInputDirect(row, QStringLiteral("local = 1"));
        QTRY_VERIFY_WITH_TIMEOUT(!doc.cellModel()->cellAt(row)->luaDiagnostics.isEmpty(), 10000);
        doc.cellModel()->applyInputDirect(row, QStringLiteral("local y = 2"));
        QTRY_VERIFY_WITH_TIMEOUT(doc.cellModel()->cellAt(row)->luaDiagnostics.isEmpty(), 10000);

        // Diagnostics never change the text and never start an evaluation.
        QCOMPARE(doc.cellModel()->cellAt(row)->input, QStringLiteral("local y = 2"));
        QCOMPARE(doc.cellModel()->cellAt(row)->executionCount, 0);
    }

    void testLuaLintFindingsReachTheModel()
    {
#ifdef Q_OS_WIN
        QSKIP("The fake luacheck is a POSIX shell script.");
#else
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString fake = dir.filePath(QStringLiteral("luacheck"));
        QFile script(fake);
        QVERIFY(script.open(QIODevice::WriteOnly | QIODevice::Truncate));
        script.write("#!/bin/sh\ncat > /dev/null\n"
                     "echo \"stdin:1:4: (W211) unused variable 'x'\"\n"
                     "exit 1\n");
        script.close();
        QVERIFY(QFile::setPermissions(fake, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                               | QFileDevice::ExeOwner));

        AppSettings settings;
        settings.setLuaLintEnabled(true);
        settings.setLuacheckPath(fake);
        QVERIFY(settings.luacheckAvailable());

        NotebookDocument doc(&settings);
        const QString luaId = doc.addLuaCell();
        const int row = doc.cellModel()->indexOfId(luaId);
        QVERIFY(row >= 0);

        // A syntactically valid cell is handed to luacheck, and its finding lands in
        // the same diagnostic list the card already renders.
        doc.cellModel()->applyInputDirect(row, QStringLiteral("local x = 1"));
        QTRY_VERIFY_WITH_TIMEOUT(
            !doc.cellModel()->cellAt(row)->luaDiagnostics.isEmpty()
                && doc.cellModel()->cellAt(row)->luaDiagnostics.first().message.contains(
                    QStringLiteral("W211")),
            15000);
        QCOMPARE(doc.cellModel()->cellAt(row)->luaDiagnostics.first().column, 4);

        // A cell the parser rejects never reaches the linter: one problem, one
        // diagnostic, no second opinion about the same line.
        doc.cellModel()->applyInputDirect(row, QStringLiteral("local = 1"));
        QTRY_VERIFY_WITH_TIMEOUT(
            !doc.cellModel()->cellAt(row)->luaDiagnostics.isEmpty()
                && !doc.cellModel()->cellAt(row)->luaDiagnostics.first().message.contains(
                    QStringLiteral("W211")),
            15000);
        QCOMPARE(doc.cellModel()->cellAt(row)->luaDiagnostics.size(), 1);
#endif
    }

    void testLuaFormattingWarningsSettingReachesTheLinter()
    {
#ifdef Q_OS_WIN
        QSKIP("The fake luacheck is a POSIX shell script.");
#else
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString fake = dir.filePath(QStringLiteral("luacheck"));
        QFile script(fake);
        QVERIFY(script.open(QIODevice::WriteOnly | QIODevice::Truncate));
        script.write("#!/bin/sh\n"
                     "config=\"\"\nprevious=\"\"\n"
                     "for argument in \"$@\"; do\n"
                     "    if [ \"$previous\" = \"--config\" ]; then config=\"$argument\"; fi\n"
                     "    previous=\"$argument\"\n"
                     "done\n"
                     "cat > /dev/null\n"
                     "if grep -q '\"612\"' \"$config\" 2>/dev/null; then exit 0; fi\n"
                     "echo \"stdin:1:1: (W612) line contains trailing whitespace\"\n"
                     "exit 1\n");
        script.close();
        QVERIFY(QFile::setPermissions(fake, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                               | QFileDevice::ExeOwner));

        AppSettings settings;
        settings.setLuaLintEnabled(true);
        settings.setLuaHideFormattingWarnings(false);
        settings.setLuacheckPath(fake);
        QVERIFY(settings.luacheckAvailable());

        NotebookDocument doc(&settings);
        const QString luaId = doc.addLuaCell();
        const int row = doc.cellModel()->indexOfId(luaId);
        QVERIFY(row >= 0);
        doc.cellModel()->applyInputDirect(row, QStringLiteral("local x = 1   "));
        QTRY_VERIFY_WITH_TIMEOUT(
            !doc.cellModel()->cellAt(row)->luaDiagnostics.isEmpty()
                && doc.cellModel()->cellAt(row)->luaDiagnostics.first().message.contains(
                    QStringLiteral("W612")),
            15000);

        // Turning the default-on suppression back on rechecks the cell and drops the
        // formatting finding.
        settings.setLuaHideFormattingWarnings(true);
        QTRY_VERIFY_WITH_TIMEOUT(doc.cellModel()->cellAt(row)->luaDiagnostics.isEmpty(), 15000);
#endif
    }

    void testLuaCellFiles()
    {
        QTemporaryDir cellsRoot;
        QVERIFY(cellsRoot.isValid());
        AppSettings settings;
        settings.setLuaCellFilesDirectory(cellsRoot.path() + QStringLiteral("/cells"));

        QStringList opened;
        NotebookDocument doc(&settings);
        // A test must never launch an editor.
        doc.setLuaCellFileUrlOpener([&opened](const QUrl &url) {
            opened.append(url.toLocalFile());
            return true;
        });

        const QString luaId = doc.addLuaCell();
        const int row = doc.cellModel()->indexOfId(luaId);
        QVERIFY(row >= 0);
        QVERIFY(!doc.luaCellFileExists(luaId));

        doc.cellModel()->applyInputDirect(row, QStringLiteral("print(1)"));
        QVERIFY(doc.openLuaCellExternally(luaId));
        const QString path = doc.luaCellFilePath(luaId);
        QVERIFY(QFile::exists(path));
        QCOMPARE(opened.size(), 1);
        QCOMPARE(opened.first(), path);
        QCOMPARE(doc.luaCellFilesRevision() > 0, true);

        auto readText = [](const QString &filePath) {
            QFile file(filePath);
            if (!file.open(QIODevice::ReadOnly)) {
                return QString();
            }
            return QString::fromUtf8(file.readAll());
        };
        auto writeText = [](const QString &filePath, const QString &text) {
            QFile file(filePath);
            if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                return false;
            }
            return file.write(text.toUtf8()) == text.toUtf8().size();
        };
        // The file mirrors the cell exactly, with one trailing newline.
        QCOMPARE(readText(path), QStringLiteral("print(1)\n"));

        // Reloading an unchanged file is a no-op, not an undo entry.
        QVERIFY(doc.reloadLuaCellFromFile(luaId));
        QCOMPARE(doc.cellModel()->cellAt(row)->input, QStringLiteral("print(1)"));

        // An external edit is imported only when the user asks, and Undo
        // restores the previous cell text.
        QVERIFY(writeText(path, QStringLiteral("print(2)\n")));
        QVERIFY(doc.reloadLuaCellFromFile(luaId));
        QCOMPARE(doc.cellModel()->cellAt(row)->input, QStringLiteral("print(2)"));
        doc.undo();
        QCOMPARE(doc.cellModel()->cellAt(row)->input, QStringLiteral("print(1)"));
        doc.redo();
        QCOMPARE(doc.cellModel()->cellAt(row)->input, QStringLiteral("print(2)"));

        // A CRLF file saved on Windows imports as LF text, without rewriting the
        // file's bytes (which would change its inode/mtime and could clobber a
        // concurrent external save).
        QVERIFY(writeText(path, QStringLiteral("print(5)\r\n")));
        QVERIFY(doc.reloadLuaCellFromFile(luaId));
        QCOMPARE(doc.cellModel()->cellAt(row)->input, QStringLiteral("print(5)"));
        QCOMPARE(readText(path), QStringLiteral("print(5)\r\n"));

        // A cell edited since the last write is protected from a blind reload.
        doc.cellModel()->applyInputDirect(row, QStringLiteral("print(3)"));
        QVERIFY(writeText(path, QStringLiteral("print(4)\n")));
        QVERIFY(!doc.reloadLuaCellFromFile(luaId));
        QVERIFY(doc.luaCellReloadConflict(luaId));
        QVERIFY(!doc.lastError().isEmpty());
        QCOMPARE(doc.cellModel()->cellAt(row)->input, QStringLiteral("print(3)"));
        QVERIFY(doc.reloadLuaCellFromFile(luaId, true));
        QVERIFY(!doc.luaCellReloadConflict(luaId));
        QVERIFY2(doc.lastError().isEmpty(), qPrintable(doc.lastError()));
        QCOMPARE(doc.cellModel()->cellAt(row)->input, QStringLiteral("print(4)"));

        // A missing file is reported as an error, not as an edit conflict.
        QVERIFY(QFile::remove(path));
        QVERIFY(!doc.reloadLuaCellFromFile(luaId));
        QVERIFY(!doc.luaCellReloadConflict(luaId));
        QVERIFY(!doc.lastError().isEmpty());

        // A cell that no longer exists cannot be opened or reloaded, and removal
        // clears any reload-conflict state.
        doc.removeCell(doc.cellModel()->indexOfId(luaId));
        QVERIFY(!doc.luaCellReloadConflict(luaId));
        QVERIFY(!doc.openLuaCellExternally(luaId));
        QVERIFY(!doc.reloadLuaCellFromFile(luaId));
    }

    void testLuaCellFilesSurviveEditorCommandChange()
    {
        QTemporaryDir cellsRoot;
        QVERIFY(cellsRoot.isValid());
        AppSettings settings;
        settings.setLuaCellFilesDirectory(cellsRoot.path() + QStringLiteral("/cells/"));
        NotebookDocument doc(&settings);
        doc.setLuaCellFileUrlOpener([](const QUrl &) { return true; });
        const QString luaId = doc.addLuaCell();
        const int row = doc.cellModel()->indexOfId(luaId);
        doc.cellModel()->applyInputDirect(row, QStringLiteral("a = 1"));
        QVERIFY(doc.openLuaCellExternally(luaId));
        const QString path = doc.luaCellFilePath(luaId);
        QVERIFY(QFile::exists(path));

        // Changing only the editor command fires the same settings signal but
        // must not discard the active cell-file directory.
        settings.setLuaCellExternalEditorCommand(QStringLiteral("kate %f"));
        QCoreApplication::processEvents();
        QVERIFY2(QFile::exists(path), "Changing the editor command removed the cell file");

        // Automatic write-through still tracks the same file afterwards.
        doc.cellModel()->applyInputDirect(row, QStringLiteral("a = 2"));
        QTRY_VERIFY_WITH_TIMEOUT([&path]() {
            QFile file(path);
            return file.open(QIODevice::ReadOnly)
                && QString::fromUtf8(file.readAll()) == QStringLiteral("a = 2\n");
        }(), 5000);
    }

    void testLuaCellFileWriteThroughSkipsChangedFile()
    {
        QTemporaryDir cellsRoot;
        QVERIFY(cellsRoot.isValid());
        AppSettings settings;
        settings.setLuaCellFilesDirectory(cellsRoot.path() + QStringLiteral("/cells"));
        NotebookDocument doc(&settings);
        doc.setLuaCellFileUrlOpener([](const QUrl &) { return true; });
        const QString luaId = doc.addLuaCell();
        const int row = doc.cellModel()->indexOfId(luaId);
        QVERIFY(row >= 0);
        doc.cellModel()->applyInputDirect(row, QStringLiteral("print(1)"));
        QVERIFY(doc.openLuaCellExternally(luaId));
        const QString path = doc.luaCellFilePath(luaId);

        doc.cellModel()->applyInputDirect(row, QStringLiteral("print(2)"));
        // The debounced write-through must notice an external edit made before
        // it fires and refuse to overwrite it.
        {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QVERIFY(file.write("print(external)\n") > 0);
        }
        QTest::qWait(600);
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(file.readAll()), QStringLiteral("print(external)\n"));
        QCOMPARE(doc.cellModel()->cellAt(row)->input, QStringLiteral("print(2)"));
    }

    void testSecondDocumentCannotDeleteFirstWindowsLuaFiles()
    {
        QTemporaryDir cellsRoot;
        QTemporaryDir notebooks;
        QVERIFY(cellsRoot.isValid());
        QVERIFY(notebooks.isValid());
        AppSettings settings;
        settings.setLuaCellFilesDirectory(cellsRoot.path() + QStringLiteral("/cells"));

        NotebookDocument owner(&settings);
        owner.setLuaCellFileUrlOpener([](const QUrl &) { return true; });
        owner.setFilePath(notebooks.filePath(QStringLiteral("shared.smax")));
        const QString luaId = owner.addLuaCell();
        const int row = owner.cellModel()->indexOfId(luaId);
        owner.cellModel()->applyInputDirect(row, QStringLiteral("a = 1"));
        QVERIFY(owner.openLuaCellExternally(luaId));
        const QString path = owner.luaCellFilePath(luaId);
        QVERIFY(QFile::exists(path));

        {
            NotebookDocument bystander(&settings);
            bystander.setFilePath(notebooks.filePath(QStringLiteral("shared.smax")));
            // These const getters must not claim ownership of the directory.
            QCOMPARE(bystander.luaCellFilePath(luaId), path);
            QVERIFY(bystander.luaCellFileExists(luaId));
            QVERIFY(!bystander.openLuaCellExternally(luaId));
        }
        QVERIFY2(QFile::exists(path), "A non-owning document must not delete another window's files");
    }

    void testLuaCellFilesCleanedOnPageRemovalAndLoad()
    {
        QTemporaryDir cellsRoot;
        QVERIFY(cellsRoot.isValid());
        AppSettings settings;
        settings.setLuaCellFilesDirectory(cellsRoot.path() + QStringLiteral("/cells"));
        NotebookDocument doc(&settings);
        doc.setLuaCellFileUrlOpener([](const QUrl &) { return true; });
        const QString pageId = doc.addPage(QStringLiteral("Second"));
        QVERIFY(!pageId.isEmpty());
        const QString luaId = doc.addLuaCell();
        const int row = doc.cellModel()->indexOfId(luaId);
        doc.cellModel()->applyInputDirect(row, QStringLiteral("a = 1"));
        QVERIFY(doc.openLuaCellExternally(luaId));
        const QString path = doc.luaCellFilePath(luaId);
        QVERIFY(QFile::exists(path));

        const int secondPage = doc.pageIndexOfId(pageId);
        QVERIFY(secondPage > 0);
        QVERIFY(doc.removePage(secondPage));
        QVERIFY2(!QFile::exists(path), "Removing a page must remove its Lua cell files");

        // Loading replacement pages clears old tracking and files too.
        const QString luaId2 = doc.addLuaCell();
        const int row2 = doc.cellModel()->indexOfId(luaId2);
        doc.cellModel()->applyInputDirect(row2, QStringLiteral("b = 2"));
        QVERIFY(doc.openLuaCellExternally(luaId2));
        const QString path2 = doc.luaCellFilePath(luaId2);
        QVERIFY(QFile::exists(path2));
        QVector<SerializedPage> emptyPages;
        SerializedPage page;
        page.title = QStringLiteral("Fresh");
        page.cells.append(CellModel::createDefaultCell(CellType::Lua));
        emptyPages.append(page);
        doc.loadPages(emptyPages, QString());
        QVERIFY2(!QFile::exists(path2), "Loading pages must remove old Lua cell files");
    }

    void testLuaCellFilesOnAnotherPage()
    {
        QTemporaryDir cellsRoot;
        QVERIFY(cellsRoot.isValid());
        AppSettings settings;
        settings.setLuaCellFilesDirectory(cellsRoot.path() + QStringLiteral("/cells"));

        NotebookDocument doc(&settings);
        doc.setLuaCellFileUrlOpener([](const QUrl &) { return true; });

        const QString pageId = doc.addPage(QStringLiteral("Second"));
        QVERIFY(!pageId.isEmpty());
        const QString luaId = doc.addLuaCell();
        const int row = doc.cellModel()->indexOfId(luaId);
        QVERIFY(row >= 0);
        doc.cellModel()->applyInputDirect(row, QStringLiteral("return 1"));

        // Files are addressed by cell id across the whole document, so a cell
        // on a non-first page is no special case.
        QVERIFY(doc.openLuaCellExternally(luaId));
        QVERIFY(QFile::exists(doc.luaCellFilePath(luaId)));
        QCOMPARE(doc.pageIdOfCell(luaId), pageId);
    }

    void testLuaCellFilesFollowTheNotebookPath()
    {
        QTemporaryDir cellsRoot;
        QVERIFY(cellsRoot.isValid());
        QTemporaryDir notebooks;
        QVERIFY(notebooks.isValid());
        AppSettings settings;
        settings.setLuaCellFilesDirectory(cellsRoot.path() + QStringLiteral("/cells"));

        NotebookDocument doc(&settings);
        doc.setLuaCellFileUrlOpener([](const QUrl &) { return true; });
        doc.setFilePath(notebooks.filePath(QStringLiteral("first.smax")));
        const QString luaId = doc.addLuaCell();
        const int row = doc.cellModel()->indexOfId(luaId);
        doc.cellModel()->applyInputDirect(row, QStringLiteral("a = 1"));
        QVERIFY(doc.openLuaCellExternally(luaId));

        const QString firstDirectory = QFileInfo(doc.luaCellFilePath(luaId)).absolutePath();
        QVERIFY(firstDirectory.contains(QStringLiteral("first-")));

        // Saving under a new name gives the notebook a new identity, so it must
        // not keep writing into the directory named after the old file.
        doc.setFilePath(notebooks.filePath(QStringLiteral("second.smax")));
        const QString secondDirectory = QFileInfo(doc.luaCellFilePath(luaId)).absolutePath();
        QVERIFY(secondDirectory != firstDirectory);
        QVERIFY(secondDirectory.contains(QStringLiteral("second-")));

        // The previous directory is unlocked, so the startup sweep can reclaim
        // it even while this document is open.
        QVERIFY(doc.openLuaCellExternally(luaId));
        QVERIFY(QFile::exists(doc.luaCellFilePath(luaId)));
        QVERIFY(doc.clearLuaCellFiles() >= 0);
    }

    void testLuaCellFilesAreRemovedWithTheDocument()
    {
        QTemporaryDir cellsRoot;
        QVERIFY(cellsRoot.isValid());
        AppSettings settings;
        settings.setLuaCellFilesDirectory(cellsRoot.path() + QStringLiteral("/cells"));

        QString directory;
        {
            NotebookDocument doc(&settings);
            doc.setLuaCellFileUrlOpener([](const QUrl &) { return true; });
            const QString luaId = doc.addLuaCell();
            const int row = doc.cellModel()->indexOfId(luaId);
            doc.cellModel()->applyInputDirect(row, QStringLiteral("a = 1"));
            QVERIFY(doc.openLuaCellExternally(luaId));
            directory = QFileInfo(doc.luaCellFilePath(luaId)).absolutePath();
            QVERIFY(QDir(directory).exists());
        }
        // The per-notebook directory goes away with the document; the root
        // directory itself is kept.
        QVERIFY(!QDir(directory).exists());
        QVERIFY(QDir(cellsRoot.path() + QStringLiteral("/cells")).exists());
    }

    void testLuaCellEvaluationAndSymbols()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString luaId = doc.addLuaCell();
        const int row = doc.cellModel()->indexOfId(luaId);
        QVERIFY(row >= 0);
        doc.cellModel()->applyInputDirect(
            row, QStringLiteral("radius = 2.5\nsmax.set(\"label\", \"circle\")\nprint(\"done\")"));

        QSignalSpy spy(&doc, &NotebookDocument::cellEvaluationFinished);
        doc.evaluateCell(row);
        QTRY_VERIFY_WITH_TIMEOUT(spy.count() >= 1, 15000);
        QCOMPARE(spy.last().at(2).toBool(), true);

        const NotebookCell *cell = doc.cellModel()->cellAt(row);
        QVERIFY(cell);
        QCOMPARE(cell->executionCount, 1);
        QCOMPARE(cell->luaOutput, QStringLiteral("done\n"));
        QVERIFY(cell->luaHasValue);
        QVERIFY(cell->errorMessage.isEmpty());
        QVERIFY(!cell->busy);
        QVERIFY(doc.luaRunning());
        QVERIFY(!doc.luaBusy());

        const QVariantList shared = doc.sharedSymbols();
        auto findSymbol = [&shared](const QString &name) -> QVariantMap {
            for (const QVariant &entry : shared) {
                const QVariantMap map = entry.toMap();
                if (map.value(QStringLiteral("name")).toString() == name) {
                    return map;
                }
            }
            return {};
        };
        QCOMPARE(findSymbol(QStringLiteral("radius")).value(QStringLiteral("value")).toString(),
                 QStringLiteral("2.5"));
        QCOMPARE(findSymbol(QStringLiteral("label")).value(QStringLiteral("origin")).toString(),
                 QStringLiteral("lua"));
        QCOMPARE(doc.symbolsForCell(luaId).size(), 2);

        // Re-evaluating with no symbols drops the cell's owned entries.
        doc.cellModel()->applyInputDirect(row, QStringLiteral("local only = 1"));
        spy.clear();
        doc.evaluateCell(row);
        QTRY_VERIFY_WITH_TIMEOUT(spy.count() >= 1, 15000);
        QVERIFY(doc.symbolsForCell(luaId).isEmpty());
    }

    void testLuaFunctionsPublishedToSharedSymbols()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString luaId = doc.addLuaCell();
        const int row = doc.cellModel()->indexOfId(luaId);
        doc.cellModel()->applyInputDirect(
            row, QStringLiteral("function square(x) return x * x end"));

        QSignalSpy spy(&doc, &NotebookDocument::cellEvaluationFinished);
        doc.evaluateCell(row);
        QTRY_VERIFY_WITH_TIMEOUT(spy.count() >= 1, 15000);
        QCOMPARE(spy.last().at(2).toBool(), true);

        const QVariantList shared = doc.sharedSymbols();
        QCOMPARE(shared.size(), 1);
        const QVariantMap symbol = shared.first().toMap();
        QCOMPARE(symbol.value(QStringLiteral("name")).toString(), QStringLiteral("square"));
        QCOMPARE(symbol.value(QStringLiteral("value")).toString(),
                 QStringLiteral("function(x) return x * x end"));
        QCOMPARE(symbol.value(QStringLiteral("origin")).toString(), QStringLiteral("lua"));
        QCOMPARE(symbol.value(QStringLiteral("ownerCellId")).toString(), luaId);
        QVERIFY(symbol.value(QStringLiteral("isFunction")).toBool());

        // A later Lua cell can retrieve and call the published function through smax.get.
        const QString callerId = doc.addLuaCell();
        const int callerRow = doc.cellModel()->indexOfId(callerId);
        doc.cellModel()->applyInputDirect(
            callerRow, QStringLiteral("smax.set(\"answer\", smax.get(\"square\")(5))"));
        spy.clear();
        doc.evaluateCell(callerRow);
        QTRY_VERIFY_WITH_TIMEOUT(spy.count() >= 1, 15000);
        QCOMPARE(spy.last().at(2).toBool(), true);
        const QVariantList updated = doc.sharedSymbols();
        auto findValue = [&updated](const QString &name) -> QString {
            for (const QVariant &entry : std::as_const(updated)) {
                const QVariantMap map = entry.toMap();
                if (map.value(QStringLiteral("name")).toString() == name) {
                    return map.value(QStringLiteral("value")).toString();
                }
            }
            return {};
        };
        QCOMPARE(findValue(QStringLiteral("answer")), QStringLiteral("25"));

        // Re-evaluating the defining cell drops the function symbol again.
        doc.cellModel()->applyInputDirect(row, QStringLiteral("local only = 1"));
        spy.clear();
        doc.evaluateCell(row);
        QTRY_VERIFY_WITH_TIMEOUT(spy.count() >= 1, 15000);
        QVERIFY(doc.symbolsForCell(luaId).isEmpty());
    }

    void testLuaFunctionsCalledFromMathAndPlot()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString luaId = doc.addLuaCell();
        const int luaRow = doc.cellModel()->indexOfId(luaId);
        doc.cellModel()->applyInputDirect(
            luaRow, QStringLiteral("function square(x)\n"
                                   "  local result = x * x\n"
                                   "  return result\n"
                                   "end\n"
                                   "function tableSum(t) return t[1] + t[2] + t[3] end\n"
                                   "function braceLen(s) return #s end"));

        QSignalSpy evalSpy(&doc, &NotebookDocument::cellEvaluationFinished);
        doc.evaluateCell(luaRow);
        QTRY_VERIFY_WITH_TIMEOUT(evalSpy.count() >= 1, 15000);
        QCOMPARE(evalSpy.last().at(2).toBool(), true);

        if (!QStandardPaths::findExecutable(QStringLiteral("maxima")).isEmpty()) {
            const QString mathId = doc.addMathCell();
            const int mathRow = doc.cellModel()->indexOfId(mathId);
            doc.cellModel()->applyInputDirect(
                mathRow,
                QStringLiteral("${square(5)} + ${square(2)} + ${tableSum({1, 2, 3})} + ${braceLen(\"}\")}"));
            evalSpy.clear();
            doc.evaluateCell(mathRow);
            QTRY_VERIFY_WITH_TIMEOUT(evalSpy.count() >= 1, 30000);
            QCOMPARE(evalSpy.last().at(2).toBool(), true);
            const NotebookCell *mathCell = doc.cellModel()->cellAt(mathRow);
            QVERIFY(mathCell);
            QCOMPARE(mathCell->outputLinear, QStringLiteral("36"));

            // smax.set functions are resolved through the active registry entry.
            NotebookDocument setDoc(&settings);
            const QString setLuaId = setDoc.addLuaCell();
            const int setLuaRow = setDoc.cellModel()->indexOfId(setLuaId);
            setDoc.cellModel()->applyInputDirect(
                setLuaRow, QStringLiteral("smax.set(\"h\", function(x) return x * 3 end)"));
            QSignalSpy setEvalSpy(&setDoc, &NotebookDocument::cellEvaluationFinished);
            setDoc.evaluateCell(setLuaRow);
            QTRY_VERIFY_WITH_TIMEOUT(setEvalSpy.count() >= 1, 15000);
            QCOMPARE(setEvalSpy.last().at(2).toBool(), true);
            int setMathRow = setDoc.cellModel()->indexOfId(setDoc.addMathCell());
            setDoc.cellModel()->applyInputDirect(setMathRow, QStringLiteral("${h(5)}"));
            setEvalSpy.clear();
            setDoc.evaluateCell(setMathRow);
            QTRY_VERIFY_WITH_TIMEOUT(setEvalSpy.count() >= 1, 30000);
            QCOMPARE(setEvalSpy.last().at(2).toBool(), true);
            const NotebookCell *setMathCell = setDoc.cellModel()->cellAt(setMathRow);
            QVERIFY(setMathCell);
            QCOMPARE(setMathCell->outputLinear, QStringLiteral("15"));

            // Deleting the later writer reverts the active registry function
            // even though Lua's global still points at the later definition.
            NotebookDocument fallbackDoc(&settings);
            const QString firstLuaId = fallbackDoc.addLuaCell();
            const int firstLuaRow = fallbackDoc.cellModel()->indexOfId(firstLuaId);
            fallbackDoc.cellModel()->applyInputDirect(
                firstLuaRow, QStringLiteral("function f(x) return x + 1 end"));
            QSignalSpy fallbackSpy(&fallbackDoc, &NotebookDocument::cellEvaluationFinished);
            fallbackDoc.evaluateCell(firstLuaRow);
            QTRY_VERIFY_WITH_TIMEOUT(fallbackSpy.count() >= 1, 15000);
            QCOMPARE(fallbackSpy.last().at(2).toBool(), true);
            const QString secondLuaId = fallbackDoc.addLuaCell();
            const int secondLuaRow = fallbackDoc.cellModel()->indexOfId(secondLuaId);
            fallbackDoc.cellModel()->applyInputDirect(
                secondLuaRow, QStringLiteral("function f(x) return x * 10 end"));
            fallbackSpy.clear();
            fallbackDoc.evaluateCell(secondLuaRow);
            QTRY_VERIFY_WITH_TIMEOUT(fallbackSpy.count() >= 1, 15000);
            QCOMPARE(fallbackSpy.last().at(2).toBool(), true);
            fallbackDoc.removeCell(fallbackDoc.cellModel()->indexOfId(secondLuaId));
            int fallbackMathRow = fallbackDoc.cellModel()->indexOfId(fallbackDoc.addMathCell());
            fallbackDoc.cellModel()->applyInputDirect(
                fallbackMathRow, QStringLiteral("${f(5)}"));
            fallbackSpy.clear();
            fallbackDoc.evaluateCell(fallbackMathRow);
            QTRY_VERIFY_WITH_TIMEOUT(fallbackSpy.count() >= 1, 30000);
            QCOMPARE(fallbackSpy.last().at(2).toBool(), true);
            const NotebookCell *fallbackMathCell = fallbackDoc.cellModel()->cellAt(fallbackMathRow);
            QVERIFY(fallbackMathCell);
            QCOMPARE(fallbackMathCell->outputLinear, QStringLiteral("6"));
        }

        // Only ${f(args)} is accepted; Lua failures fail fast before Maxima.
        {
            NotebookDocument badDoc(&settings);
            const QString badLuaId = badDoc.addLuaCell();
            const int badLuaRow = badDoc.cellModel()->indexOfId(badLuaId);
            badDoc.cellModel()->applyInputDirect(
                badLuaRow, QStringLiteral("function fail(x)\n return x + nil\nend"));
            QSignalSpy badEvalSpy(&badDoc, &NotebookDocument::cellEvaluationFinished);
            badDoc.evaluateCell(badLuaRow);
            QTRY_VERIFY_WITH_TIMEOUT(badEvalSpy.count() >= 1, 15000);
            QCOMPARE(badEvalSpy.last().at(2).toBool(), true);

            int badMathRow = badDoc.cellModel()->indexOfId(badDoc.addMathCell());
            badDoc.cellModel()->applyInputDirect(badMathRow, QStringLiteral("${fail}(1)"));
            badEvalSpy.clear();
            badDoc.evaluateCell(badMathRow);
            QTRY_VERIFY_WITH_TIMEOUT(badEvalSpy.count() >= 1, 15000);
            QCOMPARE(badEvalSpy.last().at(2).toBool(), false);
            const NotebookCell *syntaxCell = badDoc.cellModel()->cellAt(badMathRow);
            QVERIFY(syntaxCell);
            QVERIFY2(syntaxCell->errorMessage.contains(QStringLiteral("must be called")),
                     qPrintable(syntaxCell->errorMessage));
            QVERIFY(!badDoc.maximaRunning());

            badMathRow = badDoc.cellModel()->indexOfId(badDoc.addMathCell());
            badDoc.cellModel()->applyInputDirect(badMathRow, QStringLiteral("${fail(1)}"));
            badEvalSpy.clear();
            badDoc.evaluateCell(badMathRow);
            QTRY_VERIFY_WITH_TIMEOUT(badEvalSpy.count() >= 1, 15000);
            QCOMPARE(badEvalSpy.last().at(2).toBool(), false);
            const NotebookCell *failedCell = badDoc.cellModel()->cellAt(badMathRow);
            QVERIFY(failedCell);
            QVERIFY2(failedCell->errorMessage.contains(QStringLiteral("fail")),
                     qPrintable(failedCell->errorMessage));
            QVERIFY(!failedCell->busy);
            QVERIFY(!badDoc.maximaRunning());

            // Non-finite Lua results are rejected instead of substituted.
            badDoc.cellModel()->applyInputDirect(
                badLuaRow, QStringLiteral("function badNum() return 0/0 end"));
            badEvalSpy.clear();
            badDoc.evaluateCell(badLuaRow);
            QTRY_VERIFY_WITH_TIMEOUT(badEvalSpy.count() >= 1, 15000);
            QCOMPARE(badEvalSpy.last().at(2).toBool(), true);
            badMathRow = badDoc.cellModel()->indexOfId(badDoc.addMathCell());
            badDoc.cellModel()->applyInputDirect(badMathRow, QStringLiteral("${badNum()}"));
            badEvalSpy.clear();
            badDoc.evaluateCell(badMathRow);
            QTRY_VERIFY_WITH_TIMEOUT(badEvalSpy.count() >= 1, 15000);
            QCOMPARE(badEvalSpy.last().at(2).toBool(), false);
            const NotebookCell *nonFiniteCell = badDoc.cellModel()->cellAt(badMathRow);
            QVERIFY(nonFiniteCell);
            QVERIFY2(nonFiniteCell->errorMessage.contains(QStringLiteral("finite")),
                     qPrintable(nonFiniteCell->errorMessage));
            QVERIFY(!badDoc.maximaRunning());

            // Malformed argument lists report the parser error.
            badMathRow = badDoc.cellModel()->indexOfId(badDoc.addMathCell());
            badDoc.cellModel()->applyInputDirect(badMathRow, QStringLiteral("${badNum(1, )}"));
            badEvalSpy.clear();
            badDoc.evaluateCell(badMathRow);
            QTRY_VERIFY_WITH_TIMEOUT(badEvalSpy.count() >= 1, 15000);
            QCOMPARE(badEvalSpy.last().at(2).toBool(), false);
            const NotebookCell *malformedCell = badDoc.cellModel()->cellAt(badMathRow);
            QVERIFY(malformedCell);
            QVERIFY2(malformedCell->errorMessage.contains(QStringLiteral("Empty argument")),
                     qPrintable(malformedCell->errorMessage));
            QVERIFY(!badDoc.maximaRunning());
        }

        if (QStandardPaths::findExecutable(QStringLiteral("gnuplot")).isEmpty()) {
            return;
        }
        NotebookDocument plotDoc(&settings);
        const QString plotLuaId = plotDoc.addLuaCell();
        const int plotLuaRow = plotDoc.cellModel()->indexOfId(plotLuaId);
        plotDoc.cellModel()->applyInputDirect(
            plotLuaRow, QStringLiteral("x = 4\n"
                                       "function scale(v)\n"
                                       "  local result = v * 2\n"
                                       "  return result\n"
                                       "end"));
        QSignalSpy plotEvalSpy(&plotDoc, &NotebookDocument::cellEvaluationFinished);
        plotDoc.evaluateCell(plotLuaRow);
        QTRY_VERIFY_WITH_TIMEOUT(plotEvalSpy.count() >= 1, 15000);
        QCOMPARE(plotEvalSpy.last().at(2).toBool(), true);

        const QString plotId = plotDoc.addPlotCell();
        const int plotRow = plotDoc.cellModel()->indexOfId(plotId);
        plotDoc.cellModel()->updatePlotField(plotRow, QStringLiteral("expressions"),
                                             QStringLiteral("${ scale(x) } * x"));
        QSignalSpy plotSpy(&plotDoc, &NotebookDocument::plotUpdated);
        plotDoc.renderPlotCell(plotRow);
        QTRY_VERIFY_WITH_TIMEOUT(plotSpy.count() >= 1, 30000);
        NotebookCell *plotCell = plotDoc.cellModel()->mutableCellAt(plotRow);
        QVERIFY(plotCell);
        QVERIFY(!plotCell->plotBusy);
        QVERIFY2(plotCell->plotError.isEmpty(), qPrintable(plotCell->plotError));
        QCOMPARE(plotCell->plotResolvedPlaceholders.value(QStringLiteral("scale(x)")),
                 QStringLiteral("8"));
        QVERIFY2(plotCell->plotGeneratedScript.contains(QStringLiteral("8 * x")),
                 qPrintable(plotCell->plotGeneratedScript));
        const QVariantList chips = plotDoc.plotPlaceholderInfo(plotRow);
        QCOMPARE(chips.size(), 1);
        const QVariantMap chip = chips.first().toMap();
        QCOMPARE(chip.value(QStringLiteral("found")).toBool(), true);
        QCOMPARE(chip.value(QStringLiteral("origin")).toString(), QStringLiteral("lua"));
        QCOMPARE(chip.value(QStringLiteral("value")).toString(), QStringLiteral("8"));
        QCOMPARE(chip.value(QStringLiteral("ownerCellId")).toString(), plotLuaId);
        QVERIFY(!plotDoc.maximaRunning());

        plotDoc.cellModel()->updatePlotField(plotRow, QStringLiteral("expressions"),
                                             QStringLiteral("${scale}(x)"));
        plotSpy.clear();
        plotDoc.renderPlotCell(plotRow);
        QTRY_VERIFY_WITH_TIMEOUT(plotSpy.count() >= 1, 15000);
        plotCell = plotDoc.cellModel()->mutableCellAt(plotRow);
        QVERIFY(plotCell);
        QVERIFY(!plotCell->plotBusy);
        QVERIFY2(plotCell->plotError.contains(QStringLiteral("must be called")),
                 qPrintable(plotCell->plotError));
        QVERIFY(!plotDoc.maximaRunning());

        plotDoc.cellModel()->updatePlotField(plotRow, QStringLiteral("expressions"),
                                             QStringLiteral("${scale(1, )} * x"));
        plotSpy.clear();
        plotDoc.renderPlotCell(plotRow);
        QTRY_VERIFY_WITH_TIMEOUT(plotSpy.count() >= 1, 15000);
        plotCell = plotDoc.cellModel()->mutableCellAt(plotRow);
        QVERIFY(plotCell);
        QVERIFY2(plotCell->plotError.contains(QStringLiteral("Empty argument")),
                 qPrintable(plotCell->plotError));
        QVERIFY(!plotDoc.maximaRunning());
    }

    void testLuaReevaluationReclaimsSharedSymbol()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString firstId = doc.addLuaCell();
        const int firstRow = doc.cellModel()->indexOfId(firstId);
        doc.cellModel()->applyInputDirect(firstRow, QStringLiteral("x = 2"));

        const QString secondId = doc.addLuaCell();
        const int secondRow = doc.cellModel()->indexOfId(secondId);
        doc.cellModel()->applyInputDirect(secondRow, QStringLiteral("x = 10"));

        QSignalSpy evalSpy(&doc, &NotebookDocument::cellEvaluationFinished);
        auto activeSymbol = [&doc]() -> QVariantMap {
            const QVariantList symbols = doc.sharedSymbols();
            return symbols.isEmpty() ? QVariantMap{} : symbols.first().toMap();
        };

        doc.evaluateCell(firstRow);
        QTRY_VERIFY_WITH_TIMEOUT(evalSpy.count() >= 1, 15000);
        evalSpy.clear();
        doc.evaluateCell(secondRow);
        QTRY_VERIFY_WITH_TIMEOUT(evalSpy.count() >= 1, 15000);
        QCOMPARE(activeSymbol().value(QStringLiteral("value")).toString(), QStringLiteral("10"));
        QCOMPARE(activeSymbol().value(QStringLiteral("ownerCellId")).toString(), secondId);

        // Re-evaluating the first cell executes last, so it must become the
        // active writer even though its value did not change.
        evalSpy.clear();
        doc.evaluateCell(firstRow);
        QTRY_VERIFY_WITH_TIMEOUT(evalSpy.count() >= 1, 15000);
        QCOMPARE(activeSymbol().value(QStringLiteral("value")).toString(), QStringLiteral("2"));
        QCOMPARE(activeSymbol().value(QStringLiteral("ownerCellId")).toString(), firstId);
    }

    void testRestartLuaClearsBusyAndReportsCancellation()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString luaId = doc.addLuaCell();
        const int row = doc.cellModel()->indexOfId(luaId);
        doc.cellModel()->applyInputDirect(row, QStringLiteral("while true do end"));

        QSignalSpy spy(&doc, &NotebookDocument::cellEvaluationFinished);
        doc.evaluateCell(row);
        QTRY_VERIFY_WITH_TIMEOUT(doc.luaBusy(), 5000);
        doc.restartLua();
        QTRY_VERIFY(!doc.cellModel()->cellAt(row)->busy);
        QTRY_VERIFY_WITH_TIMEOUT(spy.count() >= 1, 5000);
        QCOMPARE(spy.last().at(2).toBool(), false);
        QVERIFY(!doc.luaRunning());
    }

    void testLuaInterruptAndRecovery()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString luaId = doc.addLuaCell();
        const int row = doc.cellModel()->indexOfId(luaId);
        doc.cellModel()->applyInputDirect(row, QStringLiteral("while true do end"));

        QSignalSpy spy(&doc, &NotebookDocument::cellEvaluationFinished);
        doc.evaluateCell(row);
        QTRY_VERIFY_WITH_TIMEOUT(doc.luaBusy(), 5000);
        doc.interruptEvaluation();
        QTRY_VERIFY_WITH_TIMEOUT(spy.count() >= 1, 15000);
        QCOMPARE(spy.last().at(2).toBool(), false);
        QVERIFY(!doc.cellModel()->cellAt(row)->busy);
        QVERIFY(!doc.cellModel()->cellAt(row)->errorMessage.isEmpty());

        doc.cellModel()->applyInputDirect(row, QStringLiteral("1 + 1"));
        spy.clear();
        doc.evaluateCell(row);
        QTRY_VERIFY_WITH_TIMEOUT(spy.count() >= 1, 15000);
        QCOMPARE(spy.last().at(2).toBool(), true);
        QCOMPARE(doc.cellModel()->cellAt(row)->luaOutput, QStringLiteral("2"));
    }

    void testMathUnknownPlaceholderFailsFast()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString mathId = doc.addMathCell();
        const int row = doc.cellModel()->indexOfId(mathId);
        doc.cellModel()->applyInputDirect(row, QStringLiteral("x + ${missing}"));

        QSignalSpy spy(&doc, &NotebookDocument::cellEvaluationFinished);
        doc.evaluateCell(row);
        QTRY_VERIFY_WITH_TIMEOUT(spy.count() >= 1, 5000);
        QCOMPARE(spy.last().at(2).toBool(), false);
        const NotebookCell *cell = doc.cellModel()->cellAt(row);
        QVERIFY2(cell->errorMessage.contains(QStringLiteral("Unknown symbol")),
                 qPrintable(cell->errorMessage));
        QVERIFY(!cell->busy);
        QVERIFY(!doc.maximaRunning());
    }

    void testPlotPlaceholderInfoAndRegistryResolution()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("gnuplot")).isEmpty()) {
            QSKIP("gnuplot is not installed");
        }
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString luaId = doc.addLuaCell();
        const int luaRow = doc.cellModel()->indexOfId(luaId);
        doc.cellModel()->applyInputDirect(luaRow, QStringLiteral("k = 7"));
        QSignalSpy evalSpy(&doc, &NotebookDocument::cellEvaluationFinished);
        doc.evaluateCell(luaRow);
        QTRY_VERIFY_WITH_TIMEOUT(evalSpy.count() >= 1, 15000);

        const QString plotId = doc.addPlotCell();
        const int plotRow = doc.cellModel()->indexOfId(plotId);
        doc.cellModel()->updatePlotField(plotRow, QStringLiteral("expressions"),
                                         QStringLiteral("${k} * x"));

        const QVariantList info = doc.plotPlaceholderInfo(plotRow);
        QCOMPARE(info.size(), 1);
        const QVariantMap chip = info.first().toMap();
        QCOMPARE(chip.value(QStringLiteral("name")).toString(), QStringLiteral("k"));
        QCOMPARE(chip.value(QStringLiteral("found")).toBool(), true);
        QCOMPARE(chip.value(QStringLiteral("origin")).toString(), QStringLiteral("lua"));
        QCOMPARE(chip.value(QStringLiteral("value")).toString(), QStringLiteral("7"));
        QCOMPARE(chip.value(QStringLiteral("ownerCellId")).toString(), luaId);
        QVERIFY(chip.value(QStringLiteral("tooltip")).toString().contains(QStringLiteral("Lua")));

        QSignalSpy plotSpy(&doc, &NotebookDocument::plotUpdated);
        doc.renderPlotCell(plotRow);
        QTRY_VERIFY_WITH_TIMEOUT(plotSpy.count() >= 1, 20000);
        QCOMPARE(doc.cellModel()->cellAt(plotRow)->plotResolvedPlaceholders.value(QStringLiteral("k")),
                 QStringLiteral("7"));
        QVERIFY(!doc.maximaRunning());
    }

    void testSequentialEvaluatePageLuaThenPlot()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("gnuplot")).isEmpty()) {
            QSKIP("gnuplot is not installed");
        }
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString luaId = doc.addLuaCell();
        const int luaRow = doc.cellModel()->indexOfId(luaId);
        doc.cellModel()->applyInputDirect(luaRow, QStringLiteral("k = 7"));

        const QString plotId = doc.addPlotCell();
        const int plotRow = doc.cellModel()->indexOfId(plotId);
        doc.cellModel()->updatePlotField(plotRow, QStringLiteral("expressions"),
                                         QStringLiteral("${k} * x"));

        QSignalSpy evalSpy(&doc, &NotebookDocument::cellEvaluationFinished);
        QSignalSpy plotSpy(&doc, &NotebookDocument::plotUpdated);
        doc.evaluatePageForRequest(0, QStringLiteral("page-request"));
        QTRY_VERIFY_WITH_TIMEOUT(evalSpy.count() >= 1, 15000);
        QTRY_VERIFY_WITH_TIMEOUT(plotSpy.count() >= 1, 20000);
        QCOMPARE(doc.cellModel()->cellAt(plotRow)->plotResolvedPlaceholders.value(QStringLiteral("k")),
                 QStringLiteral("7"));
        QVERIFY(!doc.maximaRunning());
    }

    void testSequentialEvaluateAllLuaMathPlot()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("gnuplot")).isEmpty()
            || QStandardPaths::findExecutable(QStringLiteral("maxima")).isEmpty()) {
            QSKIP("gnuplot or maxima is not installed");
        }
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString luaId = doc.addLuaCell();
        const int luaRow = doc.cellModel()->indexOfId(luaId);
        doc.cellModel()->applyInputDirect(luaRow, QStringLiteral("k = 7"));

        const QString mathId = doc.addMathCell();
        const int mathRow = doc.cellModel()->indexOfId(mathId);
        doc.cellModel()->applyInputDirect(mathRow, QStringLiteral("${k} + 1"));

        const QString plotId = doc.addPlotCell();
        const int plotRow = doc.cellModel()->indexOfId(plotId);
        doc.cellModel()->updatePlotField(plotRow, QStringLiteral("expressions"),
                                         QStringLiteral("${k} * x"));

        QSignalSpy evalSpy(&doc, &NotebookDocument::cellEvaluationFinished);
        QSignalSpy plotSpy(&doc, &NotebookDocument::plotUpdated);
        doc.evaluateAllForRequest(QStringLiteral("all-request"));
        QTRY_VERIFY_WITH_TIMEOUT(evalSpy.count() >= 2, 30000);
        QTRY_VERIFY_WITH_TIMEOUT(plotSpy.count() >= 1, 30000);
        QCOMPARE(doc.cellModel()->cellAt(mathRow)->outputLinear, QStringLiteral("8"));
        QCOMPARE(doc.cellModel()->cellAt(plotRow)->plotResolvedPlaceholders.value(QStringLiteral("k")),
                 QStringLiteral("7"));
        QVERIFY(doc.symbolsForCell(luaId).size() == 1);
        QVERIFY(doc.symbolsForCell(mathId).isEmpty());
    }

    void testPlotPlaceholderFallsBackToMaxima()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("gnuplot")).isEmpty()
            || QStandardPaths::findExecutable(QStringLiteral("maxima")).isEmpty()) {
            QSKIP("gnuplot or maxima is not installed");
        }
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString plotId = doc.addPlotCell();
        const int plotRow = doc.cellModel()->indexOfId(plotId);
        doc.cellModel()->updatePlotField(plotRow, QStringLiteral("expressions"),
                                         QStringLiteral("${2 + 3} * x"));

        QSignalSpy plotSpy(&doc, &NotebookDocument::plotUpdated);
        doc.renderPlotCell(plotRow);
        QTRY_VERIFY_WITH_TIMEOUT(plotSpy.count() >= 1, 30000);
        QCOMPARE(doc.cellModel()->cellAt(plotRow)->plotResolvedPlaceholders.value(QStringLiteral("2 + 3")),
                 QStringLiteral("5"));
    }

    void testClearOutputsPreservesLuaSymbolsAndRestartMaximaKeepsThem()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString luaId = doc.addLuaCell();
        const int row = doc.cellModel()->indexOfId(luaId);
        doc.cellModel()->applyInputDirect(row, QStringLiteral("a = 1\nprint(\"out\")"));
        QSignalSpy spy(&doc, &NotebookDocument::cellEvaluationFinished);
        doc.evaluateCell(row);
        QTRY_VERIFY_WITH_TIMEOUT(spy.count() >= 1, 15000);
        QCOMPARE(doc.sharedSymbols().size(), 1);

        doc.clearOutputs();
        QCOMPARE(doc.cellModel()->cellAt(row)->luaOutput, QString());
        QVERIFY(!doc.cellModel()->cellAt(row)->luaHasValue);
        QCOMPARE(doc.cellModel()->cellAt(row)->executionCount, 0);
        QCOMPARE(doc.sharedSymbols().size(), 1);

        doc.undo();
        QCOMPARE(doc.cellModel()->cellAt(row)->luaOutput, QStringLiteral("out\n"));
        QCOMPARE(doc.cellModel()->cellAt(row)->executionCount, 1);

        doc.restartMaxima();
        QCOMPARE(doc.sharedSymbols().size(), 1);
    }

    void testPlotViewTransformations()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString plotId = doc.addPlotCell();
        const int row = doc.cellModel()->indexOfId(plotId);
        QVERIFY(row >= 0);

        const PlotSpec initial = doc.cellModel()->cellAt(row)->plot;
        doc.zoomPlotCell(row, 0.5);
        const PlotSpec zoomed = doc.cellModel()->cellAt(row)->plot;
        QVERIFY(zoomed.xMax - zoomed.xMin < initial.xMax - initial.xMin);
        QVERIFY(!zoomed.autoX);
        QCOMPARE((zoomed.xMin + zoomed.xMax) / 2.0, (initial.xMin + initial.xMax) / 2.0);
        doc.undo();
        QCOMPARE(doc.cellModel()->cellAt(row)->plot.xMin, initial.xMin);
        QCOMPARE(doc.cellModel()->cellAt(row)->plot.xMax, initial.xMax);

        doc.zoomPlotCell(row, 2.0);
        const PlotSpec wide = doc.cellModel()->cellAt(row)->plot;
        QVERIFY(wide.xMax - wide.xMin > initial.xMax - initial.xMin);
        doc.undo();

        const QString beforeNoop = doc.cellModel()->cellAt(row)->plot.expressions;
        doc.zoomPlotCell(row, 0.0);
        doc.zoomPlotCell(row, -1.0);
        QCOMPARE(doc.cellModel()->cellAt(row)->plot.expressions, beforeNoop);

        // Pan shifts the range by the requested fraction of the span.
        doc.cellModel()->updatePlotField(row, QStringLiteral("autoY"), false);
        const PlotSpec panBase = doc.cellModel()->cellAt(row)->plot;
        doc.panPlotCell(row, 0.25, -0.1);
        const PlotSpec panned = doc.cellModel()->cellAt(row)->plot;
        QCOMPARE(panned.xMin, panBase.xMin + 0.25 * (panBase.xMax - panBase.xMin));
        QCOMPARE(panned.xMax, panBase.xMax + 0.25 * (panBase.xMax - panBase.xMin));
        QCOMPARE(panned.yMin, panBase.yMin - 0.1 * (panBase.yMax - panBase.yMin));
        QCOMPARE(panned.yMax, panBase.yMax - 0.1 * (panBase.yMax - panBase.yMin));
        doc.undo();

        // Parametric mode still zooms/pans the X range (t range is preserved).
        doc.cellModel()->updatePlotField(row, QStringLiteral("mode"), QStringLiteral("parametric"));
        const PlotSpec parametric = doc.cellModel()->cellAt(row)->plot;
        doc.zoomPlotCell(row, 0.5);
        QVERIFY(doc.cellModel()->cellAt(row)->plot.xMax - doc.cellModel()->cellAt(row)->plot.xMin
                < parametric.xMax - parametric.xMin);
        QCOMPARE(doc.cellModel()->cellAt(row)->plot.tMin, parametric.tMin);
        QCOMPARE(doc.cellModel()->cellAt(row)->plot.tMax, parametric.tMax);
        doc.undo();

        // 3D rotation clamps X and wraps Z.
        doc.cellModel()->updatePlotField(row, QStringLiteral("mode"), QStringLiteral("plot3d"));
        doc.cellModel()->updatePlotField(row, QStringLiteral("viewRotX"), 170.0);
        doc.cellModel()->updatePlotField(row, QStringLiteral("viewRotZ"), 10.0);
        doc.rotatePlot3D(row, 30.0, 20.0);
        QCOMPARE(doc.cellModel()->cellAt(row)->plot.viewRotX, 175.0);
        QCOMPARE(doc.cellModel()->cellAt(row)->plot.viewRotZ, 30.0);
        doc.undo();
        doc.rotatePlot3D(row, -200.0, -40.0);
        QCOMPARE(doc.cellModel()->cellAt(row)->plot.viewRotX, 5.0);
        QCOMPARE(doc.cellModel()->cellAt(row)->plot.viewRotZ, 330.0);
        doc.undo();

        // Reset restores defaults and is undoable.
        doc.cellModel()->updatePlotField(row, QStringLiteral("xMin"), -3.0);
        doc.cellModel()->updatePlotField(row, QStringLiteral("viewRotX"), 120.0);
        doc.resetPlotView(row);
        QCOMPARE(doc.cellModel()->cellAt(row)->plot.xMin, -10.0);
        QCOMPARE(doc.cellModel()->cellAt(row)->plot.viewRotX, 60.0);
        doc.undo();
        QCOMPARE(doc.cellModel()->cellAt(row)->plot.xMin, -3.0);

        // Out-of-bounds / non-plot rows are safe no-ops.
        doc.zoomPlotCell(-1, 0.5);
        doc.zoomPlotCell(99, 0.5);
        doc.panPlotCell(-1, 0.1, 0.1);
        doc.resetPlotView(99);
        doc.rotatePlot3D(99, 1.0, 1.0);
        const QString mdId = doc.addMarkdownCell();
        const int mdRow = doc.cellModel()->indexOfId(mdId);
        doc.zoomPlotCell(mdRow, 0.5);
        doc.panPlotCell(mdRow, 0.5, 0.5);
        doc.resetPlotView(mdRow);
        doc.rotatePlot3D(mdRow, 1.0, 1.0);
    }

    void testImageStaticHelpers()
    {
        QCOMPARE(NotebookDocument::detectImageMimeType(QString(), QByteArray("\x89PNG\r\n\x1a\n", 8)),
                 QStringLiteral("image/png"));
        QCOMPARE(NotebookDocument::detectImageMimeType(QString(), QByteArray("\xFF\xD8\xFF", 3)),
                 QStringLiteral("image/jpeg"));
        QCOMPARE(NotebookDocument::detectImageMimeType(QString(), QByteArray("GIF89a")),
                 QStringLiteral("image/gif"));
        QCOMPARE(NotebookDocument::detectImageMimeType(QString(), QByteArray("RIFFxxxxWEBP")),
                 QStringLiteral("image/webp"));
        QCOMPARE(NotebookDocument::detectImageMimeType(QString(), QByteArray("BM")),
                 QStringLiteral("image/bmp"));
        QCOMPARE(NotebookDocument::detectImageMimeType(QString(), QByteArray("<svg xmlns=\"http://www.w3.org/2000/svg\"/>")),
                 QStringLiteral("image/svg+xml"));
        QCOMPARE(NotebookDocument::detectImageMimeType(QString(), QByteArray("<?xml version=\"1.0\"?><svg></svg>")),
                 QStringLiteral("image/svg+xml"));

        QCOMPARE(NotebookDocument::detectImageMimeType(QStringLiteral("a.png")), QStringLiteral("image/png"));
        QCOMPARE(NotebookDocument::detectImageMimeType(QStringLiteral("a.jpg")), QStringLiteral("image/jpeg"));
        QCOMPARE(NotebookDocument::detectImageMimeType(QStringLiteral("a.jpeg")), QStringLiteral("image/jpeg"));
        QCOMPARE(NotebookDocument::detectImageMimeType(QStringLiteral("a.svg")), QStringLiteral("image/svg+xml"));
        QCOMPARE(NotebookDocument::detectImageMimeType(QStringLiteral("a.webp")), QStringLiteral("image/webp"));
        QCOMPARE(NotebookDocument::detectImageMimeType(QStringLiteral("a.gif")), QStringLiteral("image/gif"));
        QCOMPARE(NotebookDocument::detectImageMimeType(QStringLiteral("a.bmp")), QStringLiteral("image/bmp"));
        QVERIFY(NotebookDocument::detectImageMimeType(QStringLiteral("a.xyz"), QByteArray("nonsense")).isEmpty());

        for (const auto &mime : {QStringLiteral("image/png"), QStringLiteral("image/jpeg"),
                                 QStringLiteral("image/svg+xml"), QStringLiteral("image/webp"),
                                 QStringLiteral("image/gif"), QStringLiteral("image/bmp")}) {
            QVERIFY(NotebookDocument::isSupportedImageMimeType(mime));
        }
        QVERIFY(!NotebookDocument::isSupportedImageMimeType(QStringLiteral("application/pdf")));
        QVERIFY(!NotebookDocument::isSupportedImageMimeType(QStringLiteral("text/plain")));
        QVERIFY(!NotebookDocument::isSupportedImageMimeType(QString()));

        QCOMPARE(NotebookDocument::extensionForMimeType(QStringLiteral("image/png")), QStringLiteral("png"));
        QCOMPARE(NotebookDocument::extensionForMimeType(QStringLiteral("image/jpeg")), QStringLiteral("jpg"));
        QCOMPARE(NotebookDocument::extensionForMimeType(QStringLiteral("image/svg+xml")), QStringLiteral("svg"));
        QCOMPARE(NotebookDocument::extensionForMimeType(QStringLiteral("image/webp")), QStringLiteral("webp"));
        QCOMPARE(NotebookDocument::extensionForMimeType(QStringLiteral("image/gif")), QStringLiteral("gif"));
        QCOMPARE(NotebookDocument::extensionForMimeType(QStringLiteral("image/bmp")), QStringLiteral("bmp"));
        QCOMPARE(NotebookDocument::extensionForMimeType(QStringLiteral("application/pdf")), QStringLiteral("png"));

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString notebookPath = dir.filePath(QStringLiteral("book.smax"));
        QCOMPARE(NotebookDocument::resolveImagePath(QStringLiteral("images/a.png"), notebookPath),
                 QDir::cleanPath(dir.filePath(QStringLiteral("images/a.png"))));
        QTemporaryDir externalDir;
        QVERIFY(externalDir.isValid());
        const QString absImgPath = QDir::cleanPath(externalDir.filePath(QStringLiteral("a.png")));
        QCOMPARE(NotebookDocument::resolveImagePath(absImgPath, notebookPath), absImgPath);
        QCOMPARE(NotebookDocument::resolveImagePath(QStringLiteral("a.png"), QString()),
                 QDir::cleanPath(QFileInfo(QStringLiteral("a.png")).absoluteFilePath()));
        QCOMPARE(NotebookDocument::makeStoredImagePath(dir.filePath(QStringLiteral("images/a.png")), notebookPath),
                 QStringLiteral("images/a.png"));
        QCOMPARE(NotebookDocument::makeStoredImagePath(absImgPath, QString()), absImgPath);
    }

    void testImageCellErrorsClipboardAndRefresh()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString id = doc.addImageCell();
        const int row = doc.cellModel()->indexOfId(id);

        QVERIFY(!doc.setImageFromFile(row, QStringLiteral("/nonexistent/img.png"), true));
        QVERIFY(!doc.lastError().isEmpty());

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString textPath = dir.filePath(QStringLiteral("not-image.txt"));
        {
            QFile f(textPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("this is not an image");
        }
        QVERIFY(!doc.setImageFromFile(row, textPath, true));
        QVERIFY(!doc.setImageFromUrl(row, QUrl(QStringLiteral("https://example.com/a.png")), true));
        QVERIFY(!doc.exportImageCell(row, dir.filePath(QStringLiteral("out.png"))));

        const QString pngPath = writeTempPng(dir);
        QVERIFY(!pngPath.isEmpty());
        QVERIFY(doc.setImageFromFile(row, pngPath, true));
        QTRY_COMPARE(doc.cellModel()->cellAt(row)->imageNaturalWidth, 2);
        QTRY_COMPARE(doc.cellModel()->cellAt(row)->imageNaturalHeight, 2);
        QVERIFY(doc.copyImageCellToClipboard(row));
        QVERIFY(QGuiApplication::clipboard()->mimeData()->hasImage());

        const QString secondId = doc.addImageCell();
        const int secondRow = doc.cellModel()->indexOfId(secondId);
        QVERIFY(doc.pasteImageFromClipboard(secondRow));
        QTRY_COMPARE(doc.cellModel()->cellAt(secondRow)->imageNaturalWidth, 2);
        QTRY_COMPARE(doc.cellModel()->cellAt(secondRow)->imageNaturalHeight, 2);
        QCOMPARE(doc.cellModel()->cellAt(secondRow)->image.mimeType, QStringLiteral("image/png"));

        // Linked cells refresh without marking the document dirty.
        QVERIFY(doc.setImageFromFile(row, pngPath, false));
        doc.setDirty(false);
        doc.refreshAllImageCells();
        QVERIFY(!doc.isDirty());
        QCOMPARE(doc.cellModel()->cellAt(row)->imageError, QString());
        QVERIFY(doc.cellModel()->cellAt(row)->imagePreviewPath.endsWith(QStringLiteral("img.png")));
    }

    void testLatexDocumentOperations()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        QCOMPARE(doc.latexFallbackText(QStringLiteral("$$x^2$$")), QStringLiteral("x^2"));
        QCOMPARE(doc.latexFallbackText(QStringLiteral("\\[a+b\\]")), QStringLiteral("a+b"));

        const QString id = doc.addLatexCell();
        const int row = doc.cellModel()->indexOfId(id);
        QSignalSpy allowedSpy(&doc, &NotebookDocument::externalLatexAllowedChanged);
        doc.requireLatexTrust();
        QVERIFY(!doc.externalLatexAllowed());
        QCOMPARE(allowedSpy.count(), 1);
        doc.trustExternalLatex();
        QVERIFY(doc.externalLatexAllowed());
        QCOMPARE(allowedSpy.count(), 2);

        settings.setUsePdflatex(false);
        QSignalSpy latexSpy(&doc, &NotebookDocument::latexUpdated);
        doc.renderAllLatexCells();
        QVERIFY(doc.cellModel()->cellAt(row)->latexFallback);
        QVERIFY(latexSpy.count() >= 1);

        QSignalSpy errorSpy(&doc, &NotebookDocument::lastErrorChanged);
        doc.clearLastError();
        QCOMPARE(doc.lastError(), QString());
        // Trigger a public error path on an empty image cell.
        const QString imageId = doc.addImageCell();
        const int imageRow = doc.cellModel()->indexOfId(imageId);
        QTemporaryDir imageDir;
        QVERIFY(imageDir.isValid());
        QVERIFY(!doc.exportImageCell(imageRow, imageDir.filePath(QStringLiteral("x.png"))));
        QVERIFY(errorSpy.count() >= 1);
        doc.clearLastError();
        QCOMPARE(doc.lastError(), QString());
    }

    void testHelpQueryAndCellTypeDispatch()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);

        const QString mathId = doc.addMathCell();
        const int mathRow = doc.cellModel()->indexOfId(mathId);
        doc.cellModel()->updateInput(mathRow, QStringLiteral("? integrate"));
        QSignalSpy helpSpy(&doc, &NotebookDocument::helpLookupRequested);
        QSignalSpy finishedSpy(&doc, &NotebookDocument::cellEvaluationFinished);
        doc.evaluateCell(mathRow);
        QCOMPARE(helpSpy.count(), 1);
        QCOMPARE(helpSpy.first().at(0).toString(), QStringLiteral("integrate"));
        QCOMPARE(helpSpy.first().at(1).toBool(), true);
        QCOMPARE(finishedSpy.count(), 1);
        QCOMPARE(finishedSpy.first().at(0).toString(), mathId);
        QVERIFY(!finishedSpy.first().at(1).toString().isEmpty());
        QCOMPARE(finishedSpy.first().at(2).toBool(), true);

        doc.cellModel()->updateInput(mathRow, QStringLiteral("?? plot"));
        doc.evaluateCell(mathRow);
        QCOMPARE(helpSpy.count(), 2);
        QCOMPARE(helpSpy.at(1).at(0).toString(), QStringLiteral("plot"));
        QCOMPARE(helpSpy.at(1).at(1).toBool(), false);

        // Empty math cell clears error/busy without hanging.
        doc.cellModel()->updateInput(mathRow, QString());
        doc.evaluateCell(mathRow);
        QTRY_VERIFY(!doc.cellModel()->cellAt(mathRow)->busy);

        const QString mdId = doc.addMarkdownCell();
        const int mdRow = doc.cellModel()->indexOfId(mdId);
        QVERIFY(doc.cellModel()->cellAt(mdRow)->editing);
        doc.evaluateCell(mdRow);
        QVERIFY(!doc.cellModel()->cellAt(mdRow)->editing);

        doc.evaluateCell(-1);
        doc.evaluateCell(99);
    }

    void testHelpersAndUndoStackControl()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        QVERIFY(NotebookDocument::isExpressionRequestId(QStringLiteral("mcp-123")));
        QVERIFY(!NotebookDocument::isExpressionRequestId(QStringLiteral("b3f0c0de-0000-4000-8000-000000000000")));

        doc.addMathCell();
        doc.addMathCell();
        QVERIFY(doc.canUndo());
        doc.undo();
        QVERIFY(doc.canRedo());
        QSignalSpy undoSpy(&doc, &NotebookDocument::undoStateChanged);
        doc.clearUndoStack();
        QVERIFY(!doc.canUndo());
        QVERIFY(!doc.canRedo());
        QVERIFY(undoSpy.count() >= 1);

        const QString removedId = doc.cellModel()->cellAt(0)->id;
        QSignalSpy removedSpy(&doc, &NotebookDocument::cellRemoved);
        doc.removeCellDirect(0);
        QCOMPARE(doc.cellModel()->rowCount(), 0);
        QCOMPARE(removedSpy.count(), 1);
        QCOMPARE(removedSpy.first().at(0).toString(), removedId);
        QVERIFY(!doc.canUndo());

        GnuplotTheme theme;
        theme.foreground = QColor(QStringLiteral("#123456"));
        doc.applyTheme(theme);
        doc.syncToolPaths();

        const auto assets = doc.temporaryAssets();
        QVERIFY(assets);
        QVERIFY(assets->isValid());
    }
};

QTEST_MAIN(TestNotebookDocument)
#include "tst_notebookdocument.moc"
