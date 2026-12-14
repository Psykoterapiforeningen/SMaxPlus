# SMaxPlus Glossary

Canonical vocabulary for the SMaxPlus codebase and user interface.

---

## 1. Purpose & Responsibility

This glossary fixes the meaning of recurring SMaxPlus terms so that source code, tests,
documentation, and UI strings describe the same concepts with the same words. It is the
reference for *what a term means*, not for *how the application is built*: for the
high-level architecture, subsystem diagram, CI, and build layout, see
[ARCHITECTURE.md](developer/ARCHITECTURE.md) and [BUILDING.md](developer/BUILDING.md).

Two rules follow from that split:

- **Code spellings are canonical.** Identifiers such as `CellType::Plot`, `PlotSpec`,
  `boundMathCellId`, or `breeze_light` are the authoritative names. UI labels are
  translations of them and may differ (for example, the menu says **Gnuplot Cell** while
  the model says `CellType::Plot`). Where they differ, both are listed below with the
  file that defines each.
- **Do not invent synonyms.** If a new term is needed, add it here first and then use it
  consistently in code, tests, UI strings, and the other developer documents.

Labels shown in this document are the English source strings. All user-facing strings
are wrapped in `i18n()` / `i18nc()` in the code, so other locales may translate them.

---

## 2. Document & Workspace Terms

| Term | Definition | Source |
| --- | --- | --- |
| **Notebook** | One open document: an ordered list of cells plus export settings and one Maxima session. Represented by `NotebookDocument`; shown as a tab. | `../src/app/NotebookDocument.h` |
| **Notebook tab** | The header `TabButton` for one open notebook in the tab strip. Selecting it makes that document current. | `../src/qml/Main.qml` (Row 2) |
| **Current notebook** | The document returned by `WorkspaceManager::currentDocument`, i.e. the tab at `currentIndex`. All menu actions and cell edits target it. | `../src/qml/Main.qml`, `../src/app/WorkspaceManager.h` |
| **Workspace** | The `WorkspaceManager` singleton exposed to QML as `Workspace`. Owns all open notebooks, tab order, save/open/export actions, clipboard copies, notifications, and theme propagation. | `../src/app/WorkspaceManager.h`, `../src/main.cpp` |
| **Welcome Notebook** | The sample notebook created when SMaxPlus starts with no `.smax` file argument. Not a distinct type; it is a normal `NotebookDocument`. | `../src/app/WorkspaceManager.cpp` (`createWelcomeNotebook`), `../src/main.cpp` |
| **Notebook ID** | A per-process UUID identifying a `NotebookDocument` for the lifetime of the tab. Exposed read-only as `NotebookDocument::id()`. It is **not** stored in the `.smax` file, so it changes when a notebook is reopened. MCP tools address it as `notebook_id`. | `../src/app/NotebookDocument.cpp` (constructor), `../src/app/NotebookSerializer.cpp`, `../src/mcp/McpTools.cpp` |
| **`.smax` file** | The native notebook file: indented JSON with root `format` `"dk.insanitysmp.smaxplus.notebook"` and `version` `2`; `pages` holds the ordered page objects, and legacy v1 files with a top-level `cells` array still load as one page. | `../src/app/NotebookSerializer.cpp` |
| **Serialized notebook** | The in-memory result of reading a `.smax` file: `SerializedNotebook { title, latexPreamble, exportOptions, activePageId, pages }`, where each `SerializedPage` has `id`, `title`, and `cells`. `allCells()` flattens all pages. | `../src/app/NotebookSerializer.h` |
| **Inspector target** | The cell the Inspector is showing, tracked by stable cell ID as `WorkspaceManager::inspectorCellId` (`inspectorCellId` in QML). Written by `setInspectorCellId()` / `openCellInInspector()`; not the same as the keyboard-focused cell. | `../src/app/WorkspaceManager.h` |

---

## 3. Cell Terms

### 3.1 Cell, CellType, NotebookCell

