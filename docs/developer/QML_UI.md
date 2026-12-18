# SMaxPlus QML / Kirigami UI Layer

**Scope:** every QML component in [`src/qml/`](../../src/qml/) and the shared
[`EditorFocus.js`](../../src/qml/EditorFocus.js) helper.
**Audience:** contributors changing the window chrome, cell cards, dock views, dialogs, keyboard
handling, or the QML ↔ C++ boundary.

Terminology is fixed by [../GLOSSARY.md](../GLOSSARY.md). Do not coin new words here: *cell*,
*cell card*, *captured plot*, *bound Plot cell*, *inspector target*, *dock panel*, *tool view*,
*active view*, *hidden view*, and *plot collapse* all have exact meanings there. The document
model, roles, and undo rules live in [DATA_MODEL.md](DATA_MODEL.md); tab/lifecycle and clipboard
plumbing in [WORKSPACE.md](WORKSPACE.md); persisted preferences and dock-layout invariants in
[SETTINGS.md](SETTINGS.md); the MCP status surface in [MCP.md](MCP.md). This document describes
only what the QML layer does with them.

---

## 1. Purpose & Responsibility

The QML layer is the entire visible application: window chrome, notebook tabs, the split
workspace, the six cell-card types, the two symmetric dock panels with their six tool views,
the dialogs, and the built-in guides. It is deliberately **thin**:

- It **owns presentation and interaction state** that is not worth persisting: which card is
  active, which editor most recently had focus, completion popup contents, drag state, dialog
  bookkeeping, and the pending file-export choices.
- It **never owns notebook data**. Cells, plots, images, outputs, undo state, and dirty flags
  live in `CellModel` / `NotebookDocument`; open tabs, the inspector target, notifications, and
  reference requests live in `WorkspaceManager`; preferences and dock layout live in
  `AppSettings`.
- It **calls into C++** through root context properties and `Q_INVOKABLE` methods (§3), and
  **reads model state** through `Q_PROPERTY` bindings and `QAbstractListModel` roles (§3.3).
- It uses **KDE Kirigami + Qt Quick Controls (`org.kde.desktop` Breeze or Fusion)** and
  `org.kde.syntaxhighlighting`. It has no direct dependency on `src/engine/` or `src/math/`
  headers; those are reached through the C++ objects exposed to QML.

The files are registered as a single QML module, `dk.insanitysmp.smaxplus`, in
[`CMakeLists.txt`](../../CMakeLists.txt) (`SMAX_QML_FILES`, around line 134). Every file is added
to `qt_add_qml_module(... QML_FILES ...)` and re-aliased to the module root with
`QT_RESOURCE_ALIAS`, so `import dk.insanitysmp.smaxplus 1.0` exposes component names directly
(e.g. `NotebookPage`, `PlotToolbar`). `EditorFocus.js` is listed in `SMAX_QML_FILES` too and is
imported with `import "EditorFocus.js" as EditorFocus`.

---

## 2. Entry Point, Context, and Component Hierarchy

### 2.1 Startup wiring

[`src/main.cpp`](../../src/main.cpp) builds the C++ objects, registers the QML types, installs the
root context properties, and loads `Main` from the module:

| Step | Code | Effect for QML |
| --- | --- | --- |
| Type registration | `qmlRegisterType<MathFormulaItem>("dk.insanitysmp.smaxplus", 1, 0, "MathFormulaItem")` | `MathFormulaItem` is constructible in QML (native 2D math output and LaTeX fallback). |
| Uncreatable model | `qmlRegisterUncreatableType<CellModel>(..., "CellModel", "Owned by NotebookDocument")` | Exposes the `CellModel::Roles` enum values (`CellModel.TypeRole`, …) to QML without allowing construction. |
| Uncreatable document | `qmlRegisterUncreatableType<NotebookDocument>(..., "NotebookDocument", "Owned by WorkspaceManager")` | Allows `property NotebookDocument document` and `required property NotebookDocument document` declarations. |
| Context | `engine.rootContext()->setContextProperty("AppSettings", &settings)` | Global `AppSettings` in every component. |
| Context | `...("Workspace", &workspace)` | Global `Workspace` (`WorkspaceManager`). |
| Context | `...("MaximaRef", &maximaRef)` | Global `MaximaRef` (`MaximaReference`). |
| Context | `...("McpServer", &mcpServer)` | Global `McpServer` (`McpServer`). |
| Context | `...("AboutData", QVariant::fromValue(aboutData))` | `KAboutData` value consumed by `Kirigami.AboutPage`. |
| i18n | `KLocalization::setupLocalizedContext(&engine)` | Makes `i18n`, `i18nc`, `i18np` available. |
| Load | `engine.loadFromModule("dk.insanitysmp.smaxplus", "Main")` | Instantiates [`Main.qml`](../../src/qml/Main.qml). |

`--mcp` never reaches QML: it is detected before `QApplication` and runs the stdio bridge
(see [MCP.md](MCP.md) and [ARCHITECTURE.md](ARCHITECTURE.md) §6). Positional `.smax` arguments
are opened through `Workspace.openNotebookUrl()` before the engine loads; otherwise
`Workspace.createWelcomeNotebook()` runs.

### 2.2 Root context properties used by QML

| Context property | C++ type | What QML reads / calls | QML-only caveat |
| --- | --- | --- | --- |
| `ToolInstaller` | `ToolInstaller` | `supported`, `busy`, `error`, `progress`, `activity`, `awaitingConfirmation`, `managedDirectory`, `installMissing()`, `confirmDownloads()`, `cancel()` | Shared by the notebook and Settings; downloads run off the GUI thread and can be cancelled. |
| `AppSettings` | `AppSettings` | Preferences (`defaultPlotStyle`, `plotWidth`, `plotHeight`, `editorFontSize`, `plotConfigAutoUpdate`, `maximaAvailable`, `gnuplotAvailable`, panel lists/visibility/widths, view IDs, MCP toggles) and layout `Q_INVOKABLE`s | Writing a property persists immediately (`save()` in the setter, see [SETTINGS.md](SETTINGS.md)). |
| `Workspace` | `WorkspaceManager` | `currentDocument`, `documents`, `currentIndex`, `inspectorCellId`, `inspectorCellRow`, `notificationText/Type`, `referenceQuery/Exact`, save/open/export/clipboard/theme methods, `openCellInInspector`, `openReference`, `consumeReferenceRequest` | Also a `Q_SIGNALS` source: `inspectorRequested`, `referenceRequested`. |
| `MaximaRef` | `MaximaReference` | `categories`, `indexedSymbolCount`, `manualLoading`, `currentManual*`, `ghostCompletion`, `completions`, `calltipContext`, `symbolForHelpLookup`, `searchReference`, `lookupEntry`, `fetchManualEntry`, `refreshSymbolIndex` | `indexedSymbolsChanged` triggers completion/reference refresh. |
| `McpServer` | `McpServer` | `listening`, `clientConnected`, `statusText`, `clientConfigSnippet` | Status dot in the tab strip and Settings status/config section. |
| `AboutData` | `KAboutData` (QVariant) | `Kirigami.AboutPage { aboutData: AboutData }` | Only used by `Main.qml`'s About layer. |

### 2.3 Component hierarchy

```text
Kirigami.ApplicationWindow                Main.qml (id: root)
├── header: ColumnLayout
│   ├── Controls.ToolBar                 → Controls.MenuBar (File/Edit/Notebook/Cell/Maxima/View/Help)
│   ├── Kirigami.Separator
│   └── Controls.ToolBar                 → Controls.TabBar (Repeater over Workspace.documents)
│       └── plus new-notebook / notebook-settings buttons and status indicators
├── pageStack.initialPage: Kirigami.Page (workspaceHost)
│   └── Controls.SplitView (mainSplitView)
│       ├── DockPanel (leftDockPanel)
│       │   └── Loader → PaletteView | OutlineView | InspectorView | SymbolsView | ReferenceView
│       ├── NotebookPage (notebookPage)
│       │   └── ListView (cellListView)
│       │       ├── delegate: Item (required role properties)
│       │       │   └── Loader → MathCellCard | PlotCellCard | MarkdownCellCard | LatexCellCard | ImageCellCard
│       │       └── footer: Item → Flow of "Add … Cell" buttons
│       └── DockPanel (rightDockPanel)
│           └── Loader → same six tool views
├── Controls.Dialog (trustLatexDialog)
├── RecoveryDialog (recoveryDialog)
├── SettingsDialog (settingsDialog)
├── NotebookConfigDialog (notebookConfigDialog)
├── Kirigami.PromptDialog (unsavedChangesDialog)
├── FileDialog × 4 (open, save, export, exportPlot)
└── pageStack.layers
    ├── GuidePage (guidePageComponent)
    └── Kirigami.AboutPage (aboutPageComponent)
```

Cell-card internal shape (all five): `Kirigami.AbstractCard` → `contentItem: ColumnLayout` with a
**header `RowLayout`** (collapse chevron, type label / execution count, `CellTitleEditor`,
per-type actions, `CellDragHandle`, move up/down, insert, delete) and a **body** that hides
when `cellCollapsed`. `PlotCellCard` and `MathCellCard` add a *second*, independent
plot-image collapse driven by `plotCollapsed`.

### 2.4 Component inventory

| Component | Base type | Primary responsibility | Instanced by |
| --- | --- | --- | --- |
| [`Main.qml`](../../src/qml/Main.qml) | `Kirigami.ApplicationWindow` | Menu bar, notebook tab strip, split view, dock panels, file dialogs, unsaved-changes flow, trust dialog, layers | `engine.loadFromModule("…","Main")` |
| [`NotebookPage.qml`](../../src/qml/NotebookPage.qml) | `Kirigami.ScrollablePage` | Scrollable cell list, action toolbar, banners, insertion/focus helpers, image file dialogs | `Main.qml` |
| [`MathCellCard.qml`](../../src/qml/MathCellCard.qml) | `Kirigami.AbstractCard` | Math editor, completion/calltips, five output views, copy, captured Maxima plot + extract | `NotebookPage.qml` `mathCellComponent` |
| [`LuaCellCard.qml`](../../src/qml/LuaCellCard.qml) | `Kirigami.AbstractCard` | Lua editor, execution badge, plain-text output + copy, error banner, owned-symbol inspector link | `NotebookPage.qml` `luaCellComponent` |
| [`PlotCellCard.qml`](../../src/qml/PlotCellCard.qml) | `Kirigami.AbstractCard` | Structured Gnuplot controls, zoom/pan/rotate, export, bound-Maxima banner, placeholder chips | `NotebookPage.qml` `plotCellComponent` |
| [`PlotToolbar.qml`](../../src/qml/PlotToolbar.qml) | `Item` | Responsive two-group toolbar with a shared control height | `MathCellCard`, `PlotCellCard`, tests |
| [`MarkdownCellCard.qml`](../../src/qml/MarkdownCellCard.qml) | `Kirigami.AbstractCard` | Rendered Markdown ⇄ highlighted editor | `NotebookPage.qml` `markdownCellComponent` |
| [`LatexCellCard.qml`](../../src/qml/LatexCellCard.qml) | `Kirigami.AbstractCard` | LaTeX editor, SVG preview, native-renderer fallback note | `NotebookPage.qml` `latexCellComponent` |
| [`ImageCellCard.qml`](../../src/qml/ImageCellCard.qml) | `Kirigami.AbstractCard` | Drop / paste / choose image, aligned preview, caption | `NotebookPage.qml` `imageCellComponent` |
| [`CellDragHandle.qml`](../../src/qml/CellDragHandle.qml) | `Item` | Drag grip for cell reordering with drop-line indicator and edge auto-scroll | Every cell-card header |
| [`CellTitleEditor.qml`](../../src/qml/CellTitleEditor.qml) | `RowLayout` | Inline cell-title display, add/edit button, and TextField editor with Enter commit / Escape cancel | Every cell-card header |
| [`CellPageMoveButton.qml`](../../src/qml/CellPageMoveButton.qml) | `Controls.ToolButton` | Compact **Move cell to another page** menu; visible when `document.pageCount > 1` | Every cell-card header |
| [`DockPanel.qml`](../../src/qml/DockPanel.qml) | `Rectangle` | Left/right panel chrome, scrollable tab strip, tab drag/drop, view loader | `Main.qml` ×2 |
| [`PaletteView.qml`](../../src/qml/PaletteView.qml) | `Controls.ScrollView` | Quick-insert Greek/constants, calculus, algebra/matrix snippets | `DockPanel.qml` `paletteComp` |
| [`OutlineView.qml`](../../src/qml/OutlineView.qml) | `ColumnLayout` | Collapsible page headers with nested cell navigation and a **New Page** button | `DockPanel.qml` `outlineComp` |
| [`PagesView.qml`](../../src/qml/PagesView.qml) | `ColumnLayout` | Page list with active-page highlighting, inline rename, drag reorder, duplicate/delete actions, and **New Page** | `DockPanel.qml` `pagesComp` |
| [`InspectorView.qml`](../../src/qml/InspectorView.qml) | `Controls.ScrollView` | Context-sensitive plot/inline-plot/image inspector plus owned shared symbols for Lua/Math cells | `DockPanel.qml` `inspectorComp` |
| [`SymbolsView.qml`](../../src/qml/SymbolsView.qml) | `Controls.ScrollView` | Live Maxima variables/functions plus the notebook-wide **Shared Symbols** list | `DockPanel.qml` `symbolsComp` |
| [`ReferenceView.qml`](../../src/qml/ReferenceView.qml) | `Item` | Searchable Maxima reference + live manual blocks | `DockPanel.qml` `referenceComp` |
| [`GuidePage.qml`](../../src/qml/GuidePage.qml) | `Kirigami.ScrollablePage` | Four-tab built-in guides; the first three carry runnable examples | `Main.qml` `guidePageComponent` |
| [`RecoveryDialog.qml`](../../src/qml/RecoveryDialog.qml) | `Kirigami.Dialog` | Offers unsaved copies at startup and confirms individual deletions | `Main.qml` |
| [`SettingsDialog.qml`](../../src/qml/SettingsDialog.qml) | `Kirigami.Dialog` | Global settings, applied immediately | `Main.qml` |
| [`ToolInstallMessage.qml`](../../src/qml/ToolInstallMessage.qml) | `Kirigami.InlineMessage` | Install missing tools and show progress or errors | `NotebookPage.qml`, `SettingsDialog.qml` |
| [`NotebookConfigDialog.qml`](../../src/qml/NotebookConfigDialog.qml) | `Kirigami.Dialog` | Per-notebook title, LaTeX preamble, export options | `Main.qml` |
| [`EditorFocus.js`](../../src/qml/EditorFocus.js) | JS library (`.pragma library`) | Shared Tab / Shift+Tab / Ctrl+Tab focus-move policy | Math, Plot, Markdown, LaTeX cards and `NotebookConfigDialog` |

---

## 3. QML ↔ C++ Boundary

### 3.1 How QML calls into C++

All calls are ordinary `Q_INVOKABLE` invocations on the context properties or on the `document`
property passed down from `NotebookPage`. The tables below are the calls the QML layer actually
makes; full signatures and behavior are in [WORKSPACE.md](WORKSPACE.md), [DATA_MODEL.md](DATA_MODEL.md),
and [SETTINGS.md](SETTINGS.md).

**`Workspace` (`WorkspaceManager`)**

