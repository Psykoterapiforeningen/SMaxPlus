#include "NotebookDocument.h"
#include "UndoCommands.h"
#include "engine/LuaLanguageClient.h"
#include "engine/LuaLinter.h"
#include "engine/MaximaReference.h"

#include <KLocalizedString>
#include <QtConcurrent>
#include <QBuffer>
#include <QClipboard>
#include <QDir>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QImageReader>
#include <QMimeData>
#include <QPainter>
#include <QSaveFile>
#include <QSvgRenderer>
#include <QStandardPaths>
#include <QUuid>
#include <memory>
#include <algorithm>
#include <cmath>

namespace {

QString safeFileTokenForCellId(const QString &cellId)
{
    if (LuaCellFileStore::isValidCellId(cellId)) {
        return cellId;
    }
    return QString::fromLatin1(
        QCryptographicHash::hash(cellId.toUtf8(), QCryptographicHash::Sha256).toHex().left(32));
}

QStringList extractAllAssignedVariableNames(const QString &input)
{
    // Include assignments inside nested constructs like block(x: 42) or (x: 1, y: 2).
    QStringList names = MaximaSession::extractAssignedVariableNames(input);
    QSet<QString> seen(names.cbegin(), names.cend());
    int commentDepth = 0;
    bool inString = false;
    for (int i = 0; i < input.size(); ++i) {
        const QChar ch = input.at(i);
        const QChar next = (i + 1 < input.size()) ? input.at(i + 1) : QChar();
        if (commentDepth > 0) {
            if (ch == QLatin1Char('/') && next == QLatin1Char('*')) {
                ++i;
                ++commentDepth;
            } else if (ch == QLatin1Char('*') && next == QLatin1Char('/')) {
                ++i;
                --commentDepth;
            }
            continue;
        }
        if (inString) {
            if (ch == QLatin1Char('\\') && i + 1 < input.size()) {
                ++i;
            } else if (ch == QLatin1Char('"')) {
                inString = false;
            }
            continue;
        }
        if (ch == QLatin1Char('/') && next == QLatin1Char('*')) {
            ++i;
            commentDepth = 1;
            continue;
        }
        if (ch == QLatin1Char('"')) {
            inString = true;
            continue;
        }
        if (ch != QLatin1Char(':')) {
            continue;
        }
        if (next == QLatin1Char('=')) {
            ++i;
            continue;
        }
        int end = i - 1;
        while (end >= 0 && input.at(end).isSpace()) {
            --end;
        }
        int start = end;
        while (start >= 0 && (input.at(start).isLetterOrNumber() || input.at(start) == QLatin1Char('_'))) {
            --start;
        }
        if (end <= start) {
            continue;
        }
        const QString name = input.mid(start + 1, end - start);
        const QChar first = name.at(0);
        if ((first.isLetter() || first == QLatin1Char('_')) && !seen.contains(name)) {
            seen.insert(name);
            names.append(name);
        }
    }
    return names;
}

QString normalizedPathForComparison(const QString &path)
{
    if (path.isEmpty()) {
        return {};
    }
    QString cleaned = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
#ifdef Q_OS_WIN
    cleaned = cleaned.toLower();
#endif
    return cleaned;
}

} // namespace

NotebookDocument::NotebookDocument(AppSettings *settings, QObject *parent)
    : QObject(parent)
    , m_settings(settings)
    , m_id(QUuid::createUuid().toString(QUuid::WithoutBraces))
    , m_pageModel(this)
    , m_outlineModel(this)
    , m_undoStack(this)
    , m_maxima(this)
    , m_gnuplot(this)
    , m_latex(this)
    , m_lua(this)
{
    NotebookPage firstPage;
    firstPage.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    firstPage.title = i18n("Page 1");
    firstPage.cells = std::make_unique<CellModel>(this);
    configurePage(firstPage);
    m_pages.push_back(std::move(firstPage));
    m_activePageIndex = 0;
    m_outlineModel.rebuild();

    syncToolPaths();

    m_undoStack.setUndoLimit(200);
    connect(&m_undoStack, &QUndoStack::canUndoChanged, this, &NotebookDocument::undoStateChanged);
    connect(&m_undoStack, &QUndoStack::canRedoChanged, this, &NotebookDocument::undoStateChanged);
    connect(&m_undoStack, &QUndoStack::undoTextChanged, this, &NotebookDocument::undoStateChanged);
    connect(&m_undoStack, &QUndoStack::redoTextChanged, this, &NotebookDocument::undoStateChanged);
    connect(&m_undoStack, &QUndoStack::cleanChanged, this, [this](bool clean) {
        setDirty(!clean);
    });

    m_sliderTimer.setSingleShot(true);
    m_sliderTimer.setInterval(80);
    connect(&m_sliderTimer, &QTimer::timeout, this, &NotebookDocument::recalculateOutdated);

    m_luaFileWriteTimer.setSingleShot(true);
    m_luaFileWriteTimer.setInterval(400);
    connect(&m_luaFileWriteTimer, &QTimer::timeout, this, &NotebookDocument::flushLuaCellFileWrites);

    m_luaCheckTimer.setSingleShot(true);
    m_luaCheckTimer.setInterval(300);
    connect(&m_luaCheckTimer, &QTimer::timeout, this, &NotebookDocument::startLuaSyntaxChecks);
    connect(&m_luaCheckWatcher, &QFutureWatcherBase::finished, this, [this]() {
        applyLuaSyntaxChecks(m_luaCheckWatcher.result());
    });

    connect(&m_maxima, &MaximaSession::runningChanged, this, &NotebookDocument::sessionStateChanged);
    connect(&m_maxima, &MaximaSession::busyChanged, this, &NotebookDocument::sessionStateChanged);
    connect(&m_maxima, &MaximaSession::statusTextChanged, this, &NotebookDocument::sessionStateChanged);
    connect(&m_maxima, &MaximaSession::evaluationFinished, this, &NotebookDocument::handleMaximaFinished);
    connect(&m_maxima, &MaximaSession::sessionError, this, &NotebookDocument::setLastError);

    connect(&m_lua, &LuaSession::runningChanged, this, &NotebookDocument::sessionStateChanged);
    connect(&m_lua, &LuaSession::busyChanged, this, &NotebookDocument::sessionStateChanged);
    connect(&m_lua, &LuaSession::statusTextChanged, this, &NotebookDocument::sessionStateChanged);
    connect(&m_lua, &LuaSession::evaluationFinished, this, &NotebookDocument::handleLuaFinished);

    connect(&m_gnuplot, &GnuplotEngine::renderFinished, this, &NotebookDocument::handleGnuplotFinished);
    connect(&m_latex, &LatexEngine::renderFinished, this, &NotebookDocument::handleLatexFinished);

    if (m_settings) {
        m_luaFiles.setRootDirectory(m_settings->luaCellFilesDirectory());
        connect(m_settings, &AppSettings::latexRendererChanged, this, [this]() {
            syncToolPaths();
            renderAllLatexCells();
        });
        // A new toggle or a newly resolved tool changes what the next check must
        // ask for, so refresh every Lua cell instead of waiting for an edit.
        connect(m_settings, &AppSettings::luaToolSettingsChanged, this, [this]() {
            scheduleLuaSyntaxChecksForAllLuaCells();
        });
        // Only a change in what the Lua tools resolved to matters here; the same
        // signal also fires for Maxima, Gnuplot and LaTeX.
        connect(m_settings, &AppSettings::toolStatusChanged, this, [this, last = QString()]() mutable {
            if (!m_settings) return;
            const QString resolved = m_settings->resolvedLuacheckPath() + QLatin1Char('\n')
                + m_settings->resolvedLuaLanguageServerPath();
            if (resolved == last) return;
            last = resolved;
            scheduleLuaSyntaxChecksForAllLuaCells();
        });
        connect(m_settings, &AppSettings::cellFilesChanged, this, [this]() {
            // A different root only matters once this document has files in
            // the old one; the command changing must not throw them away.
            if (m_luaFileDir.isEmpty()) {
                m_luaFiles.setRootDirectory(m_settings->luaCellFilesDirectory());
                return;
            }
            const QString currentRoot = normalizedPathForComparison(QFileInfo(m_luaFileDir).absolutePath());
            const QString wantedRoot =
                normalizedPathForComparison(m_settings->resolvedLuaCellFilesDirectory());
            if (currentRoot == wantedRoot) {
                return;
            }
            resetLuaCellFileState(true);
            m_luaFiles.setRootDirectory(m_settings->luaCellFilesDirectory());
            Q_EMIT cellFilesChanged();
        });
    }
}

NotebookDocument::~NotebookDocument()
{
    cancelEvalQueue();
    // A syntax check may still run on the thread pool. Signal it to stop and
    // let it finish independently: waiting here could freeze the window for the
    // duration of luacheck or language-server timeouts.
    m_luaCheckTimer.stop();
    if (m_luaCheckCancel) {
        m_luaCheckCancel->store(true);
    }
    m_luaCheckWatcher.disconnect(this);
    // Cell files never outlive the document; the root directory does.
    m_luaFileWriteTimer.stop();
    m_luaFiles.removeNotebookDirectory(m_luaFileDir);
    m_pendingLatexRenders.clear();
    m_latex.cancelAll();
    m_lua.stop();
    m_maxima.stop();
}

void NotebookDocument::configurePage(NotebookPage &page)
{
    CellModel *model = page.cells.get();
    if (!model) {
        return;
    }
    model->setUndoHandlers(
        [this, model](int row, const QString &oldText, const QString &newText) {
            handleCellInputEdit(model, row, oldText, newText);
        },
        [this, model](int row, const QString &field, const QVariant &value) {
            handlePlotFieldEdit(model, row, field, value);
        },
        [this, model](int row, const QString &oldTitle, const QString &newTitle) {
            handleCellTitleEdit(model, row, oldTitle, newTitle);
        });
    model->setLinkedPlotResolver([this](const QString &mathCellId) {
        return findLinkedPlotCellId(mathCellId);
    });
    // Every text change - typing, undo/redo, MCP update_cell, a reload from the
    // cell file - invalidates the old diagnostics and schedules a fresh check.
    connect(model, &QAbstractItemModel::dataChanged, this,
            [this, model](const QModelIndex &topLeft, const QModelIndex &bottomRight,
                          const QVector<int> &roles) {
                if (!roles.isEmpty() && !roles.contains(CellModel::InputRole)) {
                    return;
                }
                for (int row = topLeft.row(); row <= bottomRight.row(); ++row) {
                    const NotebookCell *cell = model->cellAt(row);
                    if (!cell || cell->type != CellType::Lua) {
                        continue;
                    }
                    scheduleLuaSyntaxCheck(cell->id);
                    if (m_luaFileTracked.contains(cell->id) && !m_luaReloadingCells.contains(cell->id)) {
                        scheduleLuaCellFileWrite(cell->id);
                    }
                }
            });
    connect(model, &QAbstractItemModel::modelAboutToBeReset, this, [this, model]() {
        m_sliderTimer.stop();
        m_sliderDependencies.clear();
        for (int row = 0; row < model->rowCount(); ++row) {
            if (const NotebookCell *cell = model->cellAt(row)) {
                m_pendingUpdates.remove(cell->id);
                m_evaluatedSources.remove(cell->id);
                m_plotTraces.remove(cell->id);
            }
        }
    });
    connect(model, &CellModel::cellsModified, this, [this]() {
        m_sliderDependencies.clear();
        setDirty(true);
        Q_EMIT contentModified();
    });
    connect(model, &CellModel::nonUndoableStateChanged, this, [this]() {
        m_undoStack.resetClean();
        setDirty(true);
        Q_EMIT contentModified();
    });
    connect(model, &CellModel::dataChanged, this, [this]() { Q_EMIT contentModified(); });
    connect(model, &CellModel::countChanged, this, [this, model]() {
        Q_EMIT contentModified();
        for (int pageIndex = 0; pageIndex < pageCount(); ++pageIndex) {
            if (cellModelForPage(pageIndex) == model) {
                m_pageModel.notifyPageChanged(pageIndex, {PageModel::CellCountRole});
                break;
            }
        }
    });
    connect(model, &CellModel::rowsAboutToBeRemoved, this, [this, model](const QModelIndex &, int first, int last) {
        for (int row = first; row <= last; ++row) {
            if (NotebookCell *cell = model->mutableCellAt(row); cell && cell->type == CellType::Latex) {
                const QString cellId = cell->id;
                const bool wasBusy = cell->latexBusy;
                if (wasBusy) {
                    cell->latexBusy = false;
                }
                cancelLatexRender(cellId);
                if (wasBusy && m_activeQueuedCellId == cellId) {
                    onQueuedCellFinished(cellId, QString());
                }
            }
        }
    });
}

QString NotebookDocument::id() const { return m_id; }

QString NotebookDocument::title() const { return m_title; }
void NotebookDocument::setTitle(const QString &title)
{
    if (m_title == title) return;
    m_title = title;
    m_undoStack.resetClean();
    setDirty(true);
    Q_EMIT titleChanged();
}

void NotebookDocument::loadTitle(const QString &title)
{
    if (m_title == title) return;
    m_title = title;
    Q_EMIT titleChanged();
}

bool NotebookDocument::isPlaceholderTitle(const QString &title)
{
    const QString trimmed = title.trimmed();
    if (trimmed.isEmpty() || trimmed == QStringLiteral("Untitled Notebook")) {
        return true;
    }
    const QString prefix = QStringLiteral("Notebook ");
    if (trimmed.startsWith(prefix) && trimmed.size() > prefix.size()) {
        for (int i = prefix.size(); i < trimmed.size(); ++i) {
            if (!trimmed.at(i).isDigit()) {
                return false;
            }
        }
        return true;
    }
    return false;
}

QString NotebookDocument::latexPreamble() const { return m_latexPreamble; }
void NotebookDocument::setLatexPreamble(const QString &preamble)
{
    if (m_latexPreamble == preamble) return;
    m_latexPreamble = preamble;
    m_undoStack.resetClean();
    setDirty(true);
    Q_EMIT latexPreambleChanged();
    Q_EMIT contentModified();
    renderAllLatexCells();
}

void NotebookDocument::loadLatexPreamble(const QString &preamble)
{
    if (m_latexPreamble == preamble) return;
    m_latexPreamble = preamble;
    Q_EMIT latexPreambleChanged();
}

bool NotebookDocument::externalLatexAllowed() const
{
    return m_externalLatexAllowed;
}

void NotebookDocument::requireLatexTrust()
{
    if (m_externalLatexAllowed) {
        m_externalLatexAllowed = false;
        m_latex.cancelAll();
        Q_EMIT externalLatexAllowedChanged();
    }
}

void NotebookDocument::trustExternalLatex()
{
    if (!m_externalLatexAllowed) {
        m_externalLatexAllowed = true;
        Q_EMIT externalLatexAllowedChanged();
        renderAllLatexCells();
    }
}

NotebookExportOptions NotebookDocument::exportOptions() const { return m_exportOptions; }

void NotebookDocument::loadExportOptions(const NotebookExportOptions &options)
{
    if (m_exportOptions == options) return;
    m_exportOptions = options;
    Q_EMIT exportOptionsChanged();
}

bool NotebookDocument::exportMath2dAsLatex() const { return m_exportOptions.math2dAsLatex; }
void NotebookDocument::setExportMath2dAsLatex(bool enabled)
{
    if (m_exportOptions.math2dAsLatex == enabled) return;
    m_exportOptions.math2dAsLatex = enabled;
    m_undoStack.resetClean();
    setDirty(true);
    Q_EMIT exportOptionsChanged();
}

bool NotebookDocument::exportPdfCellFrames() const { return m_exportOptions.pdfCellFrames; }
void NotebookDocument::setExportPdfCellFrames(bool enabled)
{
    if (m_exportOptions.pdfCellFrames == enabled) return;
    m_exportOptions.pdfCellFrames = enabled;
    m_undoStack.resetClean();
    setDirty(true);
    Q_EMIT exportOptionsChanged();
}

bool NotebookDocument::exportTexNumberedHeadings() const { return m_exportOptions.texNumberedHeadings; }
void NotebookDocument::setExportTexNumberedHeadings(bool enabled)
{
    if (m_exportOptions.texNumberedHeadings == enabled) return;
    m_exportOptions.texNumberedHeadings = enabled;
    m_undoStack.resetClean();
    setDirty(true);
    Q_EMIT exportOptionsChanged();
}

QString NotebookDocument::filePath() const { return m_filePath; }
QString NotebookDocument::luaCellFileDirectoryForNotebook() const
{
    const QString absolutePath =
        m_filePath.isEmpty() ? QString() : QFileInfo(m_filePath).absoluteFilePath();
    return m_luaFiles.directoryForNotebook(absolutePath, m_id);
}

void NotebookDocument::setFilePath(const QString &path)
{
    if (m_filePath == path) return;
    const QString oldPath = m_filePath;
    m_filePath = path;
    m_luaReloadConflictCellId.clear();
    if (!m_luaFileDir.isEmpty()) {
        // The cell file directory is keyed by the notebook path, so a Save As
        // starts a new one; the old directory is unlocked here and swept at
        // the next start.
        m_luaFileWriteTimer.stop();
        m_luaFileWritePending.clear();
        m_luaFiles.releaseNotebookDirectory(m_luaFileDir);
        m_luaFileDir.clear();
        m_luaFileTracked.clear();
        m_luaFileWrittenText.clear();
        m_luaFileFingerprints.clear();
        ++m_luaFilesRevision;
        Q_EMIT cellFilesChanged();
    }
    if (!path.isEmpty() && isPlaceholderTitle(m_title)) {
        loadTitle(QFileInfo(path).completeBaseName());
    }
    for (int pageIndex = 0; pageIndex < pageCount(); ++pageIndex) {
        CellModel *model = cellModelForPage(pageIndex);
        if (!model) continue;
        for (int i = 0; i < model->rowCount(); ++i) {
            const NotebookCell *c = model->cellAt(i);
            if (!c || c->type != CellType::Image || c->image.filePath.isEmpty()) {
                continue;
            }
            const QString absPath = resolveImagePath(c->image.filePath, oldPath);
            const QString newStored = makeStoredImagePath(absPath, m_filePath);
            if (newStored != c->image.filePath) {
                model->mutableCellAt(i)->image.filePath = newStored;
                model->notifyCellChanged(i, {CellModel::ImageFilePathRole, CellModel::SummaryRole});
            }
        }
    }
    Q_EMIT filePathChanged();
}

QUrl NotebookDocument::suggestedSaveUrl(const QUrl &currentFolder) const
{
    if (!m_filePath.isEmpty()) {
        return QUrl::fromLocalFile(QFileInfo(m_filePath).absoluteFilePath());
    }

    QString fileName = m_title.trimmed();
    for (QChar &character : fileName) {
        if (character.category() == QChar::Other_Control
            || QStringLiteral("<>:\"/\\|?*").contains(character)) {
            character = QLatin1Char('_');
        }
    }
    while (fileName.endsWith(QLatin1Char('.')) || fileName.endsWith(QLatin1Char(' '))) {
        fileName.chop(1);
    }
    if (fileName.isEmpty() || fileName == QStringLiteral(".") || fileName == QStringLiteral("..")) {
        fileName = QStringLiteral("Untitled Notebook");
    }
    if (!fileName.endsWith(QStringLiteral(".smax"), Qt::CaseInsensitive)) {
        fileName += QStringLiteral(".smax");
    }

    const QString folderPath = currentFolder.isLocalFile() && !currentFolder.toLocalFile().isEmpty()
        ? currentFolder.toLocalFile()
        : QDir::currentPath();
    return QUrl::fromLocalFile(QDir(folderPath).absoluteFilePath(fileName));
}

bool NotebookDocument::isDirty() const { return m_dirty; }
void NotebookDocument::setDirty(bool dirty)
{
    if (!dirty && !m_undoStack.isClean()) {
        m_undoStack.setClean();
    }
    if (m_dirty == dirty) return;
    m_dirty = dirty;
    Q_EMIT dirtyChanged();
}

void NotebookDocument::markRecovered()
{
    // Undoing back to the recovered contents still requires an explicit save.
    m_undoStack.resetClean();
    setDirty(true);
}

bool NotebookDocument::canUndo() const { return m_undoStack.canUndo(); }
bool NotebookDocument::canRedo() const { return m_undoStack.canRedo(); }
QString NotebookDocument::undoText() const { return m_undoStack.undoText(); }
QString NotebookDocument::redoText() const { return m_undoStack.redoText(); }

void NotebookDocument::undo()
{
    if (!m_undoStack.canUndo()) return;
    m_undoStack.undo();
    Q_EMIT undoRedoPerformed();
}

void NotebookDocument::redo()
{
    if (!m_undoStack.canRedo()) return;
    m_undoStack.redo();
    Q_EMIT undoRedoPerformed();
}

void NotebookDocument::clearUndoStack()
{
    m_undoStack.clear();
    m_undoStack.setClean();
}

void NotebookDocument::beginUndoMacro(const QString &text)
{
    m_undoStack.beginMacro(text);
}

void NotebookDocument::endUndoMacro()
{
    m_undoStack.endMacro();
}

void NotebookDocument::handleCellInputEdit(CellModel *model, int row, const QString &oldText, const QString &newText)
{
    if (!model) return;
    const NotebookCell *cell = model->cellAt(row);
    if (!cell || oldText == newText) return;
    const QString label = (cell->type == CellType::Markdown)
        ? i18n("Edit Note")
        : (cell->type == CellType::Latex ? i18n("Edit LaTeX Cell")
        : (cell->type == CellType::Lua ? i18n("Edit Lua Cell") : i18n("Edit Math Cell")));
    m_undoStack.push(new EditCellInputCommand(this, cell->id, oldText, newText, label));
}

void NotebookDocument::scheduleLuaSyntaxCheck(const QString &cellId)
{
    if (cellId.isEmpty()) {
        return;
    }
    // Bump immediately, not when a round starts: an in-flight result must be
    // discarded even while the next round is still inside the debounce window.
    ++m_luaCheckGenerations[cellId];
    m_luaCheckPending.insert(cellId);
    m_luaCheckTimer.start();
}