| Term | Definition | Source |
| --- | --- | --- |
| **Cell** | One block in a notebook: an input plus its state, outputs, and view settings. Stored as `struct NotebookCell`. | `../src/app/CellModel.h` |
| **`CellType`** | The six-value enum that classifies a cell. Numeric values are part of the model API (`cellType` role) and are used by QML comparisons; `Lua = 5` was appended without renumbering `0..4`. | `../src/app/CellModel.h` |
| **Math cell** | `CellType::Math` (`0`). Holds Maxima input and the last evaluation result. | `../src/app/CellModel.h` |
| **Plot cell** | `CellType::Plot` (`1`). Holds a `PlotSpec` and rendered Gnuplot output. **Canonical term in code, `ARCHITECTURE.md`, and most UI.** | `../src/app/CellModel.h`, `developer/ARCHITECTURE.md` |
| **Gnuplot cell** | UI synonym for *Plot cell* used in the **Cell** menu (**Insert Gnuplot Cell**), the SMaxPlus guide (“Gnuplot Cells”), and the “linked Gnuplot cell” status. Same object; the enum value is `Plot`. | `../src/qml/Main.qml` (`Insert &Gnuplot Cell`), `../src/qml/GuidePage.qml` |
| **Markdown cell** | `CellType::Markdown` (`2`). Editable Markdown note; called **Markdown note** in the **Cell** menu and in the collapsed summary fallback. | `../src/app/CellModel.h`, `../src/qml/Main.qml` (`Insert Markdown &Note`) |
| **LaTeX cell** | `CellType::Latex` (`3`). LaTeX source rendered to SVG by `pdflatex` + `dvisvgm`, or by the built-in renderer on fallback. | `../src/app/CellModel.h` |
| **Image cell** | `CellType::Image` (`4`). Holds an `ImageSpec` and a runtime preview. | `../src/app/CellModel.h` |
| **Lua cell** | `CellType::Lua` (`5`). Lua 5.4 script evaluated by the document-owned `LuaSession`; publishes scalar globals, global function source, and `smax.set` values to the shared symbol registry. Output is plain text. | `../src/app/CellModel.h`, `../src/engine/LuaSession.h`, `../src/qml/LuaCellCard.qml` |
| **Lua cell file** | The `.lua` mirror of one Lua cell at `<AppLocalDataLocation>/lua-cells/<stem>-<key8>/<cellId>.lua`. Written only on request, deleted with the document, and swept at startup when its owner lock can be acquired. The directory survives restarts; the files never do. | `../src/app/LuaCellFileStore.h`, `../src/app/NotebookDocument.cpp` |
| **Lua diagnostic** | One problem reported for a Lua cell, carried on `NotebookCell::luaDiagnostics` and exposed to QML as the `luaDiagnostics` role (`{line, column, message}`; `column` is `0` when the producer reports only a line). Three producers share the type: `LuaSyntaxChecker` (always on), `LuaLinter` (luacheck), and `LuaLanguageClient` (lua-language-server). Runtime-only and never serialized. | `../src/engine/LuaSyntaxChecker.h`, `../src/app/CellModel.h` |
| **Lua linting** | The optional luacheck layer behind **Settings → Lua Tooling → Linting**. `LuaLinter` writes a generated `.luacheckrc` (`std = "lua54"`, `globals = {"smax"}`, `ignore = {"111", "112", "113"}` so notebook globals are not reported, and by default the 6xx formatting codes 611–614, 621, and 631), sends the cell over stdin, and accepts exit codes 0 and 1 only, so a tool failure reports nothing. Runs only on a cell whose syntax check passed. | `../src/engine/LuaLinter.h`, `../src/app/NotebookDocument.cpp` |
| **Lua language server** | The opt-in `lua-language-server` integration behind **Settings → Lua Tooling → Language server**. `LuaLanguageClient` opens each cell as an unsaved synthetic document, waits for `textDocument/publishDiagnostics`, and degrades silently to the other layers when anything fails. The server needs a workspace before it reports anything, so the cells get a synthetic root of their own (`<data>/lua-lsp`) with a `.luarc.json` that declares the `smax` global, Lua 5.4, and (by default) disables style/formatting diagnostics such as `lowercase-global` and `trailing-space`; keeping it apart from the cell-file folder stops a file on disk from shadowing the text sent for a cell. The **Formatting warnings** toggle controls both layers' style suppression. | `../src/engine/LuaLanguageClient.h` |
| **Managed tool folder** | `<AppLocalDataLocation>/tools/<tool>/bin/`, where `ToolPackageInstaller` puts a tool the package manager does not provide. `AppSettings::resolveExecutable()` looks there after a path typed into Settings and before `PATH`, and Settings shows the folder as **Download folder**. A downloaded tool is pinned by version, byte count, and SHA-256. | `../src/app/ToolPackageInstaller.h`, `../src/app/AppSettings.cpp` |
| **Problems block** | The `luaSyntaxBox` area under a Lua cell editor that lists up to three **Lua diagnostics** as `Line N: message` or `Line N, column M: message`, alongside the card's error icon and red accent rail. | `../src/qml/LuaCellCard.qml` |
| **Cell ID** | A UUID string (`QUuid::…toString(QUuid::WithoutBraces)`) uniquely identifying a cell. Stable across insert, move, and delete of other cells; persisted as the cell's `id` in `.smax` and regenerated on load if missing. MCP tools address it as `cell_id`. | `../src/app/CellModel.cpp` (`createDefaultCell`, `insertCell`), `../src/app/NotebookSerializer.cpp` |
| **Cell row** | The 0-based index in `CellModel`. QML and MCP-facing document methods take rows for positional operations; rows shift when cells are inserted or moved, IDs do not. Convert with `indexOfId()` / `rowOfId()`. | `../src/app/CellModel.h` |
| **Cell title** | Optional user-set label stored in `NotebookCell::title`. Shown in the cell header (expanded and collapsed) and in the Document Outline. When empty or whitespace-only, the **cell summary** fallback is used. Distinct from a Plot cell's Gnuplot canvas `plot.title`. | `../src/app/CellModel.h`, `../src/qml/CellTitleEditor.qml` |
| **Cell summary** | The one-line text shown in the cell header and the Document Outline. A custom **cell title** wins; otherwise plot title or expressions, image caption or filename, or the first input line (Markdown heading markers stripped), truncated to 42 characters. | `../src/app/CellModel.cpp` (`SummaryRole`) |
| **Cell collapse** | Hiding a whole cell down to its header (`NotebookCell::collapsed`). Distinct from **plot collapse**. | `../src/app/CellModel.h`, `../src/qml/MathCellCard.qml` |
| **Plot collapse** | Hiding only the rendered plot image while keeping inputs and controls visible (`NotebookCell::plotCollapsed`). Applies to Plot cells and captured Maxima plots. | `../src/app/CellModel.h`, `../src/qml/GuidePage.qml` |
| **Execution count** | Per-Math-cell and per-Lua-cell number assigned when an evaluation completes and displayed as `[N]` / `[LN]`. Exposed as `executionCount`; the Maxima counter restarts with the session, the Lua counter with `LuaSession::restart()`. | `../src/app/CellModel.h`, `../src/engine/MaximaSession.cpp`, `../src/engine/LuaSession.cpp`, `../src/qml/MathCellCard.qml`, `../src/qml/LuaCellCard.qml` |

### 3.2 `NotebookCell` fields (canonical state names)

| Field | Meaning | Default |
| --- | --- | --- |
| `id` | Cell ID (UUID string). | empty until inserted |
| `type` | `CellType`. | `CellType::Math` |
| `title` | Optional user-set cell title; falls back to the cell summary when empty. | empty |
| `input` | Cell source text. | empty |
| `executionCount` / `busy` | Math or Lua evaluation counter / in-flight flag. | `0` / `false` |
| `outputLatex`, `outputLinear`, `output2D` | Cached text forms of the last result. | empty |
| `errorMessage` | Last Maxima or Lua error for the cell. | empty |
| `luaOutput`, `luaHasValue` | Plain-text Lua output and whether the last Lua evaluation produced output or a return value. | empty / `false` |
| `luaDiagnostics` | Problems reported for the cell — syntax, luacheck, and language server — as a list of `{line, column, message}` maps. Cleared whenever the input changes. | empty |
| `outputViewMode` | Selected output view; see §4. | `"math2d"` |
| `capturedPlotScript` | Maxima-generated `.gp` script captured inline (see **captured plot**). | empty |
| `capturedPlotGeneratedScript`, `capturedPlotSvgPath`, `capturedPlotError`, `capturedPlotRevision` | Restyled script, rendered SVG path, error, and render generation. | empty / `0` |
| `plot` | `PlotSpec`, used by Plot cells and as overrides for captured Maxima plots. | see §5 |
| `plotSvgPath`, `plotGeneratedScript`, `plotError`, `plotBusy`, `plotRevision` | Plot render state. | empty / `false` / `0` |
| `plotCollapsed` | Plot-image collapse state. | `false` |
| `boundMathCellId` | Non-empty on a **bound** Plot cell; the Math cell it follows. | empty |
| `boundAutoUpdate` | Whether a bound plot re-renders on Math evaluation. | `true` |
| `boundPlotScript` | Last captured Maxima plot script used by the bound Plot cell. | empty |
| `plotCustomFields` | Plot fields the user edited; preserved during Maxima metadata sync. | empty |
| `editing` | Markdown/LaTeX editor visibility. | `false` |
| `latexSvgPath`, `latexError`, `latexBusy`, `latexRevision`, `latexFallback` | LaTeX render state; `latexFallback` marks native-renderer fallback. | empty / `false` |
| `image` | `ImageSpec`; see §6. | see §6 |
| `imagePreviewPath`, `imageError`, `imageRevision`, `imageNaturalWidth`, `imageNaturalHeight` | Runtime preview state. | empty / `0` |
| `collapsed` | Whole-cell collapse state. | `false` |

---

## 4. Math Output View Modes

The selected view is stored as `NotebookCell::outputViewMode` and defaults to
`AppSettings::defaultOutputView`.

| Canonical ID | UI label | What it shows |
| --- | --- | --- |
| `math2d` | **2D Math** | Native Qt renderer from Maxima `tex1()` output; falls back to 2D text when parsing fails. |
| `unicode2d` | **2D Text** | Maxima's 2D Unicode pretty-print (`output2D`). |
| `linear` | **Linear** | Maxima's linear/plain-text result (`outputLinear`). |
| `latex` | **LaTeX** | Raw LaTeX source (`outputLatex`) in a code view. |
| `maxima` | **Maxima** | The cell's plain Maxima input; also makes exports emit the Maxima code. |