| Call | Signature | Used from |
| --- | --- | --- |
| New tab | `newNotebook()` | File menu, `+` tab button |
| Open | `openNotebookUrl(const QUrl &fileUrl)` | `openDialog.onAccepted` |
| Close tab | `closeDocument(NotebookDocument *doc)` | close button, unsaved-changes flow |
| Activate | `activateDocument(NotebookDocument *doc)` | close/quit prompts |
| Lookups | `documentAt(int)`, `containsDocument(NotebookDocument *)`, `dirtyDocuments()` | `Main.qml` close/quit flow |
| Save | `saveDocument(NotebookDocument *)`, `saveDocumentAs(NotebookDocument *, const QUrl &)` | `root.triggerSave()`, save dialog |
| Export notebook | `exportCurrentNotebook(const QUrl &, const QString &format)` | `exportDialog.onAccepted` (`"pdf"`, `"tex"`, `"md"`, `"mac"`) |
| Export plot | `exportCellPlotUrl(int row, const QUrl &, const QString &format)` | `exportPlotDialog.onAccepted` (`"svg"`, `"png"`) |
| Copy output | `copyCellOutput(int row)` | Math card **Copy** |
| Copy plot | `copyCellPlot(int row, const QString &format)` | Inspector **Copy SVG / Copy PNG** |
| Image clipboard | `copyCellImage(int row)`, `exportCellImageUrl(int, const QUrl &)` | Image card and Inspector |
| Theme push | `updateBreezeTheme(const QColor &background, const QColor &foreground, const QColor &gridColor, const QColor &accentColor)` | `Main.syncThemeToBackend()` |
| Inspector | `setInspectorCellId(const QString &cellId)` (property write), `openCellInInspector(const QString &cellId)` | Plot/Image cards, example runner |
| Reference | `openReference(const QString &query = QString(), bool exact = true)`, `consumeReferenceRequest()` | F1, Help menu, `ReferenceView` |
| Notifications | `notificationText`, `notificationType` (read), `clearNotification()` | `NotebookPage` banner |
| Clipboard | `copyToClipboard(const QString &text)` | Settings **Copy Client Config** |