void NotebookDocument::scheduleLuaSyntaxChecksForAllLuaCells()
{
    for (int pageIndex = 0; pageIndex < pageCount(); ++pageIndex) {
        const CellModel *model = cellModelForPage(pageIndex);
        if (!model) continue;
        for (int row = 0; row < model->rowCount(); ++row) {
            const NotebookCell *cell = model->cellAt(row);
            if (cell && cell->type == CellType::Lua && !cell->input.trimmed().isEmpty()) {
                ++m_luaCheckGenerations[cell->id];
                m_luaCheckPending.insert(cell->id);
            }
        }
    }
    if (!m_luaCheckPending.isEmpty()) {
        m_luaCheckTimer.start();
    }
}

void NotebookDocument::startLuaSyntaxChecks()
{
    if (m_luaCheckPending.isEmpty()) {
        return;
    }
    if (m_luaCheckWatcher.isRunning()) {
        // Let the running check finish first; its results are stale anyway and
        // the pending set is checked immediately afterwards.
        m_luaCheckTimer.start();
        return;
    }

    QVector<LuaCheckRequest> requests;
    requests.reserve(m_luaCheckPending.size());
    for (const QString &cellId : std::as_const(m_luaCheckPending)) {
        int pageIndex = -1;
        int row = -1;
        const NotebookCell *cell = findCellConstById(cellId, &pageIndex, &row);
        if (!cell || cell->type != CellType::Lua) {
            m_luaCheckGenerations.remove(cellId);
            continue;
        }
        LuaCheckRequest request;
        request.cellId = cellId;
        request.source = cell->input;
        request.generation = m_luaCheckGenerations.value(cellId);
        if (request.generation == 0) {
            request.generation = ++m_luaCheckGenerations[cellId];
        }
        requests.append(request);
    }
    m_luaCheckPending.clear();
    if (requests.isEmpty()) {
        return;
    }

    // Read on the GUI thread: the pool thread must never touch AppSettings.
    const LuaToolSettings tools = luaToolSettings();
    auto cancel = std::make_shared<std::atomic_bool>(false);
    m_luaCheckCancel = cancel;

    m_luaCheckWatcher.setFuture(QtConcurrent::run([requests, tools, cancel]() {
        QVector<LuaCheckRequest> results;
        results.reserve(requests.size());

        // One language server for the whole round: a startup per cell would cost
        // more than the check itself.
        std::unique_ptr<LuaLanguageClient> client;
        if (tools.languageServer && !cancel->load()) {
            client = std::make_unique<LuaLanguageClient>();
            // The server needs a workspace before it reports anything, and the
            // workspace carries the settings it reads from .luarc.json.
            const QString workspace = LuaLanguageClient::prepareWorkspace(tools.languageServerDirectory,
                                                                          tools.hideFormattingWarnings);
            if (workspace.isEmpty() || !client->open(tools.languageServerPath, workspace)) {
                // Degrade to the syntax check and luacheck; the user opted in, so
                // nothing is reported about it.
                client.reset();
            }
        }

        for (const LuaCheckRequest &request : requests) {
            if (cancel->load()) {
                break;
            }
            LuaCheckRequest result = request;
            result.source.clear();
            const LuaSyntaxChecker::Result syntax = LuaSyntaxChecker::analyze(request.source);
            result.diagnostics = syntax.diagnostics;

            // Linters only run on a cell the parser accepted: their syntax opinions
            // would duplicate the diagnostic above with different wording.
            if (result.diagnostics.isEmpty() && !request.source.trimmed().isEmpty()) {
                if (tools.lint && !cancel->load()) {
                    const LuaLinter::Result lint =
                        LuaLinter::run(tools.luacheckPath, request.source, syntax.expression,
                                       tools.hideFormattingWarnings);
                    if (lint.ran) {
                        result.diagnostics += lint.diagnostics;
                    }
                }
                if (client && !cancel->load()) {
                    const LuaLanguageClient::Result published = client->diagnose(
                        LuaLanguageClient::documentUri(tools.languageServerDirectory, request.cellId),
                        request.source, syntax.expression);
                    if (published.ran) {
                        result.diagnostics += published.diagnostics;
                    }
                }
            }
            results.append(result);
        }

        if (client) {
            client->close();
        }
        return results;
    }));
}

void NotebookDocument::applyLuaSyntaxChecks(const QVector<LuaCheckRequest> &results)
{
    for (const LuaCheckRequest &result : results) {
        if (m_luaCheckGenerations.value(result.cellId) != result.generation) {
            continue;
        }
        const CellLocation location = findCellById(result.cellId);
        if (!location || location.cell->type != CellType::Lua) {
            continue;
        }
        if (location.cell->luaDiagnostics == result.diagnostics) {
            continue;
        }
        location.cell->luaDiagnostics = result.diagnostics;
        // Diagnostics are derived state: never dirty the document, never touch
        // the undo stack.
        location.model->notifyCellChanged(location.row, {CellModel::LuaDiagnosticsRole});
    }
}

NotebookDocument::LuaToolSettings NotebookDocument::luaToolSettings() const
{
    LuaToolSettings tools;
    if (!m_settings) {
        return tools;
    }
    // A toggle on its own is not enough: the tool also has to be installed, which
    // refreshToolStatus() resolves.
    tools.lint = m_settings->luaLintEnabled() && !m_settings->resolvedLuacheckPath().isEmpty();
    if (tools.lint) {
        tools.luacheckPath = m_settings->resolvedLuacheckPath();
    }
    tools.languageServer =
        m_settings->luaLanguageServerEnabled() && !m_settings->resolvedLuaLanguageServerPath().isEmpty();
    if (tools.languageServer) {
        tools.languageServerPath = m_settings->resolvedLuaLanguageServerPath();
        // Synthetic documents for the language server; no cell file is written for
        // this, the text only travels in didOpen.
        tools.languageServerDirectory = LuaLanguageClient::defaultWorkspaceDirectory();
    }
    tools.hideFormattingWarnings = m_settings->luaHideFormattingWarnings();
    return tools;
}

namespace {

QByteArray fileFingerprint(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256);
}

} // namespace

int NotebookDocument::luaCellFilesRevision() const
{
    return m_luaFilesRevision;
}

void NotebookDocument::setLuaCellFileUrlOpener(LuaCellFileStore::UrlOpener opener)
{
    m_luaFiles.setUrlOpener(std::move(opener));
}

QSet<QString> NotebookDocument::liveLuaCellIds() const
{
    QSet<QString> ids;
    for (int pageIndex = 0; pageIndex < pageCount(); ++pageIndex) {
        const CellModel *model = cellModelForPage(pageIndex);
        if (!model) continue;
        for (int row = 0; row < model->rowCount(); ++row) {
            const NotebookCell *cell = model->cellAt(row);
            if (cell && cell->type == CellType::Lua) {
                ids.insert(cell->id);
            }
        }
    }
    return ids;
}

QString NotebookDocument::luaCellFilePath(const QString &cellId) const
{
    const QString fileName = LuaCellFileStore::fileNameForCell(cellId);
    if (fileName.isEmpty()) {
        return {};
    }
    const QString directory = m_luaFileDir.isEmpty() ? luaCellFileDirectoryForNotebook() : m_luaFileDir;
    if (directory.isEmpty()) {
        return {};
    }
    return QDir(directory).filePath(fileName);
}

bool NotebookDocument::luaCellFileExists(const QString &cellId) const
{
    const QString path = luaCellFilePath(cellId);
    return !path.isEmpty() && QFileInfo::exists(path);
}

bool NotebookDocument::luaCellFileChangedOnDisk(const QString &cellId) const
{
    const auto known = m_luaFileFingerprints.constFind(cellId);
    if (known == m_luaFileFingerprints.constEnd()) {
        return false;
    }
    const QString path = luaCellFilePath(cellId);
    if (path.isEmpty()) {
        return true;
    }
    return fileFingerprint(path) != known.value();
}

bool NotebookDocument::writeLuaCellFileFor(const QString &cellId, QString *error)
{
    const CellLocation location = findCellById(cellId);
    if (!location || location.cell->type != CellType::Lua) {
        if (error) {
            *error = i18n("That cell is not a Lua cell.");
        }
        return false;
    }
    const QString directory =
        m_luaFileDir.isEmpty() ? luaCellFileDirectoryForNotebook() : m_luaFileDir;
    if (directory.isEmpty() || !m_luaFiles.acquireNotebookDirectory(directory, error)) {
        if (directory.isEmpty() && error && error->isEmpty()) {
            *error = i18n("The Lua cell file directory is not set.");
        }
        return false;
    }
    if (m_luaFileDir.isEmpty()) {
        // Only remember the directory after the lock was acquired, so a
        // non-owning document never deletes another window's files on close.
        m_luaFileDir = directory;
    }
    m_luaFiles.pruneToLiveCells(m_luaFileDir, liveLuaCellIds());
    if (!m_luaFiles.writeCellFile(m_luaFileDir, cellId, location.cell->input, error)) {
        return false;
    }
    m_luaFileWrittenText.insert(cellId, location.cell->input);
    const QString path = luaCellFilePath(cellId);
    m_luaFileFingerprints.insert(cellId, path.isEmpty() ? QByteArray() : fileFingerprint(path));
    return true;
}

void NotebookDocument::scheduleLuaCellFileWrite(const QString &cellId)
{
    if (m_luaReloadingCells.contains(cellId)) {
        return;
    }
    m_luaFileWritePending.insert(cellId);
    m_luaFileWriteTimer.start();
}

void NotebookDocument::flushLuaCellFileWrites()
{
    const QSet<QString> pending = m_luaFileWritePending;
    m_luaFileWritePending.clear();
    bool changed = false;
    for (const QString &cellId : pending) {
        if (!m_luaFileTracked.contains(cellId) || m_luaReloadingCells.contains(cellId)) {
            continue;
        }
        if (luaCellFileChangedOnDisk(cellId)) {
            // Somebody edited the file outside the app. The in-app text stays
            // authoritative and the file is left alone until the user reloads.
            continue;
        }
        QString error;
        if (writeLuaCellFileFor(cellId, &error)) {
            changed = true;
        }
    }
    if (changed) {
        ++m_luaFilesRevision;
        Q_EMIT cellFilesChanged();
    }
}

bool NotebookDocument::openLuaCellExternally(const QString &cellId)
{
    QString error;
    // An explicit open is a request for this cell's current text, so it always
    // rewrites the file; only the automatic write-through refuses to.
    if (!writeLuaCellFileFor(cellId, &error)) {
        setLastError(error);
        return false;
    }
    m_luaFileTracked.insert(cellId);
    ++m_luaFilesRevision;
    Q_EMIT cellFilesChanged();
    const QString command = m_settings ? m_settings->luaCellExternalEditorCommand() : QString();
    if (!m_luaFiles.openInExternalEditor(luaCellFilePath(cellId), command, &error)) {
        setLastError(error);
        return false;
    }
    clearLastError();
    return true;
}

bool NotebookDocument::luaCellReloadConflict(const QString &cellId) const
{
    return !cellId.isEmpty() && m_luaReloadConflictCellId == cellId;
}

bool NotebookDocument::reloadLuaCellFromFile(const QString &cellId, bool force)
{
    m_luaReloadConflictCellId.clear();
    const CellLocation location = findCellById(cellId);
    if (!location || location.cell->type != CellType::Lua) {
        setLastError(i18n("That cell is not a Lua cell."));
        return false;
    }
    const QString directory =
        m_luaFileDir.isEmpty() ? luaCellFileDirectoryForNotebook() : m_luaFileDir;
    QString error;
    if (directory.isEmpty() || !m_luaFiles.acquireNotebookDirectory(directory, &error)) {
        if (directory.isEmpty()) {
            error = i18n("The Lua cell file directory is not set.");
        }
        setLastError(error);
        return false;
    }
    if (m_luaFileDir.isEmpty()) {
        m_luaFileDir = directory;
    }

    QString rawText;
    if (!m_luaFiles.readCellFile(m_luaFileDir, cellId, &rawText, &error)) {
        setLastError(error);
        return false;
    }
    // Windows editors save CRLF; the cell model stores LF.
    rawText.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));

    const QString path = luaCellFilePath(cellId);
    auto refreshTracking = [&](const QString &cellText) {
        m_luaFileTracked.insert(cellId);
        m_luaFileWrittenText.insert(cellId, cellText);
        if (!path.isEmpty()) {
            m_luaFileFingerprints.insert(cellId, fileFingerprint(path));
        }
    };
    auto expectedFileContent = [](const QString &cellText) {
        QString content = cellText;
        content.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        if (!content.isEmpty() && !content.endsWith(QLatin1Char('\n'))) {
            content += QLatin1Char('\n');
        }
        return content;
    };

    const auto lastWritten = m_luaFileWrittenText.constFind(cellId);
    if (lastWritten != m_luaFileWrittenText.constEnd()
        && rawText == expectedFileContent(lastWritten.value())) {
        // The file still holds exactly what was written: nothing to import.
        const bool wasTracked = m_luaFileTracked.contains(cellId);
        refreshTracking(lastWritten.value());
        if (!wasTracked) {
            ++m_luaFilesRevision;
            Q_EMIT cellFilesChanged();
        }
        clearLastError();
        return true;
    }

    // The writer appends one newline when the cell text lacks one.
    QString text = rawText;
    if (text.endsWith(QLatin1Char('\n'))) {
        text.chop(1);
    }
    if (text == location.cell->input) {
        const bool wasTracked = m_luaFileTracked.contains(cellId);
        refreshTracking(text);
        if (!wasTracked) {
            ++m_luaFilesRevision;
            Q_EMIT cellFilesChanged();
        }
        clearLastError();
        return true;
    }

    if (!force && lastWritten != m_luaFileWrittenText.constEnd()
        && location.cell->input != lastWritten.value()) {
        m_luaReloadConflictCellId = cellId;
        setLastError(i18n("This cell changed since its file was written. Reload anyway to "
                          "discard the cell text."));
        return false;
    }

    // Going through updateInput keeps the reload undoable and marks the
    // document dirty exactly like typing would. Suppress the debounced
    // write-through for this edit: the file is already the source we imported.
    // The file is deliberately not rewritten here: keeping its bytes intact
    // avoids changing its inode/mtime and clobbering a concurrent external save.
    m_luaFileWritePending.remove(cellId);
    m_luaReloadingCells.insert(cellId);
    location.model->updateInput(location.row, text);
    m_luaReloadingCells.remove(cellId);
    refreshTracking(text);
    clearLastError();
    ++m_luaFilesRevision;
    Q_EMIT cellFilesChanged();
    return true;
}

int NotebookDocument::clearLuaCellFiles()
{
    if (m_settings) {
        m_luaFiles.setRootDirectory(m_settings->luaCellFilesDirectory());
    }
    const QString oldDir = m_luaFileDir;
    // Release this document's own lock first so sweepStale() both deletes and counts it.
    resetLuaCellFileState(false);
    if (!oldDir.isEmpty()) {
        m_luaFiles.releaseNotebookDirectory(oldDir);
    }
    const int removed = m_luaFiles.sweepStale(m_luaFiles.rootDirectory());
    if (!oldDir.isEmpty() && QDir(oldDir).exists()) {
        QDir(oldDir).removeRecursively();
    }
    Q_EMIT cellFilesChanged();
    return removed;
}

void NotebookDocument::resetLuaCellFileState(bool removeDirectory)
{
    m_luaFileWriteTimer.stop();
    m_luaFileWritePending.clear();
    m_luaReloadingCells.clear();
    m_luaReloadConflictCellId.clear();
    if (removeDirectory && !m_luaFileDir.isEmpty()) {
        m_luaFiles.removeNotebookDirectory(m_luaFileDir);
    }
    m_luaFileDir.clear();
    m_luaFileTracked.clear();
    m_luaFileWrittenText.clear();
    m_luaFileFingerprints.clear();
    ++m_luaFilesRevision;
}

bool NotebookDocument::forgetLuaCellFile(const QString &cellId)
{
    bool changed = false;
    changed = m_luaFileWritePending.remove(cellId) || changed;
    changed = m_luaReloadingCells.remove(cellId) || changed;
    changed = m_luaFileTracked.remove(cellId) || changed;
    changed = m_luaFileWrittenText.remove(cellId) || changed;
    changed = m_luaFileFingerprints.remove(cellId) || changed;
    if (m_luaReloadConflictCellId == cellId) {
        m_luaReloadConflictCellId.clear();
    }
    if (!m_luaFileDir.isEmpty() && m_luaFiles.removeCellFile(m_luaFileDir, cellId)) {
        changed = true;
    }
    return changed;
}


void NotebookDocument::handleCellTitleEdit(CellModel *model, int row, const QString &oldTitle, const QString &newTitle)
{
    if (!model) return;
    const NotebookCell *cell = model->cellAt(row);
    if (!cell || oldTitle == newTitle) return;
    m_undoStack.push(new EditCellTitleCommand(this, cell->id, oldTitle, newTitle, i18n("Edit Cell Title")));
}

void NotebookDocument::handlePlotFieldEdit(CellModel *model, int row, const QString &field, const QVariant &value)
{
    if (!model) return;
    const NotebookCell *cell = model->cellAt(row);
    if (!cell) return;

    NotebookCell preview = *cell;
    if (!CellModel::applyPlotFieldToCell(preview, field, value)) {
        return;
    }

    const QString label = (field == QStringLiteral("rawScript"))
        ? i18n("Edit Plot Script")
        : i18n("Edit Plot");
    m_undoStack.push(new EditPlotStateCommand(
        this,
        cell->id,
        QStringLiteral("plotField:") + field,
        cell->plot,
        cell->plotCustomFields,
        cell->boundAutoUpdate,
        preview.plot,
        preview.plotCustomFields,
        preview.boundAutoUpdate,
        false,
        label));
}

CellModel *NotebookDocument::cellModel()
{
    return cellModelForPage(m_activePageIndex);
}

const CellModel *NotebookDocument::cellModel() const
{
    return cellModelForPage(m_activePageIndex);
}

PageModel *NotebookDocument::pageModel() { return &m_pageModel; }
const PageModel *NotebookDocument::pageModel() const { return &m_pageModel; }
OutlineModel *NotebookDocument::outlineModel() { return &m_outlineModel; }
const OutlineModel *NotebookDocument::outlineModel() const { return &m_outlineModel; }

int NotebookDocument::pageCount() const { return static_cast<int>(m_pages.size()); }
int NotebookDocument::activePageIndex() const { return m_activePageIndex; }
QString NotebookDocument::activePageId() const
{
    const NotebookPage *page = pageAt(m_activePageIndex);
    return page ? page->id : QString();
}
QString NotebookDocument::activePageTitle() const
{
    const NotebookPage *page = pageAt(m_activePageIndex);
    return page ? page->title : QString();
}

const NotebookPage *NotebookDocument::pageAt(int index) const
{
    if (index < 0 || index >= pageCount()) {
        return nullptr;
    }
    return &m_pages.at(index);
}

NotebookPage *NotebookDocument::mutablePageAt(int index)
{
    if (index < 0 || index >= pageCount()) {
        return nullptr;
    }
    return &m_pages.at(index);
}

int NotebookDocument::pageIndexOfId(const QString &pageId) const
{
    if (pageId.isEmpty()) {
        return -1;
    }
    for (int i = 0; i < pageCount(); ++i) {
        if (m_pages.at(i).id == pageId) {
            return i;
        }
    }
    return -1;
}

CellModel *NotebookDocument::cellModelForPage(int pageIndex)
{
    NotebookPage *page = mutablePageAt(pageIndex);
    return page ? page->cells.get() : nullptr;
}

const CellModel *NotebookDocument::cellModelForPage(int pageIndex) const
{
    const NotebookPage *page = pageAt(pageIndex);
    return page ? page->cells.get() : nullptr;
}

CellModel *NotebookDocument::cellModelForPageId(const QString &pageId)
{
    return cellModelForPage(pageIndexOfId(pageId));
}

CellLocation NotebookDocument::findCellById(const QString &cellId)
{
    CellLocation location;
    if (cellId.isEmpty()) {
        return location;
    }
    for (int pageIndex = 0; pageIndex < pageCount(); ++pageIndex) {
        CellModel *model = cellModelForPage(pageIndex);
        if (!model) continue;
        const int row = model->indexOfId(cellId);
        if (row < 0) continue;
        location.pageIndex = pageIndex;
        location.row = row;
        location.pageId = m_pages.at(pageIndex).id;
        location.model = model;
        location.cell = model->mutableCellAt(row);
        return location;
    }
    return location;
}

const NotebookCell *NotebookDocument::findCellConstById(const QString &cellId, int *pageIndexOut, int *rowOut) const
{
    if (cellId.isEmpty()) {
        return nullptr;
    }
    for (int pageIndex = 0; pageIndex < pageCount(); ++pageIndex) {
        const CellModel *model = cellModelForPage(pageIndex);
        if (!model) continue;
        const int row = model->indexOfId(cellId);
        if (row < 0) continue;
        if (pageIndexOut) *pageIndexOut = pageIndex;
        if (rowOut) *rowOut = row;
        return model->cellAt(row);
    }
    return nullptr;
}

CellLocation NotebookDocument::findBoundPlotLocation(const QString &mathCellId)
{
    CellLocation location;
    if (mathCellId.isEmpty()) {
        return location;
    }
    for (int pageIndex = 0; pageIndex < pageCount(); ++pageIndex) {
        CellModel *model = cellModelForPage(pageIndex);
        if (!model) continue;
        const int row = model->findBoundPlotRow(mathCellId);
        if (row < 0) continue;
        location.pageIndex = pageIndex;
        location.row = row;
        location.pageId = m_pages.at(pageIndex).id;
        location.model = model;
        location.cell = model->mutableCellAt(row);
        return location;
    }
    return location;
}