Sources: `../src/app/AppSettings.h` (`defaultOutputView`), `../src/app/CellModel.h`
(`outputViewMode`), `../src/qml/MathCellCard.qml` (button labels),
`../src/qml/SettingsDialog.qml` (**Default math output**), `../src/qml/GuidePage.qml`.

Related terms:

- **Native 2D math renderer** — `LatexParser` + `MathFormulaRenderer` / `MathFormulaItem`
  (`src/math/`), the in-app typesetting path used by `math2d` and as the LaTeX fallback.
- **Output** — the cached result fields `outputLatex` / `outputLinear` / `output2D`.
- **Evaluate** — run the active Math cell (**Shift+Enter**); **Evaluate All** runs every
  cell sequentially through one FIFO queue.

---

## 5. Plot Terms

### 5.1 `PlotSpec`, modes, and rendering

| Term | Definition | Source |
| --- | --- | --- |
| **`PlotSpec`** | Plain struct holding a plot's mode, expressions, labels, ranges, grid/legend flags, samples, 3D view angles, per-plot size, editor/export styles, and raw script. Serialized as `plot` on Plot cells and as `capturedPlotConfig` on captured Math plots. | `../src/app/CellModel.h` |
| **Plot mode** | `PlotSpec::mode`: `plot2d`, `plot3d`, `parametric`, `polar`, or `script`. UI guide labels: **2D Plot**, **3D Surface**, **Parametric**, **Polar**, **Raw Gnuplot Script**. | `../src/app/CellModel.h`, `../src/qml/GuidePage.qml` |
| **Plot style** | `PlotSpec::style` (editor) or `exportStyle` (export). Explicit values: `breeze`, `breeze_light`, `breeze_dark`, `gnuplot`; sentinel `auto` follows the app default. UI labels: **System Theme**, **Light**, **Dark**, **Classic Gnuplot**. | `../src/app/CellModel.h`, `../src/app/AppSettings.h`, `../src/qml/SettingsDialog.qml`, `../src/qml/InspectorView.qml` |
| **Editor style** | The style used for the in-app preview (`PlotSpec::style`). App default: `AppSettings::defaultPlotStyle` = `"breeze"`. | `../src/app/NotebookDocument.cpp` (`resolvedThemeForPlot`), `../src/app/AppSettings.h` |
| **Export style** | The style used for SVG/PNG/PDF/report export (`PlotSpec::exportStyle`). App default: `AppSettings::defaultExportPlotStyle` = `"gnuplot"`. | `../src/app/NotebookDocument.cpp` (`resolvedThemeForPlotExport`), `../src/app/AppSettings.h` |
| **Effective style** | The explicit style after `auto` is resolved: `GnuplotEngine::resolvePlotStyle(plotStyle, appDefaultStyle)` returns `plotStyle` when it is one of the four explicit IDs, otherwise `appDefaultStyle` when that is a Breeze variant, otherwise `"gnuplot"`. | `../src/engine/GnuplotEngine.cpp` |
| **`GnuplotTheme`** | Resolved colors/font used to build a Gnuplot script: `background`, `foreground`, `gridColor`, `accentColor`, `fontFamily`, `fontSize`, `useBreezeStyle`, `formatSymbols`. Defaults: `#fcfcfc`, `#232629`, `#bdc3c7`, `#3daee9`, `"Noto Sans"`, `10`, `true`, `true`. | `../src/engine/GnuplotEngine.h` |
| **Plot configuration** | The Inspector section that edits `PlotSpec` fields; **Auto-update** re-renders on change, otherwise **Apply & Plot** commits. | `../src/qml/InspectorView.qml` |
| **Samples** | `PlotSpec::samples`, the curve sampling count (default `1000`). | `../src/app/CellModel.h` |
| **View angles** | `PlotSpec::viewRotX` / `viewRotZ`, the 3D rotation (defaults `60.0` / `30.0`). | `../src/app/CellModel.h` |

### 5.2 Captured, bound, and linked plots

| Term | Definition | Source |
| --- | --- | --- |
| **Captured plot** | A Maxima `plot2d` / `plot3d` / `contour_plot` result captured inline: Maxima writes `<temp>/maxima_plot.gp`, the session reads it into `MaximaEvalResult::capturedPlotScript`, and the cell stores it in `NotebookCell::capturedPlotScript`. The plot is restyled and rendered like a plot but remains part of the Math cell. | `../src/engine/MaximaSession.h`, `../src/app/NotebookDocument.h`, `developer/ARCHITECTURE.md` §4.4 |
| **Extract to Plot Cell** | Inspector/Math-cell action (`extractMaximaPlotToCell(int mathRow)`) that creates a **bound** Plot cell below the Math cell (or re-syncs the existing one) and returns that Plot cell's ID. | `../src/app/NotebookDocument.h`, `../src/qml/InspectorView.qml` |
| **Bound plot** / **Maxima-bound Plot cell** / **bound Plot cell** | A Plot cell whose `boundMathCellId` is non-empty. It follows the linked Math cell's captured script and preserves user-edited `plotCustomFields`. | `../src/app/CellModel.h`, `../src/app/NotebookDocument.cpp` (`applyMaximaMetadataToCell`) |
| **Linked Plot cell** | The same relationship seen from the Math cell: `LinkedPlotCellIdRole` (`linkedPlotCellId` in QML) returns the bound Plot cell's ID, or empty. UI shows **Focus Plot Cell** on the Math cell and **Focus Math Cell** on the Plot cell. | `../src/app/CellModel.cpp` (`LinkedPlotCellIdRole`), `../src/qml/MathCellCard.qml`, `../src/qml/PlotCellCard.qml` |
| **Auto-update (bound)** | `boundAutoUpdate`: re-render the bound Plot cell whenever the linked Math cell is re-evaluated. | `../src/app/CellModel.h`, `../src/qml/PlotCellCard.qml` |
| **Make Independent** | `unbindPlotCell(int row)`: clear `boundMathCellId`, keep the current script, and let the Plot cell be edited standalone. | `../src/app/NotebookDocument.h`, `../src/qml/PlotCellCard.qml` |
| **Maxima plot metadata** | Parsed facts about a captured plot (`MaximaPlotMetadata`: mode, expressions, labels, ranges, grid/legend, angles) used to seed or override a PlotSpec. | `../src/engine/GnuplotEngine.h` (`parseMaximaPlot`) |

---

## 6. Image Terms

