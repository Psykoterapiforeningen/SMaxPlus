# Workspace & Per-Notebook Orchestration

This document describes how SMaxPlus owns open notebooks and coordinates one notebook's
runtime: the `WorkspaceManager` (tabs, current document, inspector target, Reference requests,
Save/Open/Export, clipboard, notifications, theme push, Welcome Notebook) and the
`NotebookDocument` (one `CellModel`, one `QUndoStack`, one Maxima session, one Gnuplot engine,
one LaTeX engine, one temporary-asset directory, and all per-notebook evaluation, plot,
LaTeX, image, undo, and export orchestration).

For term definitions (**notebook**, **current notebook**, **notebook tab**, **inspector
target**, **captured plot**, **bound plot**, **trust state**, **Welcome Notebook**) see the
[Glossary](../GLOSSARY.md). For the cell/plot/image value types, QML roles, and undo-command
internals see [DATA_MODEL.md](DATA_MODEL.md); for the on-disk `.smax` contract see
[PERSISTENCE.md](PERSISTENCE.md); for report writers see [EXPORT.md](EXPORT.md). The engines
are documented separately in [MAXIMA_ENGINE.md](MAXIMA_ENGINE.md),
[GNUPLOT_ENGINE.md](GNUPLOT_ENGINE.md), and [LATEX_ENGINE.md](LATEX_ENGINE.md); this document
does not restate their protocols.

Authoritative sources for this layer:

- [`../../src/app/WorkspaceManager.h`](../../src/app/WorkspaceManager.h) and
  [`../../src/app/WorkspaceManager.cpp`](../../src/app/WorkspaceManager.cpp) — workspace API,
  tab ownership, snapshots, concurrency, notifications.
- [`../../src/app/NotebookDocument.h`](../../src/app/NotebookDocument.h) and
  [`../../src/app/NotebookDocument.cpp`](../../src/app/NotebookDocument.cpp) — per-notebook
  coordinator, ownership, evaluation/render handlers.
- [`../../src/app/CellModel.h`](../../src/app/CellModel.h) — `CellModel`, `NotebookCell`,
  `PlotSpec`, `ImageSpec`, `NotebookExportOptions`.
- [`../../src/app/UndoCommands.h`](../../src/app/UndoCommands.h) — commands pushed by
  `NotebookDocument`.
- [`../../src/main.cpp`](../../src/main.cpp) — process wiring, QML context properties, CLI.
- [`../../src/qml/Main.qml`](../../src/qml/Main.qml) — tabs, theme push, dirty-close prompts,
  Save/Open/Export dialogs.
- [`../../tests/tst_notebookio.cpp`](../../tests/tst_notebookio.cpp) and
  [`../../tests/tst_undo.cpp`](../../tests/tst_undo.cpp) — verified behavior cited below.

Both `WorkspaceManager.cpp` and `NotebookDocument.cpp` compile into the `smaxplus_core`
static library linked by the `smaxplus` executable and the test targets
([BUILDING.md](BUILDING.md), [`../../CMakeLists.txt`](../../CMakeLists.txt)).

---

## 1. Purpose & Responsibility

### 1.1 `WorkspaceManager`

`WorkspaceManager` is the process-wide workspace singleton. It:

1. **Owns the ordered list of open notebooks** and their tab order
   (`QVector<NotebookDocument *> m_documents`). It creates, appends, selects, and destroys
   documents, and reports dirty ones.
2. **Tracks the current tab** (`currentIndex`, `currentDocument`) and the **inspector
   target** (`inspectorCellId`), a stable cell ID that survives row shifts.
3. **Retains pending Reference lookups** until the Reference dock consumes them
   (`openReference`, `referenceRequestRevision`, `consumeReferenceRequest`).
4. **Performs file actions**: open `.smax`, Save, Save As, and report/plot/image export,
   including asynchronous exports on snapshots.
5. **Owns clipboard copies** (text, Math output, plot SVG/PNG, Image cell bytes) and
   **transient notifications**.
6. **Propagates Breeze theme colors** to every open document through
   `NotebookDocument::applyTheme()`.
7. **Creates the Welcome Notebook** shown when no file was opened at startup.

It does **not** parse `.smax` itself (that is `NotebookSerializer`), write report formats
(that is `NotebookExporter`), evaluate Maxima, render Gnuplot or LaTeX, or own undo state.
It also does **not** prompt about unsaved changes: dirty-close prompting is a QML-layer
responsibility (§3.2).

### 1.2 `NotebookDocument`

`NotebookDocument` is the per-tab coordinator. Each document owns exactly:

| Owned member | Type | Purpose |
| --- | --- | --- |
| `m_pages` | `std::vector<NotebookPage>` | Ordered pages; each page owns a `CellModel`. The active page's model is exposed to QML as `cells`. |
| `m_undoStack` | `QUndoStack` (by value) | Per-notebook undo/redo, clean tracking, macros; limit `200`. |
| `m_maxima` | `MaximaSession` (by value, parented to the document) | Persistent `maxima --very-quiet` CAS session. |
| `m_gnuplot` | `GnuplotEngine` (by value, parented) | Async preview and sync export rendering. |
| `m_latex` | `LatexEngine` (by value, parented) | `pdflatex` + `dvisvgm` SVG jobs. |
| `m_plotTempDir` | `std::shared_ptr<QTemporaryDir>` | Plot SVGs, LaTeX SVGs, embedded-image previews. |
| `m_pendingCellEvaluations` | `QHash<QString, QSet<QString>>` | Per-cell in-flight evaluation request IDs. |
| `m_pendingLatexRenders` | `QHash<QString, PendingLatexRender>` | One pending LaTeX job per cell ID. |
| `m_theme` | `GnuplotTheme` | Desktop Breeze colors pushed by the workspace. |

It does **not** own `AppSettings`; it stores a non-owning `AppSettings *m_settings` that may
be `nullptr` (tests construct documents that way).

Its responsibilities: adding/removing/moving cells through undo commands; evaluating Math
cells and `evaluateAll()`; rendering, zooming, panning, rotating, and resetting plots;
extracting and unbinding Maxima plots; LaTeX rendering and trust gating; Image cell
loading/refresh/conversion/export; session interrupt/restart; undo clean state; and
providing immutable `PlotExport` snapshots for report export.

The relationship to the rest of the app:

- UI → `WorkspaceManager` → `NotebookDocument` → `CellModel`/engines.
- [`../../src/main.cpp`](../../src/main.cpp) constructs `AppSettings`, `WorkspaceManager`,
  `McpServer`, and `MaximaReference`, then exposes `AppSettings`, `Workspace`, `MaximaRef`,
  `McpServer`, and `AboutData` as QML root context properties.
- The embedded MCP server mutates these same live objects (`ARCHITECTURE.md` §6).

---

## 2. Public API

### 2.1 `WorkspaceManager` properties

Declared in [`../../src/app/WorkspaceManager.h`](../../src/app/WorkspaceManager.h).

| Property | Type | Access | Initial value | Notes |
| --- | --- | --- | --- | --- |
| `documents` | `QVariantList` | read-only (`documentsVariant`) | empty | Open documents wrapped as `QVariant::fromValue(NotebookDocument *)`; used directly as a QML `Repeater` model. |
| `currentIndex` | `int` | read/write | `-1` | Index of the current tab; writing calls `setCurrentIndex()`. |
| `currentDocument` | `NotebookDocument *` | read-only | `nullptr` | Document at `currentIndex`, or `nullptr` when the index is out of range. |
| `inspectorCellId` | `QString` | read/write | empty | Stable **cell ID** of the Inspector target, not a row. |
| `inspectorCellRow` | `int` | read-only | resolved (`-1` when unset) | Row of `inspectorCellId` in the current document, or `-1`. |
| `notificationText` | `QString` | read-only | empty | Current transient message. |
| `notificationType` | `int` | read-only | `0` | `0` = info, `1` = positive, `2` = warning, `3` = error. |
| `referenceQuery` | `QString` | read-only | empty | Trimmed last Reference query. |
| `referenceExact` | `bool` | read-only | `true` | Whether the last lookup was an exact (`?`) rather than search (`??`) request. |
| `referenceRequestRevision` | `int` | read-only | `0` | Monotonic revision, incremented by every `openReference()`. |

Notification types are rendered by
[`../../src/qml/NotebookPage.qml`](../../src/qml/NotebookPage.qml) as a
`Kirigami.InlineMessage` (Positive/Warning/Error/Information); dismissing it calls
`Workspace.clearNotification()`. `NotebookDocument::lastError` is shown separately as an
error `InlineMessage`.

### 2.2 `WorkspaceManager` methods

Non-invokable programmatic API (used by MCP and tests):