QString NotebookDocument::findLinkedPlotCellId(const QString &mathCellId) const
{
    if (mathCellId.isEmpty()) {
        return {};
    }
    for (int pageIndex = 0; pageIndex < pageCount(); ++pageIndex) {
        const CellModel *model = cellModelForPage(pageIndex);
        if (!model) continue;
        const int row = model->findBoundPlotRow(mathCellId);
        if (row < 0) continue;
        if (const NotebookCell *cell = model->cellAt(row)) {
            return cell->id;
        }
    }
    return {};
}

int NotebookDocument::totalCellCount() const
{
    int count = 0;
    for (int pageIndex = 0; pageIndex < pageCount(); ++pageIndex) {
        if (const CellModel *model = cellModelForPage(pageIndex)) {
            count += model->rowCount();
        }
    }
    return count;
}

void NotebookDocument::notifyActivePageChanged(int oldIndex, int newIndex)
{
    if (oldIndex >= 0 && oldIndex < pageCount()) {
        m_pageModel.notifyPageChanged(oldIndex, {PageModel::ActiveRole});
    }
    if (newIndex >= 0 && newIndex < pageCount()) {
        m_pageModel.notifyPageChanged(newIndex, {PageModel::ActiveRole});
    }
    m_outlineModel.rebuild();
    Q_EMIT activePageChanged();
    Q_EMIT activePageTitleChanged();
}

void NotebookDocument::refreshOutline()
{
    m_outlineModel.rebuild();
}

void NotebookDocument::setActivePageIndex(int index)
{
    if (index < 0 || index >= pageCount() || index == m_activePageIndex) {
        return;
    }
    const int oldIndex = m_activePageIndex;
    m_activePageIndex = index;
    notifyActivePageChanged(oldIndex, index);
}

bool NotebookDocument::setActivePageById(const QString &pageId)
{
    const int index = pageIndexOfId(pageId);
    if (index < 0) {
        return false;
    }
    setActivePageIndex(index);
    return true;
}

void NotebookDocument::selectNextPage()
{
    setActivePageIndex(m_activePageIndex + 1);
}

void NotebookDocument::selectPreviousPage()
{
    setActivePageIndex(m_activePageIndex - 1);
}

QString NotebookDocument::nextDefaultPageTitle() const
{
    for (int n = 1;; ++n) {
        const QString candidate = i18n("Page %1", n);
        bool used = false;
        for (const NotebookPage &page : m_pages) {
            if (page.title == candidate) {
                used = true;
                break;
            }
        }
        if (!used) {
            return candidate;
        }
    }
}

QString NotebookDocument::addPage(const QString &title, int insertIndex, bool addInitialMathCell, bool switchToNew)
{
    const QString pageId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QString pageTitle = title.trimmed();
    if (pageTitle.isEmpty()) {
        pageTitle = nextDefaultPageTitle();
    }
    QVector<NotebookCell> cells;
    if (addInitialMathCell) {
        const QString view = m_settings ? m_settings->defaultOutputView() : QStringLiteral("math2d");
        cells.append(CellModel::createDefaultCell(CellType::Math, view));
    }
    const int index = (insertIndex < 0 || insertIndex > pageCount()) ? pageCount() : insertIndex;
    m_undoStack.push(new AddPageCommand(this, index, pageId, pageTitle, cells, false, switchToNew,
                                        i18n("Add Page")));
    return pageId;
}

bool NotebookDocument::renamePage(int index, const QString &newTitle)
{
    const NotebookPage *page = pageAt(index);
    if (!page) {
        return false;
    }
    return renamePageById(page->id, newTitle);
}

bool NotebookDocument::renamePageById(const QString &pageId, const QString &newTitle)
{
    const int index = pageIndexOfId(pageId);
    if (index < 0) {
        return false;
    }
    const QString trimmed = newTitle.trimmed();
    if (trimmed.isEmpty()) {
        return false;
    }
    const QString oldTitle = m_pages.at(index).title;
    if (oldTitle == trimmed) {
        return true;
    }
    m_undoStack.push(new RenamePageCommand(this, pageId, oldTitle, trimmed, i18n("Rename Page")));
    return true;
}

bool NotebookDocument::removePage(int index)
{
    if (index < 0 || index >= pageCount() || pageCount() <= 1) {
        return false;
    }
    const QString title = m_pages.at(index).title;
    m_undoStack.push(new RemovePageCommand(this, index, i18n("Delete Page")));
    Q_EMIT notificationRequested(i18n("Deleted page \"%1\" — Undo with Ctrl+Z", title), 0);
    return true;
}

bool NotebookDocument::removePageById(const QString &pageId)
{
    const int index = pageIndexOfId(pageId);
    return index >= 0 && removePage(index);
}

bool NotebookDocument::movePage(int fromIndex, int toIndex)
{
    if (fromIndex < 0 || fromIndex >= pageCount() || toIndex < 0 || toIndex >= pageCount()
        || fromIndex == toIndex) {
        return false;
    }
    m_undoStack.push(new MovePageCommand(this, fromIndex, toIndex, i18n("Move Page")));
    return true;
}

bool NotebookDocument::movePageUp(int index)
{
    return index > 0 && movePage(index, index - 1);
}

bool NotebookDocument::movePageDown(int index)
{
    return index >= 0 && index + 1 < pageCount() && movePage(index, index + 1);
}

QString NotebookDocument::duplicatePage(int index)
{
    const NotebookPage *source = pageAt(index);
    if (!source || !source->cells) {
        return {};
    }
    QHash<QString, QString> remap;
    QVector<NotebookCell> clones;
    clones.reserve(source->cells->rowCount());
    for (int row = 0; row < source->cells->rowCount(); ++row) {
        const NotebookCell *cell = source->cells->cellAt(row);
        if (!cell) continue;
        NotebookCell copy = *cell;
        const QString oldId = copy.id;
        copy.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        copy.busy = false;
        copy.plotBusy = false;
        copy.latexBusy = false;
        copy.imagePreviewPath.clear();
        copy.imageError.clear();
        copy.imageRevision = 0;
        copy.latexSvgPath.clear();
        copy.latexError.clear();
        copy.latexRevision = 0;
        copy.plotSvgPath.clear();
        copy.plotGeneratedScript.clear();
        copy.plotError.clear();
        copy.plotRevision = 0;
        copy.capturedPlotSvgPath.clear();
        copy.capturedPlotGeneratedScript.clear();
        copy.capturedPlotError.clear();
        copy.capturedPlotRevision = 0;
        remap.insert(oldId, copy.id);
        clones.append(copy);
    }
    for (NotebookCell &cell : clones) {
        if (cell.type != CellType::Plot || cell.boundMathCellId.isEmpty()) {
            continue;
        }
        const auto it = remap.constFind(cell.boundMathCellId);
        if (it != remap.constEnd()) {
            cell.boundMathCellId = it.value();
        } else {
            cell.boundMathCellId.clear();
            if (!cell.boundPlotScript.isEmpty() && cell.plot.rawScript.trimmed().isEmpty()) {
                cell.plot.rawScript = cell.boundPlotScript;
            }
            if (cell.plot.expressions.trimmed().isEmpty() && !cell.plot.rawScript.trimmed().isEmpty()) {
                cell.plot.mode = QStringLiteral("script");
            }
        }
    }
    const QString pageId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString title = i18n("%1 (Copy)", source->title);
    m_undoStack.push(new AddPageCommand(this, index + 1, pageId, title, clones, false, true,
                                        i18n("Duplicate Page")));

    // Runtime preview paths are copied with the cells. Refresh image and LaTeX
    // previews so the duplicate does not depend on the original's temp files.
    const int newIndex = pageIndexOfId(pageId);
    if (newIndex >= 0) {
        CellModel *model = cellModelForPage(newIndex);
        for (int row = 0; model && row < model->rowCount(); ++row) {
            const NotebookCell *cell = model->cellAt(row);
            if (!cell) continue;
            if (cell->type == CellType::Image) {
                refreshImageInPage(newIndex, row);
            } else if (cell->type == CellType::Latex) {
                renderLatexInPage(newIndex, row, false);
            } else if (cell->type == CellType::Plot) {
                if (NotebookCell *plotCell = model->mutableCellAt(row)) {
                    plotCell->plotSvgPath.clear();
                    plotCell->plotGeneratedScript.clear();
                    plotCell->plotRevision++;
                }
                renderPlotInPage(newIndex, row, false);
            } else if (cell->type == CellType::Math && !cell->capturedPlotScript.isEmpty()) {
                if (NotebookCell *mathCell = model->mutableCellAt(row)) {
                    mathCell->capturedPlotSvgPath.clear();
                    mathCell->capturedPlotGeneratedScript.clear();
                    mathCell->capturedPlotRevision++;
                }
                renderPlotInPage(newIndex, row, true);
            }
        }
    }
    return pageId;
}

bool NotebookDocument::moveCellToPage(const QString &cellId, const QString &targetPageId, int targetRow)
{
    const CellLocation source = findCellById(cellId);
    const int targetIndex = pageIndexOfId(targetPageId);
    if (!source || targetIndex < 0) {
        return false;
    }
    if (source.pageIndex == targetIndex) {
        if (targetRow < 0 || targetRow == source.row) {
            return true;
        }
        CellModel *model = source.model;
        if (!model || targetRow >= model->rowCount()) {
            return false;
        }
        m_undoStack.push(new MoveCellCommand(this, source.pageId, source.row, targetRow,
                                             i18n("Move Cell to Page")));
        return true;
    }
    m_undoStack.push(new MoveCellToPageCommand(this, cellId, source.pageId, source.row,
                                               targetPageId, targetRow, i18n("Move Cell to Page")));
    return true;
}

void NotebookDocument::setPageOutlineCollapsed(const QString &pageId, bool collapsed)
{
    const int index = pageIndexOfId(pageId);
    if (index < 0 || m_pages.at(index).outlineCollapsed == collapsed) {
        return;
    }
    m_pages[index].outlineCollapsed = collapsed;
    m_pageModel.notifyPageChanged(index, {PageModel::OutlineCollapsedRole});
    m_outlineModel.rebuild();
}

void NotebookDocument::togglePageOutlineCollapsed(const QString &pageId)
{
    const int index = pageIndexOfId(pageId);
    if (index < 0) {
        return;
    }
    setPageOutlineCollapsed(pageId, !m_pages.at(index).outlineCollapsed);
}

QString NotebookDocument::pageIdOfCell(const QString &cellId) const
{
    int pageIndex = -1;
    if (findCellConstById(cellId, &pageIndex, nullptr)) {
        const NotebookPage *page = pageAt(pageIndex);
        return page ? page->id : QString();
    }
    return {};
}

int NotebookDocument::rowOfCellInPage(const QString &pageId, const QString &cellId) const
{
    const CellModel *model = cellModelForPage(pageIndexOfId(pageId));
    return model ? model->indexOfId(cellId) : -1;
}

void NotebookDocument::insertPageDirect(int index, QString id, QString title, QVector<NotebookCell> cells,
                                        bool outlineCollapsed, bool activate)
{
    index = std::clamp(index, 0, pageCount());
    const int oldActiveIndex = m_activePageIndex;
    const QString oldActiveId = activePageId();
    m_pageModel.beginInsertPage(index);

    NotebookPage page;
    page.id = id.isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces) : id;
    page.title = title.trimmed().isEmpty() ? nextDefaultPageTitle() : title.trimmed();
    page.outlineCollapsed = outlineCollapsed;
    page.cells = std::make_unique<CellModel>(this);
    configurePage(page);
    if (!cells.isEmpty()) {
        page.cells->setCells(std::move(cells));
    }
    for (int row = 0; row < page.cells->rowCount(); ++row) {
        if (NotebookCell *cell = page.cells->mutableCellAt(row)) {
            cell->busy = false;
            cell->plotBusy = false;
            cell->latexBusy = false;
        }
    }
    m_pages.insert(m_pages.begin() + index, std::move(page));
    m_pageModel.endInsertPage();

    if (activate) {
        m_activePageIndex = index;
    } else if (index <= oldActiveIndex) {
        ++m_activePageIndex;
    }
    m_activePageIndex = std::clamp(m_activePageIndex, 0, pageCount() - 1);
    m_pageModel.notifyAllChanged();
    m_outlineModel.rebuild();
    Q_EMIT pagesChanged();
    Q_EMIT contentModified();
    if (activePageId() != oldActiveId) {
        Q_EMIT activePageChanged();
        Q_EMIT activePageTitleChanged();
    }
}

void NotebookDocument::cancelPendingJobsForCell(const QString &cellId)
{
    if (cellId.isEmpty()) {
        return;
    }
    m_pendingCellEvaluations.remove(cellId);
    m_pendingPlotPlaceholders.remove(cellId);
    m_pendingLuaEvaluations.remove(cellId);
    cancelLuaPlaceholderGroupsForCell(cellId);
    m_maxima.cancelQueuedCellEvaluations(cellId);
    m_maxima.cancelQueuedCellEvaluations(QStringLiteral("plotph:%1").arg(cellId));
    m_lua.cancelQueued(cellId);
    m_gnuplot.cancelRender(QStringLiteral("plot:%1").arg(cellId));
    m_gnuplot.cancelRender(QStringLiteral("cap:%1").arg(cellId));
    cancelLatexRender(cellId);

    if (!m_evalQueue.isEmpty()) {
        QQueue<QueuedEvalItem> remaining;
        while (!m_evalQueue.isEmpty()) {
            QueuedEvalItem item = m_evalQueue.dequeue();
            if (item.cellId != cellId) {
                remaining.enqueue(std::move(item));
            }
        }
        m_evalQueue = std::move(remaining);
    }
    if (m_activeQueuedCellId == cellId) {
        m_activeQueuedCellId.clear();
        m_activeQueuedRequestId.clear();
        if (m_evalQueueRunning) {
            QMetaObject::invokeMethod(this, [this]() { advanceEvalQueue(); }, Qt::QueuedConnection);
        }
    }
}

void NotebookDocument::removePageDirect(int index)
{
    if (index < 0 || index >= pageCount() || pageCount() <= 1) {
        return;
    }
    const QString pageId = m_pages.at(index).id;
    const QString oldActiveId = activePageId();
    NotebookPage &page = m_pages[index];
    QVector<QString> boundMathIds;
    bool symbolsRemoved = false;
    bool luaFilesChanged = false;
    if (page.cells) {
        for (int row = 0; row < page.cells->rowCount(); ++row) {
            const NotebookCell *cell = page.cells->cellAt(row);
            if (!cell) continue;
            cancelPendingJobsForCell(cell->id);
            m_pendingUpdates.remove(cell->id);
            m_evaluatedSources.remove(cell->id);
            m_plotTraces.remove(cell->id);
            m_luaCheckPending.remove(cell->id);
            m_luaCheckGenerations.remove(cell->id);
            if (cell->type == CellType::Lua && forgetLuaCellFile(cell->id)) {
                luaFilesChanged = true;
            }
            if (m_symbolRegistry.removeSymbolsForCell(cell->id)) {
                symbolsRemoved = true;
            }
            if (cell->type == CellType::Math) {
                detachCrossPagePlotsForMathCell(cell->id, pageId);
            } else if (cell->type == CellType::Plot && !cell->boundMathCellId.isEmpty()) {
                boundMathIds.append(cell->boundMathCellId);
            }
            Q_EMIT cellRemoved(cell->id);
        }
    }
    if (symbolsRemoved) {
        Q_EMIT symbolsChanged();
    }
    if (luaFilesChanged) {
        ++m_luaFilesRevision;
        Q_EMIT cellFilesChanged();
    }

    m_pageModel.beginRemovePage(index);
    m_pages.erase(m_pages.begin() + index);
    m_pageModel.endRemovePage();

    if (m_activePageIndex > index) {
        --m_activePageIndex;
    } else if (m_activePageIndex == index) {
        m_activePageIndex = std::clamp(index, 0, pageCount() - 1);
    }
    m_activePageIndex = std::clamp(m_activePageIndex, 0, pageCount() - 1);
    m_pageModel.notifyAllChanged();
    m_outlineModel.rebuild();
    Q_EMIT pagesChanged();
    Q_EMIT contentModified();
    for (const QString &mathId : std::as_const(boundMathIds)) {
        const CellLocation math = findCellById(mathId);
        if (math) {
            math.model->notifyCellChanged(math.row, {CellModel::LinkedPlotCellIdRole});
        }
    }
    if (activePageId() != oldActiveId) {
        Q_EMIT activePageChanged();
        Q_EMIT activePageTitleChanged();
    }
}

void NotebookDocument::renamePageDirect(const QString &pageId, const QString &newTitle)
{
    const int index = pageIndexOfId(pageId);
    if (index < 0) {
        return;
    }
    const QString trimmed = newTitle.trimmed();
    if (trimmed.isEmpty() || m_pages.at(index).title == trimmed) {
        return;
    }
    m_pages[index].title = trimmed;
    m_pageModel.notifyPageChanged(index, {PageModel::TitleRole});
    m_outlineModel.notifyPageHeaderChanged(pageId);
    Q_EMIT contentModified();
    if (index == m_activePageIndex) {
        Q_EMIT activePageTitleChanged();
    }
}

void NotebookDocument::movePageDirect(int fromIndex, int toIndex)
{
    if (fromIndex < 0 || fromIndex >= pageCount() || toIndex < 0 || toIndex >= pageCount()
        || fromIndex == toIndex) {
        return;
    }
    const QString activeId = activePageId();
    if (!m_pageModel.beginMovePage(fromIndex, toIndex)) {
        return;
    }
    NotebookPage moved = std::move(m_pages.at(fromIndex));
    m_pages.erase(m_pages.begin() + fromIndex);
    m_pages.insert(m_pages.begin() + toIndex, std::move(moved));
    m_pageModel.endMovePage();
    const int newActiveIndex = pageIndexOfId(activeId);
    const bool activeIndexChanged = newActiveIndex >= 0 && newActiveIndex != m_activePageIndex;
    if (activeIndexChanged) {
        m_activePageIndex = newActiveIndex;
    }
    m_pageModel.notifyAllChanged();
    m_outlineModel.rebuild();
    Q_EMIT pagesChanged();
    Q_EMIT contentModified();
    if (activeIndexChanged) {
        Q_EMIT activePageChanged();
    }
}

void NotebookDocument::detachCrossPagePlotsForMathCell(const QString &mathCellId, const QString &excludePageId)
{
    if (mathCellId.isEmpty()) {
        return;
    }
    for (int pageIndex = 0; pageIndex < pageCount(); ++pageIndex) {
        NotebookPage &page = m_pages[pageIndex];
        if (!page.cells || page.id == excludePageId) {
            continue;
        }
        for (int row = 0; row < page.cells->rowCount(); ++row) {
            NotebookCell *cell = page.cells->mutableCellAt(row);
            if (!cell || cell->type != CellType::Plot || cell->boundMathCellId != mathCellId) {
                continue;
            }
            cell->boundMathCellId.clear();
            if (!cell->boundPlotScript.isEmpty() && cell->plot.rawScript.trimmed().isEmpty()) {
                cell->plot.rawScript = cell->boundPlotScript;
            }
            if (cell->plot.expressions.trimmed().isEmpty() && !cell->plot.rawScript.trimmed().isEmpty()) {
                cell->plot.mode = QStringLiteral("script");
            }
            page.cells->notifyCellChanged(row, {
                CellModel::BoundMathCellIdRole,
                CellModel::PlotModeRole,
                CellModel::PlotRawScriptRole,
                CellModel::SummaryRole,
            });
        }
    }
}

bool NotebookDocument::moveCellToPageDirect(const QString &cellId, const QString &targetPageId, int targetRow)
{
    CellLocation source = findCellById(cellId);
    const int targetIndex = pageIndexOfId(targetPageId);
    if (!source || targetIndex < 0) {
        return false;
    }
    if (source.pageIndex == targetIndex) {
        if (targetRow < 0 || targetRow == source.row) {
            return true;
        }
        return source.model->moveCell(source.row, targetRow);
    }
    CellModel *targetModel = cellModelForPage(targetIndex);
    if (!targetModel) {
        return false;
    }
    const int insertAt = (targetRow < 0 || targetRow > targetModel->rowCount())
                             ? targetModel->rowCount()
                             : targetRow;
    std::optional<NotebookCell> taken = source.model->takeCell(source.row);
    if (!taken) {
        return false;
    }
    targetModel->insertCell(std::move(*taken), insertAt);
    m_outlineModel.rebuild();
    Q_EMIT contentModified();
    return true;
}