| Term | Definition | Source |
| --- | --- | --- |
| **`ImageSpec`** | Plain struct describing an Image cell's bytes or link plus display settings. | `../src/app/CellModel.h` |
| **Embedded image** | `ImageSpec::embedded == true`: encoded bytes are stored in the `.smax` file (`image.data`). Default for new images. | `../src/app/CellModel.h`, `../src/app/NotebookSerializer.cpp` |
| **Linked image** | `ImageSpec::embedded == false`: `image.filePath` points to an external file, stored relative to the notebook when possible. UI: **Linked file**. | `../src/app/NotebookDocument.h` (`makeStoredImagePath`, `resolveImagePath`), `../src/qml/InspectorView.qml` |
| **Image caption** | Optional `ImageSpec::caption` shown below the image, in exports, and in the outline/summary. | `../src/app/CellModel.h` |
| **Width percent** | `ImageSpec::widthPercent`: `0` = auto/fit, otherwise `10..100` percent of the card/page width. | `../src/app/CellModel.h` |
| **Alignment** | `ImageSpec::alignment`: `"left"`, `"center"` (default), or `"right"`. | `../src/app/CellModel.h` |
| **Supported image formats** | `image/png`, `image/jpeg`, `image/svg+xml`, `image/webp`, `image/gif`, `image/bmp`. | `../src/app/NotebookDocument.cpp` (`isSupportedImageMimeType`) |
| **Image preview** | `NotebookCell::imagePreviewPath`, a runtime temp file for embedded bytes or the resolved absolute path for linked files. | `../src/app/CellModel.h` |

---

## 7. Maxima Session Terms

| Term | Definition | Source |
| --- | --- | --- |
| **Maxima session** | The long-lived `MaximaSession` owned by one `NotebookDocument`, running `maxima --very-quiet` in a `QProcess`. Keeps variables, functions, assumptions, and `%` history across cells in that notebook. Started on demand by evaluation and stopped when the document is destroyed. | `../src/engine/MaximaSession.h`, `../src/app/NotebookDocument.h` |
| **Maxima kernel** | UI synonym for *Maxima session* in the **Maxima** menu action **Restart Maxima Kernel** (`restartMaxima()`). | `../src/qml/Main.qml` |
| **`MaximaEvalResult`** | Result struct for one evaluation: `cellId`, `executionCount`, `success`, `latex`, `linear`, `pretty2D`, `errorMessage`, `capturedPlotScript`, `variables`, `functions`, `symbolsRefreshed`, `requestId`, `discoveredSymbols`. | `../src/engine/MaximaSession.h` |
| **Evaluation request ID** | Per-call token (`requestId`) used to match asynchronous results and to cancel or time out stale work; cell evaluations pass `cellId`, MCP ad-hoc evaluations use the `mcp-` prefix (`isExpressionRequestId`). | `../src/engine/MaximaSession.h`, `../src/app/NotebookDocument.h` |
| **Evaluate All** | Sequential evaluation of every cell using a FIFO `QQueue<PendingRequest>` so ordering and prompts stay deterministic. | `developer/ARCHITECTURE.md` §4.4, `../src/engine/MaximaSession.h` |
| **Interrupt** | `interruptMaxima()`: stops the running evaluation via `SIGINT` on Unix and leaves the session usable; UI shortcut **Esc**. | `../src/app/NotebookDocument.h`, `../src/qml/Main.qml` |
| **Restart** | `restartMaxima()`: replaces the session process and loses its symbols/history. UI: **Restart Maxima Kernel**. | `../src/app/NotebookDocument.h` |
| **Session status** | Human-readable state exposed as `sessionStatus` / `sessionStatus` badge: e.g. `Starting Maxima…`, `Maxima not found`, `Failed to start Maxima`, `Maxima crashed`, `Stopped`. | `../src/engine/MaximaSession.cpp`, `../src/app/NotebookDocument.cpp`, `../src/qml/Main.qml` |
| **Symbols** | User variables and functions extracted from the session (`variables`, `functions`, `sessionSymbols`), shown in the **Variables & Symbols** view. | `../src/app/NotebookDocument.h`, `../src/qml/Main.qml` |
| **`%` (previous output)** | Maxima's previous-result variable, preserved because each evaluation returns `__smax_r` from the top-level block. | `../src/engine/MaximaSession.cpp`, `../src/qml/GuidePage.qml` |

---

## 7A. Shared Symbol Terms

| Term | Definition | Source |
| --- | --- | --- |
| **Shared symbol registry** | Document-owned `SymbolRegistry` shared by every page of one notebook. Tracks each cell's owned symbol writes and exposes the active value per name using last-writer-wins revision order. | `../src/app/SymbolRegistry.h`, `../src/app/NotebookDocument.h` |
| **Symbol origin** | `SymbolOrigin::Maxima` or `SymbolOrigin::Lua`; serialized as `"maxima"` / `"lua"`. Used to quote Lua strings for Maxima and to clear only one engine's symbols on restart. | `../src/app/SymbolRegistry.h` |
| **Shared symbol** | A registry entry with `name`, canonical `value`, `origin`, `ownerCellId`, `revision`, `isString`, and `isFunction`. Lua global functions are stored as their canonical anonymous Lua source expression (`function(...) ... end`) with `isFunction = true`; closures capturing locals and ambiguous line windows are not published. Shown in **Symbols → Shared Symbols** and in the **Inspector** owned-symbols list. | `../src/app/SymbolRegistry.h` |
| **Placeholder (`${...}`)** | Math/Plot substitution syntax resolved before Maxima or Gnuplot sees the text. `\${...}` escapes it; unknown or malformed placeholders fail fast. Published Lua functions are called only as `${f(args)}`, evaluated in the Lua worker through the active registry entry, and replaced by their finite scalar result; `${f}` and `${f}(args)` are rejected. Math cells quote Lua strings and wrap negative Lua numbers for precedence. | `../src/app/SymbolRegistry.cpp` (`substituteMathPlaceholders`), `../src/app/NotebookDocument.cpp` |
| **`smax` Lua module** | Lua-side API: `smax.get(name)`, `smax.set(name, value)`, and `smax.origin(name)`. Numbers, booleans, strings, and functions can be set; published functions are reconstructed as callable Lua functions by `smax.get`. | `../src/engine/LuaSession.cpp` |

---

## 8. LaTeX Terms

| Term | Definition | Source |
| --- | --- | --- |
| **LaTeX cell** | See §3.1. Input is either bare display math or a full LaTeX fragment/environment. | `../src/app/CellModel.h` |
| **LaTeX preamble** | Per-notebook custom packages/macros stored as `latexPreamble` and prepended to generated documents. Editable in **Notebook Settings…**. | `../src/app/NotebookDocument.h`, `../src/qml/NotebookConfigDialog.qml` |
| **`LatexEngine`** | Asynchronous `pdflatex` + `dvisvgm` renderer that produces an SVG per LaTeX cell. | `../src/engine/LatexEngine.h` |
| **pdflatex active** | `AppSettings::latexPdflatexActive()` = `usePdflatex && latexAvailable()`; `latexAvailable()` requires both `pdflatex` and `dvisvgm` to resolve. | `../src/app/AppSettings.cpp` |
| **LaTeX fallback** | Rendering with the built-in 2D math renderer when `pdflatex`/`dvisvgm` is unavailable, disabled, or fails; recorded per cell as `latexFallback`. | `../src/app/CellModel.h`, `../src/engine/LatexEngine.h` |
| **Trust state** | Runtime permission for a notebook to run external LaTeX. New notebooks start allowed; a notebook opened from disk is switched to untrusted (`requireLatexTrust()`), and **Notebook → Trust Notebook LaTeX…** restores it (`trustExternalLatex()`). The choice lasts until the notebook is closed and is not persisted in `.smax`. | `../src/app/NotebookDocument.cpp`, `../src/app/WorkspaceManager.cpp` (`openNotebookFile`), `../src/qml/Main.qml` (`trustLatexDialog`) |
| **Untrusted notebook** | `externalLatexAllowed == false`: previews and PDF export use the built-in renderer instead of external LaTeX. | `../src/app/NotebookDocument.h`, `developer/ARCHITECTURE.md` §4.4, `developer/BUILDING.md` |