| Signature | Returns | Behavior |
| --- | --- | --- |
| `explicit WorkspaceManager(AppSettings *settings, QObject *parent = nullptr)` | — | Stores `settings` (not owned); connects `AppSettings::toolStatusChanged` to `syncToolPaths()` on every open document. |
| `~WorkspaceManager() override` | — | Disconnects and **waits for** all child `QFutureWatcherBase` objects so in-flight exports finish before teardown. Documents are destroyed as QObject children. |
| `QVariantList documentsVariant() const` | list of documents | QML-facing `documents` property value. |
| `int currentIndex() const` | `int` | Current tab index. |
| `void setCurrentIndex(int index)` | — | Rejects `index < -1`, `index >= size`, or no change. On change: stores it, **clears `inspectorCellId`**, emits `currentIndexChanged()` and `inspectorCellChanged()`. |
| `NotebookDocument *currentDocument() const` | pointer or `nullptr` | Tab at `currentIndex`. |
| `QString inspectorCellId() const` | cell ID | Inspector target. |
| `void setInspectorCellId(const QString &cellId)` | — | Stores the ID and emits `inspectorCellChanged()` when changed; does not validate that the cell exists. |
| `int inspectorCellRow() const` | row or `-1` | Resolves the ID in the current document each call. |
| `QString notificationText() const` | text | Current notification. |
| `int notificationType() const` | `0..3` | Current notification severity. |
| `QString referenceQuery() const` | text | Trimmed query. |
| `bool referenceExact() const` | `bool` | Exact-vs-search flag. |
| `int referenceRequestRevision() const` | `int` | Revision counter. |
| `Q_INVOKABLE bool consumeReferenceRequest()` | `true` once per revision | Returns `false` if the latest revision was already consumed; otherwise marks it handled and returns `true`. |
| `QVector<NotebookDocument *> documents() const` | vector | Live document list. |
| `NotebookDocument *documentById(const QString &id) const` | pointer or `nullptr` | Looks up by runtime `NotebookDocument::id()`. |
| `int indexOfDocument(const NotebookDocument *doc) const` | index or `-1` | Linear search. |
| `NotebookDocument *createNotebook()` | new document | Appends a document titled `Notebook <N>` (`N` starts at `1`), adds one blank Math cell, clears undo, sets clean, applies the current theme, attaches signals, selects it. |
| `NotebookDocument *openNotebookFile(const QString &path, QString *errorOut = nullptr)` | document or `nullptr` | Loads a `.smax` file as a new tab (§3.2). Shows an error notification on failure. |
| `bool saveNotebook(NotebookDocument *doc, const QString &path = QString(), QString *errorOut = nullptr)` | `bool` | Save in place when `path` is empty, otherwise **Save As**; rebases linked image paths and clears dirty on success (§3.2). |
| `bool exportNotebook(NotebookDocument *doc, const QString &path, const QString &format, QString *errorOut = nullptr)` | `bool` | Synchronous snapshot export to `pdf`, `tex`, `md`, or `mac` (§3.9). |
| `using ExportDone = std::function<void(const QString &error)>` | — | Async completion callback; runs on the GUI thread. |
| `bool exportNotebookAsync(NotebookDocument *doc, const QString &path, const QString &format, ExportDone done = {})` | `bool` started | Snapshot + `QtConcurrent::run`; returns immediately. |
| `bool exportPlotAsync(NotebookDocument *doc, int row, const QString &path, const QString &format, ExportDone done = {})` | `bool` started | Single Plot/captured-plot SVG or PNG export. |
| `Q_INVOKABLE void closeDocument(NotebookDocument *doc)` | — | `closeNotebook(indexOfDocument(doc))`; **no dirty prompt**. |
| `static QString pathWithExtension(const QString &path, const QString &format)` | path | Appends `.<format>` unless already present (case-insensitive). Empty path/format is returned unchanged. |
| `static QStringList notebookExportFormats()` | list | `{"pdf", "tex", "md", "mac"}` in that order. |

QML-facing invokables:

| Signature | Returns | Behavior |
| --- | --- | --- |
| `Q_INVOKABLE void createWelcomeNotebook()` | — | Appends the sample Welcome Notebook (§3.2). |
| `Q_INVOKABLE void newNotebook()` | — | `createNotebook()`. |
| `Q_INVOKABLE void closeNotebook(int index)` | — | Removes and `deleteLater()`s the tab, adjusts `currentIndex`, clears the inspector target if the current tab closed, and creates a fresh notebook if the workspace became empty. |
| `Q_INVOKABLE NotebookDocument *documentAt(int index) const` | pointer or `nullptr` | Bounds-checked accessor. |
| `Q_INVOKABLE bool containsDocument(NotebookDocument *doc) const` | `bool` | `doc && indexOfDocument(doc) >= 0`. |
| `Q_INVOKABLE void activateDocument(NotebookDocument *doc)` | — | `setCurrentIndex(indexOfDocument(doc))` when found. |
| `Q_INVOKABLE bool hasDirtyDocuments() const` | `bool` | Any open document with `isDirty()`. |
| `Q_INVOKABLE QVariantList dirtyDocuments() const` | list | Dirty documents in tab order (used by the close prompt). |
| `Q_INVOKABLE bool openNotebookUrl(const QUrl &fileUrl)` | `bool` | Converts a local-file URL (or fallback URL string) and calls `openNotebookFile()`. |
| `Q_INVOKABLE bool saveCurrentNotebook()` | `bool` | `saveDocument(currentDocument())`. |
| `Q_INVOKABLE bool saveCurrentNotebookAs(const QUrl &fileUrl)` | `bool` | `saveDocumentAs(currentDocument(), fileUrl)`. |
| `Q_INVOKABLE bool saveDocument(NotebookDocument *doc)` | `bool` | Saves in place; returns `false` silently when `doc` is null or has no path. |
| `Q_INVOKABLE bool saveDocumentAs(NotebookDocument *doc, const QUrl &fileUrl)` | `bool` | Appends `.smax` via `pathWithExtension()` and calls `saveNotebook(doc, path)`. |
| `Q_INVOKABLE bool exportCurrentNotebook(const QUrl &fileUrl, const QString &format, bool currentPageOnly = false)` | `bool` started | `exportNotebookAsync(currentDocument(), …, currentPageOnly)`. |
| `Q_INVOKABLE bool exportCellPlotUrl(int row, const QUrl &fileUrl, const QString &format)` | `bool` started | `exportPlotAsync(currentDocument(), row, …)`. |
| `Q_INVOKABLE bool copyCellPlot(int row, const QString &format)` | `bool` started | Async SVG/PNG copy of the current document's plot to the clipboard. |
| `Q_INVOKABLE bool exportCellImageUrl(int row, const QUrl &fileUrl)` | `bool` | Writes one Image cell; derives an extension from `image.mimeType` when the chosen path has none. |
| `Q_INVOKABLE bool copyCellImage(int row)` | `bool` | Delegates to `NotebookDocument::copyImageCellToClipboard()`. |
| `Q_INVOKABLE void updateBreezeTheme(const QColor &background, const QColor &foreground, const QColor &gridColor, const QColor &accentColor)` | — | Overwrites only those four colors on the workspace `GnuplotTheme` and applies it to every document. |
| `Q_INVOKABLE void copyToClipboard(const QString &text)` | — | Copies text and notifies `Copied to clipboard` (type `0`). |
| `Q_INVOKABLE bool copyCellOutput(int row)` | `bool` | Copies the current document's Math output according to `outputViewMode` (§3.10). |
| `Q_INVOKABLE void clearNotification()` | — | Clears a non-empty notification and emits `notificationChanged()`. |
| `Q_INVOKABLE void openCellInInspector(const QString &cellId)` | — | If the cell is on another page of the current document, switches to that page first; then `setInspectorCellId(cellId)` and emits `inspectorRequested()`. |
| `Q_INVOKABLE void openPlotInInspector(const QString &cellId)` | — | Alias of `openCellInInspector()`. |
| `Q_INVOKABLE void openReference(const QString &query = QString(), bool exact = true)` | — | Trims the query, stores query/exact, increments `referenceRequestRevision`, emits `referenceRequested(query, exact)`. |

There is no API to reorder tabs and no API to merge two workspaces. `setCurrentIndex(-1)` is
accepted and leaves `currentDocument()` as `nullptr` while the documents remain open; the QML
tab strip never does this, and `closeNotebook()` creates a fresh notebook when the list becomes
empty.

### 2.3 `WorkspaceManager` signals

| Signal | Emitted when |
| --- | --- |
| `documentsChanged()` | A document is appended (`createWelcomeNotebook`, `createNotebook`, `openNotebookFile`) or removed (`closeNotebook`). Not emitted on tab selection changes. |
| `currentIndexChanged()` | `setCurrentIndex()` accepts a new index, and on close when the removed tab was before or at the current index. |
| `inspectorCellChanged()` | `setInspectorCellId()` changes the ID; `setCurrentIndex()` changes tabs (the ID is cleared); the current tab closes; or the current document's model emits `rowsMoved`, `rowsInserted`, `rowsRemoved`, or `modelReset` while an inspector ID is set for that document. |
| `notificationChanged()` | `showNotification()` always; `clearNotification()` when text was non-empty. |
| `inspectorRequested()` | `openCellInInspector()` / `openPlotInInspector()`. `Main.qml` reacts by calling `AppSettings.showAndFocusView("inspector")`. |
| `referenceRequested(const QString &query, bool exact)` | `openReference()`. `Main.qml` reacts by showing/focusing the `reference` dock view. |

`attachDocument()` (private) wires each document's `helpLookupRequested` to
`openReference()` and its model's structural signals to the inspector re-emit. Without this,
`inspectorCellRow` would go stale after cell insert/remove/move even though the stored ID is
still correct.

### 2.4 `NotebookDocument` properties

Declared in [`../../src/app/NotebookDocument.h`](../../src/app/NotebookDocument.h).
Initial values are the C++ member defaults set in the constructor/member initializers.