void NotebookDocument::loadPages(QVector<SerializedPage> pages, const QString &activePageId)
{
    if (pages.isEmpty()) {
        SerializedPage fallback;
        fallback.title = i18n("Page 1");
        pages.append(fallback);
    }

    bool luaFilesChanged = false;
    for (NotebookPage &page : m_pages) {
        if (!page.cells) continue;
        for (int row = 0; row < page.cells->rowCount(); ++row) {
            if (const NotebookCell *cell = page.cells->cellAt(row)) {
                cancelPendingJobsForCell(cell->id);
                m_luaCheckPending.remove(cell->id);
                m_luaCheckGenerations.remove(cell->id);
                if (cell->type == CellType::Lua && forgetLuaCellFile(cell->id)) {
                    luaFilesChanged = true;
                }
            }
        }
    }
    m_luaCheckTimer.stop();
    if (m_luaCheckCancel) {
        m_luaCheckCancel->store(true);
    }
    m_luaCheckPending.clear();
    m_luaCheckGenerations.clear();
    if (!m_luaFileDir.isEmpty() && m_luaFiles.pruneToLiveCells(m_luaFileDir, {}) > 0) {
        luaFilesChanged = true;
    }
    m_luaFileWriteTimer.stop();
    m_luaFileWritePending.clear();
    m_luaFileTracked.clear();
    m_luaFileWrittenText.clear();
    m_luaFileFingerprints.clear();
    m_luaReloadingCells.clear();
    m_luaReloadConflictCellId.clear();
    if (luaFilesChanged) {
        ++m_luaFilesRevision;
        Q_EMIT cellFilesChanged();
    }
    m_sliderTimer.stop();
    m_sliderDependencies.clear();
    m_pendingUpdates.clear();
    m_evaluatedSources.clear();
    m_plotTraces.clear();
    cancelEvalQueue();
    m_lua.stop();
    m_symbolRegistry.clear();
    Q_EMIT symbolsChanged();

    m_pageModel.notifyReset([&] {
        m_pages.clear();
        QSet<QString> seenIds;
        for (int index = 0; index < pages.size(); ++index) {
            SerializedPage &serialized = pages[index];
            NotebookPage page;
            page.id = serialized.id.trimmed();
            if (page.id.isEmpty() || seenIds.contains(page.id)) {
                page.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            }
            seenIds.insert(page.id);
            page.title = serialized.title.trimmed();
            if (page.title.isEmpty()) {
                page.title = i18n("Page %1", index + 1);
            }
            page.cells = std::make_unique<CellModel>(this);
            configurePage(page);
            page.cells->setCells(std::move(serialized.cells));
            m_pages.push_back(std::move(page));
        }
    });

    const int requestedIndex = pageIndexOfId(activePageId);
    m_activePageIndex = requestedIndex >= 0 ? requestedIndex : 0;
    m_pageModel.notifyAllChanged();
    m_outlineModel.rebuild();
    // Loaded Lua cells get their diagnostics without waiting for an edit.
    scheduleLuaSyntaxChecksForAllLuaCells();
    Q_EMIT pagesChanged();
    Q_EMIT contentModified();
    Q_EMIT activePageChanged();
    Q_EMIT activePageTitleChanged();
}

QVector<SerializedPage> NotebookDocument::snapshotPages() const
{
    QVector<SerializedPage> result;
    result.reserve(pageCount());
    for (int pageIndex = 0; pageIndex < pageCount(); ++pageIndex) {
        const NotebookPage *page = pageAt(pageIndex);
        if (!page) continue;
        SerializedPage serialized;
        serialized.id = page->id;
        serialized.title = page->title;
        if (page->cells) {
            serialized.cells = page->cells->cells();
        }
        result.append(std::move(serialized));
    }
    return result;
}

bool NotebookDocument::maximaRunning() const { return m_maxima.isRunning(); }
bool NotebookDocument::maximaBusy() const { return m_maxima.isBusy(); }
bool NotebookDocument::luaRunning() const { return m_lua.isRunning(); }
bool NotebookDocument::luaBusy() const { return m_lua.isBusy(); }
bool NotebookDocument::anyBusy() const { return m_maxima.isBusy() || m_lua.isBusy(); }
QVariantList NotebookDocument::sharedSymbols() const { return m_symbolRegistry.toVariantList(); }

QVariantList NotebookDocument::symbolsForCell(const QString &cellId) const
{
    return m_symbolRegistry.toVariantListForCell(cellId);
}

QVector<SymbolEntry> NotebookDocument::snapshotSymbolsForCell(const QString &cellId) const
{
    return m_symbolRegistry.snapshotForCell(cellId);
}

void NotebookDocument::restoreSymbolsForCell(const QString &cellId, const QVector<SymbolEntry> &entries)
{
    if (m_symbolRegistry.restoreForCell(cellId, entries)) {
        Q_EMIT symbolsChanged();
    }
}

const SymbolRegistry &NotebookDocument::symbolRegistry() const
{
    return m_symbolRegistry;
}

QVariantList NotebookDocument::plotPlaceholderInfo(int row) const
{
    const CellModel *model = cellModel();
    const NotebookCell *cell = model ? model->cellAt(row) : nullptr;
    return cell ? plotPlaceholderInfoForCell(cell->id) : QVariantList{};
}

QVariantList NotebookDocument::plotPlaceholderInfoForCell(const QString &cellId) const
{
    QVariantList result;
    int pageIndex = -1;
    const NotebookCell *cell = findCellConstById(cellId, &pageIndex, nullptr);
    if (!cell || cell->type != CellType::Plot || !cell->boundMathCellId.isEmpty()) {
        return result;
    }

    const QStringList placeholders = GnuplotEngine::extractPlotSpecPlaceholders(cell->plot);
    result.reserve(placeholders.size());
    for (const QString &placeholder : placeholders) {
        const QString name = placeholder.trimmed();
        std::optional<SymbolEntry> entry = m_symbolRegistry.lookup(name);
        if (!entry) {
            QString callName;
            QStringList callArguments;
            if (SymbolRegistry::parseFunctionCall(name, &callName, &callArguments)) {
                const std::optional<SymbolEntry> functionEntry = m_symbolRegistry.lookup(callName);
                if (functionEntry && functionEntry->isFunction) {
                    entry = functionEntry;
                }
            }
        }

        QVariantMap info;
        info.insert(QStringLiteral("placeholder"), QStringLiteral("${%1}").arg(name));
        info.insert(QStringLiteral("name"), name);
        info.insert(QStringLiteral("found"), entry.has_value());
        info.insert(QStringLiteral("origin"), QString());
        info.insert(QStringLiteral("value"), QString());
        info.insert(QStringLiteral("ownerCellId"), QString());
        info.insert(QStringLiteral("ownerCellRow"), -1);
        info.insert(QStringLiteral("ownerPageIndex"), -1);
        info.insert(QStringLiteral("ownerPageTitle"), QString());

        if (entry) {
            info.insert(QStringLiteral("origin"), SymbolRegistry::originToString(entry->origin));
            const QString resolvedValue = cell->plotResolvedPlaceholders.contains(placeholder)
                ? cell->plotResolvedPlaceholders.value(placeholder)
                : cell->plotResolvedPlaceholders.value(name, entry->value);
            info.insert(QStringLiteral("value"), resolvedValue);
            info.insert(QStringLiteral("ownerCellId"), entry->ownerCellId);

            const bool isLua = entry->origin == SymbolOrigin::Lua;
            const QString cellKind = isLua ? i18n("Lua") : i18n("Math");
            int ownerPage = -1;
            int ownerRow = -1;
            if (findCellConstById(entry->ownerCellId, &ownerPage, &ownerRow)) {
                info.insert(QStringLiteral("ownerCellRow"), ownerRow);
                info.insert(QStringLiteral("ownerPageIndex"), ownerPage);
                if (const NotebookPage *ownerPageData = pageAt(ownerPage)) {
                    info.insert(QStringLiteral("ownerPageTitle"), ownerPageData->title);
                }
                if (ownerPage == pageIndex) {
                    info.insert(QStringLiteral("tooltip"),
                                i18n("Defined by %1 cell #%2 — click to jump", cellKind, ownerRow + 1));
                } else {
                    info.insert(QStringLiteral("tooltip"),
                                i18n("Defined by %1 cell on Page %2 — click to jump", cellKind, ownerPage + 1));
                }
            } else {
                info.insert(QStringLiteral("tooltip"),
                            isLua ? i18n("Defined by a Lua cell")
                                  : i18n("Evaluated by Maxima"));
            }
        } else {
            info.insert(QStringLiteral("tooltip"),
                        i18n("Not defined yet — evaluate a Math or Lua cell that defines this symbol."));
        }
        result.append(info);
    }
    return result;
}

QString NotebookDocument::sessionStatus() const { return m_maxima.statusText(); }
QVariantList NotebookDocument::variables() const { return m_variables; }
QVariantList NotebookDocument::functions() const { return m_functions; }
QStringList NotebookDocument::sessionSymbols() const { return m_sessionSymbols; }
QString NotebookDocument::lastError() const { return m_lastError; }

void NotebookDocument::setLastError(const QString &err)
{
    if (m_lastError == err) return;
    m_lastError = err;
    Q_EMIT lastErrorChanged();
}

void NotebookDocument::clearLastError()
{
    setLastError(QString());
}

void NotebookDocument::applyTheme(const GnuplotTheme &theme)
{
    const bool fgChanged = (m_theme.foreground != theme.foreground);
    m_theme = theme;
    if (fgChanged) {
        renderAllLatexCells();
    }
}

void NotebookDocument::syncToolPaths()
{
    if (!m_settings) return;
    m_maxima.setMaximaExecutable(m_settings->resolvedMaximaPath());
    m_gnuplot.setGnuplotExecutable(m_settings->resolvedGnuplotPath());
    m_latex.setPdflatexExecutable(m_settings->resolvedPdflatexPath());
    m_latex.setDvisvgmExecutable(m_settings->resolvedDvisvgmPath());
}

QString NotebookDocument::addMathCell(int insertRow)
{
    CellModel *model = cellModel();
    if (!model) return {};
    const QString view = m_settings ? m_settings->defaultOutputView() : QStringLiteral("math2d");
    NotebookCell cell = CellModel::createDefaultCell(CellType::Math, view);
    const QString newId = cell.id;
    const int row = (insertRow < 0 || insertRow > model->rowCount()) ? model->rowCount() : insertRow;
    m_undoStack.push(new InsertCellCommand(this, std::move(cell), row, false, i18n("Add Math Cell")));
    return newId;
}

QString NotebookDocument::addPlotCell(int insertRow)
{
    CellModel *model = cellModel();
    if (!model) return {};
    NotebookCell cell = CellModel::createDefaultCell(CellType::Plot);
    const QString newId = cell.id;
    const int row = (insertRow < 0 || insertRow > model->rowCount()) ? model->rowCount() : insertRow;
    m_undoStack.push(new InsertCellCommand(this, std::move(cell), row, false, i18n("Add Plot Cell")));
    return newId;
}

QString NotebookDocument::addMarkdownCell(int insertRow)
{
    CellModel *model = cellModel();
    if (!model) return {};
    NotebookCell cell = CellModel::createDefaultCell(CellType::Markdown);
    const QString newId = cell.id;
    const int row = (insertRow < 0 || insertRow > model->rowCount()) ? model->rowCount() : insertRow;
    m_undoStack.push(new InsertCellCommand(this, std::move(cell), row, false, i18n("Add Note")));
    return newId;
}

QString NotebookDocument::addLatexCell(int insertRow)
{
    CellModel *model = cellModel();
    if (!model) return {};
    NotebookCell cell = CellModel::createDefaultCell(CellType::Latex);
    const QString newId = cell.id;
    const int row = (insertRow < 0 || insertRow > model->rowCount()) ? model->rowCount() : insertRow;
    m_undoStack.push(new InsertCellCommand(this, std::move(cell), row, false, i18n("Add LaTeX Cell")));
    return newId;
}

QString NotebookDocument::addLuaCell(int insertRow)
{
    CellModel *model = cellModel();
    if (!model) return {};
    NotebookCell cell = CellModel::createDefaultCell(CellType::Lua);
    const QString newId = cell.id;
    const int row = (insertRow < 0 || insertRow > model->rowCount()) ? model->rowCount() : insertRow;
    m_undoStack.push(new InsertCellCommand(this, std::move(cell), row, false, i18n("Add Lua Cell")));
    return newId;
}

QString NotebookDocument::addImageCell(int insertRow)
{
    return addImageCell(insertRow, {});
}

QString NotebookDocument::addImageCell(int insertRow, ImageSpec image)
{
    CellModel *model = cellModel();
    if (!model) return {};
    NotebookCell cell = CellModel::createDefaultCell(CellType::Image);
    cell.image = std::move(image);
    const QString newId = cell.id;
    const int row = (insertRow < 0 || insertRow > model->rowCount()) ? model->rowCount() : insertRow;
    m_undoStack.push(new InsertCellCommand(this, std::move(cell), row, false, i18n("Add Image Cell")));
    return newId;
}

void NotebookDocument::removeCellInPageDirect(int pageIndex, int row)
{
    CellModel *model = cellModelForPage(pageIndex);
    if (!model) return;
    const NotebookCell *cell = model->cellAt(row);
    if (!cell) {
        return;
    }
    const QString cellId = cell->id;
    const QString linkedMathId = cell->boundMathCellId;
    const CellType type = cell->type;
    cancelPendingJobsForCell(cellId);
    if (type == CellType::Math) {
        detachCrossPagePlotsForMathCell(cellId, QString());
    }
    m_pendingUpdates.remove(cellId);
    m_evaluatedSources.remove(cellId);
    m_plotTraces.remove(cellId);
    model->removeCell(row);
    if (type == CellType::Lua) {
        m_luaCheckPending.remove(cellId);
        m_luaCheckGenerations.remove(cellId);
        if (forgetLuaCellFile(cellId)) {
            // The cell is gone, so its file must not linger as a stale mirror.
            ++m_luaFilesRevision;
            Q_EMIT cellFilesChanged();
        }
    }
    if (m_symbolRegistry.removeSymbolsForCell(cellId)) {
        Q_EMIT symbolsChanged();
    }
    Q_EMIT cellRemoved(cellId);
    if (!linkedMathId.isEmpty()) {
        const CellLocation math = findCellById(linkedMathId);
        if (math && math.cell->capturedPlotScript.isEmpty() == false
            && math.cell->capturedPlotSvgPath.isEmpty()) {
            renderPlotInPage(math.pageIndex, math.row, true);
        }
    }
}

void NotebookDocument::removeCellDirect(int row)
{
    removeCellInPageDirect(m_activePageIndex, row);
}

void NotebookDocument::removeCellDirect(const QString &pageId, int row)
{
    removeCellInPageDirect(pageIndexOfId(pageId), row);
}

void NotebookDocument::removeCell(int row)
{
    const CellModel *model = cellModel();
    const NotebookCell *c = model ? model->cellAt(row) : nullptr;
    if (!c) return;
    QString label = i18n("Delete Cell");
    if (c->type == CellType::Math) {
        label = i18n("Delete Math Cell");
    } else if (c->type == CellType::Plot) {
        label = i18n("Delete Plot Cell");
    } else if (c->type == CellType::Markdown) {
        label = i18n("Delete Note");
    } else if (c->type == CellType::Latex) {
        label = i18n("Delete LaTeX Cell");
    } else if (c->type == CellType::Image) {
        label = i18n("Delete Image Cell");
    } else if (c->type == CellType::Lua) {
        label = i18n("Delete Lua Cell");
    }
    m_undoStack.push(new RemoveCellCommand(this, row, label));
}

void NotebookDocument::moveCell(int fromRow, int toRow)
{
    CellModel *model = cellModel();
    if (!model || !model->cellAt(fromRow) || !model->cellAt(toRow) || fromRow == toRow) {
        return;
    }
    QString label = i18n("Move Cell");
    if (toRow == fromRow - 1) {
        label = i18n("Move Cell Up");
    } else if (toRow == fromRow + 1) {
        label = i18n("Move Cell Down");
    }
    m_undoStack.push(new MoveCellCommand(this, activePageId(), fromRow, toRow, label));
}

void NotebookDocument::moveCellUp(int row)
{
    if (row > 0) {
        moveCell(row, row - 1);
    }
}

void NotebookDocument::moveCellTo(int fromRow, int toRow)
{
    moveCell(fromRow, toRow);
}

void NotebookDocument::moveCellDown(int row)
{
    const CellModel *model = cellModel();
    if (model && row >= 0 && row < model->rowCount() - 1) {
        moveCell(row, row + 1);
    }
}

void NotebookDocument::evaluateCell(int row)
{
    evaluateCellForRequest(row, QUuid::createUuid().toString(QUuid::WithoutBraces));
}

void NotebookDocument::evaluateCellForRequest(int row, const QString &requestId)
{
    evaluateCellInPageForRequest(m_activePageIndex, row, requestId);
}

void NotebookDocument::evaluateCellInPageForRequest(int pageIndex, int row, const QString &requestId)
{
    CellModel *model = cellModelForPage(pageIndex);
    NotebookCell *cell = model ? model->mutableCellAt(row) : nullptr;
    if (!cell) return;

    if (cell->type == CellType::Plot) {
        renderPlotInPage(pageIndex, row, true);
        return;
    }
    if (cell->type == CellType::Markdown) {
        model->setEditing(row, false);
        return;
    }
    if (cell->type == CellType::Latex) {
        renderLatexInPage(pageIndex, row, true);
        return;
    }
    if (cell->type == CellType::Image) {
        refreshImageInPage(pageIndex, row);
        return;
    }
    if (cell->type == CellType::Lua) {
        const QString cellId = cell->id;
        if (cell->input.trimmed().isEmpty()) {
            cell->luaOutput.clear();
            cell->luaHasValue = false;
            cell->errorMessage.clear();
            cell->busy = false;
            model->notifyCellChanged(row, {
                CellModel::BusyRole,
                CellModel::ErrorMessageRole,
                CellModel::LuaOutputRole,
                CellModel::LuaHasValueRole,
            });
            if (m_symbolRegistry.removeSymbolsForCell(cellId)) {
                Q_EMIT symbolsChanged();
            }
            Q_EMIT cellEvaluationFinished(cellId, requestId, true);
            onQueuedCellFinished(cellId, requestId);
            return;
        }

        clearLastError();
        m_pendingLuaEvaluations[cellId].insert(requestId);
        cell->busy = true;
        cell->errorMessage.clear();
        model->notifyCellChanged(row, {CellModel::BusyRole, CellModel::ErrorMessageRole});

        QHash<QString, SymbolEntry> snapshot;
        const QVector<SymbolEntry> active = m_symbolRegistry.entries();
        snapshot.reserve(active.size());
        for (const SymbolEntry &entry : active) {
            snapshot.insert(entry.name, entry);
        }
        m_lua.evaluate(cellId, cell->input, snapshot, requestId);
        return;
    }
    if (cell->type != CellType::Math) {
        return;
    }

    const QString cellId = cell->id;
    const QString input = cell->input;
    cancelLuaPlaceholderGroupsForCell(cellId);

    // Intercept Maxima ? topic (exact) and ?? topic (search) queries into the Reference panel
    const MaximaHelpQuery helpQuery = MaximaReference::parseHelpQuery(input);
    if (helpQuery.isHelpQuery) {
        cell->errorMessage.clear();
        model->notifyCellChanged(row, {CellModel::ErrorMessageRole});
        Q_EMIT helpLookupRequested(helpQuery.topic, helpQuery.exact);
        Q_EMIT cellEvaluationFinished(cellId, requestId, true);
        onQueuedCellFinished(cellId, requestId);
        return;
    }

    // Resolve ${symbol} placeholders from the shared registry before Maxima sees
    // the expression. Unknown or malformed placeholders fail fast.
    const SymbolRegistry::SubstitutionResult substitution =
        m_symbolRegistry.substituteMathPlaceholders(input);
    if (!substitution.ok) {
        cell->busy = false;
        cell->errorMessage = substitution.error;
        model->notifyCellChanged(row, {CellModel::BusyRole, CellModel::ErrorMessageRole});
        Q_EMIT cellEvaluationFinished(cellId, requestId, false);
        onQueuedCellFinished(cellId, requestId);
        return;
    }
    if (!substitution.pendingLuaCalls.isEmpty()) {
        cell->busy = true;
        cell->errorMessage.clear();
        model->notifyCellChanged(row, {CellModel::BusyRole, CellModel::ErrorMessageRole});
        PendingLuaPlaceholderGroup group;
        group.target = PendingLuaPlaceholderGroup::Target::MathCell;
        group.cellId = cellId;
        group.requestId = requestId;
        group.pageIndex = pageIndex;
        group.row = row;
        group.mathInput = input;
        group.placeholderKeys = substitution.pendingLuaCalls;
        group.remaining = group.placeholderKeys.size();
        const QString groupId = QStringLiteral("luaphgrp%1").arg(++m_nextLuaPlaceholderToken);
        m_pendingLuaPlaceholderGroups.insert(groupId, group);
        startLuaPlaceholderCalls(groupId);
        return;
    }
    startMathEvaluationInPage(pageIndex, row, requestId, input, substitution.output);
}

void NotebookDocument::startMathEvaluationInPage(int pageIndex, int row,
                                                 const QString &requestId,
                                                 const QString &input,
                                                 const QString &expression)
{
    CellModel *model = cellModelForPage(pageIndex);
    NotebookCell *cell = model ? model->mutableCellAt(row) : nullptr;
    if (!cell || cell->type != CellType::Math) {
        return;
    }
    const QString cellId = cell->id;
    const QString boundExpression = m_sliders.bind(expression);
    if (MaximaSession::normalizeExpression(boundExpression).isEmpty()) {
        cell->busy = false;
        cell->errorMessage.clear();
        cell->outputLatex.clear();
        cell->outputLinear.clear();
        cell->output2D.clear();
        cell->capturedPlotScript.clear();
        cell->capturedPlotGeneratedScript.clear();
        cell->capturedPlotSvgPath.clear();
        cell->capturedPlotError.clear();
        m_plotTraces.remove(cellId);
        m_evaluatedSources.insert(cellId, {input});
        m_pendingUpdates.remove(cellId);
        QVector<int> roles = {
            CellModel::BusyRole,
            CellModel::ErrorMessageRole,
            CellModel::OutputLatexRole,
            CellModel::OutputLinearRole,
            CellModel::Output2DRole,
            CellModel::CapturedPlotScriptRole,
            CellModel::CapturedPlotGeneratedScriptRole,
            CellModel::CapturedPlotSvgPathRole,
            CellModel::CapturedPlotErrorRole,
        };
        if (cell->outdated) {
            cell->outdated = false;
            roles << CellModel::OutdatedRole;
        }
        model->notifyCellChanged(row, roles);
        if (m_symbolRegistry.removeSymbolsForCell(cellId)) {
            Q_EMIT symbolsChanged();
        }
        Q_EMIT cellEvaluationFinished(cellId, requestId, true);
        onQueuedCellFinished(cellId, requestId);
        return;
    }

    syncToolPaths();
    clearLastError();
    m_evaluatedSources.insert(cellId, {input});
    m_pendingUpdates.remove(cellId);
    m_pendingCellEvaluations[cellId].insert(requestId);
    cell->busy = true;
    cell->errorMessage.clear();
    model->notifyCellChanged(row, {CellModel::BusyRole, CellModel::ErrorMessageRole});

    const bool preferFloat = m_settings ? m_settings->preferFloatOutput() : false;
    const int precision = m_settings ? m_settings->numericPrecision() : 16;
    m_maxima.setFormatSymbols(m_settings ? m_settings->formatMaximaSymbols() : true);
    if (m_pendingCellEvaluations.value(cellId).contains(requestId)) {
        m_maxima.evaluate(cellId, boundExpression, preferFloat, precision, requestId);
    }
}