---

## 9. Export Terms

| Term | Definition | Source |
| --- | --- | --- |
| **Notebook export** | Writing the whole notebook to PDF, LaTeX, Markdown, or a Maxima script, as opposed to saving `.smax`. | `../src/app/NotebookExporter.h` |
| **`NotebookExportOptions`** | Per-notebook export flags stored under `exportOptions`. Defaults: `math2dAsLatex = true`, `pdfCellFrames = false`, `texNumberedHeadings = true`. | `../src/app/CellModel.h` |
| **`math2dAsLatex`** | Export `math2d` results as real LaTeX (`true`) or as rendered PNG graphics (`false`). | `../src/app/CellModel.h` |
| **`pdfCellFrames`** | Draw notebook-style cell frames and execution badges in PDF export. | `../src/app/CellModel.h` |
| **`texNumberedHeadings`** | Use `\section` instead of `\section*` when converting Markdown headings to TeX. | `../src/app/CellModel.h` |
| **Export asset** | A rendered graphics file referenced by an export: `ExportAssetRef { path, logicalWidth, logicalHeight }`, grouped by cell role in `NotebookExportAssets`. | `../src/app/NotebookExporter.h` |
| **Asset directory** | `<name>_assets/` beside an exported Markdown or LaTeX report, holding companion PNGs; named via `latexAssetDirName()` for LaTeX output. PDF export embeds graphics instead. | `../src/app/NotebookExporter.h`, `../src/app/NotebookExporter.cpp`, `../src/app/WorkspaceManager.cpp`, `developer/ARCHITECTURE.md` §4.7 |
| **Plot export** | Exporting one rendered plot to SVG or PNG (`exportPlotImage`, `PlotExport`, **Export SVG** / **Export PNG**). | `../src/app/NotebookDocument.h`, `../src/qml/InspectorView.qml` |
| **Report export** | The document-oriented PDF/TeX/Markdown output, as opposed to the editable `.smax` notebook. | `developer/ARCHITECTURE.md` §4.7 |

---

## 10. UI Terms (Panels, Views, Inspector)

| Term | Definition | Source |
| --- | --- | --- |
| **Dock panel** | One of the two symmetric side panels (`DockPanel.qml`), **Left** and **Right**, inside the main `SplitView`. Resizable, hideable, and holds reorderable tool views. | `../src/qml/DockPanel.qml`, `../src/qml/Main.qml` |
| **Tool view** / **dock view** | A page hosted in a dock panel. The six known views and their IDs: `palette`, `outline`, `pages`, `inspector`, `symbols`, `reference`. | `../src/app/AppSettings.cpp` (`allKnownViews`), `../src/qml/DockPanel.qml` |
| **Notebook page** | A named, ordered group of cells inside one notebook. All pages share the notebook's Maxima session. | `../src/app/NotebookDocument.h` (`NotebookPage`) |
| **Pages view** (`pages`) | Page list with active-page highlighting, rename, reorder, duplicate/delete, and **New Page**. | `../src/qml/PagesView.qml`, `../src/app/PageModel.h` |
| **Math Palette** (`palette`) | Quick-insert view for Greek letters, calculus, algebra, and matrices. | `../src/qml/PaletteView.qml`, `../src/qml/Main.qml` |
| **Document Outline** (`outline`) | Collapsible page headers with nested cell summaries for navigation. | `../src/qml/OutlineView.qml`, `../src/app/OutlineModel.h`, `../src/qml/Main.qml` |
| **Inspector** (`inspector`) | Context-sensitive editor for the current **Inspector target**: plot controls (size, title, labels, ranges, grid, legend, samples, 3D angles, editor/export styles, **Auto-update**, **Gnuplot Script**) or image controls (copy/save/replace/paste, display, storage). | `../src/qml/InspectorView.qml`, `../src/qml/Main.qml`, `developer/ARCHITECTURE.md` §5 |
| **Variables & Symbols** (`symbols`) | Live list of Maxima variables and functions in the current session. | `../src/qml/SymbolsView.qml`, `../src/qml/Main.qml` |
| **Maxima Reference** (`reference`) | Dockable manual/symbol browser populated by `F1` or `?`/`??` lookups. | `../src/qml/ReferenceView.qml`, `../src/qml/Main.qml` |
| **Active view** | The front tab of a panel (`activeLeftView` / `activeRightView`). | `../src/app/AppSettings.h` |
| **Hidden view** | A known view not currently docked in either panel (`hiddenViews`). Every known view must belong to exactly one panel or be hidden. | `../src/app/AppSettings.h` (`ensureValidLayout`) |
| **Status indicators** | The two dots in the tab strip: the **Maxima** session status badge and, when MCP is enabled, the **MCP** connection status button. | `../src/qml/Main.qml` |
| **Guide page** | In-app help with **SMaxPlus Guide**, **Maxima Guide**, **Gnuplot Guide**, and **Lua Tools** tabs; the first three carry runnable examples. | `../src/qml/GuidePage.qml`, `../src/qml/Main.qml` |

---

## 11. MCP Terms

| Term | Definition | Source |
| --- | --- | --- |
| **MCP** | Model Context Protocol (JSON-RPC 2.0, tools-only) support that lets external AI clients read and edit the live workspace. Disabled by default. | `../src/mcp/McpProtocol.h`, `../src/app/AppSettings.h`, `../README.md` |
| **MCP bridge** | `McpBridge`: the `smaxplus --mcp` stdio relay. Runs on a lightweight `QCoreApplication`, converts NDJSON on stdin/stdout to a `QLocalSocket`, and auto-launches the GUI when the server is enabled but not running (up to 15 s). | `../src/mcp/McpBridge.h`, `../src/main.cpp` |
| **MCP server** | `McpServer`: the `QLocalServer` inside the GUI process. Listens on `dk.insanitysmp.smaxplus.mcp-<user>`, allows one active client, and exposes `listening` / `clientConnected` / `statusText`. | `../src/mcp/McpServer.h`, `../src/mcp/McpServer.cpp` |
| **MCP protocol** | `McpProtocol`: transport-free dispatcher for `initialize`, `notifications/initialized`, `ping`, `tools/list`, and `tools/call`; protocol version `2025-03-26`. | `../src/mcp/McpProtocol.h` |
| **MCP tools** | `McpTools`: the tool registry that mutates the same `WorkspaceManager` / `NotebookDocument` objects as the UI. Tool names include `list_notebooks`, `get_notebook`, `new_notebook`, `open_notebook`, `save_notebook`, `save_notebook_as`, `close_notebook`, `set_active_notebook`, `update_notebook_config`, `list_cells`, `get_cell`, `add_cell`, `update_cell`, `delete_cell`, `move_cell`, `undo`, `redo`, `evaluate_cell`, `evaluate_all`, `evaluate_expression`, `interrupt_maxima`, `restart_maxima`, `clear_outputs`, `render_plot`, `zoom_plot`, `pan_plot`, `rotate_plot`, `reset_plot_view`, `get_session_state`, `get_symbols`, `export_notebook`, `export_plot`, `lookup_reference`, `get_settings`, `update_settings`. | `../src/mcp/McpTools.h`, `../src/mcp/McpTools.cpp` |
| **`notebook_id` / `cell_id`** | MCP argument names for a **Notebook ID** / **Cell ID**. Tool results echo them back so an agent can address objects across calls. | `../src/mcp/McpTools.cpp` |
| **MCP settings toggle** | **Enable local MCP server** (`mcpEnabled`, default `false`) and **Allow MCP clients to change preferences** (`mcpAllowSettingsChanges`, default `false`; executable paths stay read-only). | `../src/qml/SettingsDialog.qml`, `../src/app/AppSettings.h` |