| Property | Type | Access | Initial value | Notes |
| --- | --- | --- | --- | --- |
| `id` | `QString` | read-only, `CONSTANT` | new UUID (no braces) | Runtime **Notebook ID**; never persisted. |
| `title` | `QString` | read/write | `"Untitled Notebook"` | `setTitle()` resets the undo clean point and marks dirty; `loadTitle()` does not. |
| `externalLatexAllowed` | `bool` | read-only | `true` | Per-tab **trust state**; set `false` by `requireLatexTrust()` on open. |
| `latexPreamble` | `QString` | read/write | empty | `setLatexPreamble()` marks dirty and re-renders all LaTeX cells. |
| `exportMath2dAsLatex` | `bool` | read/write | `true` | Backed by `NotebookExportOptions::math2dAsLatex`; setter dirties. |
| `exportPdfCellFrames` | `bool` | read/write | `false` | Backed by `pdfCellFrames`; setter dirties. |
| `exportTexNumberedHeadings` | `bool` | read/write | `true` | Backed by `texNumberedHeadings`; setter dirties. |
| `filePath` | `QString` | read-only | empty | Set through `setFilePath()`; emits `filePathChanged`. |
| `dirty` | `bool` | read-only | `false` | Driven by `QUndoStack::cleanChanged` plus explicit dirtying. |
| `cells` | `CellModel *` | read-only, `CONSTANT` | the owned model | QML uses `doc.cells` for roles and model methods. |
| `maximaRunning` | `bool` | read-only | `false` | `MaximaSession::isRunning()`. |
| `maximaBusy` | `bool` | read-only | `false` | `MaximaSession::isBusy()`. |
| `sessionStatus` | `QString` | read-only | `"Idle"` | `MaximaSession::statusText()`; e.g. `Starting Maxima…`, `Ready`, `Stopped`, `Maxima crashed`. |
| `variables` | `QVariantList` | read-only | empty | Last reported Maxima variables. |
| `functions` | `QVariantList` | read-only | empty | Last reported Maxima functions. |
| `sessionSymbols` | `QStringList` | read-only | empty | Last discovered symbol list. |
| `lastError` | `QString` | read-only | empty | Session-level error shown by `NotebookPage.qml`. |
| `canUndo` / `canRedo` | `bool` | read-only | `false` | `QUndoStack` state. |
| `undoText` / `redoText` | `QString` | read-only | empty | Command labels used in menus. |

### 2.5 `NotebookDocument` methods

Lifecycle, configuration, and document state:

| Signature | Returns | Behavior |
| --- | --- | --- |
| `explicit NotebookDocument(AppSettings *settings, QObject *parent = nullptr)` | — | Creates UUID, sets undo limit `200`, installs `CellModel` undo handlers, wires engine signals and dirty tracking, syncs tool paths. |
| `~NotebookDocument() override` | — | Clears pending LaTeX bookkeeping, calls `m_latex.cancelAll()` and `m_maxima.stop()`. |
| `QString id() const` | UUID | Runtime Notebook ID. |
| `QString title() const` | string | Title. |
| `void setTitle(const QString &title)` | — | User edit: resets undo clean, marks dirty, emits `titleChanged()`. |
| `void loadTitle(const QString &title)` | — | Load path: sets the title **without** dirtying. |
| `static bool isPlaceholderTitle(const QString &title)` | `bool` | `true` for empty, `"Untitled Notebook"`, or `"Notebook <digits>"`. |
| `QString latexPreamble() const` | string | Preamble. |
| `void setLatexPreamble(const QString &preamble)` | — | Dirtying edit; re-renders all LaTeX cells. |
| `void loadLatexPreamble(const QString &preamble)` | — | Non-dirtying load. |
| `bool externalLatexAllowed() const` | `bool` | Trust state. |
| `void requireLatexTrust()` | — | Sets trust `false`, cancels all LaTeX jobs, emits `externalLatexAllowedChanged()`. |
| `Q_INVOKABLE void trustExternalLatex()` | — | Sets trust `true`, emits the change, re-renders all LaTeX cells. |
| `NotebookExportOptions exportOptions() const` | struct | Current options. |
| `void loadExportOptions(const NotebookExportOptions &options)` | — | Non-dirtying load; emits `exportOptionsChanged()` on change. |
| `bool exportMath2dAsLatex() const` / `void setExportMath2dAsLatex(bool enabled)` | `bool` / — | Option accessor and dirtying setter (`resetClean()` + `setDirty(true)`). |
| `bool exportPdfCellFrames() const` / `void setExportPdfCellFrames(bool enabled)` | `bool` / — | Option accessor and dirtying setter. |
| `bool exportTexNumberedHeadings() const` / `void setExportTexNumberedHeadings(bool enabled)` | `bool` / — | Option accessor and dirtying setter. |
| `QString filePath() const` | path | Current `.smax` path. |
| `void setFilePath(const QString &path)` | — | Stores the path, derives a title from the filename stem when the title is a placeholder, and rebases every non-empty `ImageSpec::filePath` from the old directory to the new one; emits `filePathChanged()`. Not dirtying. |
| `Q_INVOKABLE QUrl suggestedSaveUrl(const QUrl &currentFolder) const` | URL | Existing path when saved; otherwise sanitized title + `.smax` joined to `currentFolder` (or CWD). |
| `bool isDirty() const` / `void setDirty(bool dirty)` | `bool` / — | `setDirty(false)` first calls `QUndoStack::setClean()`, then emits `dirtyChanged()` if the flag changed. |
| `CellModel *cellModel()` / `const CellModel *cellModel() const` | model pointer | Owned model. |
| `bool maximaRunning() const` | `bool` | Session running state. |
| `bool maximaBusy() const` | `bool` | Evaluation in flight. |
| `QString sessionStatus() const` | string | Session status text. |
| `QVariantList variables() const` / `functions() const` | lists | Last reported symbols. |
| `QStringList sessionSymbols() const` | list | Last discovered symbols. |
| `QString lastError() const` | string | Session/last operation error. |
| `bool canUndo() const` / `canRedo() const` | `bool` | Undo stack state. |
| `QString undoText() const` / `redoText() const` | string | Labels. |
| `void applyTheme(const GnuplotTheme &theme)` | — | Stores the theme; re-renders all LaTeX cells only when `foreground` changed. |
| `void syncToolPaths()` | — | Copies `resolved*Path()` from `AppSettings` into the three engines. No-op without settings. |
| `std::shared_ptr<const QTemporaryDir> temporaryAssets() const` | shared temp dir | Keeps preview files alive for export snapshots. |

Cell mutations (`*Direct` helpers are command-side operations; the other methods push undo
commands):

| Signature | Returns | Behavior |
| --- | --- | --- |
| `Q_INVOKABLE QString addMathCell(int insertRow = -1)` | new cell ID | `createDefaultCell(Math, settings->defaultOutputView())`, or `"math2d"` without settings; inserts at `insertRow` or the end via `InsertCellCommand`. |
| `Q_INVOKABLE QString addPlotCell(int insertRow = -1)` | new cell ID | Default Plot cell with seed content from `CellModel::createDefaultCell()`. |
| `Q_INVOKABLE QString addMarkdownCell(int insertRow = -1)` | new cell ID | Default Markdown note (seeded `editing = true`). |
| `Q_INVOKABLE QString addLatexCell(int insertRow = -1)` | new cell ID | Default LaTeX cell. |
| `Q_INVOKABLE QString addImageCell(int insertRow = -1)` | new cell ID | Calls the overload with an empty `ImageSpec`. |
| `QString addImageCell(int insertRow, ImageSpec image)` | new cell ID | Non-invokable overload used by MCP/imports. |
| `Q_INVOKABLE void removeCell(int row)` | — | Pushes `RemoveCellCommand` with a type-specific label. |
| `void removeCellDirect(int row)` | — | Command-side removal: cancels queued Maxima work, Gnuplot renders (`plot:<id>`, `cap:<id>`), and LaTeX jobs; removes the row; emits `cellRemoved()`; re-renders a linked Math cell's captured plot if it lost its rendered SVG. |
| `Q_INVOKABLE void moveCellUp(int row)` / `moveCellDown(int row)` | — | Bounds-checked single-step moves. |
| `Q_INVOKABLE void moveCellTo(int fromRow, int toRow)` | — | Public drag-and-drop entry point; delegates to `moveCell()`. |
| `void moveCell(int fromRow, int toRow)` | — | Rejects invalid/no-op moves, then pushes `MoveCellCommand`. |

Evaluation and session control:

| Signature | Returns | Behavior |
| --- | --- | --- |
| `Q_INVOKABLE void evaluateCell(int row)` | — | Generates a request UUID and calls `evaluateCellForRequest(row, requestId)`. |
| `void evaluateCellForRequest(int row, const QString &requestId)` | — | Type dispatch and Math submission (§3.3). |
| `Q_INVOKABLE void evaluateAll()` | — | Generates one request UUID shared by all cells and calls `evaluateAllForRequest()`. |
| `void evaluateAllForRequest(const QString &requestId)` | — | Sequentially submits every non-empty Math cell, renders Plot/LaTeX cells, and closes Markdown editors; Image cells are **not** refreshed by this path. |
| `void evaluateExpression(const QString &requestId, const QString &code)` | — | Ad-hoc Maxima evaluation in this session without creating a cell; results arrive via `expressionEvaluated()`. |
| `static bool isExpressionRequestId(const QString &id)` | `bool` | `true` for IDs starting with `"mcp-"`. |
| `Q_INVOKABLE void interruptMaxima()` | — | `MaximaSession::interrupt()` (SIGINT on Unix; see [MAXIMA_ENGINE.md](MAXIMA_ENGINE.md) §5). |
| `Q_INVOKABLE void restartMaxima()` | — | Syncs tool paths, restarts the process, clears variables/functions/symbols, emits `symbolsChanged()`. |
| `Q_INVOKABLE void clearOutputs()` | — | Snapshots all cells with output and pushes `ClearOutputsCommand`. |
| `Q_INVOKABLE void clearLastError()` | — | Clears `lastError`. |