QHash<QString, SymbolEntry> NotebookDocument::luaRegistrySnapshot() const
{
    QHash<QString, SymbolEntry> snapshot;
    const QVector<SymbolEntry> active = m_symbolRegistry.entries();
    snapshot.reserve(active.size());
    for (const SymbolEntry &entry : active) {
        snapshot.insert(entry.name, entry);
    }
    return snapshot;
}

void NotebookDocument::startLuaPlaceholderCalls(const QString &groupId)
{
    const auto it = m_pendingLuaPlaceholderGroups.constFind(groupId);
    if (it == m_pendingLuaPlaceholderGroups.cend()) {
        return;
    }
    const PendingLuaPlaceholderGroup group = it.value();
    QVector<QPair<QString, QString>> calls;
    calls.reserve(group.placeholderKeys.size());
    for (const QString &key : group.placeholderKeys) {
        QString callName;
        QStringList callArguments;
        if (!SymbolRegistry::parseFunctionCall(key, &callName, &callArguments)) {
            auto groupIt = m_pendingLuaPlaceholderGroups.find(groupId);
            if (groupIt != m_pendingLuaPlaceholderGroups.end()) {
                PendingLuaPlaceholderGroup failed = groupIt.value();
                failed.failed = true;
                failed.error = i18n("Invalid Lua function call '${%1}'.", key);
                m_pendingLuaPlaceholderGroups.erase(groupIt);
                finishLuaPlaceholderGroup(failed);
            }
            return;
        }
        // Resolve the active registry entry rather than the Lua global so
        // smax.set functions, undo/delete fallbacks, and shadowed globals all
        // use the same last-writer-wins function.
        const QString source = QStringLiteral("smax.get(\"%1\")(%2)")
                                   .arg(callName, callArguments.join(QStringLiteral(", ")));
        calls.append({key, source});
    }
    const QHash<QString, SymbolEntry> snapshot = luaRegistrySnapshot();
    for (int i = 0; i < calls.size(); ++i) {
        const QString syntheticCellId = QStringLiteral("luaph:%1:%2").arg(groupId).arg(i);
        m_pendingLuaPlaceholderCalls.insert(syntheticCellId, {groupId, calls.at(i).first});
        m_lua.evaluate(syntheticCellId, calls.at(i).second, snapshot, groupId, false);
    }
}

void NotebookDocument::cancelLuaPlaceholderGroupsForCell(const QString &cellId)
{
    if (cellId.isEmpty()) {
        return;
    }
    QStringList groupIds;
    for (auto it = m_pendingLuaPlaceholderGroups.begin();
         it != m_pendingLuaPlaceholderGroups.end();) {
        if (it->cellId == cellId) {
            groupIds.append(it.key());
            it = m_pendingLuaPlaceholderGroups.erase(it);
        } else {
            ++it;
        }
    }
    if (groupIds.isEmpty()) {
        return;
    }
    QSet<QString> groupSet(groupIds.cbegin(), groupIds.cend());
    QStringList syntheticIds;
    for (auto it = m_pendingLuaPlaceholderCalls.begin();
         it != m_pendingLuaPlaceholderCalls.end();) {
        if (groupSet.contains(it->groupId)) {
            syntheticIds.append(it.key());
            it = m_pendingLuaPlaceholderCalls.erase(it);
        } else {
            ++it;
        }
    }
    for (const QString &syntheticId : syntheticIds) {
        m_lua.cancelQueued(syntheticId);
    }
}

void NotebookDocument::handleLuaPlaceholderCallFinished(const PendingLuaPlaceholderCall &call,
                                                        const LuaEvalResult &result)
{
    auto groupIt = m_pendingLuaPlaceholderGroups.find(call.groupId);
    if (groupIt == m_pendingLuaPlaceholderGroups.end()) {
        return;
    }
    PendingLuaPlaceholderGroup &group = groupIt.value();
    if (!group.failed) {
        if (!result.success) {
            group.failed = true;
            group.error = i18n("Lua function call '${%1}' failed: %2",
                               call.placeholderKey, result.errorMessage);
        } else if (!result.hasReturnValue) {
            group.failed = true;
            group.error = i18n(
                "Lua function call '${%1}' must return a finite number, boolean, or string.",
                call.placeholderKey);
        } else {
            SymbolEntry entry;
            entry.value = result.returnValue;
            entry.origin = SymbolOrigin::Lua;
            entry.isString = result.returnIsString;
            const QString formatted = group.target == PendingLuaPlaceholderGroup::Target::MathCell
                ? SymbolRegistry::formatForMaxima(entry)
                : SymbolRegistry::formatForGnuplot(entry);
            group.resolvedCalls.insert(call.placeholderKey, formatted);
        }
    }
    --group.remaining;
    if (group.remaining > 0) {
        return;
    }
    const PendingLuaPlaceholderGroup finished = group;
    m_pendingLuaPlaceholderGroups.erase(groupIt);
    finishLuaPlaceholderGroup(finished);
}

void NotebookDocument::finishLuaPlaceholderGroup(const PendingLuaPlaceholderGroup &group)
{
    if (group.target == PendingLuaPlaceholderGroup::Target::MathCell) {
        const CellLocation loc = findCellById(group.cellId);
        if (!loc || loc.cell->type != CellType::Math) {
            return;
        }
        if (group.failed) {
            loc.cell->busy = false;
            loc.cell->errorMessage = group.error;
            loc.model->notifyCellChanged(loc.row, {CellModel::BusyRole, CellModel::ErrorMessageRole});
            Q_EMIT cellEvaluationFinished(group.cellId, group.requestId, false);
            onQueuedCellFinished(group.cellId, group.requestId);
            return;
        }
        const SymbolRegistry::SubstitutionResult substitution =
            m_symbolRegistry.substituteMathPlaceholders(group.mathInput, group.resolvedCalls);
        if (!substitution.ok || !substitution.pendingLuaCalls.isEmpty()) {
            loc.cell->busy = false;
            loc.cell->errorMessage = substitution.ok
                ? i18n("A Lua function call placeholder could not be resolved.")
                : substitution.error;
            loc.model->notifyCellChanged(loc.row, {CellModel::BusyRole, CellModel::ErrorMessageRole});
            Q_EMIT cellEvaluationFinished(group.cellId, group.requestId, false);
            onQueuedCellFinished(group.cellId, group.requestId);
            return;
        }
        startMathEvaluationInPage(loc.pageIndex, loc.row, group.requestId,
                                  group.mathInput, substitution.output);
        return;
    }

    const CellLocation loc = findCellById(group.cellId);
    if (!loc || loc.cell->type != CellType::Plot) {
        return;
    }
    if (group.failed) {
        handleGnuplotFinished(QStringLiteral("plot:%1").arg(group.cellId), {}, {}, group.error);
        return;
    }
    resolvePlotPlaceholdersInPage(loc.pageIndex, loc.row, group.resolvedCalls);
}

void NotebookDocument::evaluateAll()
{
    evaluateAllForRequest(QUuid::createUuid().toString(QUuid::WithoutBraces));
}

void NotebookDocument::evaluateAllForRequest(const QString &requestId)
{
    syncToolPaths();
    clearLastError();
    cancelEvalQueue();

    m_evalQueueRunning = true;
    for (int pageIndex = 0; pageIndex < pageCount(); ++pageIndex) {
        CellModel *model = cellModelForPage(pageIndex);
        if (!model) continue;
        for (int row = 0; row < model->rowCount(); ++row) {
            const NotebookCell *cell = model->cellAt(row);
            if (!cell) continue;
            if (cell->type == CellType::Math || cell->type == CellType::Lua) {
                if (!cell->input.trimmed().isEmpty()) {
                    m_evalQueue.enqueue({cell->id, requestId});
                }
            } else if (cell->type == CellType::Plot) {
                m_evalQueue.enqueue({cell->id, requestId});
            } else if (cell->type == CellType::Markdown) {
                model->setEditing(row, false);
            } else if (cell->type == CellType::Latex) {
                m_evalQueue.enqueue({cell->id, requestId});
            }
        }
    }

    if (m_evalQueue.isEmpty()) {
        m_evalQueueRunning = false;
        return;
    }
    advanceEvalQueue();
}

void NotebookDocument::evaluatePage(int pageIndex)
{
    evaluatePageForRequest(pageIndex < 0 ? m_activePageIndex : pageIndex,
                           QUuid::createUuid().toString(QUuid::WithoutBraces));
}

void NotebookDocument::evaluatePageForRequest(int pageIndex, const QString &requestId)
{
    CellModel *model = cellModelForPage(pageIndex);
    if (!model) {
        return;
    }
    syncToolPaths();
    clearLastError();
    cancelEvalQueue();

    m_evalQueueRunning = true;
    for (int row = 0; row < model->rowCount(); ++row) {
        const NotebookCell *cell = model->cellAt(row);
        if (!cell) continue;
        if (cell->type == CellType::Math || cell->type == CellType::Lua) {
            if (!cell->input.trimmed().isEmpty()) {
                m_evalQueue.enqueue({cell->id, requestId});
            }
        } else if (cell->type == CellType::Plot) {
            m_evalQueue.enqueue({cell->id, requestId});
        } else if (cell->type == CellType::Markdown) {
            model->setEditing(row, false);
        } else if (cell->type == CellType::Latex) {
            m_evalQueue.enqueue({cell->id, requestId});
        }
    }

    if (m_evalQueue.isEmpty()) {
        m_evalQueueRunning = false;
        return;
    }
    advanceEvalQueue();
}

void NotebookDocument::cancelEvalQueue()
{
    m_evalQueue.clear();
    m_evalQueueRunning = false;
    m_activeQueuedCellId.clear();
    m_activeQueuedRequestId.clear();
    m_evalQueueNeedsAdvance = false;
    m_advancingEvalQueue = false;
}

void NotebookDocument::advanceEvalQueue()
{
    if (m_advancingEvalQueue) {
        m_evalQueueNeedsAdvance = true;
        return;
    }
    m_advancingEvalQueue = true;
    do {
        m_evalQueueNeedsAdvance = false;
        if (!m_evalQueueRunning || m_evalQueue.isEmpty()) {
            m_evalQueueRunning = false;
            m_activeQueuedCellId.clear();
            m_activeQueuedRequestId.clear();
            break;
        }
        const QueuedEvalItem item = m_evalQueue.dequeue();
        const CellLocation loc = findCellById(item.cellId);
        if (!loc) {
            m_evalQueueNeedsAdvance = true;
            continue;
        }
        m_activeQueuedCellId = item.cellId;
        m_activeQueuedRequestId = item.requestId;
        switch (loc.cell->type) {
        case CellType::Math:
        case CellType::Lua:
            evaluateCellInPageForRequest(loc.pageIndex, loc.row, item.requestId);
            break;
        case CellType::Plot:
            renderPlotInPage(loc.pageIndex, loc.row, true);
            break;
        case CellType::Latex:
            renderLatexInPage(loc.pageIndex, loc.row, true);
            break;
        default:
            m_activeQueuedCellId.clear();
            m_activeQueuedRequestId.clear();
            m_evalQueueNeedsAdvance = true;
            break;
        }
    } while (m_evalQueueNeedsAdvance);
    m_advancingEvalQueue = false;
}

void NotebookDocument::onQueuedCellFinished(const QString &cellId, const QString &requestId)
{
    if (!m_evalQueueRunning || cellId.isEmpty() || cellId != m_activeQueuedCellId) {
        return;
    }
    if (!requestId.isEmpty() && !m_activeQueuedRequestId.isEmpty()
        && requestId != m_activeQueuedRequestId) {
        return;
    }
    m_activeQueuedCellId.clear();
    m_activeQueuedRequestId.clear();
    advanceEvalQueue();
}

GnuplotTheme NotebookDocument::resolvedThemeForPlot(const PlotSpec &spec) const
{
    const QString appDefault = m_settings ? m_settings->defaultPlotStyle() : QStringLiteral("breeze");
    const QString effectiveStyle = GnuplotEngine::resolvePlotStyle(spec.style, appDefault);
    GnuplotTheme theme = GnuplotEngine::resolveThemeForStyle(effectiveStyle, m_theme);
    theme.formatSymbols = m_settings ? m_settings->formatMaximaSymbols() : true;
    return theme;
}

GnuplotTheme NotebookDocument::resolvedThemeForPlotExport(const PlotSpec &spec) const
{
    const QString appDefault = m_settings ? m_settings->defaultExportPlotStyle() : QStringLiteral("gnuplot");
    const QString effectiveStyle = GnuplotEngine::resolvePlotStyle(spec.exportStyle, appDefault);
    GnuplotTheme theme = GnuplotEngine::resolveThemeForStyle(effectiveStyle, m_theme);
    theme.formatSymbols = m_settings ? m_settings->formatMaximaSymbols() : true;
    return theme;
}

QSize NotebookDocument::resolvedSizeForPlot(const PlotSpec &spec) const
{
    const int defaultW = m_settings ? m_settings->plotWidth() : 760;
    const int defaultH = m_settings ? m_settings->plotHeight() : 440;
    const int w = (spec.width > 0) ? spec.width : defaultW;
    const int h = (spec.height > 0) ? spec.height : defaultH;
    return {w, h};
}

void NotebookDocument::applyMaximaMetadataToCell(NotebookCell *cell,
                                                 const QString &maximaInput,
                                                 const QString &rawMaximaGp,
                                                 bool preserveCustom)
{
    if (!cell || rawMaximaGp.trimmed().isEmpty()) {
        return;
    }
    const MaximaPlotMetadata meta = GnuplotEngine::parseMaximaPlot(maximaInput, rawMaximaGp);
    const QStringList &custom = cell->plotCustomFields;

    cell->plot.mode = meta.mode;
    cell->plot.expressions = meta.expressions;
    cell->plot.rawScript = GnuplotEngine::cleanMaximaRawScript(rawMaximaGp);

    if (!preserveCustom || !custom.contains(QStringLiteral("title"))) {
        cell->plot.title = meta.title;
    }
    if (!preserveCustom || !custom.contains(QStringLiteral("xLabel"))) {
        cell->plot.xLabel = meta.xLabel;
    }
    if (!preserveCustom || !custom.contains(QStringLiteral("yLabel"))) {
        cell->plot.yLabel = meta.yLabel;
    }
    if (!preserveCustom || !custom.contains(QStringLiteral("zLabel"))) {
        cell->plot.zLabel = meta.zLabel;
    }
    if (!preserveCustom || !custom.contains(QStringLiteral("xRange"))) {
        if (meta.hasXRange) {
            cell->plot.xMin = meta.xMin;
            cell->plot.xMax = meta.xMax;
            cell->plot.autoX = false;
        } else {
            cell->plot.autoX = true;
        }
    }
    if (!preserveCustom || !custom.contains(QStringLiteral("yRange"))) {
        if (meta.hasYRange) {
            cell->plot.yMin = meta.yMin;
            cell->plot.yMax = meta.yMax;
        }
        cell->plot.autoY = true;
    }
    if (meta.hasTRange && (!preserveCustom || !custom.contains(QStringLiteral("tRange")))) {
        cell->plot.tMin = meta.tMin;
        cell->plot.tMax = meta.tMax;
    }
    if (!preserveCustom || !custom.contains(QStringLiteral("showGrid"))) {
        cell->plot.showGrid = meta.showGrid;
    }
    if (!preserveCustom || !custom.contains(QStringLiteral("showLegend"))) {
        cell->plot.showLegend = meta.showLegend;
    }
    if (!preserveCustom || !custom.contains(QStringLiteral("viewRot"))) {
        cell->plot.viewRotX = meta.viewRotX;
        cell->plot.viewRotZ = meta.viewRotZ;
    }
}

void NotebookDocument::evaluateExpression(const QString &requestId, const QString &code)
{
    syncToolPaths();
    const bool preferFloat = m_settings ? m_settings->preferFloatOutput() : false;
    const int precision = m_settings ? m_settings->numericPrecision() : 16;
    m_maxima.setFormatSymbols(m_settings ? m_settings->formatMaximaSymbols() : true);
    m_maxima.evaluate(requestId, m_sliders.bind(code), preferFloat, precision);
}

bool NotebookDocument::isExpressionRequestId(const QString &id)
{
    return id.startsWith(QStringLiteral("mcp-"));
}

void NotebookDocument::renderPlotCell(int row)
{
    renderPlotInPage(m_activePageIndex, row, true);
}

void NotebookDocument::redrawPlotCell(int row)
{
    renderPlotInPage(m_activePageIndex, row, false);
}

// Alternate two files so QML can still read the displayed frame while
// Gnuplot writes its replacement, even during continuous slider playback.
static QString previewFileName(const NotebookCell &cell)
{
    const bool captured = cell.type == CellType::Math;
    return QStringLiteral("%1_%2_%3.svg")
        .arg(captured ? QStringLiteral("cap") : QStringLiteral("plot"), safeFileTokenForCellId(cell.id))
        .arg((captured ? cell.capturedPlotRevision : cell.plotRevision) % 2);
}

void NotebookDocument::renderPlot(int row, bool evaluatePlaceholders)
{
    renderPlotInPage(m_activePageIndex, row, evaluatePlaceholders);
}

void NotebookDocument::renderPlotInPage(int pageIndex, int row, bool evaluatePlaceholders)
{
    CellModel *model = cellModelForPage(pageIndex);
    NotebookCell *cell = model ? model->mutableCellAt(row) : nullptr;
    if (!cell) return;

    syncToolPaths();
    if (cell->type == CellType::Math && !cell->capturedPlotScript.isEmpty()) {
        const QSize sz = resolvedSizeForPlot(cell->plot);
        const GnuplotTheme effectiveTheme = resolvedThemeForPlot(cell->plot);
        const QString outPath = m_plotTempDir->filePath(previewFileName(*cell));
        const QString script = GnuplotEngine::restyleMaximaPlotScript(
            cell->capturedPlotScript, effectiveTheme, outPath, QStringLiteral("svg"),
            sz.width(), sz.height(), &cell->plot);
        cell->capturedPlotGeneratedScript = script;
        cell->capturedPlotError.clear();
        model->notifyCellChanged(row, {
            CellModel::CapturedPlotGeneratedScriptRole,
            CellModel::CapturedPlotErrorRole,
        });
        m_gnuplot.renderScriptAsync(QStringLiteral("cap:%1").arg(cell->id), script, outPath,
                                    cell->plot.mode == QStringLiteral("plot2d"));
        return;
    }

    if (cell->type != CellType::Plot) {
        return;
    }

    const QString plotPhCellId = QStringLiteral("plotph:%1").arg(cell->id);
    const QString requestId = QStringLiteral("plot:%1").arg(cell->id);
    if (m_pendingPlotPlaceholders.contains(cell->id)) {
        // A pending explicit evaluation will already use the latest appearance.
        if (!evaluatePlaceholders && cell->boundMathCellId.isEmpty()
            && m_pendingPlotPlaceholders.value(cell->id).placeholders == GnuplotEngine::extractPlotSpecPlaceholders(cell->plot)) {
            return;
        }
        m_pendingPlotPlaceholders.remove(cell->id);
        m_maxima.cancelQueuedCellEvaluations(plotPhCellId);
    }
    m_gnuplot.cancelRender(requestId);
    cancelLuaPlaceholderGroupsForCell(cell->id);

    // If bound to a Maxima Math cell, pull the latest captured script on manual Plot/render
    if (!cell->boundMathCellId.isEmpty()) {
        const CellLocation src = findCellById(cell->boundMathCellId);
        if (src && src.cell->type == CellType::Math) {
            if (!src.cell->capturedPlotScript.isEmpty() && src.cell->capturedPlotScript != cell->boundPlotScript) {
                if (!src.cell->outdated) m_pendingUpdates.remove(cell->id);
                cell->boundPlotScript = src.cell->capturedPlotScript;
                applyMaximaMetadataToCell(cell, src.cell->input, src.cell->capturedPlotScript, true);
                model->notifyPlotMetadataChanged(row);
            }
        }
    }

    if (!cell->boundMathCellId.isEmpty()) {
        if (cell->boundPlotScript.isEmpty()) {
            handleGnuplotFinished(requestId, {}, {}, i18n("Run the linked Math cell before plotting."));
            return;
        }
        const QString outPath = m_plotTempDir->filePath(previewFileName(*cell));
        const QSize updatedSz = resolvedSizeForPlot(cell->plot);
        const GnuplotTheme updatedTheme = resolvedThemeForPlot(cell->plot);
        const QString script = GnuplotEngine::restyleMaximaPlotScript(
            cell->boundPlotScript, updatedTheme, outPath, QStringLiteral("svg"),
            updatedSz.width(), updatedSz.height(), &cell->plot);
        cell->plotGeneratedScript = script;
        cell->plotBusy = true;
        cell->plotError.clear();
        model->notifyCellChanged(row, {
            CellModel::PlotGeneratedScriptRole,
            CellModel::PlotBusyRole,
            CellModel::PlotErrorRole,
        });
        m_gnuplot.renderScriptAsync(requestId, script, outPath, cell->plot.mode == QStringLiteral("plot2d"));
        return;
    }

    if (!evaluatePlaceholders) {
        startGnuplotPlotRenderInPage(pageIndex, row);
        return;
    }
    cell->plotResolvedPlaceholders.clear();
    const QStringList placeholders = GnuplotEngine::extractPlotSpecPlaceholders(cell->plot);
    m_evaluatedSources.insert(cell->id, placeholders);
    m_pendingUpdates.remove(cell->id);
    if (!placeholders.isEmpty()) {
        QStringList luaCalls;
        for (const QString &placeholder : placeholders) {
            const QString trimmed = placeholder.trimmed();
            const std::optional<SymbolEntry> entry = m_symbolRegistry.lookup(trimmed);
            if (entry && entry->isFunction) {
                handleGnuplotFinished(
                    requestId, {}, {},
                    i18n("Lua function '%1' must be called as ${%1(...)}.", trimmed));
                return;
            }
            QString callName;
            QStringList callArguments;
            QString callError;
            if (SymbolRegistry::parseFunctionCall(trimmed, &callName, &callArguments, &callError)) {
                const std::optional<SymbolEntry> functionEntry = m_symbolRegistry.lookup(callName);
                if (functionEntry && functionEntry->isFunction && !luaCalls.contains(placeholder)) {
                    luaCalls.append(placeholder);
                }
            } else if (!callError.isEmpty()) {
                handleGnuplotFinished(
                    requestId, {}, {},
                    i18n("Invalid Lua function call in placeholder '${%1}': %2",
                         trimmed, callError));
                return;
            }
        }
        if (!luaCalls.isEmpty()) {
            cell->plotBusy = true;
            cell->plotError.clear();
            model->notifyCellChanged(row, {
                CellModel::PlotBusyRole,
                CellModel::PlotErrorRole,
            });
            PendingLuaPlaceholderGroup group;
            group.target = PendingLuaPlaceholderGroup::Target::PlotCell;
            group.cellId = cell->id;
            group.pageIndex = pageIndex;
            group.row = row;
            group.placeholderKeys = luaCalls;
            group.remaining = luaCalls.size();
            const QString groupId = QStringLiteral("luaphgrp%1").arg(++m_nextLuaPlaceholderToken);
            m_pendingLuaPlaceholderGroups.insert(groupId, group);
            startLuaPlaceholderCalls(groupId);
            return;
        }
    }
    resolvePlotPlaceholdersInPage(pageIndex, row, {});
}