---

## 12. Public API / Exported Vocabulary (exact declarations)

The signatures below are the authoritative definitions for the terms above. They are
copied from the headers; see each header for the full surrounding class.

### 12.1 `CellModel.h`

```cpp
enum class CellType {
    Math = 0,
    Plot = 1,
    Markdown = 2,
    Latex = 3,
    Image = 4,
    Lua = 5,
};

struct ImageSpec {
    bool embedded = true;                          // true = base64 bytes in .smax; false = external file path
    QByteArray data;                               // raw encoded image bytes when embedded
    QString mimeType;                              // "image/png", "image/jpeg", "image/svg+xml", ...
    QString filePath;                              // stored path when linked; also original source name
    QString caption;
    int widthPercent = 0;                          // 0 = auto/fit; 10..100 = explicit %
    QString alignment = QStringLiteral("center");  // "left", "center", "right"
    bool operator==(const ImageSpec &) const = default;
};

struct PlotSpec {
    QString mode = QStringLiteral("plot2d");       // plot2d, plot3d, parametric, polar, script
    QString expressions = QStringLiteral("sin(x), cos(x)");
    QString title;
    QString xLabel = QStringLiteral("x");
    QString yLabel = QStringLiteral("y");
    QString zLabel = QStringLiteral("z");
    double xMin = -10.0;
    double xMax = 10.0;
    double yMin = -2.0;
    double yMax = 2.0;
    double tMin = 0.0;
    double tMax = 6.28318530718;
    bool autoX = false;
    bool autoY = true;
    bool showGrid = true;
    bool showLegend = true;
    int samples = 1000;
    double viewRotX = 60.0;
    double viewRotZ = 30.0;
    int width = 0;                                 // 0 = AppSettings::plotWidth
    int height = 0;                                // 0 = AppSettings::plotHeight
    QString style = QStringLiteral("auto");        // "auto", "breeze", "breeze_light", "breeze_dark", "gnuplot"
    QString exportStyle = QStringLiteral("auto");  // same values
    QString rawScript;
    bool operator==(const PlotSpec &) const = default;
};

struct NotebookExportOptions {
    bool math2dAsLatex = true;
    bool pdfCellFrames = false;
    bool texNumberedHeadings = true;
    bool operator==(const NotebookExportOptions &) const = default;
};

// Cell creation / identity (exact signatures)
QString CellModel::addCell(CellType type, int insertRow = -1,
                           const QString &defaultOutputView = QStringLiteral("math2d"));
NotebookCell CellModel::createDefaultCell(CellType type,
                                          const QString &defaultOutputView = QStringLiteral("math2d"));
QString CellModel::insertCell(NotebookCell cell, int insertRow = -1);
bool CellModel::removeCell(int row);
bool CellModel::moveCell(int fromRow, int toRow);
int CellModel::indexOfId(const QString &id) const;
int CellModel::findBoundPlotRow(const QString &mathCellId) const;
Q_INVOKABLE QVariantMap CellModel::getCellMap(int row) const;
Q_INVOKABLE int CellModel::rowOfId(const QString &id) const;
Q_INVOKABLE int CellModel::findInspectableRow(int preferredRow) const;
Q_INVOKABLE void CellModel::updateOutputViewMode(int row, const QString &mode);
Q_INVOKABLE void CellModel::updateTitle(int row, const QString &title);
Q_INVOKABLE void CellModel::setCollapsed(int row, bool collapsed);
Q_INVOKABLE void CellModel::updatePlotField(int row, const QString &field, const QVariant &value);
```

QML role names relevant to this glossary: `cellId`, `cellType`, `cellTypeName`,
`cellInput`, `cellTitle`, `outputViewMode`, `capturedPlotScript`, `linkedPlotCellId`,
`boundMathCellId`, `boundAutoUpdate`, `plotCollapsed`, `cellSummary`, `collapsed`.

### 12.1a `SymbolRegistry.h` / `LuaSession.h`

```cpp
enum class SymbolOrigin { Maxima = 0, Lua = 1 };

struct SymbolEntry {
    QString name;
    QString value;
    SymbolOrigin origin = SymbolOrigin::Maxima;
    QString ownerCellId;
    quint64 revision = 0;
    bool isString = false;
    bool isFunction = false;
};

struct LuaEvalResult {
    QString cellId;
    QString requestId;
    bool success = false;
    bool hasValue = false;
    bool interrupted = false;
    int executionCount = 0;
    QString output;
    QString errorMessage;
    QVector<SymbolStagedWrite> stagedSymbols;
};
```

`SymbolRegistry` exposes `replaceSymbolsForCell`, `setSymbol`, `removeSymbolsForCell`,
`snapshotForCell` / `restoreForCell`, `clearOrigin`, `clear`, `lookup`, `contains`,
`entries`, `entriesForCell`, `toVariantList`, `describe`, and
`substituteMathPlaceholders`. `LuaSession` exposes `evaluate`, `cancelQueued`,
`interrupt`, `stop`, `restart`, and `evaluationFinished`.

### 12.2 `NotebookDocument.h`

```cpp
Q_PROPERTY(QString id READ id CONSTANT)                       // Notebook ID (runtime only)
Q_PROPERTY(bool externalLatexAllowed READ externalLatexAllowed NOTIFY externalLatexAllowedChanged)
Q_PROPERTY(bool maximaRunning READ maximaRunning NOTIFY sessionStateChanged)
Q_PROPERTY(bool maximaBusy READ maximaBusy NOTIFY sessionStateChanged)
Q_PROPERTY(QString sessionStatus READ sessionStatus NOTIFY sessionStateChanged)

bool NotebookDocument::externalLatexAllowed() const;   // trust state
void NotebookDocument::requireLatexTrust();           // mark untrusted (opened file)
Q_INVOKABLE void NotebookDocument::trustExternalLatex();

Q_INVOKABLE QString NotebookDocument::addMathCell(int insertRow = -1);   // returns cell ID
Q_INVOKABLE QString NotebookDocument::addPlotCell(int insertRow = -1);
Q_INVOKABLE QString NotebookDocument::addMarkdownCell(int insertRow = -1);
Q_INVOKABLE QString NotebookDocument::addLatexCell(int insertRow = -1);
Q_INVOKABLE QString NotebookDocument::addImageCell(int insertRow = -1);
Q_INVOKABLE void NotebookDocument::evaluateCell(int row);
Q_INVOKABLE void NotebookDocument::evaluateAll();
Q_INVOKABLE void NotebookDocument::renderPlotCell(int row);
Q_INVOKABLE void NotebookDocument::renderPlotCellById(const QString &cellId);
Q_INVOKABLE QString NotebookDocument::extractMaximaPlotToCell(int mathRow); // returns Plot cell ID or {}
Q_INVOKABLE void NotebookDocument::unbindPlotCell(int row);                 // Make Independent
Q_INVOKABLE bool NotebookDocument::exportPlotImage(int row, const QString &filePath, const QString &format);
```