**`NotebookDocument` (the page's `document`)**

| Call | Signature | Used from |
| --- | --- | --- |
| Add cells | `addMathCell(int insertRow = -1)`, `addPlotCell(int)`, `addMarkdownCell(int)`, `addLatexCell(int)`, `addLuaCell(int)`, `addImageCell(int)` → `QString` cell ID | `NotebookPage.insertCellOfType`, Math card insert, Inspector placeholder |
| Remove / move | `removeCell(int row)`, `moveCellUp(int)`, `moveCellDown(int)`, `moveCellTo(int fromRow, int toRow)` | Cell headers, `CellDragHandle` |
| Evaluate | `evaluateCell(int row)`, `evaluateAll()`, `interruptEvaluation()`, `interruptMaxima()`, `restartMaxima()`, `restartLua()` | Cards, page actions, menus |
| Symbols | `sharedSymbols`, `symbolsForCell(const QString &)`, `plotPlaceholderInfoForCell(const QString &)`, `luaRunning`, `luaBusy`, `anyBusy` | Symbols/Inspector views, Plot placeholder chips, Interrupt action |
| Render plot | `renderPlotCell(int)`, `renderPlotCellById(const QString &)`, `zoomPlotCell(int, double)`, `panPlotCell(int, double, double)`, `rotatePlot3D(int, double, double)`, `resetPlotView(int)` | Plot card, Inspector |
| Extract / unbind | `extractMaximaPlotToCell(int mathRow)` → bound Plot cell ID or empty, `unbindPlotCell(int row)` | Math card, Inspector |
| LaTeX | `renderLatexCell(int row, bool closeEditorOnSuccess = true)`, `renderAllLatexCells()`, `latexFallbackText(const QString &source)` | LaTeX card, Notebook menu |
| Image | `setImageFromUrl(int, const QUrl &, bool embed = true)`, `pasteImageFromClipboard(int)`, `convertImageToLinkedUrl(int, const QUrl &)`, `convertImageToEmbedded(int)`, `refreshImageCell(int)`, `setImageCaption(int, const QString &)`, `setImageWidthPercent(int, int)`, `setImageAlignment(int, const QString &)` | Image card, Inspector |
| Trust | `trustExternalLatex()` | trust dialog |
| Undo | `undo()`, `redo()`, `beginUndoMacro(const QString &)`, `endUndoMacro()`, `canUndo`, `canRedo`, `undoText`, `redoText` | Menus, editors, Inspector size change, example insertion |
| Config | `title`, `latexPreamble`, `exportMath2dAsLatex`, `exportPdfCellFrames`, `exportTexNumberedHeadings` (read/write properties) | `NotebookConfigDialog` |
| Misc | `clearOutputs()`, `clearLastError()`, `suggestedSaveUrl(const QUrl &)`, `dirty`, `filePath`, `sessionStatus`, `maximaRunning`, `maximaBusy`, `luaRunning`, `luaBusy`, `anyBusy`, `variables`, `functions`, `sessionSymbols`, `sharedSymbols` | Menus, banners, Symbols view |

**`CellModel` (`document.cells`)**

| Call | Signature | Used from |
| --- | --- | --- |
| Input | `updateInput(int row, const QString &text)` | All text editors |
| Roles by row | `getCellMap(int row)` → `QVariantMap` | `NotebookPage.insertIntoActiveCell`, Inspector `targetCell` |
| Row lookup | `rowOfId(const QString &id)` → `int` (`-1` if absent) | `NotebookPage`, cards, Inspector |
| Inspector fallback | `findInspectableRow(int preferredRow)` → `int` | `InspectorView.targetRow` |
| Collapse | `setCollapsed(int row, bool)` | All cards |
| Editing | `setEditing(int row, bool)` | Markdown card |
| Output view | `updateOutputViewMode(int row, const QString &mode)` | Math card |
| Plot fields | `updatePlotField(int row, const QString &field, const QVariant &value)` | Plot card, Inspector, plot collapse |
| Count | `count` (property) | Card enable states, footer |

Accepted `updatePlotField` names (see `CellModel::applyPlotFieldToCell`): `mode`, `expressions`,
`title`, `xLabel`, `yLabel`, `zLabel`, `xMin`, `xMax`, `yMin`, `yMax`, `tMin`, `tMax`, `autoX`,
`autoY`, `showGrid`, `showLegend`, `samples`, `viewRotX`, `viewRotZ`, `width`, `height`, `style`,
`exportStyle`, `rawScript`, `boundAutoUpdate`, `collapsed`. `"collapsed"` is saved as
`plotCollapsed`; every other field goes through the document's undo-aware handler. Values are
clamped in C++ (`samples` 30–20000, `viewRotX` 0–180, `width` 200–3000 or 0, `height` 160–2400 or
0).

**`AppSettings`** — the QML layer uses the layout API (`toggleView`, `showAndFocusView`,
`moveViewToPanel`, `resetPanelLayout`), `refreshToolStatus()`, `resetToDefaults()`, and plain
read/write properties. Property names, defaults, and signal semantics are documented in
[SETTINGS.md](SETTINGS.md) §4 and §5; do not restate them in new QML code.

**`MaximaRef` (`MaximaReference`)**

```qml
QVariantMap  ghostCompletion(QString text, int cursorPos,
                             QVariantList userVariables, QVariantList userFunctions,
                             QStringList sessionSymbols,
                             int minPrefixLength = 2,
                             QString insertMode = "parens")
QVariantList completions(QString text, int cursorPos,
                         QVariantList userVariables, QVariantList userFunctions,
                         QStringList sessionSymbols,
                         QString insertMode = "parens", int maxResults = 30)
QVariantMap  calltipContext(QString text, int cursorPos, QVariantList userFunctions)
QString      symbolForHelpLookup(QString text, int cursorPos)
QVariantList searchReference(QString query, QString category,
                             QVariantList userVariables, QVariantList userFunctions,
                             QStringList sessionSymbols, int maxResults = 100)
QVariantMap  lookupEntry(QString name, QVariantList userVariables, QVariantList userFunctions)
void         fetchManualEntry(QString topic)
void         refreshSymbolIndex()
```

The `MathCellCard` always passes the document's live `variables`, `functions`, and
`sessionSymbols`; `ReferenceView` does the same.

### 3.2 How C++ exposes properties and signals

- **Document properties** are `Q_PROPERTY` declarations on `NotebookDocument` (`title`, `dirty`,
  `cells`, `maximaRunning`, `maximaBusy`, `sessionStatus`, `variables`, `functions`,
  `sessionSymbols`, `lastError`, `canUndo`, `canRedo`, `undoText`, `redoText`, `filePath`,
  `latexPreamble`, export flags, `externalLatexAllowed`). QML binds to them directly, e.g.
  `document.maximaBusy`, `document.cells`.
- **Workspace properties** are `Q_PROPERTY` on `WorkspaceManager` (`documents`, `currentIndex`,
  `currentDocument`, `inspectorCellId`, `inspectorCellRow`, `notificationText`,
  `notificationType`, `referenceQuery`, `referenceExact`, `referenceRequestRevision`).
- **Signals** used by QML include `WorkspaceManager::inspectorRequested`,
  `referenceRequested(QString,bool)`, `notificationChanged`, `currentIndexChanged`,
  `inspectorCellChanged`; `NotebookDocument::plotUpdated`, `latexUpdated`,
  `undoRedoPerformed`, `dirtyChanged`, `lastErrorChanged`, `symbolsChanged`,
  `sessionStateChanged`; `AppSettings::panelViewsChanged`, `panelVisibilityChanged`,
  `panelWidthChanged`, `activeViewChanged`, `editorAssistanceChanged`, `colorSchemeChanged`,
  `toolStatusChanged`; `MaximaReference::indexedSymbolsChanged`, `manualStateChanged`.
  QML connects with `Connections { target: …; function onFooChanged() { … } }`.

### 3.3 How model roles reach QML

`CellModel` is a `QAbstractListModel`. The `ListView` in `NotebookPage.qml` declares each role it
needs as a `required property` on the delegate `Item`; Qt maps the role name to the property
(`cellId`, `cellType`, `cellInput`, `cellSummary`, `plotExportStyle`, `imageByteSize`, …). The
delegate then passes those values explicitly into the card (`MathCellCard { cellRow: cellWrapper.index; cellInput: cellWrapper.cellInput; … }`), so cards never reach into the model by row
for display. Role IDs and their types are tabulated in [DATA_MODEL.md](DATA_MODEL.md) §2.7 — that
table is authoritative and must be updated there, not here.

`CellModel`'s enum is exposed because the type is registered uncreatable. `InspectorView.qml`
uses the numeric role IDs to decide whether a `dataChanged` emission is relevant:

```qml
if (r === CellModel.TypeRole
        || r === CellModel.CapturedPlotScriptRole
        || (r >= CellModel.PlotModeRole && r <= CellModel.PlotRevisionRole)
        || (r >= CellModel.ImageEmbeddedRole && r <= CellModel.ImageHasContentRole)) { … }
```

Cell types are compared as integers (`cellType === 0` Math, `1` Plot, `3` LaTeX, `4` Image,
otherwise Markdown), matching `CellType` in [DATA_MODEL.md](DATA_MODEL.md) §2.1.

### 3.4 C++-provided visual primitives

`MathFormulaItem` (registered `qmlRegisterType`) exposes `latex`, `textColor`, `accentColor`,
`fontSize`, and `fallbackRecommended`. It is used in `MathCellCard` for the `math2d` view and in
`LatexCellCard` for the fallback preview. Text color, accent color, and font size are always fed
from `Kirigami.Theme` and `AppSettings.editorFontSize`; the item itself carries no hardcoded
theme colors.

---

## 4. `Main.qml`

`Main.qml` is the application window. Its header is deliberately **stacked inside
`ApplicationWindow.header`** rather than assigned to `menuBar`, so Kirigami reserves the exact
height and the menu bar cannot overlap the split view (see [ARCHITECTURE.md](ARCHITECTURE.md) §5).

### 4.1 Exported state, defaults, and functions

| Member | Type | Default | Purpose |
| --- | --- | --- | --- |
| `pendingExportFormat` | `string` | `"md"` | Format chosen by **File → Export** before the file dialog returns |
| `pendingPlotExportRow` | `int` | `-1` | Plot row waiting for an export path |
| `pendingPlotExportFormat` | `string` | `"svg"` | `"svg"` or `"png"` |
| `draggingViewId` | `string` | `""` | Dock tab currently being dragged |
| `draggingSourceSide` | `string` | `""` | `"left"` / `"right"` source panel |
| `allowWindowClose` | `bool` | `false` | Set after the unsaved-documents queue drains |
| `pendingCloseMode` | `string` | `""` | `""`, `"tab"`, or `"quit"` |
| `pendingCloseQueue` | `var` | `[]` | Dirty documents still to prompt on quit |
| `pendingPromptDoc` | `var` | `null` | Document shown in the unsaved-changes prompt |
| `saveDialogTargetDoc` | `var` | `null` | Document a save dialog is acting on |
| `leftPanelShown` | `readonly bool` | computed | `leftPanelVisible && visibleLeftPanelViews.length > 0` |
| `rightPanelShown` | `readonly bool` | computed | `rightPanelVisible && visibleRightPanelViews.length > 0` |
| `windowShortcutsEnabled` | `readonly bool` | computed | `pageStack.layers.depth === 1` and no dialog (settings, notebook config, open, save, export, export plot) is visible |
| `notebookShortcutsEnabled` | `readonly bool` | computed | `Workspace.currentDocument !== null && windowShortcutsEnabled` |

Window sizing: `width: gridUnit * 80`, `height: gridUnit * 48`, `minimumWidth: gridUnit * 36`,
`minimumHeight: gridUnit * 24`. Title is `"• " + title + " — SMaxPlus"` when dirty.

| Function | Signature | Behavior |
| --- | --- | --- |
| `isViewCurrentlyShown` | `(viewId)` → `bool` | Reads `visibleLeftPanelViews`, `visibleRightPanelViews`, `leftPanelVisible`, `rightPanelVisible` explicitly so the menu check state re-evaluates on layout changes |
| `syncThemeToBackend` | `()` | Pushes `Kirigami.Theme.backgroundColor`, `textColor`, `disabledTextColor`, `highlightColor` into `Workspace.updateBreezeTheme(...)` |
| `requestInsertSnippet` | `(snippet)` | Forwards to `notebookPage.insertIntoActiveCell(snippet)` |
| `requestScrollToCell` | `(row)` | Forwards to `notebookPage.scrollToCell(row)` |
| `openHelpPage` | `(component, properties)` | Pops extra layers, then `pageStack.layers.push(component, properties)` |
| `openGuide` | `(tabIndex)` | `openHelpPage(guidePageComponent, { initialTab: tabIndex })` |
| `runExampleInNotebook` | `(expr)` | One undo macro: `addMathCell()`, `cells.updateInput(...)`, `evaluateCell(row)`, scroll |
| `runPlotExampleInNotebook` | `(mode, title, expr)` | One undo macro: `addPlotCell()`, set `mode`/`title`/`expressions`, `setInspectorCellId(id)`, `renderPlotCell(row)`, scroll |
| `openSaveDialogFor` | `(doc)` | Seeds `saveDialog.selectedFile` from `doc.suggestedSaveUrl(saveDialog.currentFolder)` |
| `triggerSave` | `()` | Saves in place when `filePath` is non-empty, else opens the save dialog |
| `triggerExport`, `triggerExportPlot` | `(fmt)` / `(row, fmt)` | Configures name filters + suffix, opens the matching `FileDialog` |
| Unsaved-close helpers | `requestCloseNotebook`, `promptNextQuitDocument`, `handleUnsavedPromptSave/Discard/Cancel`, `resetPendingClose` | Drive the tab-vs-quit prompt queue |

`onClosing` refuses to close while any document is dirty; it fills `pendingCloseQueue` with
`Workspace.dirtyDocuments()` and prompts one document at a time before setting
`allowWindowClose = true` and calling `close()` again via `Qt.callLater`.

### 4.2 Menu bar (row 1)

The `Controls.MenuBar` is 28 px high or the style's implicit height, whichever is larger. Menu
mnemonics are chosen to be unique **within each English menu** (see §11).

| Menu | Actions (label → effect) | Shortcut |
| --- | --- | --- |
| **File** | New Notebook → `Workspace.newNotebook()` | `Ctrl+N` |
| | Recover Notebooks… | Available when recovery copies are pending |
| | Open Notebook… | `Ctrl+O` |
| | Save → `root.triggerSave()` | `Ctrl+S` |
| | Save As… | `Ctrl+Shift+S` |
| | Export ▸ PDF / LaTeX / Markdown / Maxima Script (all pages) | — |
| | Export ▸ Export Current Page ▸ PDF / LaTeX / Markdown / Maxima Script | — |
| | Close Notebook | `Ctrl+W` |
| | Quit | `Ctrl+Q` |
| **Edit** | Undo (label includes `undoText`) | `Ctrl+Z` |
| | Redo (label includes `redoText`) | `Ctrl+Shift+Z` |
| **Notebook** | Notebook Settings… | `Ctrl+Shift+,` |
| | Trust Notebook LaTeX… (enabled only while `!externalLatexAllowed`) | — |
| | Re-render LaTeX Cells → `renderAllLatexCells()` | — |
| | New Page → `addPage()` | `Ctrl+Shift+T` |
| | Duplicate Current Page / Delete Current Page | — |
| | Previous Page / Next Page | `Ctrl+Alt+PgUp` / `Ctrl+Alt+PgDown` |
| **Cell** | Evaluate All → `evaluateAll()` | `Ctrl+Shift+Return` |
| | Evaluate Page → `evaluatePage()` | `Ctrl+Alt+Return` |
| | Insert Math Cell / Gnuplot Cell / Markdown Note / LaTeX Cell / Lua Cell / Image Cell | `Ctrl+Shift+M` / `G` / `N` / `L` / `U` / `I` |
| | Clear Outputs → `clearOutputs()` | — |
| **Maxima** | Interrupt Evaluation (enabled while `anyBusy`) → `interruptEvaluation()` | `Esc` |
| | Restart Maxima Kernel → `restartMaxima()` | — |
| **View** | Show Left Panel / Show Right Panel (checkable) | — |
| | Math Palette / Document Outline / Notebook Pages / Inspector / Variables && Symbols / Maxima Reference (checkable via `isViewCurrentlyShown`) | — |
| | Move View to Panel ▸ each view → Left / Right (six submenus) | — |
| | Reset Panel Layout → `resetPanelLayout()` | — |
| **Help** | Maxima Reference Panel → `Workspace.openReference("", true)` | — |
| | SMaxPlus Guide / Maxima Guide / Gnuplot Guide → `openGuide(0|1|2)` | — |
| | Official Documentation ▸ Maxima docs / manual / Gnuplot docs (`Qt.openUrlExternally`) | — |
| | Configure SMaxPlus… → `settingsDialog.open()` | `Ctrl+,` |
| | About SMaxPlus → About layer | — |

The menu shortcuts are registered on `Controls.Action`s; their `enabled` state is gated by
`windowShortcutsEnabled` (all File/Help/View actions) or `notebookShortcutsEnabled` (document
actions). `Esc` is additionally handled inside editors, so the completion popup wins over the
Maxima interrupt when it is open.

### 4.3 Notebook tab strip (row 2)

- `Controls.TabBar.currentIndex` is bound to `Workspace.currentIndex`; the `Repeater` model is
  `Workspace.documents` (a `QVariantList` of `NotebookDocument*`).
- Each `Controls.TabButton` delegate shows `accessories-calculator`, a left-aligned eliding title
  (`"• "` prefix when dirty, no mnemonic underlines), and a 20 px
  `window-close-symbolic` close button. Width is clamped to
  `min(gridUnit * 18, max(contentRow + largeSpacing * 2, gridUnit * 8))`.
- `Accessible.name` is `"<title> (unsaved changes)"` when dirty, otherwise the title; the tooltip
  mirrors it. The close button's name is `"Close notebook <title>"`.
- Trailing buttons: `tab-new` (**New Notebook (Ctrl+N)**) and `configure`
  (**Notebook Settings (Ctrl+Shift+,)**, disabled without a document).
- Status indicators:
  - **MCP dot** (`visible: AppSettings.mcpEnabled`): a focusable `ToolButton`
    (`focusPolicy: Qt.StrongFocus`) with `Accessible.name` `"MCP: <statusText>"`; color is
    positive when `clientConnected`, highlight when `listening`, negative otherwise; clicking
    opens `SettingsDialog`.
  - **Maxima dot**: a non-focusable `Item` with a hover `ToolTip` and
    `Accessible.name: "Maxima: <sessionStatus>"`. Color: negative when Maxima is unavailable or
    the status is `Maxima crashed` / `Failed to start Maxima` / `Maxima not found`; neutral when
    `maximaBusy`; positive when running; disabled otherwise.

### 4.4 Split workspace, dock panels, and drop zones

`pageStack.initialPage` is a `Kirigami.Page` (`workspaceHost`) with zero padding and
`globalToolBarStyle: Kirigami.ApplicationHeaderStyle.None`, containing a horizontal
`Controls.SplitView`:

```text
[ DockPanel panelSide:"left"  |  NotebookPage  |  DockPanel panelSide:"right" ]
```

| Child | SplitView sizing | Wired to |
| --- | --- | --- |
| `leftDockPanel` | `preferredWidth: AppSettings.leftPanelWidth`, `minimumWidth: gridUnit * 12`, `maximumWidth: max(gridUnit * 18, workspaceHost.width * 0.45)` | `visibleLeftPanelViews`, `activeLeftView` |
| `notebookPage` | `fillWidth: true`, `minimumWidth: gridUnit * 20` | `Workspace.currentDocument` |
| `rightDockPanel` | `preferredWidth: AppSettings.rightPanelWidth`, `minimumWidth: gridUnit * 13`, `maximumWidth: max(gridUnit * 20, workspaceHost.width * 0.48)` | `visibleRightPanelViews`, `activeRightView` |

The split `handle` is a 5 px `Rectangle` that highlights on hover/press. Width persistence is
debounced to **release**: on `handlePressed` false, it writes `leftPanelWidth` only when the panel
is visible and at least **180 px**, and `rightPanelWidth` only when visible and at least **200 px**.

Dock-panel signals are all forwarded to `AppSettings` or to the page:

```qml
onViewActivated: (viewId) => AppSettings.activeLeftView = viewId
onMoveViewRequested: (viewId, targetSide, targetIndex) => AppSettings.moveViewToPanel(viewId, targetSide, targetIndex)
onHideViewRequested: (viewId) => AppSettings.toggleView(viewId)
onHidePanelRequested: AppSettings.leftPanelVisible = false
onTabDragStarted / onTabDragEnded  → root.draggingViewId / draggingSourceSide
onInsertSnippet / onTryExample / onSelectCell / onSelectPageCell / onRequestExportPlot → root helpers
```

Two edge `DropArea`s (`keys: ["smax-dock-tab"]`, 5 grid units wide, `z: 20`) appear at the left
and right window edges only while the corresponding panel is hidden **and** a tab is being
dragged from the other side. Dropping calls `AppSettings.moveViewToPanel(id, "left"|"right")`.
A full-size `dragOverlay` `Item` (`z: 50`) hosts the floating tab chip created by `DockPanel`.

### 4.5 Dialogs and layers

| Object | Type | Notes |
| --- | --- | --- |
| `trustLatexDialog` | `Controls.Dialog` | Modal; `Yes`/`Cancel`; calls `document.trustExternalLatex()`; text explains that external LaTeX can read local files and the choice lasts until the notebook is closed |
| `settingsDialog` | `SettingsDialog` | Global preferences |
| `notebookConfigDialog` | `NotebookConfigDialog` | `document: Workspace.currentDocument`; opened from the menu/tab strip and from a LaTeX card's **Preamble** button |
| `unsavedChangesDialog` | `Kirigami.PromptDialog` | `Warning`; `Save`/`Discard`/`Cancel`; `onAccepted` saves, `onDiscarded` closes and discards, `onRejected` cancels the whole close/quit |
| `openDialog` | `FileDialog` | `"SMaxPlus Notebooks (*.smax)"`, `"All files (*)"`; `openNotebookUrl(selectedFile)` |
| `saveDialog` | `FileDialog` | `defaultSuffix: "smax"`; `saveDocumentAs`; participates in the close/quit queue |
| `exportDialog` | `FileDialog` | Filters/suffix set by `triggerExport(fmt)` |
| `exportPlotDialog` | `FileDialog` | Filters/suffix set by `triggerExportPlot(row, fmt)` |
| `guidePageComponent` | `Component` | `GuidePage` with `onTryExample` / `onTryPlotExample` wired to `Main` |
| `aboutPageComponent` | `Component` | `Kirigami.AboutPage { aboutData: AboutData }` |

`openHelpPage()` pops any deeper layer first, so opening a guide from inside a guide does not
stack duplicates. `GuidePage` itself pops its layer with
`guidePage.applicationWindow().pageStack.layers.pop()` after launching an example.

Theme synchronization is set up with `Component.onCompleted` plus four `Connections`: three on
`Kirigami.Theme` colors and one on `AppSettings.colorSchemeChanged` (scheduled through
`Qt.callLater`). `Workspace.inspectorRequested` / `referenceRequested` call
`AppSettings.showAndFocusView("inspector"|"reference")`.

---

## 5. `NotebookPage.qml`

### 5.1 API

| Member | Signature / default | Purpose |
| --- | --- | --- |
| `document` | `NotebookDocument`, default `null` | Bound to `Workspace.currentDocument` |
| `activeCellId` | `string`, default `""` | Stable ID of the card that most recently activated |
| `activeEditorItem` | `Item`, default `null` | The focused editor item, used to insert dock snippets |
| `pendingFocusCellId` | `string`, default `""` | Cell that should take focus once its delegate loads |
| `pendingImageRow` | `int`, default `-1` | Row for the shared image file dialogs |
| `pendingImageLinkMode` | `bool`, default `false` | Choose-vs-link mode for `sharedOpenImageDialog` |
| `pendingImageSuffix` | `string`, default `"png"` | Default suffix for save/link dialogs |
| `stableCardWidth` | `readonly real` | `min(max(0, width - padding * 2), gridUnit * 58)`; independent of the page scrollbar so plot/image heights cannot oscillate |
| `requestSave` / `requestOpen` / `requestOpenSettings` / `requestOpenNotebookConfig` / `requestToggleInspector` | signals | Forwarded to `Main` |
| `requestExport(string format, bool currentPageOnly)` / `requestExportPlot(int row, string format)` | signals | Forwarded to `Main` |
| `title` | `readonly string` | `"<Notebook> — <Active Page>"` when `pageCount > 1`, otherwise the notebook title |
| `clearMissingActiveCell()` | `()` | Clears `activeCellId` when `rowOfId()` becomes `-1` |
| `selectPageAndScrollToCell(pageId, row)` | `(string, int)` | Switches to the page (if needed) and scrolls to the row after the model updates |
| `jumpToCellById(cellId)` | `(string)` | Resolves the cell's page and row and calls `selectPageAndScrollToCell`; used by cross-page linked-plot jumping |
| `insertCellOfType(cellType, appendToEnd)` | `(string, bool)` → cell ID | Shared insertion; sets `activeCellId` + `pendingFocusCellId` and focuses the editor after `positionViewAtIndex(row, ListView.Contain)` |
| `insertMathCell` / `insertPlotCell` / `insertMarkdownCell` / `insertLatexCell` / `insertImageCell` | `(appendToEnd)` → cell ID | Thin wrappers; Plot and Image also call `Workspace.setInspectorCellId(newId)` |
| `insertIntoActiveCell(snippet)` | `(string)` | Inserts into the focused editor if it exposes `insert()`, else appends to an expanded active Math cell, else creates and fills a new Math cell inside an undo macro |
| `scrollToCell(row)` | `(int)` | `positionViewAtIndex(row, Contain)` and makes that cell active |

`onDocumentChanged` resets `activeCellId`, `activeEditorItem`, and `pendingFocusCellId`.
`onActiveCellIdChanged` clears `activeEditorItem` and drops a stale `pendingFocusCellId`.
`Connections` on `document.cells` call `clearMissingActiveCell()` for `onRowsRemoved` and
`onModelReset`.

### 5.2 Page actions and banners

`actions:` supplies the page toolbar (Kirigami renders it in the header): Undo, Redo, Evaluate
All, Interrupt (enabled while busy), Restart Kernel, `+ Math`, `+ Plot`, `+ Note`, `+ LaTeX`,
`+ Image`, Export (PDF/LaTeX/Markdown/Maxima submenu), and Clear Outputs. Icon-only actions carry
tooltips with their shortcuts (e.g. `"Evaluate all Math, Lua, and Plot cells (Ctrl+Shift+Enter)"`).
Clear Outputs uses `displayHint: Kirigami.DisplayHint.AlwaysHide`.

Above the list, three `Kirigami.InlineMessage` banners stack in the page header.

1. `ToolInstallMessage` shows missing Maxima as an error and missing Gnuplot alone as a dismissible warning. The `ToolInstaller` context property provides `supported`, `busy`, `error` and `installMissing()`. The component offers the applicable install action or download links, plus **Open Settings**.
2. Workspace notification — visible while `Workspace.notificationText.length > 0`; type maps
   `notificationType` `1→Positive`, `2→Warning`, `3→Error`, otherwise `Information`; hiding it
   calls `Workspace.clearNotification()`.
3. **Error** — `document.lastError`; hiding calls `document.clearLastError()`.

### 5.3 Cell list and delegate contract

`ListView` (`cellListView`): `model: document.cells`, `spacing: largeSpacing`,
`reuseItems: false` (cards hold editor state). Empty state is a `Kirigami.PlaceholderMessage`
with **Add Math Cell**.

The delegate `Item` declares ~60 `required property` roles. The complete role list and types are
in [DATA_MODEL.md](DATA_MODEL.md) §2.7; the QML-visible set includes `cellId`, `cellType`,
`cellInput`, `executionCount`, `cellBusy`, `output*`, `outputViewMode`, all `capturedPlot*`, the
`plot*` roles except `plotExportStyle` (the Inspector reads that one through `getCellMap()`),
`bound*`, `linkedPlotCellId`, `cellEditing`, `latex*`, `image*`, `luaOutput`, `luaHasValue`,
`cellCollapsed`, and `cellSummary`. It exposes one method:

```qml
function focusCellEditor() {
    if (cellLoader.item && cellLoader.item.focusPrimaryEditor) {
        cellLoader.item.focusPrimaryEditor()
    }
}
```

Card selection by type (`cellLoader.sourceComponent`): `0 → MathCellCard`, `1 → PlotCellCard`,
`3 → LatexCellCard`, `4 → ImageCellCard`, `5 → LuaCellCard`, otherwise `MarkdownCellCard`.
`Loader.onLoaded` calls `focusCellEditor()` when `cellId === page.pendingFocusCellId`. Card width
is `Math.min(parent.width, gridUnit * 58)` and centered horizontally.

Wiring per card type:

| Card | Signals connected by `NotebookPage` |
| --- | --- |
| Math | `onFocusedEditorChanged` sets `activeCellId`/`activeEditorItem` when expanded; `onCellCollapsedChanged` clears `activeEditorItem` when that card is active; `requestExportPlot`; `jumpToCell` resolves `rowOfId` and scrolls |
| Lua | `onFocusedEditorChanged` sets `activeCellId`/`activeEditorItem` when expanded; `onActivated` sets `activeCellId` + inspector target |
| Plot | `onActivated` sets `activeCellId` and `Workspace.setInspectorCellId(cellId)`; `requestExportPlot`; `jumpToCell` |
| Markdown | `onActivated` sets `activeCellId` |
| LaTeX | `onActivated`; `onRequestOpenNotebookConfig` |
| Image | `onActivated` sets `activeCellId` + inspector target; `requestOpenImage(row, linkOnly)`, `requestLinkSave(row, suffix)`, `requestExportImage(row, suffix)` open the three shared `FileDialog`s |

Footer: a `Flow` of six buttons (**Add Math Cell**, **Add Gnuplot Cell**, **Add Markdown Note**,
**Add LaTeX Cell**, **Add Lua Cell**, **Add Image Cell**) appended to the end (`insert…(true)`).
Each button width is clamped to the flow width, and `onPositioningComplete` re-centers each
wrapped row by shifting its children's `x`.

Shared image dialogs are owned by `NotebookPage`, not by the card, so only one `FileDialog` exists
per action; the card signals only carry the row and mode.

---

## 6. Cell Cards

### 6.1 Shared anatomy and conventions

All six cards derive from `Kirigami.AbstractCard` with `showClickFeedback: false` and share:

- **Left accent rail** — a 3 px `Rectangle` whose color encodes state (error → negative,
  busy → neutral, active/focused → highlight, otherwise transparent; Plot uses positive by
  default, Image transparent).
- **Header row** — chevron (`go-next` collapsed / `go-down` expanded) calling
  `cells.setCollapsed(row, !cellCollapsed)`, type label, `CellTitleEditor` (shows the custom
  cell title, or the elided `cellSummary` when collapsed and untitled), optional busy
  indicator, then per-type actions, `CellDragHandle`, `go-up`,
  `go-down` (disabled at the ends), and `edit-delete` (`removeCell`). Icon-only buttons set
  `Accessible.name: Controls.ToolTip.text` and show the tooltip on hover/focus.
- **Editors** — `Controls.TextArea`, `Kirigami.Theme.fixedWidthFont`, `font.pointSize:
  AppSettings.editorFontSize`, border 2 px highlight on focus / 1 px disabled otherwise, and
  a `SyntaxHighlighting.SyntaxHighlighter` with definition `"Maxima"`, `"Gnuplot"`, `"Markdown"`,
  or `"LaTeX"`.
- **Two-way text sync** — a `Connections` block copies external `cellInput` changes into the
  editor while preserving the cursor (`Math.min(cursorPosition, newLength)`), and
  `onTextChanged` writes back with `cells.updateInput(row, text)` only when the text actually
  differs (prevents feedback loops).
- **Undo/redo** — editors intercept `StandardKey.Undo`/`Redo` and call `document.undo()/redo()`
  so QUndoStack, not the `TextArea`, is the single undo source.

### 6.2 `MathCellCard.qml`

| Group | Members |
| --- | --- |
| Required properties | `document`, `cellRow`, `cellId`, `cellInput`, `executionCount`, `cellBusy`, `outputLatex`, `outputLinear`, `output2D`, `errorMessage`, `outputViewMode`, `capturedPlotScript`, `capturedPlotSvgPath`, `capturedPlotError`, `capturedPlotRevision`, `linkedPlotCellId`, `plotWidth`, `plotHeight`, `plotStyle`, `plotCollapsed`, `cellCollapsed`, `cellSummary`, `cellTitle` |
| Optional properties | `isActive` (`false`), `stableCardWidth` (`0`), `ghostData` (`{ available: false }`), `ghostDismissed` (`false`), `completionItems` (`[]`), `calltipData` (`{ active: false }`) |
| Read-only | `effectivePlotStyle` (`auto`/empty → `AppSettings.defaultPlotStyle`), `plotCanvasColor` (`#fcfcfc` light, `#232629` dark, `Kirigami.Theme.backgroundColor` for `breeze`, `#ffffff` otherwise), `effectivePlotWidth`/`Height` (`0` → `AppSettings.plotWidth`/`plotHeight`) |
| Signals | `focusedEditorChanged(var editorItem)`, `requestExportPlot(int row, string format)`, `jumpToCell(string targetCellId)` |
| Functions | `focusPrimaryEditor()`, `sessionVars()`, `sessionFuncs()`, `sessionSyms()`, `escapeHtml(s)`, `formatCalltipSignature(ctx)`, `kindBadgeText(kind)`, `kindBadgeColor(kind, source)`, `refreshEditorAssistance()`, `refreshEditorAssistanceNow()`, `activeInlineGhostSuffix()`, `refreshCompletionPopup(openIfFound)`, `acceptCompletion(payload)` |

Behavior:

- Header shows the execution-count badge (empty `[  ]` before the first run), the label **Maxima**, and an **Evaluate** button
  (disabled while busy or when `!AppSettings.maximaAvailable`); hint `"Evaluate cell (Shift+Enter)"`.
  [NEEDS REVIEW: the source builds the badge as `"[%i" + executionCount + "]"` (and `"[%o"` in
  the output strip), which renders a literal `%i`/`%o` prefix; confirm whether these are leftover
  format tokens or intentional.]
- Output view buttons (**2D Math**, **2D Text**, **Linear**, **LaTeX**, **Maxima**) write
  `cells.updateOutputViewMode(row, mode)` inside a `ButtonGroup`.
- `math2d` renders `MathFormulaItem { latex: outputLatex; textColor; accentColor; fontSize:
  max(15, editorFontSize * 1.65) }` inside a two-axis `Flickable` (max height 18 grid units). If
  the item reports `fallbackRecommended`, an informational inline message explains that 2D text is
  shown alongside; the `unicode2d` Flickable then displays `output2D` (or `outputLinear`).
- **Copy** calls `Workspace.copyCellOutput(cellRow)`; its tooltip depends on the view mode.
- Completion lifecycle: `refreshEditorAssistance()` restarts a 0-interval coalescing `Timer`;
  `refreshEditorAssistanceNow()` returns early without focus, otherwise refreshes calltips (when
  `AppSettings.parameterHintsEnabled`), ghost text (when `inlineCompletionEnabled`, not dismissed,
  no selection), and an open popup. `acceptCompletion(payload)` removes the replaced range,
  inserts `replacementText`, applies `selectionStart`/`selectionLength` or `cursorOffset`, refocuses,
  and refreshes.

Keys handled while the editor has focus:

| Key | Effect |
| --- | --- |
| `Shift+Enter` / `Shift+Return` | Close completion, clear ghost, `document.evaluateCell(row)` |
| `Ctrl+Space` | Open full completion list |
| `Tab` (no modifier) | Accept inline ghost text |
| `Down` / `Up` | Move popup selection (wraps) |
| `Tab` / `Enter` while popup open | Accept selected candidate |
| `Esc` | Close popup or dismiss ghost |
| `F1` | Look up the selected candidate name, else `MaximaRef.symbolForHelpLookup(text, cursor)`, then `Workspace.openReference(sym, true)` |
| `Ctrl+Z` / `Ctrl+Shift+Z` | Document undo/redo |
| `Ctrl+Tab` / `Shift+Tab` | `EditorFocus.move(editor, event, false)` |
| `Esc` (no popup/ghost) | Not consumed by the editor, so the window-level `Esc` action (Interrupt Evaluation) can handle it while Maxima is busy |

Popup and calltip details:

- Popup is non-modal and non-focus-stealing (`focus: false`, `closePolicy: CloseOnPressOutside`).
  It opens **above** the cursor when `spaceBelow < height && spaceAbove > spaceBelow`. Width is
  `min(editorFrame.width, gridUnit * 32, max(gridUnit * 22, editorFrame.width * 0.65))`; list
  height is capped at 11 grid units and the available space. The selected row's kind badge switches
  to `Kirigami.Theme.highlightedTextColor`; each row has an **Open in Reference (F1)** button.
- Calltip bar shows `formatCalltipSignature()` with the active parameter underlined in
  `Kirigami.Theme.highlightColor`, the entry summary, and a **Docs** button.
- Captured inline plot: when `capturedPlotScript` is non-empty, a separator and
  `PlotToolbar` (`capturedPlotActions`) appear. Leading group: plot-collapse chevron
  (`updatePlotField(row,"collapsed",…)`), chart icon, `"Captured Maxima Plot (Gnuplot)"`. Trailing
  group: **Extract to Plot Cell** (`extractMaximaPlotToCell`), **Open in Inspector**,
  **SVG**, **PNG** (`requestExportPlot`). If `linkedPlotCellId` is non-empty, the toolbar is hidden
  and a compact badge (**"Plot extracted to linked Gnuplot cell below"** + **Focus Plot Cell**)
  opens the inspector and jumps to the cell.
- The plot preview reserves height from `stableCardWidth` (min 10, max 32 grid units), uses
  `Image.PreserveAspectFit`, and debounces `sourceSize.width` by 120 ms with
  `max(effectivePlotWidth, round(width * Screen.devicePixelRatio))`, appending
  `?v=<capturedPlotRevision>` for cache busting.

### 6.3 `PlotCellCard.qml`

| Group | Members |
| --- | --- |
| Required properties | `document`, `cellRow`, `cellId`, `plotMode`, `plotExpressions`, `plotTitle`, `plotXLabel`, `plotYLabel`, `plotZLabel`, `plotXMin`, `plotXMax`, `plotYMin`, `plotYMax`, `plotTMin`, `plotTMax`, `plotAutoX`, `plotAutoY`, `plotShowGrid`, `plotShowLegend`, `plotSamples`, `plotViewRotX`, `plotViewRotZ`, `plotWidth`, `plotHeight`, `plotStyle`, `plotRawScript`, `plotSvgPath`, `plotGeneratedScript`, `plotError`, `plotBusy`, `plotRevision`, `plotCollapsed`, `cellCollapsed`, `cellSummary`, `cellTitle`, `boundMathCellId`, `boundAutoUpdate`, `boundPlotScript` |
| Optional | `isActive` (`false`), `showGeneratedScript` (`false`), `stableCardWidth` (`0`), `symbolsTick` (`0`) |
| Read-only | `isBoundToMaxima` (`boundMathCellId.length > 0`), `effectivePlotStyle`, `plotCanvasColor`, `effectivePlotWidth`/`Height`, `placeholderChips` (from `document.plotPlaceholderInfoForCell()`), `modeIds` = `["plot2d","plot3d","parametric","polar","script"]`, `modeLabels` (translated: **2D Function y = f(x)**, **3D Surface z = f(x, y)**, **Parametric (x(t), y(t))**, **Polar r = f(t)**, **Raw Gnuplot Script**) |
| Signals | `activated()`, `requestExportPlot(int row, string format)`, `jumpToCell(string targetCellId)` |
| Functions | `focusPrimaryEditor()`, `handleUndoRedoKey(event)`, `syncRangeFields()`, `commitRangeField(fieldItem, fieldName, currentVal)`, `commitXOrTMin()`, `commitXOrTMax()`, `commitYMin()`, `commitYMax()`, `handleRangeFieldKey(event, commitFn)` |

Behavior:

- Header: **Gnuplot** label, mode `ComboBox` (disabled when bound), **Plot**
  (`renderPlotCell`), **Inspector** (`Workspace.openCellInInspector(cellId)`), drag/move/delete.
- **Bound banner** when `isBoundToMaxima`: link icon, **Bound to Maxima evaluation**,
  **Focus Math Cell** (`jumpToCell(boundMathCellId)`), **Auto-update** checkbox
  (`updatePlotField(row,"boundAutoUpdate",checked)`), **Make Independent**
  (`unbindPlotCell(row)`). The banner is a `PlotToolbar`.
- Structured controls (`visible: plotMode !== "script" || isBoundToMaxima`): expressions field
  (disabled when bound, placeholder explains **Make Independent**; `Enter` renders), title,
  X or t range (`xOrTMinField`/`xOrTMaxField`, `objectName` used by tests), Grid, Legend, Auto Y,
  and Y range (`yMinField`/`yMaxField`) only when `!plotAutoY`.
- Placeholder chips (`Flow`) below the structured controls when `!isBoundToMaxima`: one chip per
  `${...}` key, showing the placeholder and a `lua` / `maxima` origin badge. The tooltip adds the
  value and writer location; clicking a resolved chip calls `jumpToCell(ownerCellId)` and works
  across pages. `Connections` on `document.symbolsChanged` bumps `symbolsTick` so the chips
  refresh when symbols change.
- Raw script mode (`plotMode === "script" && !isBoundToMaxima`): highlighted `Gnuplot` editor
  (`rawScriptEditor`), writes `rawScript`, `Shift+Enter` renders.
- `PlotToolbar` (`plotActions`) leading group: plot collapse, **Zoom in** (`zoomPlotCell(row,0.7)`),
  **Zoom out** (`1.4`), **Pan left/right** (`panPlotCell(row, ∓0.2, 0.0)`), 3D rotate left/right
  (`rotatePlot3D(row, 0, ∓15)`, only for `plot3d`), **Reset plot view** (`resetPlotView`).
  Trailing group: **Script** toggle (`showGeneratedScript`), **SVG**, **PNG** (enabled only when
  `AppSettings.gnuplotAvailable`).
- Range fields commit on `onEditingFinished`; `Shift+Enter`/`Shift+Return` commits and renders.
  Numbers are reformatted with `toFixed(2)`.
- SVG canvas reserves height from `stableCardWidth` (min 10, max 34 grid units) and uses the same
  120 ms `sourceSize` debounce with `?v=<plotRevision>`. Placeholder **"Click Plot to render this
  Gnuplot chart"** appears before the first render. The generated script preview (read-only
  `TextArea`) appears when `showGeneratedScript && plotGeneratedScript.length > 0`.