void NotebookDocument::resolvePlotPlaceholdersInPage(
    int pageIndex, int row, const QHash<QString, QString> &resolvedLuaCalls)
{
    CellModel *model = cellModelForPage(pageIndex);
    NotebookCell *cell = model ? model->mutableCellAt(row) : nullptr;
    if (!cell || cell->type != CellType::Plot) {
        return;
    }
    const QString plotPhCellId = QStringLiteral("plotph:%1").arg(cell->id);
    const QString requestId = QStringLiteral("plot:%1").arg(cell->id);
    const QStringList placeholders = GnuplotEngine::extractPlotSpecPlaceholders(cell->plot);
    QHash<QString, QString> preResolved;
    QStringList maximaMisses;
    for (const QString &placeholder : placeholders) {
        const QString trimmed = placeholder.trimmed();
        const std::optional<SymbolEntry> entry = m_symbolRegistry.lookup(trimmed);
        if (entry && entry->isFunction) {
            handleGnuplotFinished(
                requestId, {}, {},
                i18n("Lua function '%1' must be called as ${%1(...)}.", trimmed));
            return;
        }
        // Maxima-origin slider variables keep using the live Maxima batch
        // path so dragging a slider still updates the plot.
        if (entry && !(entry->origin == SymbolOrigin::Maxima
                       && m_sliders.indexOf(trimmed) >= 0)) {
            preResolved.insert(placeholder, SymbolRegistry::formatForGnuplot(*entry));
            continue;
        }
        QString callName;
        QStringList callArguments;
        QString callError;
        if (SymbolRegistry::parseFunctionCall(trimmed, &callName, &callArguments, &callError)) {
            const std::optional<SymbolEntry> functionEntry = m_symbolRegistry.lookup(callName);
            if (functionEntry && functionEntry->isFunction) {
                if (!resolvedLuaCalls.contains(placeholder)) {
                    handleGnuplotFinished(
                        requestId, {}, {},
                        i18n("No Lua result was found for '${%1}'.", placeholder));
                    return;
                }
                preResolved.insert(placeholder, resolvedLuaCalls.value(placeholder));
                continue;
            }
        } else if (!callError.isEmpty()) {
            handleGnuplotFinished(
                requestId, {}, {},
                i18n("Invalid Lua function call in placeholder '${%1}': %2",
                     trimmed, callError));
            return;
        }
        maximaMisses.append(placeholder);
    }

    if (maximaMisses.isEmpty()) {
        cell->plotResolvedPlaceholders = std::move(preResolved);
        startGnuplotPlotRenderInPage(pageIndex, row);
        return;
    }

    const quint64 tokenNum = ++m_nextPlotPlaceholderToken;
    const QString reqId = QStringLiteral("plotph-req-%1").arg(tokenNum);
    const QString separator = QStringLiteral("@@SMAX_PH_%1@@").arg(MaximaSession::generateRequestToken());

    PendingPlotPlaceholderEval pending;
    pending.requestId = reqId;
    pending.placeholders = maximaMisses;
    pending.separator = separator;
    pending.preResolved = std::move(preResolved);
    m_pendingPlotPlaceholders.insert(cell->id, pending);

    cell->plotBusy = true;
    cell->plotError.clear();
    model->notifyCellChanged(row, {
        CellModel::PlotBusyRole,
        CellModel::PlotErrorRole,
    });

    const QString batchExpr = MaximaSession::buildBatchEvalExpression(maximaMisses, separator);
    const bool preferFloat = m_settings ? m_settings->preferFloatOutput() : false;
    const int precision = m_settings ? m_settings->numericPrecision() : 16;
    m_maxima.setFormatSymbols(m_settings ? m_settings->formatMaximaSymbols() : true);
    m_maxima.evaluate(plotPhCellId, m_sliders.bind(batchExpr), preferFloat, precision, reqId, true);
}

void NotebookDocument::startGnuplotPlotRender(int row)
{
    startGnuplotPlotRenderInPage(m_activePageIndex, row);
}

void NotebookDocument::startGnuplotPlotRenderInPage(int pageIndex, int row)
{
    CellModel *model = cellModelForPage(pageIndex);
    NotebookCell *cell = model ? model->mutableCellAt(row) : nullptr;
    if (!cell || cell->type != CellType::Plot) {
        return;
    }

    const QSize sz = resolvedSizeForPlot(cell->plot);
    const GnuplotTheme effectiveTheme = resolvedThemeForPlot(cell->plot);
    const QString outPath = m_plotTempDir->filePath(previewFileName(*cell));
    const QString requestId = QStringLiteral("plot:%1").arg(cell->id);
    QString error;
    const QString script = GnuplotEngine::buildScript(
        cell->plot, effectiveTheme, outPath, QStringLiteral("svg"), sz.width(), sz.height(),
        cell->plotResolvedPlaceholders, &error);
    if (script.isEmpty()) {
        handleGnuplotFinished(requestId, {}, {}, error);
        return;
    }

    const PlotSpec &spec = cell->plot;
    const bool captureBounds = spec.mode != QStringLiteral("script") && spec.mode != QStringLiteral("polar")
        && (spec.mode != QStringLiteral("parametric") || !spec.autoY)
        && (!spec.xMinExpr.isEmpty() || !spec.xMaxExpr.isEmpty()
            || (!spec.autoY && (!spec.yMinExpr.isEmpty() || !spec.yMaxExpr.isEmpty())));
    cell->plotGeneratedScript = script;
    cell->plotBusy = true;
    cell->plotError.clear();
    model->notifyCellChanged(row, {
        CellModel::PlotGeneratedScriptRole,
        CellModel::PlotBusyRole,
        CellModel::PlotErrorRole,
    });
    m_gnuplot.renderScriptAsync(requestId, script, outPath, captureBounds || spec.mode == QStringLiteral("plot2d"));
}

void NotebookDocument::renderPlotCellById(const QString &cellId)
{
    const CellLocation loc = findCellById(cellId);
    if (loc) {
        renderPlotInPage(loc.pageIndex, loc.row, true);
    }
}

void NotebookDocument::redrawPlotCellById(const QString &cellId)
{
    const CellLocation loc = findCellById(cellId);
    if (loc) {
        renderPlotInPage(loc.pageIndex, loc.row, false);
    }
}

void NotebookDocument::refreshImageCellById(const QString &cellId)
{
    const CellLocation loc = findCellById(cellId);
    if (loc) {
        refreshImageInPage(loc.pageIndex, loc.row);
    }
}

// Use Gnuplot's actual coordinates for bounds such as -${p}, pi/2 or sqrt(2).
// An unrendered expression must never jump to the numeric fallback on navigation.
static bool useRenderedBounds(PlotSpec &spec, const QRectF &bounds)
{
    if (!spec.xMinExpr.isEmpty() || !spec.xMaxExpr.isEmpty()) {
        if (bounds.isNull()) return false;
        spec.xMin = bounds.left();
        spec.xMax = bounds.right();
        spec.xMinExpr.clear();
        spec.xMaxExpr.clear();
    }
    if (!spec.autoY && (!spec.yMinExpr.isEmpty() || !spec.yMaxExpr.isEmpty())) {
        if (bounds.isNull()) return false;
        spec.yMin = bounds.top();
        spec.yMax = bounds.bottom();
        spec.yMinExpr.clear();
        spec.yMaxExpr.clear();
    }
    return true;
}

void NotebookDocument::zoomPlotCell(int row, double factor)
{
    const CellModel *model = cellModel();
    const NotebookCell *cell = model ? model->cellAt(row) : nullptr;
    const bool isPlotTarget = cell && (cell->type == CellType::Plot
                                       || (cell->type == CellType::Math && !cell->capturedPlotScript.isEmpty()));
    if (!isPlotTarget || factor <= 0.0) return;

    PlotSpec afterPlot = cell->plot;
    QStringList afterCustom = cell->plotCustomFields;

    if (!useRenderedBounds(afterPlot, cell->plotRenderedBounds)) {
        handleGnuplotFinished(QStringLiteral("plot:%1").arg(cell->id), {}, {},
                              i18n("Click Plot to evaluate the range before zooming or panning."));
        return;
    }
    const double cx = 0.5 * (afterPlot.xMin + afterPlot.xMax);
    const double halfX = 0.5 * (afterPlot.xMax - afterPlot.xMin) * factor;
    afterPlot.xMin = cx - halfX;
    afterPlot.xMax = cx + halfX;
    afterPlot.autoX = false;
    if (!afterCustom.contains(QStringLiteral("xRange"))) {
        afterCustom.append(QStringLiteral("xRange"));
    }

    if (!afterPlot.autoY) {
        const double cy = 0.5 * (afterPlot.yMin + afterPlot.yMax);
        const double halfY = 0.5 * (afterPlot.yMax - afterPlot.yMin) * factor;
        afterPlot.yMin = cy - halfY;
        afterPlot.yMax = cy + halfY;
        if (!afterCustom.contains(QStringLiteral("yRange"))) {
            afterCustom.append(QStringLiteral("yRange"));
        }
    }

    m_undoStack.push(new EditPlotStateCommand(
        this,
        cell->id,
        QStringLiteral("zoom"),
        cell->plot,
        cell->plotCustomFields,
        cell->boundAutoUpdate,
        afterPlot,
        afterCustom,
        cell->boundAutoUpdate,
        true,
        i18n("Zoom Plot")));
}

void NotebookDocument::panPlotCell(int row, double dxFraction, double dyFraction)
{
    const CellModel *model = cellModel();
    const NotebookCell *cell = model ? model->cellAt(row) : nullptr;
    const bool isPlotTarget = cell && (cell->type == CellType::Plot
                                       || (cell->type == CellType::Math && !cell->capturedPlotScript.isEmpty()));
    if (!isPlotTarget) return;

    PlotSpec afterPlot = cell->plot;
    QStringList afterCustom = cell->plotCustomFields;

    if (!useRenderedBounds(afterPlot, cell->plotRenderedBounds)) {
        handleGnuplotFinished(QStringLiteral("plot:%1").arg(cell->id), {}, {},
                              i18n("Click Plot to evaluate the range before zooming or panning."));
        return;
    }
    const double spanX = afterPlot.xMax - afterPlot.xMin;
    afterPlot.xMin = afterPlot.xMin + spanX * dxFraction;
    afterPlot.xMax = afterPlot.xMax + spanX * dxFraction;
    afterPlot.autoX = false;
    if (!afterCustom.contains(QStringLiteral("xRange"))) {
        afterCustom.append(QStringLiteral("xRange"));
    }

    if (!afterPlot.autoY) {
        const double spanY = afterPlot.yMax - afterPlot.yMin;
        afterPlot.yMin = afterPlot.yMin + spanY * dyFraction;
        afterPlot.yMax = afterPlot.yMax + spanY * dyFraction;
        if (!afterCustom.contains(QStringLiteral("yRange"))) {
            afterCustom.append(QStringLiteral("yRange"));
        }
    }

    m_undoStack.push(new EditPlotStateCommand(
        this,
        cell->id,
        QStringLiteral("pan"),
        cell->plot,
        cell->plotCustomFields,
        cell->boundAutoUpdate,
        afterPlot,
        afterCustom,
        cell->boundAutoUpdate,
        true,
        i18n("Pan Plot")));
}

void NotebookDocument::resetPlotView(int row)
{
    const CellModel *model = cellModel();
    const NotebookCell *cell = model ? model->cellAt(row) : nullptr;
    const bool isCaptured = cell && cell->type == CellType::Math && !cell->capturedPlotScript.isEmpty();
    const bool isBound = cell && cell->type == CellType::Plot && !cell->boundMathCellId.isEmpty() && !cell->boundPlotScript.isEmpty();
    if (!cell || (cell->type != CellType::Plot && !isCaptured)) return;

    NotebookCell preview = *cell;
    if (isCaptured || isBound) {
        preview.plotCustomFields.removeAll(QStringLiteral("xRange"));
        preview.plotCustomFields.removeAll(QStringLiteral("yRange"));
        preview.plotCustomFields.removeAll(QStringLiteral("viewRot"));
        const QString &gp = isCaptured ? cell->capturedPlotScript : cell->boundPlotScript;
        QString inputStr = isCaptured ? cell->input : QString();
        if (isBound) {
            const CellLocation src = findCellById(cell->boundMathCellId);
            if (src) {
                inputStr = src.cell->input;
            }
        }
        applyMaximaMetadataToCell(&preview, inputStr, gp, true);
    } else {
        preview.plot.xMin = -10.0;
        preview.plot.xMax = 10.0;
        preview.plot.yMin = -2.0;
        preview.plot.yMax = 2.0;
        preview.plot.xMinExpr.clear();
        preview.plot.xMaxExpr.clear();
        preview.plot.yMinExpr.clear();
        preview.plot.yMaxExpr.clear();
        preview.plot.autoX = false;
        preview.plot.autoY = true;
        preview.plot.viewRotX = 60.0;
        preview.plot.viewRotZ = 30.0;
    }

    m_undoStack.push(new EditPlotStateCommand(
        this,
        cell->id,
        QString(),
        cell->plot,
        cell->plotCustomFields,
        cell->boundAutoUpdate,
        preview.plot,
        preview.plotCustomFields,
        cell->boundAutoUpdate,
        true,
        i18n("Reset Plot View")));
}

void NotebookDocument::rotatePlot3D(int row, double dRotX, double dRotZ)
{
    const CellModel *model = cellModel();
    const NotebookCell *cell = model ? model->cellAt(row) : nullptr;
    const bool isPlotTarget = cell && (cell->type == CellType::Plot
                                       || (cell->type == CellType::Math && !cell->capturedPlotScript.isEmpty()));
    if (!isPlotTarget) return;

    PlotSpec afterPlot = cell->plot;
    QStringList afterCustom = cell->plotCustomFields;

    afterPlot.viewRotX = std::clamp(afterPlot.viewRotX + dRotX, 5.0, 175.0);
    afterPlot.viewRotZ = std::fmod(afterPlot.viewRotZ + dRotZ + 360.0, 360.0);
    if (!afterCustom.contains(QStringLiteral("viewRot"))) {
        afterCustom.append(QStringLiteral("viewRot"));
    }

    m_undoStack.push(new EditPlotStateCommand(
        this,
        cell->id,
        QStringLiteral("rotate3d"),
        cell->plot,
        cell->plotCustomFields,
        cell->boundAutoUpdate,
        afterPlot,
        afterCustom,
        cell->boundAutoUpdate,
        true,
        i18n("Rotate 3D Plot")));
}

QString NotebookDocument::extractMaximaPlotToCell(int mathRow)
{
    CellModel *model = cellModel();
    const NotebookCell *mathCell = model ? model->cellAt(mathRow) : nullptr;
    if (!mathCell || mathCell->type != CellType::Math || mathCell->capturedPlotScript.isEmpty()) {
        return {};
    }

    // If a bound Plot cell already exists for this Math cell, sync and return it
    const CellLocation existing = findBoundPlotLocation(mathCell->id);
    if (existing) {
        existing.cell->boundPlotScript = mathCell->capturedPlotScript;
        applyMaximaMetadataToCell(existing.cell, mathCell->input, mathCell->capturedPlotScript, true);
        existing.model->notifyPlotMetadataChanged(existing.row);
        renderPlotInPage(existing.pageIndex, existing.row, true);
        return existing.cell->id;
    }

    NotebookCell plotCell;
    plotCell.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    plotCell.type = CellType::Plot;
    plotCell.plot = mathCell->plot;
    plotCell.plotCustomFields = mathCell->plotCustomFields;
    plotCell.boundMathCellId = mathCell->id;
    plotCell.boundAutoUpdate = true;
    plotCell.boundPlotScript = mathCell->capturedPlotScript;
    applyMaximaMetadataToCell(&plotCell, mathCell->input, mathCell->capturedPlotScript, !plotCell.plotCustomFields.isEmpty());

    const QString newId = plotCell.id;
    const int insertAt = mathRow + 1;
    m_undoStack.push(new InsertCellCommand(this, std::move(plotCell), insertAt, true, i18n("Extract Plot Cell")));
    return newId;
}

void NotebookDocument::unbindPlotCell(int row)
{
    const CellModel *model = cellModel();
    const NotebookCell *cell = model ? model->cellAt(row) : nullptr;
    if (!cell || cell->type != CellType::Plot || cell->boundMathCellId.isEmpty()) {
        return;
    }

    m_undoStack.push(new UnbindPlotCellCommand(this, row, i18n("Make Plot Independent")));
}

bool PlotExport::render(GnuplotEngine &engine, const QString &path, const QString &format, QString *errorOut) const
{
    const int scale = format == QStringLiteral("png") ? 2 : 1;
    const int width = baseSize.width() * scale;
    const int height = baseSize.height() * scale;
    const QString script = maximaScript.isEmpty()
        ? GnuplotEngine::buildScript(spec, theme, path, format, width, height, resolvedPlaceholders, errorOut)
        : GnuplotEngine::restyleMaximaPlotScript(maximaScript, theme, path, format, width, height, &spec);
    if (script.isEmpty() && maximaScript.isEmpty()) return false;
    return engine.renderScriptSync(script, path, errorOut);
}

std::optional<PlotExport> NotebookDocument::plotExport(int row) const
{
    const CellModel *model = cellModel();
    const NotebookCell *cell = model ? model->cellAt(row) : nullptr;
    if (!cell) {
        return std::nullopt;
    }
    return plotExportForCell(*cell);
}

std::optional<PlotExport> NotebookDocument::plotExportForCell(const NotebookCell &cell) const
{
    if (cell.type != CellType::Plot && cell.capturedPlotScript.isEmpty()) {
        return std::nullopt;
    }

    QString maximaScript = cell.capturedPlotScript;
    QHash<QString, QString> resolvedPlaceholders;
    if (cell.type == CellType::Plot) {
        maximaScript = cell.boundMathCellId.isEmpty() ? QString() : cell.boundPlotScript;
        if (cell.boundMathCellId.isEmpty()) {
            resolvedPlaceholders = cell.plotResolvedPlaceholders;
        }
    }
    return PlotExport{
        cell.plot,
        maximaScript,
        resolvedThemeForPlotExport(cell.plot),
        resolvedSizeForPlot(cell.plot),
        std::move(resolvedPlaceholders),
    };
}

std::shared_ptr<const QTemporaryDir> NotebookDocument::temporaryAssets() const
{
    return m_plotTempDir;
}

bool NotebookDocument::exportPlotImage(int row, const QString &filePath, const QString &format)
{
    const auto plot = plotExport(row);
    if (!plot) {
        setLastError(i18n("This cell does not contain a plot to export."));
        return false;
    }

    syncToolPaths();
    QString error;
    if (!plot->render(m_gnuplot, filePath, format, &error)) {
        setLastError(error);
        return false;
    }
    return true;
}

void NotebookDocument::interruptMaxima()
{
    cancelEvalQueue();
    m_sliderTimer.stop();
    m_maxima.interrupt();
}

void NotebookDocument::interruptEvaluation()
{
    m_sliderTimer.stop();
    cancelEvalQueue();
    if (m_maxima.isBusy()) {
        m_maxima.interrupt();
    }
    if (m_lua.isBusy()) {
        m_lua.interrupt();
    }
}

void NotebookDocument::restartMaxima()
{
    syncToolPaths();
    // MaximaSession reports cancellation for each pending evaluation. Leave
    // unrelated Gnuplot jobs and the last successful export snapshots intact.
    cancelEvalQueue();
    m_sliderTimer.stop();
    m_evaluatedSources.clear();
    m_variables.clear();
    m_functions.clear();
    m_sessionSymbols.clear();
    m_symbolRegistry.clearOrigin(SymbolOrigin::Maxima);
    m_maxima.restart();
    Q_EMIT symbolsChanged();
}