### 12.3 `NotebookSerializer.h`

```cpp
static QByteArray NotebookSerializer::toJson(const QString &title,
                                             const QVector<NotebookCell> &cells,
                                             const QString &latexPreamble = QString(),
                                             const NotebookExportOptions &exportOptions = {});
static bool NotebookSerializer::fromJson(const QByteArray &data,
                                         SerializedNotebook *out,
                                         QString *errorOut = nullptr);
static bool NotebookSerializer::saveToFile(const QString &filePath,
                                           const QString &title,
                                           const QVector<NotebookCell> &cells,
                                           QString *errorOut = nullptr,
                                           const QString &latexPreamble = QString(),
                                           const NotebookExportOptions &exportOptions = {});
static bool NotebookSerializer::loadFromFile(const QString &filePath,
                                             SerializedNotebook *out,
                                             QString *errorOut = nullptr);
```

`.smax` cell `type` strings are exactly `math`, `plot`, `markdown`, `latex`, `image`, `lua`
(`NotebookSerializer.cpp`, `typeToJsonString`).

### 12.4 `GnuplotEngine.h`

```cpp
static bool GnuplotEngine::resolveUseBreezeStyle(const QString &plotStyle, bool appDefaultBreeze);
static QString GnuplotEngine::resolvePlotStyle(const QString &plotStyle, const QString &appDefaultStyle);
static GnuplotTheme GnuplotEngine::breezeLightTheme(const QColor &accentColor = QColor(QStringLiteral("#3daee9")));
static GnuplotTheme GnuplotEngine::breezeDarkTheme(const QColor &accentColor = QColor(QStringLiteral("#3daee9")));
static GnuplotTheme GnuplotEngine::resolveThemeForStyle(const QString &effectiveStyle,
                                                        const GnuplotTheme &desktopBreezeTheme);
static QString GnuplotEngine::buildScript(const PlotSpec &spec,
                                          const GnuplotTheme &theme,
                                          const QString &outputPath,
                                          const QString &format = QStringLiteral("svg"),
                                          int width = 760,
                                          int height = 440);
static QString GnuplotEngine::restyleMaximaPlotScript(const QString &rawMaximaGp,
                                                      const GnuplotTheme &theme,
                                                      const QString &outputPath,
                                                      const QString &format = QStringLiteral("svg"),
                                                      int width = 760,
                                                      int height = 440,
                                                      const PlotSpec *overrideSpec = nullptr);
```

`PlotSpec::style == "auto"` means “use `AppSettings::defaultPlotStyle`”;
`exportStyle == "auto"` means “use `AppSettings::defaultExportPlotStyle`”.

### 12.5 `AppSettings.h` (vocabulary-bearing properties and defaults)

```cpp
QString defaultOutputView() const;        // default "math2d": math2d|unicode2d|linear|latex|maxima
QString defaultPlotStyle() const;         // default "breeze": breeze|breeze_light|breeze_dark|gnuplot
QString defaultExportPlotStyle() const;   // default "gnuplot": gnuplot|breeze|breeze_light|breeze_dark
bool    plotConfigAutoUpdate() const;     // default true
int     plotWidth() const;                // default 760
int     plotHeight() const;               // default 440
QString colorScheme() const;              // default "system": system|light|dark
QString uiStyle() const;                  // default "breeze": breeze|fusion
int     numericPrecision() const;         // default 16, clamped 4..64
bool    usePdflatex() const;              // default true
bool    latexAvailable() const;           // pdflatex AND dvisvgm resolved
bool    latexPdflatexActive() const;      // usePdflatex && latexAvailable()
bool    mcpEnabled() const;               // default false
bool    mcpAllowSettingsChanges() const;  // default false
QStringList leftPanelViews() const;       // default {palette, outline, pages}
QStringList rightPanelViews() const;      // default {inspector, symbols, reference}
QStringList hiddenViews() const;          // default {reference}
Q_INVOKABLE void toggleView(const QString &viewId);
Q_INVOKABLE void showAndFocusView(const QString &viewId);
Q_INVOKABLE void moveViewToPanel(const QString &viewId, const QString &targetPanel, int targetIndex = -1);
Q_INVOKABLE void resetPanelLayout();
```

Dock view IDs accepted by these methods: `palette`, `outline`, `pages`, `inspector`, `symbols`,
`reference` (`AppSettings::allKnownViews`). Panel IDs are `left` and `right`.

### 12.6 MCP

```cpp
static constexpr const char *McpProtocol::ProtocolVersion = "2025-03-26";
static constexpr int McpProtocol::ErrorParse = -32700;          // plus InvalidRequest -32600,
                                                                // MethodNotFound -32601,
                                                                // InvalidParams -32602,
                                                                // Internal -32603
void McpProtocol::handleMessage(const QByteArray &rawMessage);  // one JSON-RPC frame, no newline
static QByteArray McpProtocol::makeErrorFrame(const QJsonValue &id, int code, const QString &message);

static constexpr int McpTools::DefaultTimeoutMs = 30000;
static constexpr int McpTools::MaxTimeoutMs = 600000;
QJsonArray McpTools::listTools() const;
void McpTools::callTool(const QString &name, const QJsonObject &arguments, const Done &done);

static constexpr int McpBridge::DefaultLaunchTimeoutMs = 15000;
static int McpBridge::run(const QString &socketName = QString(),
                          const QString &guiExecutable = QString(),
                          int launchTimeoutMs = DefaultLaunchTimeoutMs);
```

MCP socket name: `dk.insanitysmp.smaxplus.mcp-<user>` (`McpServer::defaultSocketName`).

### 12.7 Command line and build targets

| Option / target | Meaning | Source |
| --- | --- | --- |
| `smaxplus [files...]` | Launch the GUI; each positional argument is a `.smax` file to open. If none open, a Welcome Notebook is created. | `../src/main.cpp` |
| `smaxplus --mcp` | Run the stdio MCP bridge instead of the GUI. Registered with `QCommandLineParser`, so it appears in `--help`. | `../src/main.cpp` |
| `--mcp-socket <name>` | Override the MCP local socket name. Parsed manually before `QCommandLineParser`; not listed in `--help`. | `../src/main.cpp` |
| `--mcp-no-launch` | Do not auto-launch the GUI from the bridge (launch timeout `0`). Parsed manually; not listed in `--help`. | `../src/main.cpp` |
| `smaxplus` (executable target) | The GUI application target built by `qt_add_executable`. | `../CMakeLists.txt` |
| `smaxplus_core` (static library) | Non-`main.cpp` C++ sources linked by both the app and the tests. | `../CMakeLists.txt`, `developer/BUILDING.md` |