### 6.4 `PlotToolbar.qml`

A reusable, responsive two-group toolbar (no Qt Quick Controls superclass; a plain `Item`).

| Property | Type | Default | Meaning |
| --- | --- | --- | --- |
| `leadingContent` | `Component` | — | Left-aligned group, normally a `Flow` |
| `trailingContent` | `Component` | — | Right-aligned group, normally a `Flow` |
| `groupSpacing` | `int` | `Kirigami.Units.smallSpacing` | Gap between groups (and used by callers for intra-group spacing) |
| `leadingNaturalWidth` | `readonly real` | computed | Sum of visible `implicitWidth` + spacing of the leading group |
| `trailingNaturalWidth` | `readonly real` | computed | Same for the trailing group |
| `controlHeight` | `readonly real` | computed | Max visible `implicitHeight` across both groups |
| `groupsFit` | `readonly bool` | computed | `leadingNaturalWidth + trailingNaturalWidth + groupSpacing <= width` |
| `leadingAvailableWidth` | `readonly real` | computed | `width - trailingNaturalWidth - groupSpacing` when they fit, else `width` |
| `implicitWidth` | `real` | sum of both groups + spacing | Natural width |
| `implicitHeight` | `real` | one row or two | One row when `groupsFit`, otherwise leading height + spacing + trailing height |