void NotebookDocument::restartLua()
{
    cancelEvalQueue();
    const auto pending = m_pendingLuaEvaluations;
    m_pendingLuaEvaluations.clear();
    for (auto it = pending.cbegin(); it != pending.cend(); ++it) {
        const CellLocation loc = findCellById(it.key());
        if (loc && loc.cell->busy) {
            loc.cell->busy = false;
            loc.model->notifyCellChanged(loc.row, {CellModel::BusyRole});
        }
        for (const QString &requestId : it.value()) {
            Q_EMIT cellEvaluationFinished(it.key(), requestId, false);
        }
    }
    const auto groups = m_pendingLuaPlaceholderGroups;
    m_pendingLuaPlaceholderGroups.clear();
    m_pendingLuaPlaceholderCalls.clear();
    for (PendingLuaPlaceholderGroup group : groups) {
        group.failed = true;
        group.error = i18n("Lua was restarted.");
        finishLuaPlaceholderGroup(group);
    }
    m_symbolRegistry.clearOrigin(SymbolOrigin::Lua);
    m_lua.restart();
    Q_EMIT symbolsChanged();
}

void NotebookDocument::clearOutputs()
{
    QVector<ClearOutputsCommand::CellOutputSnapshot> snapshots;
    for (int pageIndex = 0; pageIndex < pageCount(); ++pageIndex) {
        const CellModel *model = cellModelForPage(pageIndex);
        if (!model) continue;
        for (int i = 0; i < model->rowCount(); ++i) {
            const NotebookCell *c = model->cellAt(i);
            if (!c) continue;
            const bool hasOutput = c->executionCount != 0
                || !c->outputLatex.isEmpty()
                || !c->outputLinear.isEmpty()
                || !c->output2D.isEmpty()
                || !c->errorMessage.isEmpty()
                || !c->capturedPlotScript.isEmpty()
                || !c->capturedPlotGeneratedScript.isEmpty()
                || !c->capturedPlotSvgPath.isEmpty()
                || !c->capturedPlotError.isEmpty()
                || !c->plotGeneratedScript.isEmpty()
                || !c->plotSvgPath.isEmpty()
                || !c->plotError.isEmpty()
                || c->luaHasValue
                || !c->luaOutput.isEmpty();
            if (!hasOutput) continue;

            ClearOutputsCommand::CellOutputSnapshot snap;
            snap.cellId = c->id;
            snap.executionCount = c->executionCount;
            snap.outputLatex = c->outputLatex;
            snap.outputLinear = c->outputLinear;
            snap.output2D = c->output2D;
            snap.errorMessage = c->errorMessage;
            snap.capturedPlotScript = c->capturedPlotScript;
            snap.capturedPlotGeneratedScript = c->capturedPlotGeneratedScript;
            snap.capturedPlotSvgPath = c->capturedPlotSvgPath;
            snap.capturedPlotError = c->capturedPlotError;
            snap.plotGeneratedScript = c->plotGeneratedScript;
            snap.plotResolvedPlaceholders = c->plotResolvedPlaceholders;
            snap.plotRenderedBounds = c->plotRenderedBounds;
            snap.outdated = c->outdated;
            snap.plotSvgPath = c->plotSvgPath;
            snap.plotError = c->plotError;
            snap.luaOutput = c->luaOutput;
            snap.luaHasValue = c->luaHasValue;
            snapshots.append(std::move(snap));
        }
    }
    if (snapshots.isEmpty()) return;
    m_pendingUpdates.clear();
    m_undoStack.push(new ClearOutputsCommand(this, std::move(snapshots), i18n("Clear Outputs")));
}

void NotebookDocument::handleMaximaFinished(const MaximaEvalResult &result)
{
    static const QString plotPhPrefix = QStringLiteral("plotph:");
    if (result.cellId.startsWith(plotPhPrefix) && result.requestId.startsWith(QStringLiteral("plotph-req-"))) {
        const QString plotCellId = result.cellId.mid(plotPhPrefix.size());
        const auto pendingIt = m_pendingPlotPlaceholders.find(plotCellId);
        if (pendingIt == m_pendingPlotPlaceholders.end() || pendingIt->requestId != result.requestId) {
            return;
        }
        const PendingPlotPlaceholderEval pending = *pendingIt;
        m_pendingPlotPlaceholders.erase(pendingIt);

        const CellLocation loc = findCellById(plotCellId);
        if (!loc || loc.cell->type != CellType::Plot) {
            return;
        }

        QHash<QString, QString> resolved;
        QString error = result.errorMessage;
        if (!result.success || !MaximaSession::parseBatchEvalResult(
                result.linear, pending.placeholders, pending.separator, &resolved, &error)) {
            handleGnuplotFinished(QStringLiteral("plot:%1").arg(plotCellId), {}, {},
                                  error.isEmpty() ? i18n("Could not evaluate Maxima expressions for this plot.") : error);
            return;
        }

        QHash<QString, QString> merged = pending.preResolved;
        for (auto it = resolved.cbegin(); it != resolved.cend(); ++it) {
            merged.insert(it.key(), it.value());
        }
        loc.cell->plotResolvedPlaceholders = std::move(merged);
        startGnuplotPlotRenderInPage(loc.pageIndex, loc.row);
        return;
    }

    if (isExpressionRequestId(result.cellId)) {
        Q_EMIT expressionEvaluated(result);
    }

    auto pending = m_pendingCellEvaluations.find(result.cellId);
    if (pending != m_pendingCellEvaluations.end() && pending->remove(result.requestId)) {
        const bool stillBusy = !pending->isEmpty();
        if (!stillBusy) {
            m_pendingCellEvaluations.erase(pending);
        }
        const CellLocation loc = findCellById(result.cellId);
        if (loc) {
            NotebookCell *cell = loc.cell;
            CellModel *model = loc.model;
            QVector<int> roles = {CellModel::BusyRole, CellModel::ExecutionCountRole, CellModel::ErrorMessageRole};
            cell->busy = stillBusy;
            cell->executionCount = result.executionCount;
            if (result.success) {
                if (!stillBusy && cell->outdated && !m_pendingUpdates.contains(cell->id)) {
                    cell->outdated = false;
                    roles << CellModel::OutdatedRole;
                }
                roles.append({CellModel::OutputLatexRole, CellModel::OutputLinearRole, CellModel::Output2DRole});
                if (!cell->capturedPlotScript.isEmpty() || !result.capturedPlotScript.isEmpty()
                    || !cell->capturedPlotGeneratedScript.isEmpty() || !cell->capturedPlotSvgPath.isEmpty()
                    || !cell->capturedPlotError.isEmpty()) {
                    roles.append({CellModel::CapturedPlotScriptRole, CellModel::CapturedPlotGeneratedScriptRole,
                                  CellModel::CapturedPlotSvgPathRole, CellModel::CapturedPlotErrorRole});
                }
                cell->outputLatex = result.latex;
                cell->outputLinear = result.linear;
                cell->output2D = result.pretty2D;
                cell->errorMessage.clear();
                cell->capturedPlotScript = result.capturedPlotScript;
                if (result.capturedPlotScript.isEmpty()) {
                    m_plotTraces.remove(cell->id);
                    cell->capturedPlotGeneratedScript.clear();
                    cell->capturedPlotSvgPath.clear();
                    cell->capturedPlotError.clear();
                } else {
                    applyMaximaMetadataToCell(cell, cell->input, result.capturedPlotScript, !cell->plotCustomFields.isEmpty());
                }
            } else {
                cell->errorMessage = result.errorMessage;
            }

            bool sessionListsChanged = false;
            bool symbolsChangedNow = false;
            if (result.success) {
                QHash<QString, QString> previousVariables;
                for (const QVariant &value : std::as_const(m_variables)) {
                    const QVariantMap map = value.toMap();
                    previousVariables.insert(map.value(QStringLiteral("name")).toString(),
                                             map.value(QStringLiteral("value")).toString());
                }
                QHash<QString, QString> currentVariables;
                for (const QVariant &value : result.variables) {
                    const QVariantMap map = value.toMap();
                    currentVariables.insert(map.value(QStringLiteral("name")).toString(),
                                            map.value(QStringLiteral("value")).toString());
                }
                if (m_variables != result.variables || m_functions != result.functions
                    || (result.symbolsRefreshed && m_sessionSymbols != result.discoveredSymbols)) {
                    m_variables = result.variables;
                    m_functions = result.functions;
                    if (result.symbolsRefreshed) {
                        m_sessionSymbols = result.discoveredSymbols;
                    }
                    sessionListsChanged = true;
                }
                if (cell->type == CellType::Math) {
                    const QStringList assigned = extractAllAssignedVariableNames(cell->input);
                    QVector<SymbolStagedWrite> staged;
                    for (auto it = currentVariables.cbegin(); it != currentVariables.cend(); ++it) {
                        const auto previous = previousVariables.constFind(it.key());
                        const bool explicitlyAssigned = assigned.contains(it.key());
                        const bool changed = previous == previousVariables.cend()
                            || previous.value() != it.value();
                        if (explicitlyAssigned || changed) {
                            staged.append({it.key(), it.value(), false});
                        }
                    }
                    symbolsChangedNow =
                        m_symbolRegistry.replaceSymbolsForCell(cell->id, SymbolOrigin::Maxima, staged);
                    for (auto it = previousVariables.cbegin(); it != previousVariables.cend(); ++it) {
                        if (!currentVariables.contains(it.key())) {
                            symbolsChangedNow = m_symbolRegistry.removeSymbol(it.key(), SymbolOrigin::Maxima)
                                || symbolsChangedNow;
                        }
                    }
                }
                if (symbolsChangedNow || sessionListsChanged) {
                    Q_EMIT symbolsChanged();
                }
            }

            if (result.success && !result.capturedPlotScript.isEmpty()) {
                model->notifyPlotMetadataChanged(loc.row, std::move(roles));
            } else {
                model->notifyCellChanged(loc.row, roles);
            }
            m_undoStack.resetClean();
            setDirty(true);

            // If Maxima produced a plot2d/plot3d script, render inline or update linked bound Plot cell
            if (result.success && !result.capturedPlotScript.isEmpty()) {
                const CellLocation bound = findBoundPlotLocation(cell->id);
                if (bound) {
                    if (bound.cell->boundAutoUpdate) {
                        if (!cell->outdated) m_pendingUpdates.remove(bound.cell->id);
                        bound.cell->boundPlotScript = result.capturedPlotScript;
                        applyMaximaMetadataToCell(bound.cell, cell->input, result.capturedPlotScript, true);
                        bound.model->notifyPlotMetadataChanged(bound.row);
                        renderPlotInPage(bound.pageIndex, bound.row, true);
                    }
                } else {
                    renderPlotInPage(loc.pageIndex, loc.row, true);
                }
            }
            Q_EMIT cellEvaluationFinished(result.cellId, result.requestId, result.success);
            onQueuedCellFinished(result.cellId, result.requestId);
        }
        return;
    }

    if (result.success && (m_variables != result.variables || m_functions != result.functions
                           || (result.symbolsRefreshed && m_sessionSymbols != result.discoveredSymbols))) {
        m_variables = result.variables;
        m_functions = result.functions;
        if (result.symbolsRefreshed) {
            m_sessionSymbols = result.discoveredSymbols;
        }
        Q_EMIT symbolsChanged();
    }
}

void NotebookDocument::handleLuaFinished(const LuaEvalResult &result)
{
    const auto placeholderIt = m_pendingLuaPlaceholderCalls.find(result.cellId);
    if (placeholderIt != m_pendingLuaPlaceholderCalls.cend()) {
        const PendingLuaPlaceholderCall call = placeholderIt.value();
        m_pendingLuaPlaceholderCalls.erase(placeholderIt);
        handleLuaPlaceholderCallFinished(call, result);
        return;
    }

    auto pending = m_pendingLuaEvaluations.find(result.cellId);
    if (pending == m_pendingLuaEvaluations.end() || !pending->remove(result.requestId)) {
        return;
    }
    const bool stillBusy = !pending->isEmpty();
    if (!stillBusy) {
        m_pendingLuaEvaluations.erase(pending);
    }

    const CellLocation loc = findCellById(result.cellId);
    if (loc) {
        NotebookCell *cell = loc.cell;
        CellModel *model = loc.model;
        const QVector<int> roles = {
            CellModel::BusyRole,
            CellModel::ExecutionCountRole,
            CellModel::LuaOutputRole,
            CellModel::LuaHasValueRole,
            CellModel::ErrorMessageRole,
        };
        cell->busy = stillBusy;
        cell->executionCount = result.executionCount;
        if (result.success) {
            cell->luaOutput = result.output;
            cell->luaHasValue = result.hasValue;
            cell->errorMessage.clear();
            if (m_symbolRegistry.replaceSymbolsForCell(result.cellId, SymbolOrigin::Lua,
                                                       result.stagedSymbols)) {
                Q_EMIT symbolsChanged();
            }
        } else {
            cell->errorMessage = result.errorMessage;
        }
        model->notifyCellChanged(loc.row, roles);
        m_undoStack.resetClean();
        setDirty(true);
        Q_EMIT cellEvaluationFinished(result.cellId, result.requestId, result.success);
    }
    onQueuedCellFinished(result.cellId, result.requestId);
}

QVariantList NotebookDocument::plotMarkers(const QString &id) const
{
    return m_plotTraces.value(id).markers();
}

QVariantMap NotebookDocument::tracePlot(const QString &id, double u, double v) const
{
    return m_plotTraces.value(id).at(u, v);
}

void NotebookDocument::handleGnuplotFinished(const QString &requestId,
                                             const QString &outputPath,
                                             const QString &script,
                                             const QString &errorMessage,
                                             const QRectF &bounds,
                                             const PlotTrace &trace)
{
    const bool isCaptured = requestId.startsWith(QStringLiteral("cap:"));
    const QString cellId = requestId.mid(isCaptured ? 4 : 5);
    const CellLocation loc = findCellById(cellId);
    if (!loc) return;
    NotebookCell *cell = loc.cell;
    CellModel *model = loc.model;

    if (cell->plot.mode == QStringLiteral("plot2d") && errorMessage.isEmpty()) {
        m_plotTraces.insert(cellId, trace);
    } else {
        m_plotTraces.remove(cellId);
    }
    if (isCaptured) {
        cell->capturedPlotGeneratedScript = script;
        cell->capturedPlotSvgPath = outputPath;
        cell->capturedPlotError = errorMessage;
        cell->capturedPlotRevision++;
        model->notifyCellChanged(loc.row, {
            CellModel::CapturedPlotGeneratedScriptRole,
            CellModel::CapturedPlotSvgPathRole,
            CellModel::CapturedPlotErrorRole,
            CellModel::CapturedPlotRevisionRole,
        });
    } else {
        cell->plotBusy = false;
        if (errorMessage.isEmpty() && !m_pendingUpdates.contains(cellId)) cell->outdated = false;
        cell->plotRenderedBounds = bounds;
        if (!errorMessage.isEmpty()) cell->plotResolvedPlaceholders.clear();
        cell->plotGeneratedScript = script;
        cell->plotSvgPath = outputPath;
        cell->plotError = errorMessage;
        cell->plotRevision++;
        model->notifyCellChanged(loc.row, {
            CellModel::OutdatedRole,
            CellModel::PlotBusyRole,
            CellModel::PlotGeneratedScriptRole,
            CellModel::PlotSvgPathRole,
            CellModel::PlotErrorRole,
            CellModel::PlotRevisionRole,
        });
    }
    Q_EMIT plotUpdated(cellId);
    if (!isCaptured) {
        onQueuedCellFinished(cellId, QString());
    }
}

QString NotebookDocument::latexFallbackText(const QString &source) const
{
    return LatexEngine::stripMathDelimitersForFallback(source);
}

void NotebookDocument::cancelLatexRender(const QString &cellId)
{
    const auto it = m_pendingLatexRenders.find(cellId);
    if (it == m_pendingLatexRenders.end()) {
        return;
    }
    const QString reqId = it.value().requestId;
    m_pendingLatexRenders.erase(it);
    m_latex.cancelRender(reqId);
}

void NotebookDocument::renderLatexCell(int row, bool closeEditorOnSuccess)
{
    renderLatexInPage(m_activePageIndex, row, closeEditorOnSuccess);
}

void NotebookDocument::renderLatexInPage(int pageIndex, int row, bool closeEditorOnSuccess)
{
    CellModel *model = cellModelForPage(pageIndex);
    NotebookCell *cell = model ? model->mutableCellAt(row) : nullptr;
    if (!cell || cell->type != CellType::Latex) {
        return;
    }

    cancelLatexRender(cell->id);

    syncToolPaths();
    const bool useExternal = externalLatexAllowed()
        && (m_settings ? m_settings->latexPdflatexActive() : m_latex.isAvailable());

    if (!useExternal) {
        const QString prevSvgPath = cell->latexSvgPath;
        cell->latexFallback = true;
        cell->latexBusy = false;
        cell->latexError.clear();
        cell->latexSvgPath.clear();
        cell->latexRevision++;
        if (closeEditorOnSuccess) {
            cell->editing = false;
        }
        model->notifyCellChanged(row, {
            CellModel::LatexFallbackRole,
            CellModel::LatexBusyRole,
            CellModel::LatexErrorRole,
            CellModel::LatexSvgPathRole,
            CellModel::LatexRevisionRole,
            CellModel::EditingRole,
        });
        removeTempFileIfOwned(prevSvgPath);
        Q_EMIT latexUpdated(cell->id, true);
        onQueuedCellFinished(cell->id, QString());
        return;
    }

    if (cell->input.trimmed().isEmpty()) {
        const QString prevSvgPath = cell->latexSvgPath;
        cell->latexFallback = false;
        cell->latexBusy = false;
        cell->latexError.clear();
        cell->latexSvgPath.clear();
        cell->latexRevision++;
        if (closeEditorOnSuccess) {
            cell->editing = false;
        }
        model->notifyCellChanged(row, {
            CellModel::LatexFallbackRole,
            CellModel::LatexBusyRole,
            CellModel::LatexErrorRole,
            CellModel::LatexSvgPathRole,
            CellModel::LatexRevisionRole,
            CellModel::EditingRole,
        });
        removeTempFileIfOwned(prevSvgPath);
        Q_EMIT latexUpdated(cell->id, true);
        onQueuedCellFinished(cell->id, QString());
        return;
    }

    const quint64 token = ++m_nextLatexRenderToken;
    const QString requestId = QStringLiteral("%1#%2").arg(cell->id).arg(token);

    cell->latexFallback = false;
    cell->latexBusy = true;
    cell->latexError.clear();
    m_pendingLatexRenders.insert(cell->id, {requestId, closeEditorOnSuccess});
    model->notifyCellChanged(row, {
        CellModel::LatexFallbackRole,
        CellModel::LatexBusyRole,
        CellModel::LatexErrorRole,
    });

    const QString texDoc = LatexEngine::buildDocument(cell->input, m_latexPreamble, m_theme.foreground);
    const QString svgPath = m_plotTempDir->filePath(
        QStringLiteral("latex_%1_%2.svg").arg(safeFileTokenForCellId(cell->id)).arg(token));
    m_latex.renderAsync(requestId, texDoc, m_plotTempDir->path(), svgPath);
}

void NotebookDocument::renderAllLatexCells()
{
    for (int pageIndex = 0; pageIndex < pageCount(); ++pageIndex) {
        const CellModel *model = cellModelForPage(pageIndex);
        if (!model) continue;
        for (int row = 0; row < model->rowCount(); ++row) {
            const NotebookCell *cell = model->cellAt(row);
            if (cell && cell->type == CellType::Latex) {
                renderLatexInPage(pageIndex, row, false);
            }
        }
    }
}

void NotebookDocument::handleLatexFinished(const QString &requestId,
                                           const QString &outputSvgPath,
                                           const QString &errorMessage)
{
    const qsizetype sep = requestId.lastIndexOf(QLatin1Char('#'));
    const QString cellId = (sep >= 0) ? requestId.left(sep) : requestId;
    const auto pendingIt = m_pendingLatexRenders.find(cellId);
    if (pendingIt == m_pendingLatexRenders.end() || pendingIt.value().requestId != requestId) {
        return;
    }
    const bool closeOnSuccess = pendingIt.value().closeEditorOnSuccess;
    m_pendingLatexRenders.erase(pendingIt);

    const CellLocation loc = findCellById(cellId);
    if (!loc || loc.cell->type != CellType::Latex) {
        return;
    }
    NotebookCell *cell = loc.cell;
    CellModel *model = loc.model;

    cell->latexBusy = false;
    cell->latexError = errorMessage;
    const bool ok = errorMessage.isEmpty();
    QString prevSvgPath;
    if (ok) {
        prevSvgPath = cell->latexSvgPath;
        cell->latexSvgPath = outputSvgPath;
        cell->latexRevision++;
        if (closeOnSuccess) {
            cell->editing = false;
        }
    } else {
        cell->editing = true;
    }

    model->notifyCellChanged(loc.row, {
        CellModel::LatexBusyRole,
        CellModel::LatexErrorRole,
        CellModel::LatexSvgPathRole,
        CellModel::LatexRevisionRole,
        CellModel::EditingRole,
    });
    if (ok && prevSvgPath != cell->latexSvgPath) {
        removeTempFileIfOwned(prevSvgPath);
    }
    Q_EMIT latexUpdated(cellId, ok);
    onQueuedCellFinished(cellId, QString());
}

// ---------------------------------------------------------------------------
// Image cell helpers & operations
// ---------------------------------------------------------------------------