Plot operations:

| Signature | Returns | Behavior |
| --- | --- | --- |
| `Q_INVOKABLE void renderPlotCell(int row)` | — | Renders a Plot cell or a Math cell with a captured plot (§3.4). |
| `Q_INVOKABLE void redrawPlotCell(int row)` | — | Rebuilds the plot with cached Maxima values for appearance changes and undo. |
| `Q_INVOKABLE void renderPlotCellById(const QString &cellId)` | — | Resolves the row by ID, then renders. |
| `Q_INVOKABLE void zoomPlotCell(int row, double factor)` | — | Scales the visible x range (and y only when `!autoY`) about the center; `factor <= 0` is ignored. |
| `Q_INVOKABLE void panPlotCell(int row, double dxFraction, double dyFraction)` | — | Shifts ranges by a fraction of their span. |
| `Q_INVOKABLE void resetPlotView(int row)` | — | Restores captured/bound metadata or the default `PlotSpec` ranges/angles. |
| `Q_INVOKABLE void rotatePlot3D(int row, double dRotX, double dRotZ)` | — | Adds angles: `viewRotX` clamped to `5..175`, `viewRotZ` normalized into `0..360`. |
| `Q_INVOKABLE QString extractMaximaPlotToCell(int mathRow)` | Plot cell ID or `{}` | Creates or re-syncs a bound Plot cell under the Math cell (§3.5). |
| `Q_INVOKABLE void unbindPlotCell(int row)` | — | **Make Independent** through `UnbindPlotCellCommand`. |
| `std::optional<PlotExport> plotExport(int row) const` | snapshot | Plot spec, bound/captured script, export theme, base size. |
| `Q_INVOKABLE bool exportPlotImage(int row, const QString &filePath, const QString &format)` | `bool` | Synchronous single-plot export using the document's Gnuplot engine. |

LaTeX:

| Signature | Returns | Behavior |
| --- | --- | --- |
| `Q_INVOKABLE void renderLatexCell(int row, bool closeEditorOnSuccess = true)` | — | Trust/settings-gated external render, or native fallback (§3.6). |
| `Q_INVOKABLE void renderAllLatexCells()` | — | Renders every LaTeX cell with `closeEditorOnSuccess = false`. |
| `Q_INVOKABLE QString latexFallbackText(const QString &source) const` | text | `LatexEngine::stripMathDelimitersForFallback(source)` for the built-in renderer. |

Image operations:

| Signature | Returns | Behavior |
| --- | --- | --- |
| `static QString detectImageMimeType(const QString &filePath, const QByteArray &data = QByteArray())` | MIME or empty | Sniffs PNG/JPEG/GIF/WebP/BMP/SVG bytes, then falls back to the file suffix. |
| `static bool isSupportedImageMimeType(const QString &mimeType)` | `bool` | Accepts `image/png`, `image/jpeg`, `image/svg+xml`, `image/webp`, `image/gif`, `image/bmp`. |
| `static QString extensionForMimeType(const QString &mimeType)` | extension | `jpg`/`svg`/`webp`/`gif`/`bmp`, otherwise `png`. |
| `static QString resolveImagePath(const QString &storedPath, const QString &notebookFilePath)` | absolute path | Resolves relative stored paths against the notebook directory (or CWD). |
| `static QString makeStoredImagePath(const QString &absolutePath, const QString &notebookFilePath)` | stored path | Relative to the notebook directory when a path is known, otherwise absolute. |
| `Q_INVOKABLE bool setImageFromFile(int row, const QString &filePath, bool embed = true)` | `bool` | Validates and loads bytes, then pushes `EditImageStateCommand`. |
| `Q_INVOKABLE bool setImageFromUrl(int row, const QUrl &fileUrl, bool embed = true)` | `bool` | URL wrapper around `setImageFromFile()`. |
| `Q_INVOKABLE bool pasteImageFromClipboard(int row)` | `bool` | Prefers a local image-file URL, then `image/svg+xml`, then a raster image re-encoded as PNG; always embeds. |
| `Q_INVOKABLE void setImageCaption(int row, const QString &caption)` | — | Undoable metadata edit. |
| `Q_INVOKABLE void setImageWidthPercent(int row, int widthPercent)` | — | `<= 0` means auto/fit; otherwise clamped to `10..100`. |
| `Q_INVOKABLE void setImageAlignment(int row, const QString &alignment)` | — | `left`/`right`; any other value becomes `center`. |
| `Q_INVOKABLE bool convertImageToEmbedded(int row)` | `bool` | Reads the linked file and stores its bytes. |
| `Q_INVOKABLE bool convertImageToLinked(int row, const QString &filePath = QString())` | `bool` | Writes bytes to `filePath`, or reuses the remembered original path; stores a relative link. |
| `Q_INVOKABLE bool convertImageToLinkedUrl(int row, const QUrl &fileUrl)` | `bool` | URL wrapper. |
| `Q_INVOKABLE bool exportImageCell(int row, const QString &filePath)` | `bool` | Writes embedded bytes or the resolved linked file; sets `lastError` on failure. |
| `Q_INVOKABLE bool copyImageCellToClipboard(int row)` | `bool` | Copies image data; SVG is rasterized at 2× and also offered as `image/svg+xml`. |
| `Q_INVOKABLE void refreshImageCell(int row)` | — | Rebuilds `imagePreviewPath`, natural size, and `imageError`; writes embedded bytes to the temp dir. |
| `Q_INVOKABLE void refreshAllImageCells()` | — | Refreshes every Image cell (called after load). |
| `bool loadImageSpecFromFile(const QString &filePath, bool embed, ImageSpec &image, QString &error) const` | `bool` | Non-invokable loader shared by file/URL/clipboard paths; validates decodability. |

Undo control:

| Signature | Returns | Behavior |
| --- | --- | --- |
| `Q_INVOKABLE void undo()` / `redo()` | — | No-op when unavailable; emits `undoRedoPerformed()` after the stack changes. |
| `Q_INVOKABLE void clearUndoStack()` | — | `clear()` + `setClean()`; the connected `cleanChanged` handler clears `dirty` when the stack becomes clean. |
| `Q_INVOKABLE void beginUndoMacro(const QString &text)` / `endUndoMacro()` | — | Group commands into one undo step (used by the Guide examples). |

### 2.6 `NotebookDocument` signals

| Signal | Emitted when |
| --- | --- |
| `titleChanged()` | `setTitle()` / `loadTitle()` actually change the title. |
| `latexPreambleChanged()` | Preamble setters/loaders change it. |
| `externalLatexAllowedChanged()` | Trust is revoked or granted. |
| `exportOptionsChanged()` | Any export option changes (including `loadExportOptions()` when different). |
| `filePathChanged()` | `setFilePath()` changes the path. |
| `dirtyChanged()` | `setDirty()` changes the flag. |
| `sessionStateChanged()` | Maxima `runningChanged`, `busyChanged`, or `statusTextChanged`. |
| `symbolsChanged()` | A successful evaluation reported symbols, or the session restarted. |
| `lastErrorChanged()` | `setLastError()` changes the message. |
| `plotUpdated(const QString &cellId)` | A Gnuplot async render (`plot:<id>` or `cap:<id>`) finished. |
| `latexUpdated(const QString &cellId, bool success)` | A LaTeX render finished, was replaced by the native fallback, or was cleared. |
| `helpLookupRequested(const QString &query, bool exact)` | A Math cell's input was a Maxima `?topic` / `??topic` query. |
| `undoStateChanged()` | `canUndo`, `canRedo`, `undoText`, or `redoText` changed. |
| `undoRedoPerformed()` | After `undo()` or `redo()` ran. |
| `cellEvaluationFinished(const QString &cellId, const QString &requestId, bool success)` | A Math cell finished (success or error), or was redirected to the Reference panel. |
| `cellRemoved(const QString &cellId)` | `removeCellDirect()` removed a cell. |
| `expressionEvaluated(const MaximaEvalResult &result)` | An ad-hoc `evaluateExpression()` result arrived. |

### 2.7 `PlotExport`

Declared in [`../../src/app/NotebookDocument.h`](../../src/app/NotebookDocument.h); it is the
immutable plot snapshot used by report export.

```cpp
struct PlotExport {
    PlotSpec spec;
    QString maximaScript;
    GnuplotTheme theme;
    QSize baseSize;

    bool render(GnuplotEngine &engine, const QString &path, const QString &format,
                QString *errorOut) const;
};
```

`render()` uses a 2× pixel scale for `"png"` and 1× for everything else. It calls
`GnuplotEngine::buildScript()` when `maximaScript` is empty, otherwise
`restyleMaximaPlotScript(..., &spec)`, then `renderScriptSync()`. See
[GNUPLOT_ENGINE.md](GNUPLOT_ENGINE.md) §2.6 and [EXPORT.md](EXPORT.md) §2.5.

### 2.8 QML and CLI exposure

`main.cpp`:

| Entry point | Effect |
| --- | --- |
| `smaxplus [files...]` | Each positional argument is opened with `Workspace.openNotebookUrl(QUrl::fromLocalFile(arg))`; if none opened, `Workspace.createWelcomeNotebook()` runs. |
| `smaxplus --mcp` | Runs the stdio MCP bridge instead of the GUI (see `ARCHITECTURE.md` §6). Not part of this module. |
| `engine.rootContext()->setContextProperty("Workspace", &workspace)` | QML sees the `WorkspaceManager` as `Workspace`. |
| `qmlRegisterUncreatableType<NotebookDocument>(..., "NotebookDocument", "Owned by WorkspaceManager")` | Documents cannot be constructed from QML. |
| `qmlRegisterUncreatableType<CellModel>(..., "CellModel", "Owned by NotebookDocument")` | Models cannot be constructed from QML. |

`Main.qml` binds `controls.TabBar.currentIndex: Workspace.currentIndex`, uses
`Workspace.documents` as the `Repeater` model, and sets `Workspace.currentIndex = index` on tab
clicks.

---

## 3. Key Data Flows & Dependencies

### 3.1 Ownership and wiring

```mermaid
flowchart TD
    MAIN["main.cpp\nAppSettings + WorkspaceManager + McpServer"]
    WS["WorkspaceManager\nm_documents: QVector<NotebookDocument*>"]
    DOC["NotebookDocument\nparent = WorkspaceManager"]
    MODEL["CellModel\nby value"]
    UNDO["QUndoStack\nby value, limit 200"]
    MAX["MaximaSession\nby value"]
    GNU["GnuplotEngine\nby value"]
    TEX["LatexEngine\nby value"]
    TMP["shared_ptr<QTemporaryDir>"]

    MAIN --> WS
    WS --> DOC
    DOC --> MODEL
    DOC --> UNDO
    DOC --> MAX
    DOC --> GNU
    DOC --> TEX
    DOC --> TMP
```

- `WorkspaceManager` creates every document with itself as `QObject` parent; `m_documents`
  additionally owns tab order. `closeNotebook()` removes the pointer from the vector
  immediately and calls `deleteLater()`, so the document survives until the event loop
  processes deletion.
- `NotebookDocument`'s engine/model members are value members initialized with `this` as
  parent (`m_pageModel(this)`, `m_outlineModel(this)`, `m_undoStack(this)`, `m_maxima(this)`,
  `m_gnuplot(this)`, `m_latex(this)`), so their lifetimes are exactly the document's. Each
  page's `CellModel` is created with the document as parent and destroyed with its page.
- `AppSettings *` is borrowed, never owned, and may be null.
- Each document has its **own** Maxima session and temp directory; there is no cross-notebook
  sharing of CAS state, plots, or previews.

### 3.2 Tab lifecycle: new, open, close, welcome, theme

**New notebook** (`createNotebook()`):

1. `new NotebookDocument(m_settings, this)`.
2. `loadTitle(i18n("Notebook %1", m_untitledCounter++))` — non-dirtying.
3. `applyTheme(m_currentTheme)`.
4. `addMathCell()` (undoable in isolation), then `clearUndoStack()` and `setDirty(false)` so
   the blank notebook starts clean with no undo history.
5. `attachDocument(doc)`, append, `documentsChanged()`, select the new tab.

**Open** (`openNotebookFile(path, errorOut)`):

1. Empty path → sets `"No file path given."` in `errorOut` and returns `nullptr` without a
   notification.
2. `NotebookSerializer::loadFromFile(path, &loaded, &err)`; on failure shows
   `showNotification(err, 3)`, writes `errorOut`, and returns `nullptr`.
3. Creates a document and calls `requireLatexTrust()` (opened files start untrusted), then
   `setFilePath(path)` (which may derive a filename-stem title).
4. If `loaded.title` is not a placeholder, `loadTitle(loaded.title)` overrides it; then
   `loadLatexPreamble`, `loadExportOptions`, `applyTheme`.
5. `cellModel()->setCells(std::move(loaded.cells))`, `clearUndoStack()`, `setDirty(false)`.
6. `refreshAllImageCells()` and `renderAllLatexCells()` rebuild runtime preview state.
7. Appends/selects the tab and notifies `Opened <file>` (type `1`).

The full JSON contract and trust consequences are in [PERSISTENCE.md](PERSISTENCE.md) §4–5.

**Save / Save As** (`saveNotebook(doc, path, errorOut)`):

1. `targetPath = path.isEmpty() ? doc->filePath() : path`. Empty target → `"The notebook has
   no file path yet; use Save As."`.
2. `changingPath` compares the target with the current file. Saves back to the same file check the tab's stored digest immediately before committing. A conflict asks the user to save elsewhere.
3. Copies `cellModel()->cells()`. When the path changes, every linked/remembered image path is
   resolved against the old notebook path and re-expressed relative to the target.
4. The stored title is the target filename stem when the document's title is a placeholder and
   the path is changing; otherwise the current title.
5. `NotebookSerializer::saveToFile(...)`; failure shows an error notification, writes
   `errorOut`, and leaves the document untouched.
6. On success: `setFilePath(targetPath)` when changing, `setDirty(false)`, and notify
   `Saved <file>` (type `1`).

`saveDocument()` saves in place and returns `false` silently when there is no document or no
path; `saveDocumentAs()` appends `.smax` first.