---

## 13. Key Data Flows & Dependencies

The high-level diagram lives in [ARCHITECTURE.md](developer/ARCHITECTURE.md#2-high-level-architecture).
The vocabulary-centric flows are:

1. **UI → model.** QML cell cards call `NotebookDocument::addMathCell()` /
   `addPlotCell()` / `cells.updatePlotField()` / `cells.updateOutputViewMode()`.
   `CellModel` owns the `QVector<NotebookCell>` and emits roles; `NotebookDocument`
   wraps cell/text/plot-field edits in `QUndoStack` commands. Non-undoable changes such
   as `outputViewMode` and collapse state still mark the tab dirty
   (`nonUndoableStateChanged`).
2. **Math evaluation.** `NotebookDocument` → `MaximaSession` (one per notebook) →
   `MaximaEvalResult` → `CellModel` output fields (`outputLatex`, `outputLinear`,
   `output2D`). If the result carries `capturedPlotScript`, `NotebookDocument` restyles
   it with `GnuplotEngine::restyleMaximaPlotScript()` and renders it inline, keyed by the
   cell ID.
3. **Plot rendering.** `PlotSpec` + `GnuplotTheme` → `GnuplotEngine::buildScript()` (or
   `restyleMaximaPlotScript()` for captured/bound plots) → async SVG for the UI, sync
   SVG/PNG for export. The effective style comes from `resolvedThemeForPlot()` (editor)
   and `resolvedThemeForPlotExport()` (export), both delegating to
   `GnuplotEngine::resolvePlotStyle()`.
4. **Extract / bind.** A Math cell's captured plot → `extractMaximaPlotToCell()` creates
   a Plot cell with `boundMathCellId` set. Later evaluations propagate through
   `applyMaximaMetadataToCell()`, preserving `plotCustomFields`. `unbindPlotCell()`
   clears the binding.
5. **LaTeX.** `LatexCellCard` → `NotebookDocument::renderLatexCell()` → `LatexEngine`
   (`pdflatex` + `dvisvgm`), gated by `externalLatexAllowed` (trust) and
   `latexPdflatexActive()`; failures set `latexFallback` and use the native renderer.
6. **Save / load.** `NotebookDocument` → `NotebookSerializer::saveToFile()` /
   `loadFromFile()` (`format` + `version` + title + `latexPreamble` + `exportOptions` +
   `activePageId` + `pages`). `WorkspaceManager::openNotebookFile()` calls
   `requireLatexTrust()` on load.
7. **MCP.** External client ↔ `smaxplus --mcp` (`McpBridge`) ↔ `QLocalSocket` ↔
   `McpServer` ↔ `McpProtocol` ↔ `McpTools` ↔ the live `WorkspaceManager` /
   `NotebookDocument` / `AppSettings` / `MaximaReference` objects.
8. **Theme.** `Main.qml` pushes `Kirigami.Theme` colors into
   `WorkspaceManager::updateBreezeTheme()`, which calls `NotebookDocument::applyTheme()`
   and replaces the `GnuplotTheme` used for `breeze` plots.

Dependency direction is one-way at the top: `src/qml` → `src/app` → `src/engine`,
`src/math`; `src/mcp` depends on `src/app` and `src/engine`; `src/main.cpp` wires all of
them. Nothing in `src/engine` or `src/math` includes QML.

---

## 14. Illustrative Example (verified code path)

> **Illustrative, not runnable.** This walks through a normal UI sequence and names the
> exact members each step touches. It is not a command or script.

A notebook with one **Math cell** (ID `m1`) evaluates `plot2d(sin(x), [x,-%pi,%pi])`:

1. `NotebookDocument::evaluateCell(row)` sends the request to the notebook's **Maxima
   session**. Maxima writes `<temp>/maxima_plot.gp`.
2. The reply arrives as `MaximaEvalResult`; `NotebookDocument::handleMaximaFinished()`
   stores `capturedPlotScript` on cell `m1`. Cell `m1` is now a **Math cell with a
   captured plot**; the UI shows the inline image via `capturedPlotSvgPath`.
3. The user clicks **Extract to Plot Cell** → `extractMaximaPlotToCell(mathRow)` creates a
   new **Plot cell** (ID `p1`) immediately below, with `boundMathCellId = "m1"`,
   `boundAutoUpdate = true`, and `boundPlotScript` set. Cell `m1` now reports
   `linkedPlotCellId == "p1"`, so its card shows **Focus Plot Cell**; cell `p1` shows
   **Focus Math Cell**, **Auto-update**, and **Make Independent**.
4. Because `PlotSpec::style` and `exportStyle` are both `"auto"`, the preview resolves to
   `AppSettings::defaultPlotStyle` (`"breeze"` → UI **System Theme**), and export resolves
   to `AppSettings::defaultExportPlotStyle` (`"gnuplot"` → **Classic Gnuplot**). This is
   `GnuplotEngine::resolvePlotStyle(spec.style, defaultPlotStyle)` and
   `resolvePlotStyle(spec.exportStyle, defaultExportPlotStyle)`.
5. The Inspector is opened (`inspectorCellId = "p1"`). Setting **Editor style: Dark**
   writes `PlotSpec::style = "breeze_dark"` via
   `cells.updatePlotField(row, "style", "breeze_dark")`; with **Auto-update** on
   (`plotConfigAutoUpdate`), `renderPlotCell()` re-renders. Turning Auto-update off makes
   **Apply & Plot** the commit action.
6. **File → Save** writes a `.smax` file whose active page's `cells` array contains
   `{"id":"m1","type":"math","capturedPlotScript":…,"capturedPlotConfig":{…}}` and
   `{"id":"p1","type":"plot","plot":{…},"boundMathCellId":"m1","boundAutoUpdate":true,"boundPlotScript":…}`.
   `exportOptions` is written only when it differs from the defaults, and
   `latexPreamble` only when non-empty. The runtime **Notebook ID**
   (`NotebookDocument::id()`) and the **trust state** are *not* written to the file.
7. Exporting the notebook applies each cell's **output view mode**. With `math2d` and
   `NotebookExportOptions::math2dAsLatex == true`, the Math result is emitted as LaTeX;
   the Plot cell becomes a rendered graphic (a companion PNG in `<name>_assets/` for
   Markdown/LaTeX reports, embedded vector graphics for PDF).

The same objects are reachable through MCP using `notebook_id` and `cell_id`
(`get_cell`, `evaluate_cell`, `export_plot`, …), so “Math cell `m1`”, “captured plot”,
“bound Plot cell `p1`”, and “export style” mean exactly the same thing to the UI, the
serializer, the exporters, and an MCP client.

---

## 15. Related Documents

- [ARCHITECTURE.md](developer/ARCHITECTURE.md) — subsystems, diagrams, CI, and file map.
- [BUILDING.md](developer/BUILDING.md) — dependencies, build/test commands, installers.
- [README.md](../README.md) — user-facing overview, feature list, and MCP setup.
- `../src/qml/GuidePage.qml` — built-in user guides that use the UI labels listed here.