QString NotebookDocument::detectImageMimeType(const QString &filePath, const QByteArray &data)
{
    if (data.size() >= 8 && data.startsWith(QByteArrayView("\x89PNG\r\n\x1a\n", 8))) {
        return QStringLiteral("image/png");
    }
    if (data.size() >= 3
        && static_cast<unsigned char>(data[0]) == 0xFF
        && static_cast<unsigned char>(data[1]) == 0xD8
        && static_cast<unsigned char>(data[2]) == 0xFF) {
        return QStringLiteral("image/jpeg");
    }
    if (data.size() >= 6 && (data.startsWith("GIF87a") || data.startsWith("GIF89a"))) {
        return QStringLiteral("image/gif");
    }
    if (data.size() >= 12 && data.startsWith("RIFF") && data.mid(8, 4) == "WEBP") {
        return QStringLiteral("image/webp");
    }
    if (data.size() >= 2 && data.startsWith("BM")) {
        return QStringLiteral("image/bmp");
    }
    if (!data.isEmpty()) {
        const QByteArray head = data.left(1024).trimmed();
        if (head.startsWith("<svg")
            || (head.startsWith("<?xml") && head.contains("<svg"))
            || head.contains("<svg ")
            || head.contains("<svg\n")
            || head.contains("<svg>")) {
            return QStringLiteral("image/svg+xml");
        }
    }

    const QString ext = QFileInfo(filePath).suffix().toLower();
    if (ext == QStringLiteral("png")) return QStringLiteral("image/png");
    if (ext == QStringLiteral("jpg") || ext == QStringLiteral("jpeg")) return QStringLiteral("image/jpeg");
    if (ext == QStringLiteral("svg")) return QStringLiteral("image/svg+xml");
    if (ext == QStringLiteral("webp")) return QStringLiteral("image/webp");
    if (ext == QStringLiteral("gif")) return QStringLiteral("image/gif");
    if (ext == QStringLiteral("bmp")) return QStringLiteral("image/bmp");
    return {};
}

bool NotebookDocument::isSupportedImageMimeType(const QString &mimeType)
{
    return mimeType == QStringLiteral("image/png")
        || mimeType == QStringLiteral("image/jpeg")
        || mimeType == QStringLiteral("image/svg+xml")
        || mimeType == QStringLiteral("image/webp")
        || mimeType == QStringLiteral("image/gif")
        || mimeType == QStringLiteral("image/bmp");
}

QString NotebookDocument::extensionForMimeType(const QString &mimeType)
{
    if (mimeType == QStringLiteral("image/jpeg")) return QStringLiteral("jpg");
    if (mimeType == QStringLiteral("image/svg+xml")) return QStringLiteral("svg");
    if (mimeType == QStringLiteral("image/webp")) return QStringLiteral("webp");
    if (mimeType == QStringLiteral("image/gif")) return QStringLiteral("gif");
    if (mimeType == QStringLiteral("image/bmp")) return QStringLiteral("bmp");
    return QStringLiteral("png");
}

QString NotebookDocument::resolveImagePath(const QString &storedPath, const QString &notebookFilePath)
{
    const QString trimmed = storedPath.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }
    const QFileInfo fi(trimmed);
    if (fi.isAbsolute()) {
        return QDir::cleanPath(fi.filePath());
    }
    if (!notebookFilePath.isEmpty()) {
        const QDir baseDir = QFileInfo(notebookFilePath).absoluteDir();
        return QDir::cleanPath(baseDir.filePath(trimmed));
    }
    return QDir::cleanPath(fi.absoluteFilePath());
}

QString NotebookDocument::makeStoredImagePath(const QString &absolutePath, const QString &notebookFilePath)
{
    const QString trimmed = absolutePath.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }
    const QString cleanAbs = QDir::cleanPath(QFileInfo(trimmed).absoluteFilePath());
    if (notebookFilePath.isEmpty()) {
        return cleanAbs;
    }
    const QDir baseDir = QFileInfo(notebookFilePath).absoluteDir();
    const QString rel = baseDir.relativeFilePath(cleanAbs);
    return QDir::cleanPath(rel);
}

bool NotebookDocument::setImageFromFile(int row, const QString &filePath, bool embed)
{
    const CellModel *model = cellModel();
    const NotebookCell *cell = model ? model->cellAt(row) : nullptr;
    if (!cell || cell->type != CellType::Image) {
        return false;
    }
    ImageSpec after = cell->image;
    QString error;
    if (!loadImageSpecFromFile(filePath, embed, after, error)) {
        setLastError(error);
        return false;
    }

    if (after == cell->image) {
        refreshImageCell(row);
        return true;
    }

    m_undoStack.push(new EditImageStateCommand(
        this,
        cell->id,
        QString(),
        cell->image,
        std::move(after),
        i18n("Set Image")));
    return true;
}

bool NotebookDocument::loadImageSpecFromFile(const QString &filePath, bool embed, ImageSpec &image, QString &error) const
{
    const QString cleanPath = QDir::cleanPath(QFileInfo(filePath).absoluteFilePath());
    QFile f(cleanPath);
    if (!f.exists() || !f.open(QIODevice::ReadOnly)) {
        error = i18n("Could not open image file: %1", filePath);
        return false;
    }
    // Linked raster images only need the header to identify and validate the format.
    const QByteArray bytes = embed ? f.readAll() : f.peek(1024);
    if (bytes.isEmpty()) {
        error = i18n("Image file is empty: %1", filePath);
        return false;
    }

    const QString mime = detectImageMimeType(cleanPath, bytes);
    if (!isSupportedImageMimeType(mime)) {
        error = i18n("Unsupported image format. Supported formats: PNG, JPEG, SVG, WebP, GIF, BMP.");
        return false;
    }

    // Validate image decodability
    if (mime == QStringLiteral("image/svg+xml")) {
        QSvgRenderer svg(embed ? bytes : f.readAll());
        if (!svg.isValid()) {
            error = i18n("Invalid SVG image file: %1", filePath);
            return false;
        }
    } else {
        QBuffer buf;
        QImageReader reader;
        if (embed) {
            buf.setData(bytes);
            buf.open(QIODevice::ReadOnly);
            reader.setDevice(&buf);
        } else {
            reader.setDevice(&f);
        }
        if (!reader.canRead()) {
            error = i18n("Could not decode image file: %1", filePath);
            return false;
        }
    }

    image.embedded = embed;
    image.mimeType = mime;
    image.filePath = makeStoredImagePath(cleanPath, m_filePath);
    image.data = embed ? bytes : QByteArray();

    return true;
}

bool NotebookDocument::setImageFromUrl(int row, const QUrl &fileUrl, bool embed)
{
    const QString localPath = fileUrl.isLocalFile() ? fileUrl.toLocalFile() : fileUrl.toString();
    if (localPath.trimmed().isEmpty()) {
        return false;
    }
    return setImageFromFile(row, localPath, embed);
}

bool NotebookDocument::pasteImageFromClipboard(int row)
{
    const CellModel *model = cellModel();
    const NotebookCell *cell = model ? model->cellAt(row) : nullptr;
    if (!cell || cell->type != CellType::Image) {
        return false;
    }
    QClipboard *cb = QGuiApplication::clipboard();
    if (!cb || !cb->mimeData()) {
        setLastError(i18n("Clipboard does not contain an image."));
        return false;
    }
    const QMimeData *mimeData = cb->mimeData();

    // If clipboard has a local image file URL, load it preserving original bytes/format
    if (mimeData->hasUrls()) {
        for (const QUrl &url : mimeData->urls()) {
            if (url.isLocalFile()) {
                const QString path = url.toLocalFile();
                if (isSupportedImageMimeType(detectImageMimeType(path))) {
                    return setImageFromFile(row, path, true);
                }
            }
        }
    }

    const QString svgMimeType = QStringLiteral("image/svg+xml");
    ImageSpec after = cell->image;
    after.data = mimeData->data(svgMimeType);
    if (!after.data.isEmpty() && QSvgRenderer(after.data).isValid()) {
        after.mimeType = svgMimeType;
    } else {
        const QImage image = mimeData->hasImage() ? cb->image() : QImage();
        if (image.isNull()) {
            setLastError(i18n("Clipboard does not contain an image."));
            return false;
        }
        after.data.clear();
        QBuffer buffer(&after.data);
        buffer.open(QIODevice::WriteOnly);
        if (!image.save(&buffer, "PNG")) {
            setLastError(i18n("Failed to encode pasted image."));
            return false;
        }
        after.mimeType = QStringLiteral("image/png");
    }
    after.embedded = true;
    after.filePath.clear();
    m_undoStack.push(new EditImageStateCommand(
        this,
        cell->id,
        QString(),
        cell->image,
        std::move(after),
        i18n("Paste Image")));
    return true;
}

void NotebookDocument::setImageCaption(int row, const QString &caption)
{
    const CellModel *model = cellModel();
    const NotebookCell *cell = model ? model->cellAt(row) : nullptr;
    if (!cell || cell->type != CellType::Image || cell->image.caption == caption) {
        return;
    }
    const EditImageMetadataCommand::ImageMetadata before{
        cell->image.caption, cell->image.widthPercent, cell->image.alignment};
    EditImageMetadataCommand::ImageMetadata after = before;
    after.caption = caption;
    m_undoStack.push(new EditImageMetadataCommand(
        this,
        cell->id,
        QStringLiteral("imageCaption"),
        before,
        std::move(after),
        i18n("Edit Image Caption")));
}

void NotebookDocument::setImageWidthPercent(int row, int widthPercent)
{
    const CellModel *model = cellModel();
    const NotebookCell *cell = model ? model->cellAt(row) : nullptr;
    if (!cell || cell->type != CellType::Image) {
        return;
    }
    const int clamped = (widthPercent <= 0) ? 0 : std::clamp(widthPercent, 10, 100);
    if (cell->image.widthPercent == clamped) {
        return;
    }
    const EditImageMetadataCommand::ImageMetadata before{
        cell->image.caption, cell->image.widthPercent, cell->image.alignment};
    EditImageMetadataCommand::ImageMetadata after = before;
    after.widthPercent = clamped;
    m_undoStack.push(new EditImageMetadataCommand(
        this,
        cell->id,
        QStringLiteral("imageWidthPercent"),
        before,
        std::move(after),
        i18n("Resize Image")));
}

void NotebookDocument::setImageAlignment(int row, const QString &alignment)
{
    const CellModel *model = cellModel();
    const NotebookCell *cell = model ? model->cellAt(row) : nullptr;
    if (!cell || cell->type != CellType::Image) {
        return;
    }
    const QString norm = (alignment == QStringLiteral("left") || alignment == QStringLiteral("right"))
                             ? alignment
                             : QStringLiteral("center");
    if (cell->image.alignment == norm) {
        return;
    }
    const EditImageMetadataCommand::ImageMetadata before{
        cell->image.caption, cell->image.widthPercent, cell->image.alignment};
    EditImageMetadataCommand::ImageMetadata after = before;
    after.alignment = norm;
    m_undoStack.push(new EditImageMetadataCommand(
        this,
        cell->id,
        QStringLiteral("imageAlignment"),
        before,
        std::move(after),
        i18n("Align Image")));
}

bool NotebookDocument::convertImageToEmbedded(int row)
{
    const CellModel *model = cellModel();
    const NotebookCell *cell = model ? model->cellAt(row) : nullptr;
    if (!cell || cell->type != CellType::Image) {
        return false;
    }
    if (cell->image.embedded) {
        return true;
    }
    const QString absPath = resolveImagePath(cell->image.filePath, m_filePath);
    QFile f(absPath);
    if (absPath.isEmpty() || !f.exists() || !f.open(QIODevice::ReadOnly)) {
        setLastError(i18n("Could not read linked image file to embed: %1", cell->image.filePath));
        return false;
    }
    const QByteArray bytes = f.readAll();
    f.close();
    if (bytes.isEmpty()) {
        setLastError(i18n("Linked image file is empty: %1", cell->image.filePath));
        return false;
    }
    const QString mime = !cell->image.mimeType.isEmpty()
                             ? cell->image.mimeType
                             : detectImageMimeType(absPath, bytes);
    ImageSpec after = cell->image;
    after.embedded = true;
    after.data = bytes;
    after.mimeType = mime;

    m_undoStack.push(new EditImageStateCommand(
        this,
        cell->id,
        QString(),
        cell->image,
        std::move(after),
        i18n("Embed Image")));
    return true;
}

bool NotebookDocument::convertImageToLinked(int row, const QString &filePath)
{
    const CellModel *model = cellModel();
    const NotebookCell *cell = model ? model->cellAt(row) : nullptr;
    if (!cell || cell->type != CellType::Image) {
        return false;
    }
    if (!cell->image.embedded) {
        return true;
    }
    if (cell->image.data.isEmpty()) {
        return false;
    }

    QString targetAbs;
    if (!filePath.trimmed().isEmpty()) {
        targetAbs = QDir::cleanPath(QFileInfo(filePath).absoluteFilePath());
        QSaveFile out(targetAbs);
        if (!out.open(QIODevice::WriteOnly)) {
            setLastError(i18n("Could not write image file: %1", targetAbs));
            return false;
        }
        if (out.write(cell->image.data) != cell->image.data.size()
            || !out.flush()
            || out.error() != QFileDevice::NoError
            || !out.commit()) {
            out.cancelWriting();
            setLastError(i18n("Failed to write image file: %1", targetAbs));
            return false;
        }
    } else if (!cell->image.filePath.trimmed().isEmpty()) {
        const QString existingAbs = resolveImagePath(cell->image.filePath, m_filePath);
        if (QFileInfo::exists(existingAbs)) {
            targetAbs = existingAbs;
        } else {
            setLastError(i18n("Original image file no longer exists. Choose a save location to link."));
            return false;
        }
    } else {
        setLastError(i18n("Choose a file location to save and link this image."));
        return false;
    }

    ImageSpec after = cell->image;
    after.embedded = false;
    after.filePath = makeStoredImagePath(targetAbs, m_filePath);
    after.data.clear();

    m_undoStack.push(new EditImageStateCommand(
        this,
        cell->id,
        QString(),
        cell->image,
        std::move(after),
        i18n("Link Image to File")));
    return true;
}

bool NotebookDocument::convertImageToLinkedUrl(int row, const QUrl &fileUrl)
{
    const QString localPath = fileUrl.isLocalFile() ? fileUrl.toLocalFile() : fileUrl.toString();
    return convertImageToLinked(row, localPath);
}

bool NotebookDocument::exportImageCell(int row, const QString &filePath)
{
    const CellModel *model = cellModel();
    const NotebookCell *cell = model ? model->cellAt(row) : nullptr;
    if (!cell || cell->type != CellType::Image || filePath.trimmed().isEmpty()) {
        return false;
    }
    QByteArray bytes;
    if (cell->image.embedded) {
        bytes = cell->image.data;
    } else {
        const QString absPath = resolveImagePath(cell->image.filePath, m_filePath);
        QFile src(absPath);
        if (src.open(QIODevice::ReadOnly)) {
            bytes = src.readAll();
        }
    }
    if (bytes.isEmpty()) {
        setLastError(i18n("No image data available to export."));
        return false;
    }
    QSaveFile dst(filePath);
    if (!dst.open(QIODevice::WriteOnly)) {
        setLastError(i18n("Could not write image file: %1", filePath));
        return false;
    }
    if (dst.write(bytes) != bytes.size()
        || !dst.flush()
        || dst.error() != QFileDevice::NoError
        || !dst.commit()) {
        dst.cancelWriting();
        setLastError(i18n("Failed to write image file: %1", filePath));
        return false;
    }
    return true;
}

bool NotebookDocument::copyImageCellToClipboard(int row)
{
    const CellModel *model = cellModel();
    const NotebookCell *cell = model ? model->cellAt(row) : nullptr;
    if (!cell || cell->type != CellType::Image) {
        return false;
    }
    QClipboard *cb = QGuiApplication::clipboard();
    if (!cb) {
        return false;
    }
    QByteArray bytes;
    QString mime = cell->image.mimeType;
    if (cell->image.embedded) {
        bytes = cell->image.data;
    } else {
        const QString absPath = resolveImagePath(cell->image.filePath, m_filePath);
        QFile src(absPath);
        if (src.open(QIODevice::ReadOnly)) {
            bytes = src.readAll();
            if (mime.isEmpty()) {
                mime = detectImageMimeType(absPath, bytes);
            }
        }
    }
    if (bytes.isEmpty()) {
        return false;
    }
    if (mime == QStringLiteral("image/svg+xml")) {
        QSvgRenderer svg(bytes);
        if (!svg.isValid()) {
            return false;
        }
        QSize sz = svg.defaultSize();
        if (!sz.isValid() || sz.isEmpty()) {
            sz = QSize(800, 600);
        }
        QImage img(sz * 2, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        svg.render(&p);
        p.end();
        auto *md = new QMimeData();
        md->setImageData(img);
        md->setData(QStringLiteral("image/svg+xml"), bytes);
        cb->setMimeData(md);
        return true;
    }
    QImage img;
    if (!img.loadFromData(bytes)) {
        return false;
    }
    cb->setImage(img);
    return true;
}

void NotebookDocument::removeTempFileIfOwned(const QString &path) const
{
    if (path.isEmpty() || !m_plotTempDir || !m_plotTempDir->isValid()) {
        return;
    }
    const QString tempRoot = QDir::cleanPath(QDir(m_plotTempDir->path()).absolutePath());
    const QString fileDir = QDir::cleanPath(QFileInfo(path).absolutePath());
    if (fileDir == tempRoot) {
        QFile::remove(path);
    }
}

void NotebookDocument::refreshImageCell(int row)
{
    refreshImageInPage(m_activePageIndex, row);
}

void NotebookDocument::refreshImageInPage(int pageIndex, int row)
{
    CellModel *model = cellModelForPage(pageIndex);
    NotebookCell *cell = model ? model->mutableCellAt(row) : nullptr;
    if (!cell || cell->type != CellType::Image) {
        return;
    }
    const QString prevPreviewPath = cell->imagePreviewPath;
    cell->imageError.clear();
    cell->imagePreviewPath.clear();
    cell->imageNaturalWidth = 0;
    cell->imageNaturalHeight = 0;

    if (cell->image.embedded) {
        if (!cell->image.data.isEmpty()) {
            if (cell->image.mimeType.isEmpty()) {
                cell->image.mimeType = detectImageMimeType(cell->image.filePath, cell->image.data);
            }
            if (cell->image.mimeType == QStringLiteral("image/svg+xml")) {
                QSvgRenderer svg(cell->image.data);
                if (svg.isValid()) {
                    const QSize sz = svg.defaultSize();
                    cell->imageNaturalWidth = sz.width();
                    cell->imageNaturalHeight = sz.height();
                } else {
                    cell->imageError = i18n("Embedded SVG image is invalid.");
                }
            } else {
                QBuffer buf;
                buf.setData(cell->image.data);
                buf.open(QIODevice::ReadOnly);
                QImageReader reader(&buf);
                const QSize sz = reader.size();
                if (sz.isValid()) {
                    cell->imageNaturalWidth = sz.width();
                    cell->imageNaturalHeight = sz.height();
                }
            }

            if (cell->imageError.isEmpty() && m_plotTempDir->isValid()) {
                cell->imageRevision++;
                const QString ext = extensionForMimeType(cell->image.mimeType);
                const QString tempPath = m_plotTempDir->filePath(
                    QStringLiteral("img_%1_%2.%3")
                        .arg(safeFileTokenForCellId(cell->id))
                        .arg(cell->imageRevision)
                        .arg(ext));
                QFile out(tempPath);
                if (out.open(QIODevice::WriteOnly) && out.write(cell->image.data) == cell->image.data.size()) {
                    cell->imagePreviewPath = tempPath;
                } else {
                    cell->imageError = i18n("Could not create temporary preview for embedded image.");
                }
            }
        }
    } else {
        if (!cell->image.filePath.trimmed().isEmpty()) {
            const QString absPath = resolveImagePath(cell->image.filePath, m_filePath);
            const QFileInfo fi(absPath);
            if (!fi.exists() || !fi.isFile()) {
                cell->imageError = i18n("Linked image file not found: %1", cell->image.filePath);
            } else {
                QFile f(absPath);
                QByteArray head;
                if (f.open(QIODevice::ReadOnly)) {
                    head = f.read(1024);
                    f.close();
                }
                const QString mime = !cell->image.mimeType.isEmpty()
                                         ? cell->image.mimeType
                                         : detectImageMimeType(absPath, head);
                if (!isSupportedImageMimeType(mime)) {
                    cell->imageError = i18n("Unsupported linked image format: %1", cell->image.filePath);
                } else {
                    cell->image.mimeType = mime;
                    if (mime == QStringLiteral("image/svg+xml")) {
                        QSvgRenderer svg(absPath);
                        if (svg.isValid()) {
                            const QSize sz = svg.defaultSize();
                            cell->imageNaturalWidth = sz.width();
                            cell->imageNaturalHeight = sz.height();
                            cell->imageRevision++;
                            cell->imagePreviewPath = absPath;
                        } else {
                            cell->imageError = i18n("Invalid SVG image file: %1", cell->image.filePath);
                        }
                    } else {
                        QImageReader reader(absPath);
                        if (reader.canRead()) {
                            const QSize sz = reader.size();
                            cell->imageNaturalWidth = sz.width();
                            cell->imageNaturalHeight = sz.height();
                            cell->imageRevision++;
                            cell->imagePreviewPath = absPath;
                        } else {
                            cell->imageError = i18n("Could not read image file: %1", cell->image.filePath);
                        }
                    }
                }
            }
        }
    }

    model->notifyCellChanged(row, {
        CellModel::ImageMimeTypeRole,
        CellModel::ImageFilePathRole,
        CellModel::ImagePreviewPathRole,
        CellModel::ImageErrorRole,
        CellModel::ImageRevisionRole,
        CellModel::ImageNaturalWidthRole,
        CellModel::ImageNaturalHeightRole,
        CellModel::ImageByteSizeRole,
        CellModel::ImageHasContentRole,
        CellModel::SummaryRole,
    });
    if (prevPreviewPath != cell->imagePreviewPath) {
        removeTempFileIfOwned(prevPreviewPath);
    }
}

void NotebookDocument::refreshAllImageCells()
{
    for (int pageIndex = 0; pageIndex < pageCount(); ++pageIndex) {
        const CellModel *model = cellModelForPage(pageIndex);
        if (!model) continue;
        for (int i = 0; i < model->rowCount(); ++i) {
            const NotebookCell *cell = model->cellAt(i);
            if (cell && cell->type == CellType::Image) {
                refreshImageInPage(pageIndex, i);
            }
        }
    }
}