**Recovery** uses `startRecovery(directory)` and the read-only `recoveryEntries` list. A selection invokes `recoverNotebook(index)` or, after confirmation, `discardRecovery(index)`. The workspace marks recovered tabs dirty even after undoing their first edit. `finishRecovery()` runs only when the main window accepts the close event. See [Autosave and recovery](PERSISTENCE.md#56-autosave-and-recovery).

**Close** (`closeNotebook(index)`):

- Takes the document out of `m_documents`, `deleteLater()`.
- If the list is now empty: sets `currentIndex = -1`, emits `documentsChanged()`, and calls
  `newNotebook()` so the workspace is never intentionally empty.
- Otherwise adjusts `currentIndex` (decrement when the closed tab was before it; clamp to the
  next tab when it was current), clears the inspector target when the current tab closed,
  and emits `documentsChanged()`, conditional `currentIndexChanged()`, and conditional
  `inspectorCellChanged()`.

**Dirty-close UI** ([`../../src/qml/Main.qml`](../../src/qml/Main.qml)):

- Window `onClosing` refuses to close and collects `Workspace.dirtyDocuments()`; it asks for
  each in turn (`pendingCloseMode = "quit"`), then sets `allowWindowClose` and closes.
- Tab close (`requestCloseNotebook(index)`) closes immediately when `!doc.dirty`; otherwise
  activates the tab and shows the unsaved-changes dialog.
- Save in the prompt calls `Workspace.saveDocument(doc)` when the document already has a path,
  else opens the save dialog seeded with `doc.suggestedSaveUrl()`. A successful save during a
  tab close then calls `Workspace.closeDocument(doc)`; during quit it advances the queue.
- Discard calls `Workspace.closeDocument(doc)` directly; Cancel resets the queue.
- `WorkspaceManager` itself never blocks or asks; it trusts the caller.

**Welcome Notebook** (`createWelcomeNotebook()`):

- Creates a normal document titled `"Welcome to SMaxPlus"` (not a separate type) and applies
  the current theme.
- Seeds eight cells **without undo commands**: a Markdown intro, three Math cells
  (`integrate(x^2 / (1 + x^2), x)`, `solve(a*x^2 + b*x + c = 0, x)`,
  `M : matrix([2, -1], [-1, 2]); invert(M)`), a LaTeX integral, a Markdown plotting
  explanation, a Math `plot2d([sin(x), cos(x)], [x, -%pi, %pi])`, and a styled Plot cell
  titled `Damped Harmonic Oscillator`.
- `setCells()`, then `clearUndoStack()` and `setDirty(false)`, appends/selects the tab, and
  sets the inspector target to the last Plot cell's ID.
- `main.cpp` calls it only when no positional file opened successfully.

**Theme propagation**:

`Main.qml` calls `Workspace.updateBreezeTheme(Kirigami.Theme.backgroundColor,
Kirigami.Theme.textColor, Kirigami.Theme.disabledTextColor, Kirigami.Theme.highlightColor)` on
completion, on Kirigami background/text/highlight changes, and after a color-scheme change. The
workspace writes those four values into a `GnuplotTheme` (font family/size and other flags keep
their `GnuplotTheme` defaults: `Noto Sans`, `10`, `useBreezeStyle = true`,
`formatSymbols = true`) and calls `applyTheme()` on every document.

`NotebookDocument::applyTheme()` only stores the theme and re-renders LaTeX cells when the
foreground color changed. It does **not** immediately re-render existing plot SVGs; those pick
up the new theme on their next `renderPlotCell()` (for example after an edit or re-evaluation).
[NEEDS REVIEW: confirm that deferred plot re-theming on a live theme switch is intended;
`GNUPLOT_ENGINE.md` §3.4 describes the push but not an automatic plot refresh.]

### 3.3 Evaluation and sequential `evaluateAll()`

`evaluateCell(row)` → `evaluateCellForRequest(row, newRequestId)` dispatches by `CellType`:

| Cell type | Effect |
| --- | --- |
| `Plot` | `renderPlotCell(row)` queues one Maxima request when a standalone plot uses `${...}` in an active field. |
| `Markdown` | `setEditing(row, false)` — commits the note. |
| `Latex` | `renderLatexCell(row, true)` — render and close the editor on success. |
| `Image` | `refreshImageCell(row)` — no Maxima request. |
| `Math` | Maxima evaluation path below. |

For a Math cell:

1. `MaximaReference::parseHelpQuery(input)` detects `?topic` / `??topic`. Such a cell clears
   its error, emits `helpLookupRequested(topic, exact)`, emits
   `cellEvaluationFinished(cellId, requestId, true)`, and is not evaluated. The workspace
   turns that signal into `openReference()` and shows the Reference dock.
2. Otherwise: `syncToolPaths()`, `clearLastError()`, add `requestId` to
   `m_pendingCellEvaluations[cellId]`, set `busy = true`, clear `errorMessage`, and notify
   `BusyRole`/`ErrorMessageRole`.
3. Read `preferFloatOutput()`, `numericPrecision()` (default `16`), and
   `formatMaximaSymbols()` from settings (defaults when null: `false`, `16`, `true`), then
   call `m_maxima.evaluate(cellId, input, preferFloat, precision, requestId)`.
   `MaximaSession` queues requests FIFO, so UI calls and `evaluateAll()` never interleave
   prompts (see [MAXIMA_ENGINE.md](MAXIMA_ENGINE.md) §4).

`evaluateAll()` → `evaluateAllForRequest(newRequestId)`:

- Calls `syncToolPaths()` and `clearLastError()` once.
- Iterates cells in order: non-empty Math cells are submitted with the **same** request ID;
  Plot cells render; Markdown cells close their editors; LaTeX cells render. Empty/whitespace
  Math cells are skipped. Image cells are not refreshed by this path.
- Ordering and completion are guaranteed by `MaximaSession`'s FIFO queue, not by the document.
  `m_pendingCellEvaluations[cellId]` is a set, so the shared request ID is tracked per cell.

Result handling (`handleMaximaFinished(const MaximaEvalResult &result)`):

1. If `isExpressionRequestId(result.cellId)`, emits `expressionEvaluated(result)` first.
2. Removes `result.requestId` from that cell's pending set. Only if it was pending does it
   update the cell:
   - `busy` remains true while other request IDs for the cell are still pending.
   - `executionCount` is always updated.
   - Success writes `outputLatex`, `outputLinear`, `output2D`, clears `errorMessage`, stores
     `capturedPlotScript`; when no captured plot was returned, the cached captured-plot
     script/SVG/error are cleared; otherwise `applyMaximaMetadataToCell()` seeds the override
     `PlotSpec` while preserving custom fields.
   - Failure writes `errorMessage` and keeps previous outputs.
   - Notifies the row, then `m_undoStack.resetClean()` and `setDirty(true)` — evaluation output
     is intentionally not undoable and invalidates the clean point.
3. If a captured plot was produced, the first bound Plot cell is updated and rendered when
   `boundAutoUpdate` is true; if no bound Plot cell exists, the Math cell's captured plot is
   rendered inline.
4. Emits `cellEvaluationFinished(cellId, requestId, success)`.
5. On success, refreshes `variables`/`functions`, and `sessionSymbols` when
   `symbolsRefreshed`, then emits `symbolsChanged()`.

Cells removed while a request is pending are dropped: the handler resolves `indexOfId()`,
and `removeCellDirect()` erases the pending set and cancels queued Maxima work.

### 3.4 Plot render, zoom, pan, rotate, reset

`renderPlotCell(row)`:

1. Requires a cell; `syncToolPaths()`; computes the size with `resolvedSizeForPlot()` and the
   editor theme with `resolvedThemeForPlot()`.
2. **Math cell with a captured plot**: writes `cap_<cellId>.svg` in the document temp dir,
   restyles the captured script with the cell's `PlotSpec` overrides, stores
   `capturedPlotGeneratedScript`, clears `capturedPlotError`, and calls
   `GnuplotEngine::renderScriptAsync("cap:<cellId>", script, outPath)`.
3. **Plot cell**: if bound, first pulls the source Math cell's newest
   `capturedPlotScript` when it differs from `boundPlotScript`, applies Maxima metadata with
   `preserveCustom = true`, and notifies the row. Bound plots require a captured script
   and use `restyleMaximaPlotScript()`. Standalone plots resolve active `${...}` expressions
   through the Maxima queue before calling `buildScript()`. A superseded or removed cell's
   pending result is discarded by request ID. The render writes `plot_<cellId>.svg`, sets `plotGeneratedScript`,
   `plotBusy = true`, clears `plotError`, and renders asynchronously under
   `"plot:<cellId>"`.
4. Other cell types are ignored.

`handleGnuplotFinished(requestId, outputPath, script, errorMessage, bounds)` strips the `cap:` or
`plot:` prefix, re-resolves the row by ID (`-1` drops the result), writes the corresponding
SVG path/script/error, increments the revision, notifies the relevant roles, and emits
`plotUpdated(cellId)`.

Zoom and pan use the bounds returned by Gnuplot to replace active range expressions
with numeric coordinates. Undo restores the original inputs. Zoom, pan, rotation, and
reset are undoable `EditPlotStateCommand`s.

| Operation | Geometry change | Custom field marked | Merge key | Render on first redo |
| --- | --- | --- | --- | --- |
| `zoomPlotCell(row, factor)` | Scale x span about its center; scale y only when `!autoY`; sets `autoX = false` | `xRange` (and `yRange` when y changed) | `"zoom"` | yes |
| `panPlotCell(row, dx, dy)` | Shift x span by `dx * spanX`; shift y span only when `!autoY`; sets `autoX = false` | `xRange` (and `yRange` when y changed) | `"pan"` | yes |
| `rotatePlot3D(row, dRotX, dRotZ)` | `viewRotX = clamp(viewRotX + dRotX, 5, 175)`; `viewRotZ` normalized to `0..360` | `viewRot` | `"rotate3d"` | yes |
| `resetPlotView(row)` | Captured/bound cells: drop `xRange`, `yRange`, `viewRot` and re-derive metadata from the current script; plain Plot cells: restore `x = [-10, 10]`, `y = [-2, 2]`, `autoX = false`, `autoY = true`, angles `60/30` | — | empty | yes |

The target check is identical for zoom/pan/rotate: a `Plot` cell, or a `Math` cell with a
non-empty `capturedPlotScript`. Anything else is a no-op. Reset additionally accepts only
Plot cells and captured Math cells.

### 3.5 Maxima plot extraction, binding, and auto-update

- **Extract** (`extractMaximaPlotToCell(mathRow)`): requires a Math cell with a non-empty
  `capturedPlotScript`; otherwise returns `{}`.
  - If a bound Plot cell already exists (`findBoundPlotRow`), it updates `boundPlotScript`,
    reapplies metadata with `preserveCustom = true`, notifies, re-renders, and returns that
    cell's ID.
  - Otherwise it creates a Plot cell below the Math cell, copying `plot`, `plotCustomFields`,
    `boundMathCellId`, `boundAutoUpdate = true`, and `boundPlotScript`, applies metadata
    (`preserveCustom = !plotCustomFields.isEmpty()`), and pushes
    `InsertCellCommand(..., renderPlotAfterInsert = true, "Extract Plot Cell")`.
- **Metadata sync** (`applyMaximaMetadataToCell`, private static): always writes `mode`,
  `expressions`, and `rawScript`; only writes `title`, `xLabel`, `yLabel`, `zLabel`,
  `xRange`, `yRange`, `showGrid`, `showLegend`, and `viewRot` when the field is not listed in
  `plotCustomFields` (or when `preserveCustom` is false), and writes `tRange` only when the
  script actually has a parameter range. This is what keeps manual Inspector edits during
  re-evaluation.
- **Auto-update**: in `handleMaximaFinished()`, a successful evaluation with a captured plot
  looks up the first bound Plot cell. If one exists and `boundAutoUpdate` is true, it is
  updated and re-rendered; if one exists and auto-update is off, it is left untouched; if none
  exists, the Math cell's captured plot is rendered inline.
- **Unbind** (`unbindPlotCell(row)`): only for a Plot cell with a non-empty
  `boundMathCellId`; pushes `UnbindPlotCellCommand`, which clears the binding, installs the
  cleaned script as `rawScript`, and switches to `script` mode when expressions are empty;
  undo restores the binding and modes. See [DATA_MODEL.md](DATA_MODEL.md) §2.9.

Deleting the source Math cell auto-detaches its bound Plot cells at the model layer; undo
restores the binding (`tst_undo.cpp::testBoundPlotExtractUnbindAndDeleteUndoRedo`).
`removeCellDirect()` also re-renders a linked Math cell's captured plot if removing a Plot cell
left it without a rendered SVG.

### 3.6 LaTeX render and trust

`renderLatexCell(row, closeEditorOnSuccess)`:

1. Requires a LaTeX cell; cancels any pending job for that cell first.
2. `syncToolPaths()`; `useExternal = externalLatexAllowed() && latexPdflatexActive()` (or
   `m_latex.isAvailable()` when settings are absent).
3. **No external renderer** (untrusted tab, `pdflatex` disabled/missing): sets
   `latexFallback = true`, clears the SVG path and error, increments the revision, optionally
   closes the editor, removes the previous owned SVG, notifies roles, and emits
   `latexUpdated(cellId, true)` so the card uses the built-in 2D renderer.
4. **Empty input**: `latexFallback = false`, clears the SVG/error, optionally closes the
   editor, removes the old temp SVG, and emits `latexUpdated(cellId, true)`.
5. Otherwise builds a per-notebook document
   (`LatexEngine::buildDocument(input, m_latexPreamble, m_theme.foreground)`) to
   `latex_<cellId>_<token>.svg`, records `PendingLatexRender{requestId, closeEditorOnSuccess}`,
   sets `latexBusy = true`, and calls `m_latex.renderAsync()`.

`handleLatexFinished()` ignores results whose request ID no longer matches the pending entry
for that cell. On failure it clears busy, stores `latexError`, and reopens the editor. On
success it clears the error, stores `latexSvgPath`, bumps the revision, optionally closes the
editor, and deletes the previous owned SVG.

Trust is runtime-only and per tab:

- New and created notebooks start trusted (`true`).
- `openNotebookFile()` calls `requireLatexTrust()`, so opened notebooks use the built-in
  renderer until `trustExternalLatex()` runs (**Notebook → Trust Notebook LaTeX…**).
- Changing the app's LaTeX renderer (`AppSettings::latexRendererChanged`) triggers
  `syncToolPaths()` + `renderAllLatexCells()`.
- `applyTheme()` re-renders LaTeX cells only when the foreground color changes, because the
  engine bakes that color into generated documents.

See [LATEX_ENGINE.md](LATEX_ENGINE.md) for process arguments, directory isolation, and the
concurrency cap.

### 3.7 Image operations

- All edits that change `ImageSpec` go through `EditImageStateCommand`;
  caption/width/alignment go through `EditImageMetadataCommand`. Preview paths and natural
  sizes are runtime-only.
- Loading (`loadImageSpecFromFile`) validates decodability: SVG through `QSvgRenderer`, other
  formats through `QImageReader`, before writing the spec.
- `refreshImageCell()` writes embedded bytes to
  `img_<cellId>_<revision>.<ext>` in the document temp dir and records the natural size; for
  linked files it resolves the stored path and records `Linked image file not found: …`,
  `Unsupported linked image format: …`, `Invalid SVG image file: …`, or
  `Could not read image file: …` in `imageError` without failing the notebook.
- `removeTempFileIfOwned()` deletes a file only when its directory equals the document temp
  root, so user files are never removed.
- Copy/export semantics live in `NotebookDocument` (§2.5) and are wrapped by
  `WorkspaceManager::copyCellImage()` / `exportCellImageUrl()`.

### 3.8 Undo, dirty state, and evaluation

- `QUndoStack::cleanChanged` drives `setDirty(!clean)`; `CellModel::cellsModified` also marks
  dirty for edits applied without a command.
- `CellModel::nonUndoableStateChanged` (output view mode, cell/plot collapse) calls
  `m_undoStack.resetClean()` and `setDirty(true)`. Undoing back to the last saved cell content
  therefore does **not** restore clean state after a view-mode change.
- Title, preamble, export options, plot/image edits, cell add/remove/move, extraction,
  unbinding, and `clearOutputs()` participate in undo.
- A completed cell evaluation calls `m_undoStack.resetClean()` and marks dirty; evaluation
  output is not undoable. Plot and LaTeX render completion only update runtime fields (SVG
  paths, revisions, errors) and notify; they do not dirty the document.
- Loading/creating a notebook explicitly calls `clearUndoStack()` + `setDirty(false)`, which
  is required because `setCells()` does not emit `cellsModified()`.
- `tst_undo.cpp::testCleanDirtySyncAndMacros` verifies: undo to clean clears dirty, redo marks
  dirty, `setDirty(false)` marks clean, and undoing past the saved point marks dirty again.

### 3.9 Export snapshots and `QtConcurrent`

`snapshotForExport(doc, format, currentPageOnly = false)` copies, on the GUI thread:

| Snapshot field | Source |
| --- | --- |
| `pages` | `doc.snapshotPages()` for all pages, or one `ExportPage` for the active page when `currentPageOnly` |
| `temporaryAssets` | `doc.temporaryAssets()` (shared temp dir) |
| `plots` | `doc.plotExportForCell(cell)` for every cell in flattened page order, skipped for `mac` |
| `options` | `doc.exportOptions()` |
| `title`, `latexPreamble` | document getters |
| `gnuplot` | `AppSettings::resolvedGnuplotPath()` |
| `pdflatex`, `dvisvgm` | PDF only, and only when `externalLatexAllowed()` and `latexPdflatexActive()` |

When `m_settings == nullptr`, the snapshot falls back to
`QStandardPaths::findExecutable("gnuplot")` **only for PDF**; for `md`/`tex`/`mac` the Gnuplot
path stays empty, so no plot PNGs are pre-rendered.

`exportNotebookAsync()`:

1. Validates document/path; appends the extension; reserves the destination (and the
   `<base>_assets` directory for `md`/`tex`) in `m_pendingExportPaths`. A second export to the
   same key is refused with `"An export to this path is already running."`.
2. Shows `Exporting <file>…` (type `0`).
3. Captures the snapshot by value and starts `QtConcurrent::run([snapshot, path, format] {
   return writeNotebookExport(snapshot, path, format); })`.
4. `QFutureWatcher<ExportResult>` (parented to the workspace) releases the reserved keys on the
   GUI thread, shows the result (`Exported <file>` type `1`; the “N unevaluated Math cells were
   skipped” warning type `2`; errors type `3`), and invokes the optional callback.

`exportNotebook()` runs the same `writeNotebookExport()` synchronously, releases the keys
immediately, and does not show a progress notification.

`exportPlotAsync()` captures a `PlotExport` value, renders through a fresh `GnuplotEngine` in
the worker, and shows `Exported plot to <file>` or the error. Only `svg` and `png` are
accepted. `copyCellPlot()` uses the same worker pattern plus a revision counter
(`m_plotCopyRevision`) so only the newest copy result reaches the clipboard.

`WorkspaceManager::~WorkspaceManager()` disconnects and waits for all child
`QFutureWatcherBase` instances, so destroying the workspace does not tear down a document while
its snapshot export is still reading the shared temp directory.

Report writers and asset-directory rules are documented in [EXPORT.md](EXPORT.md) §4 and §8.

### 3.10 Clipboard and notifications

| Operation | Clipboard content | Notification |
| --- | --- | --- |
| `copyToClipboard(text)` | plain text | `Copied to clipboard` (type `0`) |
| `copyCellOutput(row)` (`math2d`) | tightly cropped rendered 2D math image on white, produced by `MathFormulaRenderer::renderToImage()`; falls back to `output2D`, then `outputLinear` text | `Copied rendered 2D math image to clipboard` or `Copied result to clipboard` (type `0`) |
| `copyCellOutput(row)` (`unicode2d`) | `output2D`, else `outputLinear` | `Copied 2D text result to clipboard` |
| `copyCellOutput(row)` (`linear`) | `outputLinear` | `Copied linear result to clipboard` |
| `copyCellOutput(row)` (`latex`) | raw `outputLatex` | `Copied LaTeX to clipboard` |
| `copyCellOutput(row)` (`maxima`) | the cell input | `Copied Maxima code to clipboard` |
| `copyCellPlot(row, "svg")` | `image/svg+xml` MIME data plus the SVG text | `Copied plot SVG to clipboard` |
| `copyCellPlot(row, "png")` | `QImage` | `Copied plot PNG to clipboard` |
| `copyCellImage(row)` | image bytes; SVG also carries `image/svg+xml` | `Copied image to clipboard` |

`copyCellOutput()` returns `false` without a notification when there is no current document,
the row is not a Math cell, the selected text output is empty, or no rendered image could be
produced for `math2d`. A missing clipboard produces `Clipboard is unavailable.` (type `3`).

Notifications are a single string/type pair, not a queue: a new notification replaces the
previous one. They have no automatic timeout; `NotebookPage.qml` displays them until dismissed
or replaced.

### 3.11 Error paths

| Operation | Condition | Result |
| --- | --- | --- |
| `openNotebookFile` | empty path | `errorOut = "No file path given."`, returns `nullptr`, no notification. |
| `openNotebookFile` | serializer failure | error notification (type `3`), `errorOut`, `nullptr`; no document is created. |
| `saveNotebook` | null document / no target path | `errorOut` set, returns `false`. |
| `saveNotebook` | write/commit failure | error notification (type `3`), `errorOut`, `false`; path/title/image paths/dirty flag unchanged. |
| `saveDocument` / `saveDocumentAs` | null document or empty path | `false`, no notification. |
| `exportNotebook` | null document / empty path / path already exporting | `errorOut` set, returns `false`; no notification for the first two. |
| `exportNotebookAsync` | same conditions | error notification (type `3`) and `done(error)`. |
| `exportNotebook` / `Async` | writer failure | `ExportResult::error`; notification type `3`; returns `false`/callback error. |
| `exportPlotAsync` | not a plot, unsupported format, empty path, path busy | error notification (type `3`) and `done(error)`. |
| `copyCellPlot` | not a plot / unsupported format | error notification (type `3`), `false`. |
| `copyCellPlot` | render/read failure | error notification (type `3`); stale revisions silently dropped. |
| `exportCellImageUrl` | no document / empty path | `false`, no notification. |
| `exportCellImageUrl` | write failure | error notification (type `3`) using `NotebookDocument::lastError()`. |
| `copyCellImage` | no document / copy failure | `false`, no notification when there is no document; `Could not copy image to clipboard` (type `3`) on copy failure. |
| `evaluateCell` (Math) | Maxima error | `errorMessage` on the cell, `cellEvaluationFinished(..., false)`; the session stays usable. |
| `evaluateCell` (Math) | `?topic` input | diverted to `helpLookupRequested`; reported as a successful completion. |
| `renderPlotCell` | non-Plot/non-captured row | no-op. |
| `renderPlotCell` | Gnuplot failure | `plotError`/`capturedPlotError`, `plotBusy = false`, `plotUpdated()`. |
| `renderLatexCell` | non-LaTeX row | no-op. |
| `renderLatexCell` | external renderer unavailable or untrusted | native fallback, `latexFallback = true`, `latexUpdated(id, true)`. |
| `renderLatexCell` / job | compilation failure | `latexError`, original editor reopened, `latexUpdated(id, false)`. |
| `extractMaximaPlotToCell` | non-Math or no captured plot | returns an empty `QString`. |
| `unbindPlotCell` | non-Plot or already unbound | no-op. |
| `zoomPlotCell` / `panPlotCell` / `rotatePlot3D` | wrong cell type, `factor <= 0` (zoom) | no-op. |
| `setImageFromFile` / `loadImageSpecFromFile` | unreadable/empty/unsupported/invalid file | `false`; `setImageFromFile` stores the message in `lastError`. |
| `convertImageToLinked` | no remembered file and no target path | `false` with a `lastError` explaining the missing location. |
| `refreshImageCell` | missing/unreadable linked file | `imageError` set; notebook load still succeeds. |
| `evaluateExpression` | any Maxima error | delivered in `expressionEvaluated()`; no cell is touched. |

---

## 4. Lifecycle & Ownership Invariants

1. **One workspace per process.** `main.cpp` constructs `WorkspaceManager workspace(&settings)`
   on the stack and exposes it as the `Workspace` context property. Documents are QObject
   children of the workspace: a closed document survives until the event loop handles its
   `deleteLater()`, and any still-open documents are destroyed with the workspace.
2. **`m_documents` is the tab order.** There is no separate tab model. `documentsVariant()`
   preserves the same order, and `currentIndex` indexes it.
3. **`currentIndex` indexes `m_documents` or is `-1`.** The workspace itself sets `-1` only
   transiently while replacing the last closed notebook, then immediately calls
   `newNotebook()`. `setCurrentIndex(-1)` is accepted from callers but leaves documents open
   with no current tab, so UI code does not use it.
4. **The inspector target is an ID, not a row.** It is scoped to the current document, is
   cleared on tab switches and when the current tab closes, and is re-resolved through
   `inspectorCellRow()` on every query. Structural model changes to the current document
   re-emit `inspectorCellChanged()` so QML bindings refresh.
5. **Reference requests are retained until consumed.** `openReference()` increments a
   monotonic revision; `consumeReferenceRequest()` returns `true` exactly once per revision,
   even if the Reference dock was hidden when the request was made.
6. **One owner per notebook resource.** Each `NotebookDocument` owns its `CellModel`,
   `QUndoStack`, `MaximaSession`, `GnuplotEngine`, `LatexEngine`, and shared temp directory.
   No engine, model, or undo stack is shared across tabs.
7. **`AppSettings` is borrowed.** The workspace and documents only read it (and connect to its
   signals); they never delete it. Null settings are supported and select documented defaults
   (`math2d`, `breeze`, `gnuplot`, `760×440`, precision `16`, formatting on).
8. **Undo commands never outlive their document.** `QUndoStack` is a member of
   `NotebookDocument`; commands store a non-owning document pointer, most resolve cells by
   stable ID, and `MoveCellCommand` stores rows and is only meaningful while it is the current
   stack entry.
9. **Asynchronous results are ID-addressed.** Maxima results carry a cell ID/request ID,
   Gnuplot requests use `plot:<cellId>` / `cap:<cellId>`, and LaTeX requests carry
   `<cellId>#<token>`. Handlers re-resolve rows; missing cells or superseded tokens are
   dropped. Cell removal cancels queued jobs.
10. **Runtime state is disposable.** Busy flags, revisions, SVG paths, preview paths, errors,
    and generated scripts are never persisted; loading rebuilds them through
    `refreshAllImageCells()` and `renderAllLatexCells()`.
11. **Snapshots outlive tabs.** Export snapshots hold cell/option copies plus the shared
    `QTemporaryDir`, so closing a tab mid-export does not invalidate the worker's inputs; the
    plot-copy path captures a `PlotExport` value. The workspace destructor waits for
    outstanding watchers.
12. **Trust and Notebook ID are runtime-only.** Neither is written to `.smax`. Reopening a file
    produces a new ID and an untrusted document.
13. **Notifications and clipboard are GUI-thread operations.** Workers only produce values;
    `QFutureWatcher::finished` handlers update the UI on the GUI thread.
14. **Dirty prompting is a UI concern.** `WorkspaceManager::closeDocument()` and
    `closeNotebook()` never block; only `Main.qml` inspects `dirtyDocuments()` and asks the
    user.
15. **The Welcome Notebook is ordinary.** It differs only in its seeded title/cells and its
    initial inspector target; it has the same ownership, undo, trust, and persistence rules as
    any other document.

---

## 5. Verified Usage Example

### 5.1 C++ — tabs, current document, and inspector lifetime

> **Adapted from an existing test, not a verbatim test.** The sequence is
> `tst_notebookio.cpp::testClosingOtherTabsKeepsActiveNotebookAndInspector`, reduced to a
> standalone function. It needs a KConfig environment, so call
> `QStandardPaths::setTestModeEnabled(true)` first in a test or throwaway binary.

```cpp
#include "app/AppSettings.h"
#include "app/NotebookDocument.h"
#include "app/WorkspaceManager.h"

#include <QStandardPaths>

// Returns true when closing non-current tabs preserves the active notebook and
// inspector target, and closing the last inspected tab clears it.
bool workspaceTabExample()
{
    QStandardPaths::setTestModeEnabled(true);
    AppSettings settings;
    WorkspaceManager workspace(&settings);

    // createNotebook() appends, selects the new tab, and seeds one Math cell.
    NotebookDocument *left = workspace.createNotebook();
    NotebookDocument *active = workspace.createNotebook();
    NotebookDocument *right = workspace.createNotebook();

    workspace.setCurrentIndex(workspace.indexOfDocument(active));

    // The inspector target is a stable cell ID, not a row.
    const QString cellId = active->cellModel()->cellAt(0)->id;
    workspace.setInspectorCellId(cellId);

    // Closing a tab before the current one keeps the current document and target.
    workspace.closeDocument(left);
    if (workspace.currentIndex() != 0
        || workspace.currentDocument() != active
        || workspace.inspectorCellId() != cellId
        || workspace.inspectorCellRow() != 0) {
        return false;
    }

    // Closing a tab after the current one changes nothing about the target.
    workspace.closeDocument(right);
    if (workspace.currentDocument() != active || workspace.inspectorCellId() != cellId) {
        return false;
    }

    // Closing the inspected tab clears the target and selects a remaining tab.
    NotebookDocument *next = workspace.createNotebook();
    workspace.setCurrentIndex(workspace.indexOfDocument(active));
    workspace.setInspectorCellId(cellId);
    workspace.closeDocument(active);

    return workspace.currentDocument() == next
        && workspace.inspectorCellId().isEmpty();
}
```

Why each call is valid:

- `createNotebook()` returns `NotebookDocument *`, selects the tab, and leaves one Math cell
  with a generated UUID, so `cellAt(0)` is non-null — see `WorkspaceManager::createNotebook()`.
- `indexOfDocument()` is the non-invokable index lookup; `setCurrentIndex()` is the same
  property setter QML uses.
- `inspectorCellId()` and `inspectorCellRow()` are the QML-visible properties; the row is
  resolved from the ID against the current document.
- `closeDocument()` is the invokable used by the tab close button; it does not prompt, which is
  exactly what allows this headless sequence.

For Save/Open semantics see the round-trip example in [PERSISTENCE.md](PERSISTENCE.md) §9;
for export semantics see [EXPORT.md](EXPORT.md) §8.

### 5.2 QML — tab strip and theme push

Excerpted in shape from [`../../src/qml/Main.qml`](../../src/qml/Main.qml) (`syncThemeToBackend`
and the tab `Repeater`). The model is `Workspace.documents`.

```qml
function syncThemeToBackend() {
    Workspace.updateBreezeTheme(
        Kirigami.Theme.backgroundColor,
        Kirigami.Theme.textColor,
        Kirigami.Theme.disabledTextColor,
        Kirigami.Theme.highlightColor
    )
}

Controls.TabBar {
    currentIndex: Workspace.currentIndex

    Repeater {
        model: Workspace.documents
        delegate: Controls.TabButton {
            required property var modelData
            required property int index

            text: (modelData.dirty ? "• " : "") + modelData.title
            onClicked: Workspace.currentIndex = index
        }
    }
}
```

`modelData` is the `NotebookDocument *`, so `dirty`, `title`, `cells`, `evaluateAll()`, and the
other properties from §2.4 are available on it directly.

---

## 6. Related Documents

- [ARCHITECTURE.md](ARCHITECTURE.md) — subsystem overview, §4.3 workspace/document summary,
  §6 MCP server.
- [DATA_MODEL.md](DATA_MODEL.md) — `NotebookCell`, `CellModel` roles, undo commands.
- [PERSISTENCE.md](PERSISTENCE.md) — `.smax` schema, save/open details, temp assets.
- [EXPORT.md](EXPORT.md) — report writers, asset directories, snapshot concurrency.
- [MAXIMA_ENGINE.md](MAXIMA_ENGINE.md) — evaluation protocol, FIFO queue, timeout/interrupt.
- [GNUPLOT_ENGINE.md](GNUPLOT_ENGINE.md) — script generation, restyling, async/sync rendering.
- [LATEX_ENGINE.md](LATEX_ENGINE.md) — document assembly, process isolation, concurrency.
- [BUILDING.md](BUILDING.md) — build/test targets and commands.
- [Glossary](../GLOSSARY.md) — canonical terms for workspace, notebook, inspector target,
  captured/bound plot, trust state, and export.