Functions: `contentNaturalWidth(contentItem)` (sums visible children's `implicitWidth` plus
`contentItem.spacing`), `contentControlHeight(contentItem)` (max visible `implicitHeight`).

Layout: the leading `Loader` spans `leadingAvailableWidth`; the trailing `Loader` is right-aligned
and placed either at `y: 0` (fit) or below the leading group (wrap). Callers set each control's
`height: toolbar.controlHeight` and the same `spacing: toolbar.groupSpacing`, which is what makes
the toolbar visually consistent in narrow dock panels. `tests/tst_plottoolbar.cpp` verifies the
shared height, spacing, and wrap/return behavior at 600, 300, 330, and 150 px widths with an extra
40 px control.

### 6.5 `MarkdownCellCard.qml`

| Group | Members |
| --- | --- |
| Required | `document`, `cellRow`, `cellInput`, `cellEditing`, `cellCollapsed`, `cellSummary`, `cellTitle` |
| Optional | `isActive` (`false`) |
| Signal | `activated()` |
| Functions | `focusPrimaryEditor()` (only when `cellEditing`) |

Rendered mode uses `Controls.Label { textFormat: Text.MarkdownText }`; a `MouseArea` selects the
card on click and enters edit mode on double-click (`cells.setEditing(row, true)`). Edit mode is a
highlighted `Markdown` `TextArea`; `Shift+Enter` sets editing false (render); `Ctrl+Z`/`Ctrl+Shift+Z`
undo/redo; **Edit**/**Done** toggles editing. `onCellEditingChanged` schedules
`mdEditor.forceActiveFocus()` with `Qt.callLater` when the card is expanded.

### 6.6 `LatexCellCard.qml`

| Group | Members |
| --- | --- |
| Required | `document`, `cellRow`, `cellInput`, `cellEditing`, `cellCollapsed`, `cellSummary`, `cellTitle`, `latexSvgPath`, `latexError`, `latexBusy`, `latexRevision`, `latexFallback` |
| Optional | `isActive` (`false`) |
| Signals | `activated()`, `requestOpenNotebookConfig()` |
| Functions | `focusPrimaryEditor()` (unless collapsed), `renderCell()` → `activated()` + `renderLatexCell(row, false)` |

Header actions: **Preamble** (opens Notebook Settings) and **Render** (disabled while busy;
tooltip `"Render LaTeX cell (Shift+Enter)"`). The editor is always visible when expanded. Output:
an SVG `Flickable` when `!latexFallback && latexSvgPath.length > 0` (horizontal flick only,
image centered when it fits), or the native `MathFormulaItem` fallback with
`latex: document.latexFallbackText(cellInput)`. The fallback note distinguishes the three causes:
untrusted notebook → **"Built-in math renderer. To use external LaTeX, choose Notebook → Trust
Notebook LaTeX."**; `!AppSettings.usePdflatex` → **"Built-in math renderer (pdflatex disabled in
Settings)"**; otherwise → **"Built-in math renderer (pdflatex or dvisvgm not found)"**.

### 6.7 `ImageCellCard.qml`

| Group | Members |
| --- | --- |
| Required | `document`, `cellRow`, `cellId`, `imageEmbedded`, `imageMimeType`, `imageFilePath`, `imageCaption`, `imageWidthPercent`, `imageAlignment`, `imagePreviewPath`, `imageError`, `imageRevision`, `imageNaturalWidth`, `imageNaturalHeight`, `imageByteSize`, `imageHasContent`, `cellCollapsed`, `cellSummary`, `cellTitle`, `stableCardWidth` |
| Optional | `isActive` (`false`), `pendingLinkMode` (`false`) |
| Read-only | `kLargeEmbeddedBytes` (`10 * 1024 * 1024`), `isLargeEmbedded` (`imageEmbedded && imageByteSize > 10 MiB`) |
| Signals | `activated()`, `requestOpenImage(int cellRow, bool linkOnly)`, `requestLinkSave(int cellRow, string defaultSuffix)`, `requestExportImage(int cellRow, string defaultSuffix)` |
| Functions | `focusPrimaryEditor()` (FocusScope unless collapsed), `formatByteSize(bytes)`, `defaultFileSuffix()`, `openImagePicker(linkOnly)` |

Header actions: **Inspector**, **Replace image…** (`openImagePicker(!imageEmbedded)`), **Copy image
to clipboard** (`Workspace.copyCellImage`), **Save image to file…**, drag/move/delete. The
`FocusScope` body handles `Ctrl+V` (`pasteImageFromClipboard`), `Ctrl+Z`/`Ctrl+Shift+Z`. Empty
state offers **Choose Image…**, **Link File…**, **Paste from Clipboard**. A `DropArea` accepts
`text/uri-list` and calls `setImageFromUrl(row, drop.urls[0], imageHasContent ? imageEmbedded : true)`.
A missing linked file shows an error banner with **Locate File…** and **Retry**
(`refreshImageCell`). Files over 10 MiB show a warning with **Link to File…**.

Preview sizing uses `stableCardWidth` (not the scrollbar-affected width):
`maxAvailableWidth = max(120, stableCardWidth - largeSpacing*2)`;
`targetWidth` is `widthPercent%` when 10–100, else the natural width capped to the available width;
`targetHeight` preserves aspect ratio. Height is reserved from `targetWidth`, so showing a scrollbar
cannot resize the image. Alignment maps to `x` (`left`, `center`, `right`) and caption alignment.
SVG sources request a 2× `sourceSize` with a 120 ms debounce; very large raster images are capped
at 2048×2048.

### 6.7a `LuaCellCard.qml`

| Group | Members |
| --- | --- |
| Required | `document`, `cellRow`, `cellId`, `cellInput`, `executionCount`, `cellBusy`, `luaOutput`, `luaHasValue`, `luaDiagnostics`, `errorMessage`, `cellCollapsed`, `cellSummary`, `cellTitle` |
| Optional | `isActive` (`false`) |
| Signals | `focusedEditorChanged(var editorItem)`, `activated()` |
| Functions | `focusPrimaryEditor()` (focuses `luaEditor`) |

Header: collapse chevron, `[LN]` execution badge, **Lua** type label, `CellTitleEditor`, busy
indicator, **Evaluate** (`Shift+Enter`), **Show owned symbols in Inspector**
(`Workspace.openCellInInspector`), page move, drag handle, up/down, **Insert Lua cell below**, and
delete, plus **Open in external editor** and **Reload from file** for the cell file. Body: a
`SyntaxHighlighting.SyntaxHighlighter` with definition `"Lua"`, the **Problems** block
(`objectName: "luaSyntaxBox"`) listing up to three `luaDiagnostics` rows as `Line N: message` or
`Line N, column M: message`, a plain-text output box with **Copy** (`Workspace.copyCellOutput`),
and a `Kirigami.InlineMessage` error banner. `Ctrl+Z`/`Ctrl+Shift+Z` route to document
undo/redo; `Shift+Enter` evaluates.

### 6.8 `CellTitleEditor.qml`

A compact header slot shared by all six cell cards. It displays the custom cell title, or
falls back to the elided cell summary when the cell is collapsed; when expanded and untitled
it shows an "Add title…" hint on hover.

| Member | Type / default | Purpose |
| --- | --- | --- |
| `document` | `required NotebookDocument` | Used to call `cells.updateTitle(row, title)` |
| `cellRow` | `required int` | Row passed to `updateTitle()` |
| `cellTitle` | `required string` | Custom title from `TitleRole`; empty means untitled |
| `cellSummary` | `required string` | Fallback text from `SummaryRole` |
| `cellCollapsed` | `required bool` | Whether the card body is collapsed |
| `monospaceFallback` | `bool`, `false` | Renders the collapsed summary in the fixed-width font (Math cells) |
| `editing` | `bool`, `false` | Whether the inline `TextField` is visible |
| `hasCustomTitle` | `readonly bool` | `cellTitle.trim().length > 0` |
| `startEditing()` / `commitEdit()` / `cancelEdit()` | functions | Open, trim-and-commit, or discard the inline editor |
| `activated()` | signal | Emitted when editing starts; cards use it to clear the active editor or select the cell |

`commitEdit()` trims whitespace and calls `updateTitle()`, so an empty result clears the
custom title and the summary fallback takes over. Enter commits; Escape cancels without an
undo step (the `TextField` accepts `Qt.Key_Escape` in `onShortcutOverride` so it does not
trigger the window-level interrupt action). In display mode the row has
`Layout.minimumWidth: 0` and elides right, so narrow headers do not clip.

### 6.9 `CellDragHandle.qml`

| Member | Type / default | Purpose |
| --- | --- | --- |
| `document` | `var`, `null` | Calls `moveCellTo(fromRow, toRow)` |
| `cellRow` | `int`, `-1` | Source row |
| `dragging` | `readonly bool` | `area.pressed` |
| `findList()` | `()` → list item | Walks parents until an item exposes `indexAt()` and `contentItem` |
| `updateTarget()` | `()` | Maps the mouse position into the list, resolves the hovered row with `indexAt(list.width/2, y)`, adjusts for spacing, positions the drop-line `indicator` |

A grip icon (`handle-sort-symbolic`) sits in every card header. On release, if the target row
differs, it calls `document.moveCellTo(cellRow, target)` (undoable). A 30 ms `Timer` auto-scrolls
the list when the pointer is within 2 grid units of the top/bottom edge, then recomputes the
target. `Accessible.role: Accessible.Button`, `Accessible.name: "Drag to move cell"`, tooltip
mirrors the name.

---

## 7. `DockPanel.qml`

### 7.1 API

| Member | Signature / default | Purpose |
| --- | --- | --- |
| `panelSide` | `required string` | `"left"` or `"right"` |
| `viewIds` | `required var` (`QStringList`) | Visible views for this panel |
| `activeViewId` | `required string` | Front tab |
| `document` | `NotebookDocument`, `null` | Passed to Outline/Pages/Inspector/Symbols/Reference |
| `inspectorCellId` | `string`, `""` | Passed to Inspector |
| `dragLayer` | `Item`, `null` | Overlay that hosts the floating drag chip |
| `oppositeSide` | `readonly string` | `"right"` for a left panel and vice versa |
| `viewTitle(id)` | `(string)` → translated title | `palette`→**Palette**, `outline`→**Outline**, `pages`→**Pages**, `inspector`→**Inspector**, `symbols`→**Symbols**, `reference`→**Reference**, else the raw ID |
| `viewIcon(id)` | `(string)` → icon name | `accessories-calculator`, `view-list-tree`, `document-multiple`, `document-properties`, `code-variable`, `help-contents`, else `view-list-details` |
| `viewActivated(string viewId)` | signal | Front the tab |
| `moveViewRequested(string viewId, string targetSide, int targetIndex)` | signal | Reorder / cross-panel move |
| `hideViewRequested(string viewId)` | signal | Toggle a view off |
| `hidePanelRequested()` | signal | Hide the whole panel |
| `tabDragStarted(string viewId, string sourceSide)` / `tabDragEnded()` | signals | Main tracks drag state for edge drop zones |
| `insertSnippet(string snippet)` | signal | Palette / Symbols / Reference insertion |
| `tryExample(string maximaExpr)` | signal | Reference **Try** |
| `selectCell(int row)` | signal | Outline / Inspector navigation |
| `selectPageCell(string pageId, int row)` | signal | Outline navigation to a cell on another page |
| `requestExportPlot(int row, string format)` | signal | Inspector export buttons |

The panel is a `Rectangle` with `Kirigami.Theme.backgroundColor`, clipped, plus a 1 px inner divider
on the notebook-facing edge.

### 7.2 Tab strip

- `Controls.ButtonGroup` (`dockTabs`) keeps exactly one checked tab.
- The tabs live in a horizontally flickable `Flickable` (`tabFlick`) with
  `flickableDirection: HorizontalFlick`, `boundsBehavior: StopAtBounds`, and a `WheelHandler` that
  scrolls by half the wheel delta (horizontal delta preferred). The strip's implicit height adds
  the scrollbar height only while `tabStripRow.implicitWidth > width`; the `ScrollBar` is
  `AsNeeded`. This is the "scrollbar lane below the buttons" rule from [BUILDING.md](BUILDING.md).
- Each tab is a `Controls.ToolButton` (`TextBesideIcon`, default font) with a 2 px bottom accent
  when current. Dragging is handled by an overlay `MouseArea` with `acceptedButtons: Left|Right`;
  right-click opens the context menu, and a left drag beyond 8 px (`dx²+dy² > 64`) creates a
  floating chip (`dragChipComponent`) in `dragLayer` and emits `tabDragStarted`.
- The hide-panel button uses `sidebar-collapse-left`/`sidebar-collapse-right`, with
  `Accessible.name` **Hide Left Panel** / **Hide Right Panel**, and emits `hidePanelRequested()`.

### 7.3 Drag, drop, and context menu

- The floating chip sets `Drag.active: true`, `Drag.keys: ["smax-dock-tab"]`, and a centered hot
  spot; `proxy.Drag.drop()` triggers the drop areas synchronously before the chip is destroyed.
- `tabStripDropArea` (over the header) computes an insertion index. Same-panel reordering ignores
  the no-op slot; cross-panel docking accepts an insertion slot from 0 to `count`. It emits
  `moveViewRequested(source.viewId, panelSide, index)`. A 3 px `tabDropIndicator` shows the
  insertion point.
- `panelDropArea` (over the body below the header) accepts only tabs from the opposite panel,
  appends them (`targetIndex = -1`), and shows a highlighted **"Drop tab to dock in Left/Right
  Panel"** overlay while dragging.
- Tab context menu (`Controls.Menu`): **Move Tab Left** (enabled when `index > 0`),
  **Move Tab Right** (enabled when `index + 1 < viewIds.length`), a separator, **Move to Right
  Panel** / **Move to Left Panel**, and **Hide <View>**. The first two and the separator are
  hidden when the panel has only one view.

### 7.4 View loader and default layout

`viewLoader.sourceComponent` maps `activeViewId` to one of six components:

| ID | Component | Wiring |
| --- | --- | --- |
| `palette` | `PaletteView` | `onInsertSnippet` → panel |
| `outline` | `OutlineView` | `document`, `onSelectCell`, `onSelectPageCell` |
| `pages` | `PagesView` | `document`, `onSelectPage` → `setActivePageById` |
| `inspector` | `InspectorView` | `document`, `cellId: inspectorCellId`, `onRequestExportPlot`, `onSelectCell` |
| `symbols` | `SymbolsView` | `document`, `onInsertSymbol` → `insertSnippet` |
| `reference` | `ReferenceView` | `document`, `onInsertSnippet`, `onTryExample` |

Default layout (from `AppSettings` load defaults / `resetPanelLayout`, see [SETTINGS.md](SETTINGS.md)
§5.6 and §7; verified by `tests/tst_notebookio.cpp`):

| Setting | Default |
| --- | --- |
| `leftPanelViews` | `palette`, `outline`, `pages` |
| `rightPanelViews` | `inspector`, `symbols`, `reference` |
| `hiddenViews` | `reference` |
| `leftPanelVisible` / `rightPanelVisible` | `true` / `true` |
| `leftPanelWidth` / `rightPanelWidth` | `270` / `360` |
| `activeLeftView` / `activeRightView` | `palette` / `inspector` |

`reference` is docked in the right panel but hidden until opened (F1, Help menu, or the
Reference view toggle). Panel width clamps are `180..720` and `200..800` in `AppSettings`.

---

## 8. Tool Views

### 8.1 `PaletteView.qml`

`Controls.ScrollView` (horizontal bar always off) with `signal insertSnippet(string snippet)`.
Three sections, each heading is a `Kirigami.Heading level: 5`:

| Section | Contents (label → inserted text) |
| --- | --- |
| **Constants & Greek** | 4-column grid: π→`%pi`, e→`%e`, i→`%i`, ∞→`inf`, α/β/γ/δ/θ/λ/σ/ω→`alpha` … `omega` |
| **Calculus** | `diff(sin(x), x)`, `integrate(x^2, x)`, definite integral, `limit(sin(x)/x, x, 0)`, `sum(1/k^2, k, 1, inf), simpsum`, `taylor(exp(x), x, 0, 5)` |
| **Algebra & Matrices** | `solve`, `factor`, `expand`, `ratsimp`, `matrix([1, 2], [3, 4])`, `determinant`, `invert`, `plot2d(sin(x), [x, -%pi, %pi])` |

Buttons carry tooltips `"Insert %1"`. Insertions go to `NotebookPage.insertIntoActiveCell`
(active expanded Math cell, else a new Math cell).

### 8.2 `OutlineView.qml`

`ColumnLayout` with `property NotebookDocument document`, `readonly property alias count:
outlineList.count`, `signal selectCell(int row)`, and `signal selectPageCell(string pageId, int
row)`. The `ListView` is backed by `document.outline` (`OutlineModel`), a flattened list of page
headers and their cells. Page headers always appear (even for one-page notebooks), carry a
collapse chevron, page icon, bold title when active, cell-count badge, and a **Page actions**
menu (rename, duplicate, move up/down, delete). Cells are indented and show `"<n>. <cellSummary>"`
(which prefers custom cell titles and falls back to the expression / plot title / caption / filename
when cleared); clicking one emits `selectPageCell(pageId, row)` and, when it belongs to the active
page, also `selectCell(row)`. Page headers declare a `smax-outline-cell` drop target; the current UI
moves cells between pages with the cell-header **Move cell to another page** button or the cell
context menu. The cell context menu is offered only when the notebook has more than one page,
and its **Move to Page** submenu lists every page except the cell's own page. A full-width
**New Page** button is pinned below the list.

### 8.3 `PagesView.qml`

`ColumnLayout` with `property NotebookDocument document`, `property string renamingPageId`,
`signal selectPage(string pageId)`, and helper functions `canDeletePage(index)`,
`beginRename(pageId)`, `commitRename(pageId, title)`, and `cancelRename()`. The `ListView` is
backed by `document.pages` (`PageModel`). Each delegate shows a drag grip (calling
`document.movePage(from, to)` with a drop-line indicator), an active-page accent bar, a page
icon, an elided title (double-click to rename inline), a cell-count badge, and an overflow menu
with rename/duplicate/move up/down/delete. The delete action is disabled for the last page.
Starting a rename resets the inline field to the current page title, including after a
cancelled rename. A full-width **New Page** button is pinned below the list.

### 8.4 `SymbolsView.qml`

`Controls.ScrollView` with `property NotebookDocument document` and
`signal insertSymbol(string symbolText)`. Two sections:

- **Variables** — count badge, empty hint (`"No variables defined in this Maxima session yet. Try x : 42."`), and one `ItemDelegate` per `document.variables` entry showing `name` (highlight color) and `value`. Clicking inserts the name; the `help-contents` button calls `Workspace.openReference(name, true)`.
- **Functions** — count badge, empty hint (`"No user functions defined yet. Try f(x) := x^2 + 1."`), entries from `document.functions` showing `name` and `definition`. Clicking inserts the name; the reference button trims the `(…)` suffix before looking up.

### 8.4 `ReferenceView.qml`

| Member | Type / default | Purpose |
| --- | --- | --- |
| `document` | `NotebookDocument`, `null` | Session symbols in search results; refreshes on `onSymbolsChanged` |
| `selectedCategory` | `string`, `"All"` | Category chip filter |
| `selectedTopic` | `string`, `""` | Non-empty switches to detail mode |
| `detailEntry` | `var`, `null` | Result of `MaximaRef.lookupEntry` |
| `searchResults` | `var`, `[]` | Result of `MaximaRef.searchReference` |
| `completed` | `bool`, `false` | Guards `applyWorkspaceRequest` until construction finishes |
| `insertSnippet(string)` / `tryExample(string)` | signals | Forwarded by `DockPanel` |
| `sessionVars()`, `sessionFuncs()`, `sessionSyms()` | functions | Live session data |
| `refreshSearch()` | `()` | Re-runs search with `maxResults = 120` |
| `openTopic(topicName)` | `(string)` | Looks up the entry and calls `MaximaRef.fetchManualEntry(topic)` |
| `refreshDocument()` | `()` | Search + re-resolve the open topic |
| `applyWorkspaceRequest()` | `()` | Consumes `Workspace.consumeReferenceRequest()`; empty query clears the topic and focuses the search field; `referenceExact` opens the topic |
| `insertTextForEntry(entry)` | `(var)` → `string` | Function insertion honours `AppSettings.completionInsertMode` (`name`, `params`, otherwise `parens`) |
| `kindLabel(kind)` | `(string)` → translated label | Function / Constant / Variable / Keyword / Symbol |

Layout: `Kirigami.SearchField`; a horizontally flickable category chip row (same scrollbar-lane
rule) built from `MaximaRef.categories`; browse mode shows a result count with `i18np` and
`MaximaRef.indexedSymbolCount`, a **"Look up "<query>" in Maxima manual"** row, and the results
list. Detail mode shows the name, kind · category, signature box, summary/details, examples with
**Insert** and **Try** (`enabled: AppSettings.maximaAvailable`), **See Also** chips, and the live
**Maxima Manual** section driven by `MaximaRef.currentManualBlocks` (`heading`, `signature`,
`code`, paragraph components) with a loading indicator and an **Online** button.
`Connections` on `Workspace.referenceRequested`, `MaximaRef.indexedSymbolsChanged`, and
`document.symbolsChanged` keep it current. Opening it is orchestrated by `Main` reacting to
`Workspace.referenceRequested` → `showAndFocusView("reference")`.

### 8.5 `InspectorView.qml`

The inspector follows the **inspector target**, not keyboard focus.

| Member | Type / default | Purpose |
| --- | --- | --- |
| `document` | `NotebookDocument`, `null` | Source document |
| `cellId` | `string`, `""` | Inspector target ID (from `Workspace.inspectorCellId`) |
| `refreshTick` | `int`, `0` | Bumped to force re-evaluation of role-derived properties |
| `configExpanded` | `bool`, `true` | **Plot Configuration** section |
| `scriptExpanded` | `bool`, `false` | **Gnuplot Script** viewer |
| `lastSyncedCellId` | `string`, `""` | Prevents clobbering fields while the same cell is edited |
| `pendingImageLinkMode` | `bool`, `false` | Image picker mode |
| `requestExportPlot(int, string)` / `selectCell(int)` | signals | Forwarded by `DockPanel` |
| `targetRow` | `readonly int` | `document.cells.findInspectableRow(preferred)` where `preferred` is `Workspace.inspectorCellRow` only while `cellId` is set and the model is non-empty, otherwise `-1`; `-1` when nothing is inspectable |
| `targetCell` | `readonly var` | `document.cells.getCellMap(targetRow)` (recomputed with `refreshTick`) |
| `isPlotCell`, `isImageCell`, `isCapturedMaximaPlot`, `isPlotInspectable`, `isBoundToMaxima`, `isRawScriptMode`, `is3DPlot`, `isParametricOrPolar` | `readonly bool` | Section visibility |
| `effectivePlotStyle`, `plotCanvasColor`, `plotCanvasPlaceholderColor`, `effectivePlotWidth`, `effectivePlotHeight`, `usingDefaultSize` | `readonly` | Styling/size resolution |
| `handleUndoRedoKey(event)` | function | Consumes `Ctrl+Z`/`Ctrl+Shift+Z` in inspector text fields |
| `plotStyleDisplayName(styleId)` | function | `breeze`→**System Theme**, `breeze_light`→**Light**, `breeze_dark`→**Dark**, else **Classic Gnuplot** |
| `formatRangeNumber(val)` / `formatByteSize(bytes)` / `imageDefaultSuffix()` / `imageFormatLabel(mime)` | functions | Formatting helpers |
| `syncFieldsFromModel(forceAll)` | function | Copies model values into fields unless the field has focus (or the cell changed) |
| `commitFieldIfChanged(fieldName, newVal, currentVal)` / `commitNumericField(fieldName, textVal, currentVal)` | functions | Write-through helpers |
| `applyAndRender()` | function | Commits all visible fields, then `renderPlotCell(targetRow)` |
| `scheduleAutoRender()` / `triggerAutoRenderNow()` | functions | 350 ms debounce when `AppSettings.plotConfigAutoUpdate`; immediate commit otherwise |

Sections:

1. **No Cell Selected** placeholder — explanation and **Add Gnuplot Cell**
   (`addPlotCell()` + `setInspectorCellId`).
2. **Image inspector** (`isImageCell`) — header with caption or **Image Cell** and a **Reload
   linked image from disk** button; empty-state **Choose Image… / Link File… / Paste from
   Clipboard**; populated **Copy Image / Save Image…** and **Replace… / Paste**; metadata line
   (`FORMAT · W × H px · size`); **Display** (caption, **Auto** width checkbox, 10–100 % slider +
   spin box step 5, alignment left/center/right); **Storage** (embedded size or linked path,
   **Reload**, **Embed**, **Link to File…**).
3. **Plot/inline-plot inspector** (`isPlotInspectable`) — title (plot title, else expressions, else
   `i18n("Maxima Plot [%i%1]", executionCount)`), apply/re-render button, **Copy SVG / Copy PNG**, **Export SVG / Export
   PNG**, contextual banner (**Inline Maxima plot** / **Bound to Maxima evaluation** / **Extracted
   to linked Gnuplot cell**), **Extract to Plot Cell** / **Open Linked Plot Cell**, **Auto-update**,
   **Focus Math Cell**, **Make Independent**; preview canvas; zoom/pan/reset; 3D arrows
   (←/→ = `rotatePlot3D(row, 0, ∓15)`, ↑/↓ = `rotatePlot3D(row, ∓10, 0)`).
4. **Plot Configuration** (`configExpanded`) with a global **Auto-update** checkbox bound to
   `AppSettings.plotConfigAutoUpdate`: editor/export style combos (`auto` + four styles),
   **Use default (W × H)** checkbox, width 200–3000 / height 160–2400 spins (step 20), title and
   axis labels, t range for parametric/polar, X range, **Auto Y** + Y range, Grid/Legend,
   samples 30–20000 (plot cells only, not bound), elevation 0–180 and azimuth 0–360 for 3D, and
   **Apply && Plot** (visible only when auto-update is off; enabled only when gnuplot is available).
5. **Gnuplot Script** (`scriptExpanded`) — read-only `TextArea` showing `plotGeneratedScript ||
   plotRawScript` for Plot cells or `capturedPlotGeneratedScript || capturedPlotScript` for
   captured plots.

Refresh strategy: `Connections` on the document's `undoRedoPerformed` (resync + stop timer),
`plotUpdated`/`dirtyChanged` (bump `refreshTick`), and on `cells.dataChanged`/`countChanged`.
`dataChanged` is ignored when none of the changed roles is inspector-relevant, and changes to rows
other than the target are ignored unless they affect selection (`TypeRole`,
`CapturedPlotScriptRole`, `LinkedPlotCellIdRole`, `BoundMathCellIdRole`). Preview height is derived
from `root.width` (max 22 grid units) with the same reasoning as the cards: the vertical scrollbar
must not shrink the canvas.

---

## 9. Dialogs and Guides

### 9.1 `SettingsDialog.qml`

`Kirigami.Dialog`, title **SMaxPlus Settings**, `standardButtons: Kirigami.Dialog.Close`,
`preferredWidth: gridUnit * 38`. There is **no OK/Cancel**: every control writes its
`AppSettings` property immediately, so changes persist. Footer actions: **Reset Defaults**
(`resetToDefaults()`) and **Re-check Tools** (`refreshToolStatus()`).

The control-to-property matrix is maintained in [SETTINGS.md](SETTINGS.md) §9.1; use that table
when adding a setting. QML-specific details worth keeping in mind:

- The engine section reuses `ToolInstallMessage` with `showSettingsAction: false`. **Use Auto-Detection** clears only unresolved custom paths. Both engine fields are disabled during installation.
- The **Lua cell files** controls show `resolvedLuaCellFilesDirectory`, **Change…** (a `FolderDialog`
  kept outside `FormLayout` and converting through `AppSettings.localFileUrl()` /
  `localFilePath()`), **Clear now** (`Workspace.clearLuaCellFiles()` plus removed-count status), and
  the **Open Lua files with** field (`luaCellExternalEditorCommand`).
- The **Lua Tooling** section holds the Lua feature toggles (linting, language server, and
  **Formatting warnings:** to hide style/formatting findings, on by default), the luacheck and
  lua-language-server path fields, **Install Missing Tools** (`ToolInstaller.installMissing()`), the
  **Download and Install** / **Not Now** pair shown while `ToolInstaller.awaitingConfirmation`,
  **Cancel** (`ToolInstaller.cancel()`) shown while `ToolInstaller.busy`, the
  `ToolInstaller.activity` line, one row per tool from `ToolInstaller.progress` (`name`, `state`,
  `detail`, `percent`), the `error` line, and the **Download folder**
  (`ToolInstaller.managedDirectory`). Text labels for activity, progress detail, errors, and status
  use `Text.PlainText`; the install action is disabled while busy or awaiting confirmation. The
  section carries its own install action because the notebook banner only covers Maxima and Gnuplot.
- Executable fields show `resolved*Path` as a placeholder and use `data-success` / `data-error`
  / `data-warning` status icons.
- Spin-box ranges mirror the C++ clamps (`numericPrecision` 4–64, `editorFontSize` 8–28,
  `plotWidth` 320–2400, `plotHeight` 200–1600, `completionMinPrefixLength` 1–4).
- Interface style shows a restart note when `uiStyle !== activeUiStyle`, and a fallback note when
  Breeze is not installed.
- The MCP section binds `McpServer.clientConnected`, `McpServer.listening`,
  `McpServer.statusText`, and `McpServer.clientConfigSnippet`; **Copy Client Config** calls
  `Workspace.copyToClipboard(...)`.

### 9.2 `NotebookConfigDialog.qml`

`Kirigami.Dialog`, title **Notebook Settings**, `Save`/`Cancel`,
`preferredWidth: gridUnit * 34`, `property NotebookDocument document` (default `null`).

- `onAboutToShow` seeds the title, preamble, and three export checkboxes from the document (or
  defaults `""`, `""`, `true`, `false`, `true` when there is no document).
- `onAccepted` writes only changed values: trimmed non-empty `title`, `latexPreamble`,
  `exportMath2dAsLatex`, `exportPdfCellFrames`, `exportTexNumberedHeadings`.
- Fields: notebook title; **PDF & TeX Export** group (export 2D Math as LaTeX; numbered section
  headings; PDF cell frames/badges); **Custom LaTeX Preamble** with a highlighted `LaTeX` editor.
- The preamble editor is the one place where **plain `Tab` moves focus**:
  `Keys.onPressed: EditorFocus.move(preambleEditor, event, true)`.

### 9.3 `GuidePage.qml`

`Kirigami.ScrollablePage`, title **Guides & Documentation**, `property int initialTab: 0`
(0 = SMaxPlus, 1 = Maxima, 2 = Gnuplot, 3 = Lua Tools), signals `tryExample(string maximaExpr)` and
`tryPlotExample(string mode, string title, string expressions)`.

Header is a `Controls.TabBar` with four `TabButton`s (app icon, calculator, chart, script). Content is
capped at `min(pageWidth - 2*largeSpacing, gridUnit * 54)` and centered:

- **SMaxPlus Guide** — Markdown text covering cells, collapsible cells/plots, dockable panels,
  narrow-layout behavior, the full shortcut list, and MCP; two official-documentation buttons.
- **Maxima Guide** — quick reference plus eight example cards (**Try in Notebook**) covering
  integration, definite integrals, derivatives, solving, Taylor series, matrices, limits, and
  captured `plot2d`.
- **Gnuplot Guide** — quick reference, supported modes, built-in functions, and four preset
  cards (**Add Plot Cell**) for 2D, 3D, parametric, and polar.
- **Lua Tools** — the three checking layers (syntax, luacheck, language server), what each one
  reports, how to install the tools per package manager, checksum/archive verification, and the
  privacy note; two documentation buttons in their own row, because next to the heading they
  overflowed the page width. The Help menu has a direct **Lua Tools Guide** entry that opens this tab.

Examples call the page signals, then pop the layer. `Main` implements the example runners with
undo macros (§4.1), so examples are undoable and immediately evaluated/rendered.

---

## 10. Keyboard Shortcuts, Focus, and Completion

### 10.1 Window-level shortcuts (exact strings)

Registered as `Controls.Action.shortcut` in `Main.qml`:

| Shortcut | Action | Enabled when |
| --- | --- | --- |
| `Ctrl+N` | New Notebook | `windowShortcutsEnabled` |
| `Ctrl+O` | Open Notebook… | `windowShortcutsEnabled` |
| `Ctrl+S` | Save | `notebookShortcutsEnabled` |
| `Ctrl+Shift+S` | Save As… | `notebookShortcutsEnabled` |
| `Ctrl+W` | Close Notebook | `notebookShortcutsEnabled && pendingCloseMode === ""` |
| `Ctrl+Q` | Quit | always |
| `Ctrl+Z` | Undo | `notebookShortcutsEnabled && canUndo` |
| `Ctrl+Shift+Z` | Redo | `notebookShortcutsEnabled && canRedo` |
| `Ctrl+Shift+,` | Notebook Settings… | `notebookShortcutsEnabled` |
| `Ctrl+Shift+Return` | Evaluate All pages | `notebookShortcutsEnabled` |
| `Ctrl+Alt+Return` | Evaluate Page | `notebookShortcutsEnabled` |
| `Ctrl+Shift+T` | New Page | `notebookShortcutsEnabled` |
| `Ctrl+Alt+PgUp` / `Ctrl+Alt+PgDown` | Previous / Next Page | `notebookShortcutsEnabled` |
| `Ctrl+Shift+M` | Insert Math Cell | `notebookShortcutsEnabled` |
| `Ctrl+Shift+G` | Insert Gnuplot Cell | `notebookShortcutsEnabled` |
| `Ctrl+Shift+U` | Insert Lua Cell | `notebookShortcutsEnabled` |
| `Ctrl+Shift+N` | Insert Markdown Note | `notebookShortcutsEnabled` |
| `Ctrl+Shift+L` | Insert LaTeX Cell | `notebookShortcutsEnabled` |
| `Ctrl+Shift+I` | Insert Image Cell | `notebookShortcutsEnabled` |
| `Esc` | Interrupt Evaluation | `notebookShortcutsEnabled && maximaBusy` |
| `Ctrl+,` | Configure SMaxPlus… | `!settingsDialog.opened && !notebookConfigDialog.opened` |

`windowShortcutsEnabled` is false while `pageStack.layers.depth > 1` (a guide/about page is open)
or while any of the settings, notebook-config, open, save, export, or export-plot dialogs is
visible. Menu actions reuse the same gates, so shortcuts and menu items stay consistent.

### 10.2 Editor and card shortcuts

| Shortcut | Where | Effect |
| --- | --- | --- |
| `Shift+Enter` / `Shift+Return` | Math, Plot raw-script, and LaTeX editors; Markdown editor; Plot range fields | Evaluate/render the cell; in Markdown it ends editing; in a Plot X/t/Y range field it commits the value and renders |
| `Enter` | Plot expressions or title field | `renderPlotCell(row)` (`onAccepted`) |
| `Ctrl+Space` | Math editor | Open full completion dropdown |
| `Tab` | Math editor | Accept inline ghost completion |
| `Tab` / `Enter` | Open completion popup | Accept selected candidate |
| `Down` / `Up` | Open completion popup | Move selection (wraps) |
| `Esc` | Editors | Close popup, else dismiss ghost text; otherwise falls through to the window interrupt action |
| `F1` | Math editor / completion popup | Look up the selected candidate, else the symbol/enclosing function at the cursor, in the Reference view |
| `Tab` | Notebook Settings preamble | Move focus forward (`EditorFocus.move(editor, event, true)`) |
| `Shift+Tab` | Math, Plot raw-script, Markdown, and LaTeX editors | Move focus backward (`EditorFocus.move(..., false)`) |
| `Ctrl+Tab` | Math, Plot raw-script, Markdown, and LaTeX editors | Move focus forward out of the editor (`EditorFocus.move(..., false)`) |
| `Ctrl+Z` / `Ctrl+Shift+Z` | All editors | Document undo/redo |
| `Ctrl+V` | Image card body | Paste image from clipboard |

`Ctrl+Shift+Enter` appears in *tooltips* (e.g. `"Evaluate all Math and Plot cells
(Ctrl+Shift+Enter)"`); the action itself is registered with the equivalent Qt key name
`Ctrl+Shift+Return`.

### 10.3 `EditorFocus.js`

```js
.pragma library

function move(editor, event, navigateOnTab) {
    if (event.key !== Qt.Key_Tab && event.key !== Qt.Key_Backtab) return false

    const modifiers = event.modifiers
    if (modifiers & (Qt.AltModifier | Qt.MetaModifier)) return false
    const backwards = event.key === Qt.Key_Backtab || Boolean(modifiers & Qt.ShiftModifier)
    if (!backwards && !navigateOnTab && !(modifiers & Qt.ControlModifier)) return false

    const next = editor.nextItemInFocusChain(!backwards)
    if (next && next !== editor) {
        next.forceActiveFocus(backwards ? Qt.BacktabFocusReason : Qt.TabFocusReason)
    }
    event.accepted = true
    return true
}
```

Rules encoded there, which every caller relies on:

- **Plain `Tab` inside a cell editor is editing input, not navigation** — `navigateOnTab = false`
  plus no `Ctrl` means the function returns `false` without consuming the event, so Tab reaches
  the `TextArea` (indentation or completion acceptance). `NotebookConfigDialog` passes `true` so
  Tab leaves the preamble editor.
- **`Shift+Tab` and `Backtab` always navigate backward**, even with `navigateOnTab = false`.
- **`Ctrl+Tab` navigates forward** when `navigateOnTab = false`; with `navigateOnTab = true`, a
  bare `Tab` navigates forward.
- **`Alt` and `Meta` are never intercepted**, so desktop shortcuts keep working.
- Navigation uses `nextItemInFocusChain(!backwards)` and `forceActiveFocus()` with the correct
  focus reason; the event is consumed and the function returns `true`.

Callers: `MathCellCard` (`EditorFocus.move(mathEditor, event, false)` before any key handling),
`PlotCellCard` (`rawScriptEditor`), `MarkdownCellCard` (`mdEditor`), `LatexCellCard`
(`latexEditor`), `NotebookConfigDialog` (`preambleEditor`, `true`). Because the call is the first
statement in `Keys.onPressed`, Tab handling wins over popup/ghost handling only where intended.

### 10.4 Focus and active-cell rules

- `NotebookPage.activeCellId` is the *stable cell ID* of the card that last activated. Math
  updates it from `onFocusedEditorChanged`, the others from their `onActivated` signals.
- `activeEditorItem` is only set by Math (the one card that exposes its editor item).
  `insertIntoActiveCell()` therefore prefers a live `activeEditorItem` with `insert()`, then
  appends to an expanded active Math cell, and only then creates a new Math cell.
- Collapsing the active cell clears `activeEditorItem`; row removal or model reset clears a stale
  `activeCellId` via `clearMissingActiveCell()`.
- After insertion, `pendingFocusCellId` is consumed by `Loader.onLoaded` (or the `Qt.callLater`
  block in `insertCellOfType`) and `focusPrimaryEditor()` runs:
  Math → editor; Plot → raw script editor in `script` mode, else expressions field; Markdown →
  editor only while `cellEditing`; LaTeX → editor unless collapsed; Image → body `FocusScope`
  unless collapsed.
- `Main.runExampleInNotebook` / `runPlotExampleInNotebook` and `scrollToCell` scroll with
  `ListView.Contain` so the target card is fully visible before focus/selection is applied.
- The Inspector target is independent: `Workspace.inspectorCellId` (plus
  `findInspectableRow()`'s fallback) decides what the Inspector edits. Selecting a card does not
  change the target unless the card (or the page for Plot/Image insertion) calls
  `Workspace.setInspectorCellId` / `openCellInInspector`.

---

## 11. Context Menus and i18n Conventions

### 11.1 Context menus

The only true context menu in the QML layer is the dock-tab menu in `DockPanel.qml`
(**Move Tab Left**, **Move Tab Right**, **Move to Right/Left Panel**, **Hide <View>**). The
application menu bar and its submenus are described in §4.2.

Related per-item affordances that are not context menus: the completion row's
**Open in Reference (F1)** button, Symbols/Reference **Inspect in Reference panel** buttons,
Reference example **Insert** / **Try** buttons, and the image card's file actions.

### 11.2 i18n conventions

- Every user-facing string is wrapped in `i18n()`; plural counts use `i18np()`
  (`ReferenceView`: `i18np("%1 topic", "%1 topics", count)`). `i18nc("@title", …)` appears only in
  `main.cpp` for the application name.
- Placeholders are positional: `i18n("%1 × %2 px", w, h)`, `i18n("Maxima: %1", status)`,
  `i18n("Hide %1", viewTitle)`, `i18n("Image (*.%1)", suffix)`.
- Menus use `&` for mnemonics and `&&` for a literal ampersand. **Variables && &Symbols** and
  **Apply && Plot** are the two places this matters; keep both ampersands when editing.
- Mnemonics are unique within each English menu, not globally (e.g. `&N` is *New Notebook* in
  File and *Notebook Settings* in Notebook).
- Do **not** translate: the dirty marker `"• "`, the em dash separator in the window title
  (`i18n("SMaxPlus")` is translated, the punctuation is not), completion kind badges
  (`fn`, `const`, `var`, `kw`, `sym`), the ghost-accept hint `"Tab ⇥"`, math placeholder examples
  (`sin(x), cos(x)`, `sin(sqrt(x^2+y^2))/sqrt(x^2+y^2)`), and numeric literals.
- Accessibility strings are translated too (`i18n("Drag to move cell")`,
  `i18n("Close notebook %1", title)`, `i18n("%1 (unsaved changes)", title)`,
  `i18n("Math cell input")`, etc.), and icon-only buttons normally set
  `Accessible.name: Controls.ToolTip.text` so the tooltip and the accessible name cannot drift.
- Tooltips that advertise shortcuts embed the shortcut in the translated string
  (`i18n("Evaluate cell (Shift+Enter)")`, `i18n("Insert Math cell (Ctrl+Shift+M)")`); when a
  shortcut changes, update the menu `shortcut`, the `GuidePage` text, and every such tooltip.

### 11.3 Accessibility names

Icon-only controls set `Accessible.name: Controls.ToolTip.text`; the table lists the names that
are written out separately or that carry state, so they can be checked when changing the UI.

| Element | `Accessible.name` |
| --- | --- |
| Notebook tab | `<title>` or `i18n("%1 (unsaved changes)", title)` |
| Tab close button | `i18n("Close notebook %1", title)` |
| New-notebook / notebook-settings header buttons | their tooltips (`"New Notebook (Ctrl+N)"`, `"Notebook Settings (Ctrl+Shift+,)"`) |
| MCP status button | `i18n("MCP: %1", McpServer.statusText)`; tooltip adds `" (open settings)"` |
| Maxima status dot | `i18n("Maxima: %1", document.sessionStatus)` |
| Cell chevron | **Expand cell** / **Collapse cell** (Plot actions: **Expand plot** / **Collapse plot**) |
| Cell move/insert/delete buttons | **Move cell up**, **Move cell down**, **Insert Math cell below**, **Delete cell** |
| Cell drag grip | `Accessible.role: Accessible.Button`, **Drag to move cell** |
| Card editors | **Math cell input**, **Gnuplot script editor**, **Markdown cell input**, **LaTeX cell input** |
| Notebook preamble editor | **Custom LaTeX Preamble** |
| Dock hide-panel button | **Hide Left Panel** / **Hide Right Panel** |
| Inspector scroll toggle | **Gnuplot Script** |
| Reference back / insert buttons | **Back to reference list**, **Insert into active Math cell**, **Inspect in Reference panel** |
| Settings / MCP diagnostics | Labels and status text are read-only text; the status icon has no separate name — [NEEDS REVIEW: consider adding an accessible description to the read-only MCP status row.] |

---

## 12. Responsive Layout Rules

The UI is designed for a desktop window that can be narrowed until both dock panels are open.

| Area | Rule (source) |
| --- | --- |
| Window | Default `gridUnit * 80 × 48`; minimum `gridUnit * 36 × 24` (`Main.qml`) |
| Split view | Left panel min 12 gu / max `max(18 gu, 45 %)`; notebook min 20 gu; right panel min 13 gu / max `max(20 gu, 48 %)`; 5 px handle |
| Card width | `min(page width, gridUnit * 58)`, centered (`NotebookPage.qml`) |
| Stable width | `stableCardWidth = min(max(0, pageWidth - 2*largeSpacing), 58 gu)`; every plot/image height is derived from it, never from the possibly-scrollbar-shrunk width |
| Plot toolbar | One row while `leading + trailing + spacing <= width`; otherwise the trailing group wraps below; controls share `controlHeight` and `groupSpacing` (`PlotToolbar.qml`, tested by `tst_plottoolbar`) |
| Plot preview (card) | Height `clamp(stableCardWidth * (plotHeight / plotWidth), 10 gu, 32 gu)` for captured plots, 34 gu for Plot cells |
| Inspector preview | Height `clamp(inspectorWidth * ratio, 10 gu, 22 gu)` |
| Dock tabs | Horizontal `Flickable`; scrollbar lane added only while the row overflows; wheel scrolls horizontally |
| Reference categories | Same flickable + scrollbar-lane pattern |
| Notebook footer | `Flow` wraps; `onPositioningComplete` centers each resulting row |
| Image preview | Width from `stableCardWidth`; `widthPercent` 10–100 or natural width capped to available width; height reserved from width; 2048 px raster cap; SVG 2× source |
| Completion popup | Width clamped to the editor/card; height clamped to 11 gu and the space above/below; opens above the cursor when below is tighter |
| Page actions | Kirigami action toolbar; icon-only hints and tooltips; no fixed widths |
| Cards | `ListView` with spacing `largeSpacing`; no horizontal scroll; long text elides (headers) or wraps (editors, Markdown, captions) |

[NEEDS REVIEW: the exact breakpoint behavior of Kirigami's page action toolbar in very narrow
windows is style-dependent and is not asserted by tests; the statements above cover only what the
QML sets explicitly.]

---

## 13. Key Data Flows & Dependencies

Dependency direction is one-way: `src/qml` → (`WorkspaceManager`, `NotebookDocument`,
`CellModel`, `AppSettings`, `MaximaReference`, `McpServer`) → `src/app` → `src/engine` /
`src/math`. QML includes no engine headers.

| Flow | Path |
| --- | --- |
| **Startup** | `main.cpp` → context properties + type registration → `Main.qml` → `Component.onCompleted` pushes Kirigami colors into `WorkspaceManager::updateBreezeTheme()` → documents re-render Breeze plots |
| **Tab switch** | tab click → `Workspace.currentIndex` → `currentDocument` changes → `NotebookPage.document` changes → `onDocumentChanged` clears active cell/editor/pending focus; cards re-bind |
| **Insert cell** | menu/action/footer → `NotebookPage.insertCellOfType` → `document.addMathCell/…` → new stable ID → `pendingFocusCellId` → Loader creates the card → `focusPrimaryEditor()` |
| **Edit text** | editor `onTextChanged` → `cells.updateInput` → `CellModel` → document undo coalescing → `cellInput` role → other bindings (summary, outline) |
| **Evaluate** | `Shift+Enter` → `document.evaluateCell(row)` → `MaximaSession` → `MaximaEvalResult` → model output roles → Math card switches to the chosen view; captured plot script → `GnuplotEngine` → `capturedPlotSvgPath` + revision → card image |
| **Plot** | Plot card/Inspector → `cells.updatePlotField` → `document.renderPlotCell` → Gnuplot SVG → `plotSvgPath` + `plotRevision` → card/Inspector images |
| **Inspector** | card **Inspector** / activation → `Workspace.setInspectorCellId` → `openCellInInspector` emits `inspectorRequested` → `Main` calls `showAndFocusView("inspector")` → `DockPanel` instantiates `InspectorView` with `cellId` → `targetRow`/`targetCell` → fields |
| **Extract** | Math card/Inspector → `extractMaximaPlotToCell(mathRow)` → new bound Plot cell ID → `openCellInInspector` / `jumpToCell` → Math card shows the linked badge |
| **Reference** | F1 / `? topic` / Symbols button → `Workspace.openReference(query, exact)` → `referenceRequested` → `Main.showAndFocusView("reference")` → `ReferenceView.applyWorkspaceRequest()` consumes it → `MaximaRef.searchReference` / `lookupEntry` / `fetchManualEntry` |
| **Snippet insertion** | Palette/Symbols/Reference → `DockPanel.insertSnippet` → `Main.requestInsertSnippet` → `NotebookPage.insertIntoActiveCell` → focused editor, expanded Math cell, or new Math cell |
| **Dock layout** | tab click/menu/drag/drop → `DockPanel` signals → `Main` → `AppSettings` (`active*View`, `toggleView`, `moveViewToPanel`) → `visible*PanelViews` / panel visibility → `SplitView` children and menu check state |
| **Save / export** | menu/dialog → `Workspace.saveDocumentAs` / `exportCurrentNotebook` / `exportCellPlotUrl` → `NotebookSerializer` / `NotebookExporter` / `GnuplotEngine`; completion surfaces through `Workspace.notificationText` or a launcher dialog |
| **Settings** | `SettingsDialog` control → `AppSettings` setter → `save()` + signal → QML bindings (`editorFontSize`, plot defaults, availability, panel lists) update live |
| **MCP status** | `McpServer` property changes → `statusChanged` → dot color, tooltip, `Accessible.name`, and Settings status text |

Theme flow and color-scheme application are described in [SETTINGS.md](SETTINGS.md) §6 and are not
repeated here.

---

## 14. Verified Usage Example

### 14.1 `PlotToolbar` as used in `PlotCellCard` (excerpted)

This is an **excerpt** (elisions marked `…`) of the real plot-action toolbar in
[`src/qml/PlotCellCard.qml`](../../src/qml/PlotCellCard.qml), lines around the `PlotToolbar { id:
plotActions … }` block. It shows the contract every caller follows: `leadingContent` and
`trailingContent` are `Component`s whose root is a `Flow` with `spacing: <toolbar>.groupSpacing`,
every control sets `height: <toolbar>.controlHeight`, and the leading label sizes itself from
`leadingAvailableWidth`.

```qml
PlotToolbar {
    id: plotActions
    Layout.fillWidth: true
    Layout.minimumWidth: 0
    leadingContent: Component {
        Flow {
            spacing: plotActions.groupSpacing

            Controls.ToolButton {
                height: plotActions.controlHeight
                icon.name: card.plotCollapsed ? "go-next" : "go-down"
                display: Controls.AbstractButton.IconOnly
                Accessible.name: Controls.ToolTip.text
                Controls.ToolTip.visible: hovered || activeFocus
                Controls.ToolTip.text: card.plotCollapsed ? i18n("Expand plot") : i18n("Collapse plot")
                onClicked: card.document.cells.updatePlotField(card.cellRow, "collapsed", !card.plotCollapsed)
            }
            Controls.ToolButton {
                height: plotActions.controlHeight
                icon.name: "zoom-in"
                enabled: card.plotMode !== "script"
                Accessible.name: Controls.ToolTip.text
                Controls.ToolTip.visible: hovered || activeFocus
                Controls.ToolTip.text: i18n("Zoom in")
                onClicked: card.document.zoomPlotCell(card.cellRow, 0.7)
            }
            …
        }
    }
    trailingContent: Component {
        Flow {
            spacing: plotActions.groupSpacing

            Controls.ToolButton {
                height: plotActions.controlHeight
                icon.name: "code-context"
                checkable: true
                checked: card.showGeneratedScript
                text: i18n("Script")
                display: Controls.AbstractButton.TextBesideIcon
                font: Kirigami.Theme.smallFont
                onClicked: card.showGeneratedScript = !card.showGeneratedScript
            }
            Controls.ToolButton {
                height: plotActions.controlHeight
                icon.name: "document-export"
                text: i18n("SVG")
                display: Controls.AbstractButton.TextBesideIcon
                font: Kirigami.Theme.smallFont
                enabled: AppSettings.gnuplotAvailable
                onClicked: card.requestExportPlot(card.cellRow, "svg")
            }
            …
        }
    }
}
```

What this verifies against the implementation: the control height is shared, the two groups wrap
when they do not fit, `SVG`/`PNG` are disabled without Gnuplot, the plot-collapse chevron writes
`plotCollapsed` through `updatePlotField`, and export requests are emitted as a card signal that
`NotebookPage` forwards to `Main.triggerExportPlot`.

### 14.2 Card instantiation contract (excerpted)

This is the exact shape used by `NotebookPage.qml`'s `plotCellComponent` (elided), and the same
required-property set is instantiated by `tests/tst_plottoolbar.cpp`
(`rangeFieldShiftEnterRendersPlot`):

```qml
PlotCellCard {
    document: page.document
    cellRow: cellWrapper.index
    cellId: cellWrapper.cellId
    plotMode: cellWrapper.plotMode
    plotExpressions: cellWrapper.plotExpressions
    …
    boundMathCellId: cellWrapper.boundMathCellId
    boundAutoUpdate: cellWrapper.boundAutoUpdate
    boundPlotScript: cellWrapper.boundPlotScript
    stableCardWidth: page.stableCardWidth
    isActive: page.activeCellId === cellWrapper.cellId
    onActivated: {
        page.activeCellId = cellWrapper.cellId
        Workspace.setInspectorCellId(cellWrapper.cellId)
    }
    onRequestExportPlot: (row, fmt) => page.requestExportPlot(row, fmt)
    onJumpToCell: (targetId) => {
        if (!page.document) return
        const r = page.document.cells.rowOfId(targetId)
        if (r >= 0) {
            page.scrollToCell(r)
        }
    }
}
```

The test does not go through `NotebookPage`; it supplies the same required properties and a
`NotebookDocument` context property (`testDoc`), which is why those properties must stay
`required` and cannot silently gain a dependency on `Workspace` at construction time.

---

## 15. Source Map

| File | Key symbols for navigation |
| --- | --- |
| [`src/main.cpp`](../../src/main.cpp) | context properties, `qmlRegisterType` / `qmlRegisterUncreatableType`, `loadFromModule` |
| [`src/qml/Main.qml`](../../src/qml/Main.qml) | `root` window properties, menu actions, `header`, `mainSplitView`, `leftDockPanel`, `rightDockPanel`, `syncThemeToBackend()`, unsaved-close queue, `FileDialog`s |
| [`src/qml/NotebookPage.qml`](../../src/qml/NotebookPage.qml) | `stableCardWidth`, `insertCellOfType()`, `insertIntoActiveCell()`, `scrollToCell()`, delegate roles, `cellLoader`, footer `Flow` |
| [`src/qml/MathCellCard.qml`](../../src/qml/MathCellCard.qml) | `refreshEditorAssistanceNow()`, `acceptCompletion()`, `completionPopup`, output `Flickable`s, `capturedPlotActions` |
| [`src/qml/PlotCellCard.qml`](../../src/qml/PlotCellCard.qml) | `modeIds`/`modeLabels`, `syncRangeFields()`, bound banner, `plotActions`, `plotSvgImage` |
| [`src/qml/PlotToolbar.qml`](../../src/qml/PlotToolbar.qml) | `groupsFit`, `controlHeight`, `leadingAvailableWidth`, `contentNaturalWidth()` |
| [`src/qml/MarkdownCellCard.qml`](../../src/qml/MarkdownCellCard.qml) | render/edit toggle, `mdEditor` |
| [`src/qml/LatexCellCard.qml`](../../src/qml/LatexCellCard.qml) | `renderCell()`, SVG and fallback Flickables, fallback note |
| [`src/qml/ImageCellCard.qml`](../../src/qml/ImageCellCard.qml) | image picker signals, `DropArea`, `imageContainer` sizing, `isLargeEmbedded` |
| [`src/qml/CellDragHandle.qml`](../../src/qml/CellDragHandle.qml) | `findList()`, `updateTarget()`, auto-scroll `Timer` |
| [`src/qml/CellTitleEditor.qml`](../../src/qml/CellTitleEditor.qml) | `startEditing()`, `commitEdit()`, `cancelEdit()`, `activated()` |
| [`src/qml/DockPanel.qml`](../../src/qml/DockPanel.qml) | `viewTitle()`, `viewIcon()`, `tabFlick`, `tabStripDropArea`, `panelDropArea`, `dragChipComponent`, `viewLoader` |
| [`src/qml/PaletteView.qml`](../../src/qml/PaletteView.qml) | `insertSnippet` and the three `Repeater` models |
| [`src/qml/OutlineView.qml`](../../src/qml/OutlineView.qml) | delegate `cellSummary` and `selectCell` |
| [`src/qml/InspectorView.qml`](../../src/qml/InspectorView.qml) | `targetRow`, `targetCell`, `applyAndRender()`, `syncFieldsFromModel()`, image/plot sections |
| [`src/qml/SymbolsView.qml`](../../src/qml/SymbolsView.qml) | `document.variables`, `document.functions` |
| [`src/qml/ReferenceView.qml`](../../src/qml/ReferenceView.qml) | `applyWorkspaceRequest()`, `openTopic()`, `insertTextForEntry()`, manual block components |
| [`src/qml/GuidePage.qml`](../../src/qml/GuidePage.qml) | `initialTab`, `tryExample`, `tryPlotExample` |
| [`src/qml/SettingsDialog.qml`](../../src/qml/SettingsDialog.qml) | `Kirigami.FormLayout` sections and footer actions |
| [`src/qml/NotebookConfigDialog.qml`](../../src/qml/NotebookConfigDialog.qml) | `onAboutToShow`, `onAccepted`, preamble `EditorFocus.move(..., true)` |
| [`src/qml/EditorFocus.js`](../../src/qml/EditorFocus.js) | `move(editor, event, navigateOnTab)`, `syncTextPreservingCursor(editor, value)` |
| [`src/qml/IconToolButton.qml`](../../src/qml/IconToolButton.qml) | shared icon-only `ToolButton` with `tooltipText` bound to `Accessible.name` and `ToolTip` |
| [`src/qml/CodeEditorBox.qml`](../../src/qml/CodeEditorBox.qml) | shared syntax-highlighted `TextArea` frame with `EditorFocus` and Shift+Enter signal |
| [`src/qml/CellCardFrame.qml`](../../src/qml/CellCardFrame.qml) | shared `AbstractCard`, accent rail, collapse toggle, title/page/drag/move/delete header |
| [`src/qml/PlotHelpers.js`](../../src/qml/PlotHelpers.js) | `effectiveStyle()`, `canvasColor()` |
| [`src/qml/PlotSvgCanvas.qml`](../../src/qml/PlotSvgCanvas.qml) | shared debounced SVG `Image` with `PlotTraceOverlay` |
| [`src/qml/ImageFileDialogs.qml`](../../src/qml/ImageFileDialogs.qml) | lazy `Loader`-wrapped Open, Link-Save, and Export `FileDialog`s |
| [`tests/tst_plottoolbar.cpp`](../../tests/tst_plottoolbar.cpp) | responsive toolbar assertions; `PlotCellCard` instantiation and range-field `Shift+Enter` |
| [`tests/tst_notebookio.cpp`](../../tests/tst_notebookio.cpp) | dock-layout defaults/migration and `AppSettings` behavior relied on by `Main`/`DockPanel` |

## 16. Related Documents

- [ARCHITECTURE.md](ARCHITECTURE.md) — subsystems, diagrams, and the §5 UI overview.
- [BUILDING.md](BUILDING.md) — build/test commands and manual UI checks.
- [DATA_MODEL.md](DATA_MODEL.md) — `CellType`, `PlotSpec`, `NotebookCell`, model roles, undo.
- [WORKSPACE.md](WORKSPACE.md) — tabs, save/open/export, clipboard, notifications, theme push.
- [SETTINGS.md](SETTINGS.md) — every persisted preference, dock-layout invariants, UI integration.
- [MCP.md](MCP.md) — the server whose status the tab strip and Settings surface.
- [../GLOSSARY.md](../GLOSSARY.md) — canonical names for cells, plots, dock views, and Inspector.
- [`../src/qml/GuidePage.qml`](../../src/qml/GuidePage.qml) — the user-facing shortcut and feature
  guide; keep it in sync with this document.
