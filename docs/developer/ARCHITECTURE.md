# SMaxPlus Architecture

**Application ID:** `dk.insanitysmp.smaxplus`  
**Stack:** C++20, CMake (Ninja), Qt 6, KDE Frameworks 6 (Kirigami, QQC2DesktopStyle / Breeze, KConfig, KI18n, KCoreAddons, KIconThemes, KSyntaxHighlighting), Maxima, Gnuplot

---

## 1. Overview & Design Goals

SMaxPlus is a desktop-first mathematical notebook application built with **KDE Kirigami** following the [KDE Human Interface Guidelines](https://develop.kde.org/hig/) and styled with **KDE Breeze** (`org.kde.desktop`). It combines:

- **Ordered notebook worksheets** with six cell types: **Math (Maxima)**, **Plot (Gnuplot)**, **Markdown notes**, **LaTeX cells** (hybrid `pdflatex` + `dvisvgm` SVG renderer with automatic fallback to the native 2D math renderer and per-notebook custom LaTeX preambles), **Lua cells** (bundled Lua 5.4 with a document-wide shared symbol registry), and **Image cells** (embedded base64, including clipboard SVGs, or relative-path linked PNG/JPEG/SVG/WebP/GIF/BMP images with captions, width scaling, and alignment).
- **Persistent per-notebook Maxima CAS sessions** retaining variables, user functions, assumptions, and `%` history across evaluations.
- **Native Qt/C++ 2D mathematical typesetting** rendered directly from Maxima's `tex1()` output using `Kirigami.Theme` Breeze colors, with automatic fallback to Maxima's 2D Unicode pretty-print.
- **Integrated Gnuplot plotting** supporting dedicated structured/script Plot cells, automatic inline capture of Maxima `plot2d`/`plot3d` calls (with extraction into Maxima-bound or independent Plot cells), separate Editor/Export styling (**Breeze (System)**, **Breeze Light**, **Breeze Dark**, **Classic Gnuplot**), and a live configurable Inspector.
- **Symmetric dockable side panels** (Left and Right) that can be resized, hidden, and freely reconfigured by moving and reordering tool views (`Palette`, `Outline`, `Inspector`, `Symbols`, `Reference`) within and between panels.
- **Native persistence & multi-format export**: `.smax` JSON notebooks, plus export to PDF, LaTeX (`.tex`), Markdown (`.md`), and Maxima script (`.mac`).

---

## 2. High-Level Architecture

```mermaid
flowchart TB
    subgraph UI["Kirigami / QML UI Layer (src/qml/)"]
        Main["Main.qml\nMenuBar + Notebook TabBar\nSplitView"]
        LeftDock["DockPanel (Left)\nMovable Tool Views"]
        RightDock["DockPanel (Right)\nMovable Tool Views"]
        NBPage["NotebookPage.qml\nMath / Plot / Markdown / LaTeX / Lua / Image Cell Cards"]
        Views["Tool Views\nPaletteView · OutlineView\nInspectorView · SymbolsView · ReferenceView"]
        Dialogs["GuidePage · SettingsDialog · NotebookConfigDialog · AboutPage"]
    end

    subgraph App["Application & Document Layer (src/app/)"]
        WS["WorkspaceManager\nOpen Tabs · File Dialog Actions\nBreeze Theme Sync · Clipboard"]
        Doc["NotebookDocument\nPer-Tab Coordinator"]
        Model["CellModel\nQAbstractListModel of NotebookCell"]
        Registry["SymbolRegistry\nShared Maxima/Lua Symbols\nSnapshots · ${...} Substitution"]
        Settings["AppSettings\nKConfig Persistence\nTool Detection · Panel Layout"]
        IO["NotebookSerializer (.smax JSON)\nNotebookExporter (.pdf/.tex/.md/.mac)"]
    end

    subgraph Math["Native 2D Math Renderer (src/math/)"]
        Parser["LatexParser\nMaxima tex1() -> MathAst"]
        Formula["MathFormulaItem\nQQuickPaintedItem + QPainter"]
    end

    subgraph Engines["Bundled & External Engines (src/engine/)"]
        Maxima["MaximaSession\nPersistent QProcess (maxima --very-quiet)"]
        Lua["LuaSession\nBundled Lua 5.4 Worker Thread\nSandbox · smax API"]
        Gnuplot["GnuplotEngine\nScript Builder · Maxima .gp Restyler\nAsync SVG / Sync PNG+SVG Runner"]
        Latex["LatexEngine\npdflatex + dvisvgm SVG Renderer"]
    end

    Main --> LeftDock
    Main --> RightDock
    Main --> NBPage
    Main --> Dialogs
    LeftDock --> Views
    RightDock --> Views

    Main <--> WS
    Main <--> Settings
    NBPage <--> Doc
    NBPage --> Formula
    Formula --> Parser

    WS --> Doc
    WS --> IO
    Doc --> Model
    Doc --> Registry
    Doc --> Maxima
    Doc --> Lua
    Doc --> Gnuplot
    Doc --> Latex
    Doc --> Settings
```

---

## 3. Repository Structure

```text
SMaxPlus/
├── CMakeLists.txt                       # Qt6/KF6 build, QML module, install rules, CTest hookup
├── THIRD_PARTY_LICENSES.md              # Bundled third-party notices (Lua 5.4)
├── cmake/
│   └── BundleLua.cmake                  # Builds vendored static Lua 5.4.9 (offline override)
├── third_party/
│   └── lua-5.4.9/                       # Vendored Lua 5.4.9 sources + MIT notice reference
├── README.md                            # User-facing overview, installation, and quick start
├── .gitignore                           # Ignores build/, dist/, artifacts/, .ccache/
├── dk.insanitysmp.smaxplus.desktop      # XDG desktop entry
├── dk.insanitysmp.smaxplus.metainfo.xml # AppStream metadata
├── dk.insanitysmp.smaxplus.xml          # Shared-MIME-Info registration for *.smax
├── icons/
│   └── dk.insanitysmp.smaxplus.svg      # Breeze-styled scalable app icon
├── docs/
│   └── developer/
│       ├── ARCHITECTURE.md              # This architecture document
│       ├── BUILDING.md                  # Dependencies, build/test commands, and advanced installer options
│       └── PERFORMANCE.md               # Linux performance and memory audit, methodology, and results
├── .github/
│   ├── actions/
│   │   ├── setup-linux/action.yml       # Shared Ubuntu 26.04 Azure APT mirror, APT/ccache caches, Qt6/KF6 setup
│   │   └── setup-windows/action.yml     # Shared Windows Defender exclusions, ccache, and MSYS2 UCRT64 setup
│   └── workflows/
│       ├── pr-test.yml                  # PR CI: Ubuntu 26.04 + Windows UCRT64 Release builds & tests
│       ├── main-build.yml               # Main branch CI: Test + Linux/Windows artifact uploads
│       └── release.yml                  # Release CI: Test + Linux/Windows packaging + GH Release upload
├── scripts/
│   ├── install.sh                       # Linux installer (releases, prerelease fallback, main/commit artifacts)
│   └── install.ps1                      # Windows installer (releases, prerelease fallback, main/commit artifacts)
├── src/
│   ├── main.cpp                         # Breeze style setup, KAboutData, CLI parsing, QML registration
│   ├── app/
│   │   ├── AppSettings.h / .cpp         # KConfig settings, tool detection, dock panel layout state
│   │   ├── LuaCellFileStore.h / .cpp    # Lua cell file workspace, external editor handoff, ownership locks
│   │   ├── ToolInstaller.h / .cpp       # On-demand Maxima, Gnuplot, and Lua tool installation
│   │   ├── ToolPackageInstaller.h / .cpp # Pinned download, checksum, unpacking, placement
│   │   ├── CellModel.h / .cpp           # QAbstractListModel for Math, Plot, Markdown, LaTeX, Image, and Lua cells
│   │   ├── SymbolRegistry.h / .cpp      # Document-wide Maxima/Lua symbols, staging, snapshots, ${...} substitution
│   │   ├── PageModel.h / .cpp           # QAbstractListModel projecting a notebook's ordered pages
│   │   ├── OutlineModel.h / .cpp        # Flattened page headers + nested cells for the Outline view
│   │   ├── NotebookDocument.h / .cpp    # Per-notebook controller (pages + QUndoStack + Maxima + Lua + Gnuplot)
│   │   ├── NotebookSliders.cpp          # Slider changes and pending updates for each notebook
│   │   ├── SliderSettings.h / .cpp      # Slider validation, Maxima bindings and dependency detection
│   │   ├── StartupLog.h / .cpp          # Private startup log path resolution, rotation, and line formatting
│   │   ├── UndoCommands.h / .cpp        # QUndoCommand subclasses for cell, text, plot, binding, and output undo/redo
│   │   ├── NotebookRecovery.h / .cpp    # Autosave, recovery locks and cleanup
│   │   ├── NotebookSerializer.h / .cpp  # Native .smax JSON v2 (pages) read/write + legacy v1 loading
│   │   ├── NotebookExporter.h / .cpp    # Export to Markdown, LaTeX, Maxima script, and PDF
│   │   └── WorkspaceManager.h / .cpp    # Multi-tab document manager, welcome notebook, notifications
│   ├── engine/
│   │   ├── LuaSession.h / .cpp          # Background Lua 5.4 worker, sandbox, shared symbols
│   │   ├── LuaSyntaxChecker.h / .cpp    # In-process Lua parse check for cell diagnostics
│   │   ├── LuaLinter.h / .cpp           # luacheck runner: generated config, stdin input, plain-formatter parser
│   │   ├── LuaLanguageClient.h / .cpp   # Minimal lua-language-server client: framing, didOpen, publishDiagnostics
│   │   ├── MaximaSession.h / .cpp       # Persistent Maxima QProcess session & protocol framing
│   │   ├── MaximaReference.h / .cpp     # Inline completion, calltips, disk-cached symbol index, and Maxima manual lookup
│   │   ├── GnuplotEngine.h / .cpp       # Gnuplot script builder, style resolver, Maxima .gp parser/restyler, runner
│   │   ├── PlotTrace.h / .cpp           # Cartesian SVG curve interpolation and markers
│   │   ├── LatexEngine.h / .cpp         # Asynchronous LaTeX-to-SVG rendering with pdflatex and dvisvgm
│   │   └── ProcessReaper.h              # Shared async/sync QProcess detach and shutdown helpers
│   ├── math/
│   │   ├── MathAst.h                    # Math AST node definitions
│   │   ├── LatexParser.h / .cpp         # Recursive-descent parser for Maxima tex1() LaTeX
│   │   ├── MathFormulaRenderer.h / .cpp # Reusable QPainter 2D math box layout, painter & high-DPI image renderer
│   │   ├── MathFormulaItem.h / .cpp     # Native QQuickPaintedItem wrapper around MathFormulaRenderer
│   │   └── MaximaSymbolFormatter.h/.cpp # Unicode formatter for Maxima symbols in 2D text & Gnuplot labels
│   ├── mcp/
│   │   ├── McpBridge.h / .cpp           # Stdio relay for external MCP clients
│   │   ├── McpServer.h / .cpp           # Local IPC server and connection lifecycle
│   │   ├── McpProtocol.h / .cpp         # JSON-RPC request dispatch and responses
│   │   └── McpTools.h / .cpp            # Notebook, Maxima, rendering, and settings tools
│   └── qml/
│       ├── EditorFocus.js               # Tab/Backtab focus navigation & cursor-preserving text sync
│       ├── IconToolButton.qml           # Shared icon-only ToolButton with Accessible.name & ToolTip
│       ├── CodeEditorBox.qml            # Shared syntax-highlighted code editor frame
│       ├── CellCardFrame.qml            # Shared cell card chrome, accent rail, and header controls
│       ├── PlotHelpers.js               # Shared plot style & canvas color helpers
│       ├── PlotSvgCanvas.qml            # Shared debounced SVG plot canvas with trace overlay
│       ├── ImageFileDialogs.qml         # Lazy Open/Link-Save/Export image FileDialogs
│       ├── Main.qml                     # ApplicationWindow, unified header/MenuBar, SplitView
│       ├── NotebookConfigDialog.qml     # Notebook title, LaTeX preamble, and report export options
│       ├── NotebookPage.qml             # Scrollable cell list, action toolbar, status banners
│       ├── MathCellCard.qml             # Collapsible Maxima cell, completions/calltips, 2D/text/linear/LaTeX output, inline plot
│       ├── PlotCellCard.qml             # Collapsible Gnuplot cell, Maxima-bound controls, separate plot-image collapse, SVG view
│       ├── PlotToolbar.qml              # Responsive action groups with shared control sizing for plot toolbars
│       ├── PlotTraceOverlay.qml         # Hover coordinates and markers in cards and the Inspector
│       ├── SliderPanel.qml              # Notebook slider controls, playback and editor
│       ├── MarkdownCellCard.qml         # Collapsible rendered Markdown / syntax-highlighted editor
│       ├── LatexCellCard.qml            # Collapsible LaTeX editor + hybrid SVG / native 2D math preview
│       ├── ImageCellCard.qml            # Collapsible Image cell (embedded/linked, drop/paste, caption/width/alignment preview)
│       ├── CellDragHandle.qml           # Drag grip in each cell header for drag-and-drop cell reordering
│       ├── CellTitleEditor.qml          # Inline cell-title display and rename editor shared by all cell headers
│       ├── CellPageMoveButton.qml       # Compact "Move cell to another page" menu in cell headers
│       ├── DockPanel.qml                # Symmetric Left/Right dock panel with draggable/reorderable tabs
│       ├── PaletteView.qml              # Greek symbols, calculus, algebra & matrix quick-insert
│       ├── OutlineView.qml              # Collapsible page headers with nested cell navigation
│       ├── PagesView.qml                # Page list, inline rename, reorder, duplicate/delete, New Page
│       ├── InspectorView.qml            # Context-sensitive cell inspector (plot configuration/export & image display/storage options)
│       ├── SymbolsView.qml              # Live Maxima variables & functions inspector
│       ├── ReferenceView.qml            # Dockable Maxima manual & symbol reference browser
│       ├── GuidePage.qml                # Built-in SMaxPlus/Maxima/Gnuplot guides + interactive examples
│       ├── RecoveryDialog.qml           # Recover or discard individual copies
│       ├── SettingsDialog.qml           # Kirigami.FormLayout settings dialog
│       └── ToolInstallMessage.qml       # Shared notebook and Settings banner
└── tests/
    ├── CMakeLists.txt                   # QtTest target definitions and optional Linux benchmark target
    ├── tst_latexparser.cpp              # LaTeX AST & Maxima matrix parsing tests
    ├── tst_latexengine.cpp              # LaTeX document generation, fallback, errors, and live SVG conversion
    ├── tst_maximasymbolformatter.cpp    # Unicode Maxima symbols in text and Gnuplot labels
    ├── tst_gnuplotengine.cpp            # Gnuplot scripts, Breeze/Classic styling, Maxima .gp parsing & override tests
    ├── tst_recovery.cpp                 # Interrupted writes, recovery and conflicting saves
    ├── tst_notebookio.cpp               # .smax JSON round-trip, exporters, Maxima plot binding, & AppSettings tests
    ├── tst_notebookexporter.cpp         # Export escaping, image/symlink validation, bounded SVG rasterization, atomic PDF
    ├── tst_interactivemath.cpp          # Slider persistence, dependencies, live updates and trace geometry
    ├── tst_maximasession.cpp            # Live Maxima evaluation, symbols, error recovery & plot2d tests
    ├── tst_maximareference.cpp          # Completion, calltips, and Maxima manual describe() tests
    ├── tst_undo.cpp                     # Per-notebook undo/redo, text coalescing, plot/binding & clean-state tests
    ├── tst_mcpprotocol.cpp              # JSON-RPC protocol and tool guards
    ├── tst_mcptools.cpp                 # Workspace, cell, Maxima, plotting, and settings tools
    ├── tst_mcpbridge.cpp                # Local socket round-trip and client lifecycle
    ├── tst_startuplog.cpp               # Startup log formatting, permissions, rotation
    ├── tst_plottoolbar.cpp              # Responsive plot controls and math output visibility tests
    ├── tst_cellmodel.cpp                # CellModel roles, CRUD, plot fields, summaries
    ├── tst_appsettings.cpp              # AppSettings defaults, validation, KConfig, panels
    ├── tst_toolinstaller.cpp            # Package selection, detection, progress and retries
    ├── tst_toolpackageinstaller.cpp     # Pinned downloads, checksum, archive safety, staging
    ├── tst_luasyntaxchecker.cpp         # In-process Lua syntax diagnostics
    ├── tst_luacellfiles.cpp             # Lua cell files, editor handoff, locks and sweep
    ├── tst_luacelllint.cpp              # luacheck config, argv, parser and exit codes
    ├── tst_lualanguageclient.cpp        # LSP framing, lifecycle, diagnostics mapping
    ├── tst_notebookdocument.cpp         # Plot view transforms, images, LaTeX, help queries
    ├── tst_pages.cpp                    # Page CRUD, PageModel/OutlineModel, page undo, cross-page evaluation
    ├── QmlTestHelper.h                  # Shared QML test harness helpers
    ├── tst_qml_cells.cpp                # Cell cards, EditorFocus.js, CellDragHandle
    ├── tst_qml_dockviews.cpp            # DockPanel and dock tool views
    ├── tst_qml_app.cpp                  # Dialogs, GuidePage, NotebookPage, Main.qml
    ├── bench_performance.cpp            # Opt-in Linux C++ core benchmark runner
    └── measure_performance.py           # Opt-in Linux core + UI RSS benchmark harness
```

---

## 4. Core Subsystems

### 4.1 Application Bootstrap & Breeze Styling (`src/main.cpp`)
- Calls `KIconTheme::initTheme()` before `QApplication` initialization so Breeze icons resolve cleanly even outside Plasma (e.g., Hyprland/Wayland or Windows).
- Applies the configured interface style (`AppSettings::uiStyle`: `breeze` via `org.kde.desktop`, or `fusion`) with automatic fallback to `Fusion` when `org.kde.desktop` is missing (unless `QT_QUICK_CONTROLS_STYLE` is explicitly set), mirrors the choice for Qt Widgets dialogs via `QApplication::setStyle`, and applies the configured `AppSettings::colorScheme` (`system`, `light`, `dark`) live via `AppSettings::applyColorScheme()`. Also adds `<appDir>/qml` to the QML import path when present for bundled builds.
- Configures `KAboutData` (`dk.insanitysmp.smaxplus`, GPLv3) and `KLocalization::setupLocalizedContext(&engine)` from `KF6::I18nQml`.
- Parses positional CLI arguments to open `.smax` notebooks on startup; otherwise creates a sample Welcome Notebook via `WorkspaceManager::createWelcomeNotebook()`.
- Registers `MathFormulaItem` under `dk.insanitysmp.smaxplus 1.0` and exposes `AppSettings`, `ToolInstaller`, `Workspace`, `MaximaRef`, `McpServer`, and `AboutData` as QML root context properties.

### 4.2 Settings & Dock Layout Persistence (`AppSettings`)
Persists all user preferences in `KSharedConfig::openConfig()` across six groups.
- **`Engines`**: `MaximaPath`, `GnuplotPath`, `PdflatexPath`, `DvisvgmPath`, `UsePdflatex`, `NumericPrecision` (4–64), `PreferFloatOutput` (`numer`).
- **`Appearance`**: `EditorFontSize`, `DefaultOutputView` (`math2d`, `unicode2d`, `linear`, `latex`, `maxima`), `FormatMaximaSymbols`, `UiStyle` (`breeze`, `fusion`), `ColorScheme` (`system`, `light`, `dark`).
- **`Plotting`**: `PlotWidth`, `PlotHeight`, `DefaultPlotStyle` (`breeze` [default], `breeze_light`, `breeze_dark`, `gnuplot`), `DefaultExportPlotStyle` (`gnuplot` [default], `breeze`, `breeze_light`, `breeze_dark`), `PlotConfigAutoUpdate` (default `true`), and legacy `SyncPlotThemeWithBreeze`.
- **`EditorAssistance`**: `InlineCompletionEnabled`, `ParameterHintsEnabled`, `CompletionMinPrefixLength`, `CompletionInsertMode`.
- **`MCP`**: `Enabled`, `AllowSettingsChanges` (both disabled by default).
- **`PanelLayout`**: `LeftPanelViews`, `RightPanelViews`, `HiddenViews`, `LeftPanelVisible`, `RightPanelVisible`, `LeftPanelWidth`, `RightPanelWidth`, `ActiveLeftView`, `ActiveRightView`.

Provides auto-detection of `maxima` and `gnuplot` via `QStandardPaths::findExecutable`, exposing `maximaAvailable` / `gnuplotAvailable` so the UI displays non-blocking `Kirigami.InlineMessage` guidance when a binary is missing. Also centralizes dock-layout transitions (`toggleView`, `showAndFocusView`, `moveViewToPanel`, `resetPanelLayout`) with invariant validation (`ensureValidLayout`) so every known tool view always belongs to exactly one panel.

The notebook and Settings share a `ToolInstaller` that runs the system package manager asynchronously on user request. After each exit, `AppSettings` repeats detection, including registered installations on Windows. The existing `toolStatusChanged` connections propagate new paths to open notebooks and the Maxima reference. The installer reports one row per missing tool (`progress`) plus a one-line `activity`; a tool the active package manager has no package for becomes an offer instead, and `ToolPackageInstaller` then downloads a pinned release off the GUI thread into a staging sibling, verifies the pinned SHA-256 (a missing or mismatched digest is a hard failure and nothing is written), validates archive entries (regular files/directories only, bounded size/count, paths contained) before unpacking through the platform `tar`, and swaps the verified result into `<AppLocalDataLocation>/tools/<tool>/bin`. Nothing is downloaded before `confirmDownloads()`, so the user always sees the source first. See [tool resolution](SETTINGS.md#57-tool-resolution-resolveexecutable-resolved-available).

### 4.3 Workspace & Document Model (`WorkspaceManager`, `NotebookDocument`, `CellModel`)
- **`WorkspaceManager`** owns the list of open `NotebookDocument*` tabs, tracks `currentIndex` and `inspectorCellId`, retains pending Reference lookups until a dock view consumes them, handles Save / Open / Export URLs, clipboard copies, transient notifications, and propagates live `Kirigami.Theme` colors (`background`, `foreground`, `gridColor`, `accentColor`) to every open document for Breeze-matched Gnuplot rendering.
- **`NotebookDocument`** owns an ordered list of pages (`std::vector<NotebookPage>`), each with its own `CellModel`; `cellModel()` returns the active page's model. It owns one `QUndoStack` (with clean/dirty tracking, macros, and `UndoCommands` for add/delete/move cell, add/rename/move/remove/duplicate page, move cell between pages, coalesced text and title edits, plot configuration/view edits, Maxima plot extract/unbind, clear outputs, and symbol snapshots), one dedicated `MaximaSession` shared by all pages, one `LuaSession`, one `SymbolRegistry`, one `GnuplotEngine`, one `LatexEngine`, and a per-document `QTemporaryDir` for plot, LaTeX, and embedded image previews. It orchestrates cell evaluation, sequential `evaluateAll()` / `evaluatePage()` across engines in notebook order, plot zoom/pan/3D-rotation/reset, Maxima plot extraction (`extractMaximaPlotToCell`, `unbindPlotCell`) with cross-page auto-update sync and custom-field preservation, separate editor vs export plot style resolution, SVG (1×) / PNG (2×) export, and session interrupt/restart. `PageModel` projects the page list for the **Pages** view, and `OutlineModel` flattens pages and their cells for the collapsible **Outline**.
- **`CellModel`** is a `QAbstractListModel` exposing 50+ QML roles covering `CellType::Math`, `CellType::Plot` (with `PlotSpec`, per-plot size/editor style/export style, Maxima binding fields, and separate `plotCollapsed` / `cellCollapsed` states), `CellType::Markdown`, `CellType::Latex` (with preview and fallback state), `CellType::Image` (with `ImageSpec` and preview state), and `CellType::Lua` (`luaOutput` / `luaHasValue`), plus cell add/remove/reorder (header buttons or drag-and-drop via `CellDragHandle`), optional per-cell titles (`title` / `TitleRole`, editable via `CellTitleEditor` and undoable through `EditCellTitleCommand`), and summary generation for the Document Outline and cell headers with custom-title precedence.

Notebook and plot exports run on QtConcurrent workers using snapshots of the cells, export settings, and resolved plot styles. The snapshot keeps temporary preview assets available when the tab closes. Workspace notifications and clipboard updates run on the GUI thread. Each notebook’s LaTeX preview engine processes at most two jobs at a time and replaces queued requests for the same cell.

### 4.4 Persistent Maxima Engine (`MaximaSession`)
- Maintains a long-lived `QProcess` running `maxima --very-quiet` per notebook tab. Startup and shutdown use process signals so the notebook stays responsive.
- Uses a FIFO `QQueue<PendingRequest>` so multi-cell **Evaluate All** runs deterministically without prompt interleaving.
- **`normalizeExpression()`** strips trailing `;`/`$` terminators and converts multi-statement cells (outside strings, comments, parentheses, and brackets) into Maxima compound expressions `(stmt1, stmt2, ...)`.
- **Resilient self-contained protocol**: Each evaluation sends a self-contained `block([__smax_p, __smax_r, ...], ...)` with unique per-request markers (`@@SMAX_BEGIN_<tok>@@`, `@@SMAX_TEX_<tok>@@`, `@@SMAX_LIN_<tok>@@`, `@@SMAX_2D_<tok>@@`, `@@SMAX_VARS_<tok>@@`, `@@SMAX_FUNCS_<tok>@@`, `@@SMAX_ERR_<tok>@@`, `@@SMAX_END_<tok>@@`):
  - Survives user calls to `kill(all)` without losing framing logic.
  - Wraps execution in `errcatch(eval_string(...))` so Maxima errors report cleanly without crashing or desynchronizing the session.
  - Returns `__smax_r` from the top-level block so Maxima's `%` (previous output) works naturally across cells.
  - Extracts user-defined `values` and `functions` (via `apply(fundef, [op(...)])`) while filtering internal `__smax_*` locals.
- **Inline Maxima Plot Capture**: Before each evaluation, configures `set_plot_option([plot_format, gnuplot])`, `[run_viewer, false]`, and `[gnuplot_out_file, "<temp>/maxima_plot.gp"]`. If Maxima's `plot2d`/`plot3d`/`contour_plot` writes to that file, `MaximaSession` reads the generated `.gp` script into `MaximaEvalResult::capturedPlotScript`, and `NotebookDocument` immediately restyles and renders it inline via `GnuplotEngine`; the captured-plot toolbar supports direct SVG and PNG export.
- **Interrupt & Recovery**: Sends `SIGINT` on Unix (`#ifdef Q_OS_UNIX`) and cleanly restarts the session, plus enforces a 30-second per-evaluation watchdog timer.

LaTeX previews and exports run each `pdflatex` and `dvisvgm` job in a fresh temporary directory. The TeX process requests restrictive file access and disables shell escape. Because TeX Live 2026 no longer enforces the read restriction, previews and PDF export use the built-in renderer for notebooks opened from disk until the user grants per-tab permission. SVG conversion disables specials that can embed external resources or raw SVG. [TeX Live change record](https://tug.tug.org/pipermail/tex-live-commits/2026-January/035883.html)

#### Interactive variables

Each document stores up to 64 sliders in optional `.smax` metadata (`sliders` and `sliderAutoRecalculate`). A local Maxima `block` binds their values during each evaluation, including Plot cell expressions. Removing a slider releases its binding. Playback belongs to the QML panel and stops on a tab switch or collapse.

`SliderSettings::dependentCells` scans identifiers, simple assignments, function definitions and active plot placeholders in notebook order. The scan skips strings, comments and shadowing function arguments. It cannot infer arbitrary dynamic Maxima code. The document invalidates this cache on edits, marks affected results `outdated`, and collects pending cell IDs. An 80 ms timer waits until the engines are idle before submitting one batch in order. A later change during execution keeps the result marked until a fresh evaluation succeeds. Disabling automatic updates stops the timer.

Automatic replay requires the same Math input or Plot placeholder list already submitted during this session. Opening and recovering notebooks restore settings and stale flags without running Maxima. Restarting Maxima clears the list of eligible inputs.

### 4.4a Bundled Lua Runtime & Shared Symbols (`LuaSession`, `SymbolRegistry`)
- **`LuaSession`** owns a lazily started `QThread` worker with a Lua 5.4.9 `lua_State` per notebook. It opens the standard libraries except `debug`, replaces `print`/`io.write`/`io.stdout`/`io.stderr` with output capture, disables `os.exit`, `io.read`, and stdin reads, and exposes the `smax.get` / `smax.set` / `smax.origin` module. A persistent proxy `_ENV` records bare global writes while `local` variables stay private. Scalar globals and global functions are staged; functions are captured as canonical anonymous Lua source (`function(...) ... end`) with `isFunction`, cached by value, and reconstructed as callable Lua functions by `smax.get` with the cell environment proxy. Closures with non-`_ENV` upvalues and ambiguous multi-function line windows are refused rather than published with wrong bodies; chunk sources use bounded FIFO eviction. Tables remain private. Published functions are called only as `${f(args)}` placeholders: Math and Plot resolution invokes `smax.get("name")(args)` in the Lua worker so it uses the active registry entry (including `smax.set` functions and undo/delete fallbacks), then substitutes the finite scalar result (number, boolean, or string) before Maxima/Gnuplot sees the expression; `${f}` and `${f}(args)` forms are rejected. Expression-first evaluation (`return <source>`) preserves exact line numbers; a `lua_sethook` watchdog enforces `Esc` interruption and a 30-second timeout without destroying the session. **`LuaSyntaxChecker`** compiles a cell with the same two attempts on a private `lua_State` (no libraries opened, nothing executed) and shares its `chunk:line: message` parsing with `LuaSession::formatLuaError`, so inline diagnostics and runtime errors agree. **`LuaCellFileStore`** materialises cells as `<cellId>.lua` (restricted to safe portable ids) under a per-notebook directory marked as SMaxPlus-owned and guarded by a `QLockFile`; only lock-owning documents may delete it, and the startup sweep requires the marker while excluding hidden, system, and symlink entries. `NotebookDocument` owns write-through, fingerprints, normalised CRLF reload, and the manual, undoable conflict-aware reload. **`LuaLinter`** runs luacheck with a generated `.luacheckrc` (`std = "lua54"`, the `smax` global, `ignore = {"111", "112", "113"}` because a cell's globals are published symbols that outlive the chunk, and by default the 6xx formatting codes behind the **Formatting warnings** setting), passes `--no-default-config`, and feeds the cell over stdin, so no cell file is involved and the user's own config is never executed; it accepts only exit codes 0 and 1, parses the plain formatter, and shifts line-1 expression columns back by 7. **`LuaLanguageClient`** speaks just enough LSP to `initialize`, `textDocument/didOpen` the cell as an unsaved synthetic document (wrapping expression cells with `return `), and read the `publishDiagnostics` it publishes, with 0-based positions converted to the editor's 1-based ones, version-filtered stale notifications, bound header/frame buffers, and normalised URI comparison. The server needs a workspace root before it publishes anything, so it gets one of its own (`<data>/lua-lsp`) with an atomically written `.luarc.json` declaring the `smax` global, Lua 5.4, and (by default) a `diagnostics.disable` list for style and formatting codes, kept apart from the cell-file folder. One server serves a whole check round, workers are cancellable on tab close, and every failure path (missing binary, failed handshake, timeout) degrades to the syntax check. See [LUA_EDITOR_ASSISTANCE.md](LUA_EDITOR_ASSISTANCE.md).
- **`SymbolRegistry`** is document-owned and shared across pages. Each cell stages writes (`replaceSymbolsForCell`) and the active value is the highest revision (last writer wins), so deleting or re-evaluating a cell reveals the next writer. Snapshots/restores make delete, page delete, and insert undoable. Maxima assignments are synced from `MaximaEvalResult::variables` plus `extractAssignedVariableNames()`; `kill()` removes Maxima-origin symbols. `clearOrigin()` powers **Restart Maxima Kernel** without touching Lua symbols.
- **Cross-engine flow:** no engine invokes another. Math cells run `substituteMathPlaceholders()` before slider binding and Maxima evaluation; Plot cells resolve registry hits first (except active Maxima-origin sliders) and send only misses to a Maxima batch. Sequential **Evaluate All**/**Evaluate Page** uses `m_evalQueue` and `advanceEvalQueue()` so Lua → Math → Plot/LaTeX complete in notebook order, including synchronous fast-fails and asynchronous engine callbacks.

### 4.5 Gnuplot Rendering Engine (`GnuplotEngine`)
- **Styling (`resolvePlotStyle`, `resolveThemeForStyle`, `breezeLightTheme`, `breezeDarkTheme`)**: Supports four explicit plot styles—**Breeze (System)** (`breeze`), **Breeze Light** (`breeze_light`), **Breeze Dark** (`breeze_dark`), and **Classic Gnuplot** (`gnuplot`, preserving Gnuplot's native colors/linetypes/palette on a white canvas)—plus per-plot `auto` following the app-wide Editor or Export default.
- **`buildScript()`** generates complete Gnuplot scripts for five modes:
  1. `plot2d`: multi-curve Cartesian `plot` with KDE Breeze palette or native Gnuplot line colors.
  2. `plot3d`: `splot` with `pm3d depthorder`, `hidden3d`, Breeze or native Gnuplot palette, and configurable `set view rotX, rotZ`.
  3. `parametric`: `set parametric`, `set trange`, equal aspect ratio, paired `(x(t), y(t))` curves.
  4. `polar`: `set polar`, polar grid, `r = f(t)` curves.
  5. `script`: raw user Gnuplot script wrapped with the resolved terminal/output preamble.
- **Process input validation** checks the final script before both preview and export, including scripts captured by Maxima or loaded from a notebook. The renderer accepts numeric expressions, inline numeric data, and supported plot and styling commands. It skips Gnuplot startup scripts and controls the terminal and output path.
- **`convertPowersToGnuplot()` & `maximaExprToGnuplot()`** translate `^` → `**`, Maxima constants `%pi` → `pi` and `%e` → `exp(1)`, bigfloat exponents, `ceiling`/`signum`, and integer division numerators (`1/2` → `1.0/2`) in structured expressions, preserving quoted strings and modulo operators.
- **Maxima expressions in standalone plots.** `NotebookDocument::renderPlotCell()` resolves `${...}` placeholders from `SymbolRegistry` first. Lua symbols become Gnuplot-ready text immediately; Maxima expressions and active Maxima-origin sliders are submitted in one internal `MaximaSession` batch request per plot. The request preserves `%` and the visible evaluation count. `redrawPlotCell()` and image exports reuse the resolved values without executing Maxima. Gnuplot reports the numeric bounds of expression-based axes for zoom and pan. Plot cards show origin-badged placeholder chips that jump to the defining cell. See [Gnuplot script generation](GNUPLOT_ENGINE.md#4-script-generation-buildscript).
- **`MaximaSymbolFormatter`** applies Unicode symbol formatting to literal Gnuplot labels and titles while preserving escape sequences and line continuations.
- **`parseMaximaPlot()` & `cleanMaximaRawScript()`** parse Maxima `plot2d`/`plot3d` calls and generated `.gp` headers to populate mode, expressions (rewriting domain variables to `x`/`y`/`t`), labels, ranges, grid, legend, and clean raw script fallbacks for discrete/non-structured plots.
- **`restyleMaximaPlotScript()`** strips Maxima's `set term GNUTERM` and hardcoded white background rectangle, applies the resolved Breeze or Classic Gnuplot theme, and optionally injects `PlotSpec` overrides (size, title, axis labels, ranges, grid, legend, 3D view angles) while preserving Maxima's sampled inline data.
- Each notebook runs up to two asynchronous Gnuplot previews at a time. A new request for the same cell supersedes its queued or running preview. The timeout starts at launch. SVG/PNG/PDF export uses the synchronous renderer separately.

### 4.6 Native 2D Math Renderer (`src/math/`)
- **`LatexParser`**:
  - Preprocesses Maxima `tex1()` quirks (removing comments and display wrappers, normalizing Maxima's conditional `\ifx\endpmatrix\undefined\pmatrix{\else\begin{pmatrix}\fi ...` wrappers into standard `\begin{pmatrix}...\end{pmatrix}`).
  - Recursive-descent parser producing a typed `MathAst::Node` tree supporting `Fraction` (`\frac` and TeX infix `\over`), `Sqrt` (square and nth roots), `Script` (`_`, `^`, primes `'`), `BigOp` (`\int`, `\iint`, `\sum`, `\prod`, `\lim` with bounds), `Delimited` (`\left` / `\right`), `Matrix` (`pmatrix`, `bmatrix`, `vmatrix`, `matrix`, `array`, `cases`), binomial coefficients (`\\choose` and `\\binom`), Greek letters, one-sided limit arrows, matrix power delimiters, math operators, known functions, font styles (`\it`, `\rm`, `\bf`, `\mathrm`, `\mathbf`), and spacing commands.
  - Bounds parser nesting and reports malformed expressions. Parse failures and unsupported TeX macros trigger `fallbackRecommended`.
- **`MathFormulaRenderer` & `MathFormulaItem`** (`QQuickPaintedItem`):
  - Two-pass box-metrics measurement (`width`, `ascent`, `descent`) and antialiased `QPainter` rendering using serif math fonts (`STIX Two Math` / `DejaVu Serif` / `Liberation Serif` / `Noto Serif`), vector-drawn stretching delimiters (`( ) [ ] { } | ‖`), vector radical signs, and fraction bars colored from `Kirigami.Theme.textColor`.
  - Measurement and painting use the same geometry for scripts, operator bounds, radical indices, and matrix cells. Aligned equations and piecewise cases use their environment’s column alignment.
  - Bounds recursion independently in both measurement and painting.
  - Builds reusable paint commands with cached measurements, interned fonts, and command bounding boxes. Text-color changes reuse the commands, the parsed AST is released after layout, and `MathFormulaItem` paints only the visible `Flickable` viewport.
  - Shared between interactive QML display (`MathFormulaItem`) and offscreen high-DPI PNG generation (`MathFormulaRenderer::renderToImage` / `renderToPngFile`) for PDF and TeX report exports.
  - Automatically exposes `implicitWidth` / `implicitHeight` for horizontal flicking in wide formulas.

### 4.7 Persistence & Export (`NotebookSerializer`, `NotebookExporter`)
- File saves stream indented JSON directly into a byte buffer through `QSaveFile` and encode embedded images in 48 KiB blocks. The in-memory `toJson()` helper produces the same bytes. Loading streams UTF-8 JSON and base64 image payloads directly into notebook structures while computing SHA-256 incrementally.
- `WorkspaceManager` owns `NotebookRecovery`. GUI startup scans local recovery files and offers unlocked copies through `RecoveryDialog.qml`. A timer schedules one background write at a time for modified tabs. Only a successful save, a return to the clean state, or an explicit discard retires a copy. See [Persistence](PERSISTENCE.md#56-autosave-and-recovery).
- Before replacing the original file, the serializer checks its SHA-256 against the version opened or saved by that tab. A conflict keeps the tab dirty and offers guidance to save elsewhere.
- **`.smax` Native Format (`NotebookSerializer`)**: Indented JSON (`format: "dk.insanitysmp.smaxplus.notebook"`, `version: 2`) preserving document title, custom `latexPreamble`, per-notebook `exportOptions` (`math2dAsLatex`, `pdfCellFrames`, `texNumberedHeadings`), the ordered `pages` array (`id`, `title`, `cells`), the `activePageId`, cell order, inputs, optional per-cell `title`, cached math outputs, view modes (`math2d`, `unicode2d`, `linear`, `latex`, `maxima`), captured Maxima plot scripts and overrides, Maxima-to-Plot binding state (`boundMathCellId`, `boundAutoUpdate`, `boundPlotScript`, `plotCustomFields`), collapse states (`collapsed`, `plotCollapsed`), `ImageSpec` data and display settings, and full `PlotSpec` configurations (including per-plot `width`, `height`, `style`, and `exportStyle`). Legacy v1 files with a top-level `cells` array load as a single `"Page 1"`. Streamed saves remain byte-identical to `toJson()`.
- **Exporters (`NotebookExporter`)**:
  - **Markdown (`.md`)**: Report-style Markdown following each Math cell's selected output format (`math2d` as `$$...$$` or companion PNG, `unicode2d` as preformatted 2D ASCII/Unicode code block, `linear` as plaintext, `latex` as fenced `latex` block, `maxima` as fenced `maxima` block) with rendered plot PNGs in `<name>_assets/`.
  - **LaTeX (`.tex`)**: Standalone report-style `article` document using `amsmath`/`amssymb`/`graphicx`/`hyperref` with full Markdown-to-TeX conversion (`markdownToLatex`, configurable numbered vs unnumbered headings, preserving `$...$`/`$$...$$` math), per-cell Math output formatting (hiding Maxima input unless set to `maxima`, and suppressing Maxima's temporary `maxima_plot.gp` return artifact; `math2d` exported as proper LaTeX by default via `math2dAsLatex` or as companion high-DPI PNGs in `<name>_assets/`; `unicode2d` as aligned 2D ASCII/Unicode `verbatim`; `linear` as plaintext; `latex` as raw TeX verbatim), Lua code highlighted with `minted`, and rendered Plot PNGs included via `\includegraphics`.
  - **Maxima Script (`.mac`)**: Runnable Maxima batch file with Markdown notes as `/* ... */` comments and plot cells converted to `plot2d`/`plot3d` calls.
  - **PDF (`.pdf`)**: High-resolution A4 report PDF generated via `QPdfWriter` + `QTextDocument` with a custom `QTextObjectInterface` that renders SVGs (Gnuplot plots and `pdflatex`+`dvisvgm` LaTeX) directly as vector graphics and 5× high-DPI PNG fallbacks cleanly into the PDF; Lua code is syntax-highlighted with KSyntaxHighlighting-colored HTML spans (clean document layout by default, or optional notebook cell frames/badges via `pdfCellFrames`).

---

## 5. Kirigami Breeze UI Architecture (`src/qml/`)

- **Unified Non-Overlapping Window Header (`Main.qml`)**:
  - Stacked inside `Kirigami.ApplicationWindow.header` (avoiding `Kirigami.ApplicationWindow.menuBar` overlay collisions):
    - **Row 1 (Slim 28px Breeze MenuBar)**: Standard `Controls.MenuBar` (`File`, `Edit`, `Notebook`, `Cell`, `Maxima`, `View`, `Help`), relying on the desktop's native window titlebar and controls.
    - Notebook tabs and icon-only actions expose accessible names. The MCP status indicator is a focusable button that opens Settings.
    - Menu actions use distinct mnemonics within each English menu. Literal ampersands in menu actions and button text use `&&`.
    - **Row 2 (Notebook Tabs)**: Custom `RowLayout` `TabButton` delegates (icon + left-aligned eliding label without mnemonic underlines + compact `window-close-symbolic` close button), `+` new tab button, and Maxima session status badge.
  - First-save dialogs are seeded from their target document: unsaved notebooks use a safe `.smax` filename derived from the title in the dialog's current folder, while saved notebooks retain their existing filename for **Save As**.
- **Symmetric Dockable Side Panels (`Main.qml`, `DockPanel.qml`)**:
  - Central `Kirigami.Page` hosts a horizontal `Controls.SplitView` containing `[Left DockPanel | NotebookPage | Right DockPanel]` with Breeze-styled split handles and debounced width persistence to `AppSettings`.
  - Six standalone tool views—`PaletteView`, `OutlineView`, `PagesView`, `InspectorView`, `SymbolsView`, and `ReferenceView`—can be docked in either panel, toggled on/off from `View`, reordered within a panel, and moved between panels via drag-and-drop, tab context menu, or **View → Move View to Panel**. The **Pages** view is docked in the left panel and visible by default; existing configurations gain it on load.
  - Dock tabs and Reference category filters scroll horizontally in narrow panels; their scrollbars occupy a lane below the buttons only while the row overflows.
- **Inspector (`InspectorView.qml`)**:
  - Context-sensitive cell inspector supporting both **Plot / Inline Maxima Plot cells** (top **Copy SVG / Copy PNG** and **Export SVG / Export PNG** buttons, contextual Maxima link controls, live preview canvas, zoom/pan/3D-rotate controls, collapsible **Plot Configuration** with Editor/Export styles, size, titles, ranges, Grid/Legend, Samples, 3D angles, **Auto-update**, and **Gnuplot Script** viewer), **Image cells** (Copy/Save/Replace/Paste actions, image metadata, Display options for caption/width/alignment, and Storage options for switching between Embedded and Linked modes), and **Lua/Math owned symbols** (a list of shared symbols defined by the selected cell, with origin badges).
- **Notebook Cell Cards (`NotebookPage.qml`, `MathCellCard.qml`, `LuaCellCard.qml`, `PlotCellCard.qml`, `MarkdownCellCard.qml`, `LatexCellCard.qml`, `ImageCellCard.qml`)**:
  - Uses `org.kde.syntaxhighlighting` `SyntaxHighlighter` with `"Maxima"`, `"Lua"`, `"Gnuplot"`, `"Markdown"`, and `"LaTeX"` definitions.
  - Every cell has a header chevron to collapse the entire cell down to its summary line; Plot cells and inline captured Maxima plots also provide a separate chevron to collapse only the rendered plot image while keeping inputs/controls visible.
  - Every cell header includes `CellTitleEditor`, which shows an optional custom cell title (or the summary when collapsed) and opens an inline editor on click; Enter commits, Escape cancels, and an empty value restores the summary fallback. Title edits are undoable.
  - `Shift+Enter` evaluates the active Math/Lua/Plot/LaTeX cell or renders the active Markdown cell; while a Plot X/t or Y range field has focus, it also commits the pending range value and renders the plot. `Ctrl+Shift+Enter` evaluates all cells; `Ctrl+Shift+M/G/N/L/I/U` inserts Math/Plot/Markdown/LaTeX/Image/Lua cells; `Esc` interrupts Maxima or Lua.
  - Cell editors support **Ctrl+Tab** and **Shift+Tab** to move focus while preserving plain **Tab** for editing and completion. The Notebook Settings preamble uses plain **Tab** to move forward.
  - Notebook insertion and cell action bars wrap within their panes. Image previews use the available width while reserving height independently of scrollbar visibility.
  - The completion popup fits within the window and opens above the cursor if there is more room there. The selected row uses the theme’s highlighted text color for its badge.
  - `MathCellCard` provides inline ghost-text completion, parameter calltips, `F1` reference lookup, **2D Math / 2D Text / Linear / LaTeX** output views, clipboard copy, and inline Maxima plot capture with **Extract to Plot Cell** (replaced by a compact linked badge with **Focus Plot Cell** once extracted). `LuaCellCard` provides a Lua editor, execution badge, plain-text output with **Copy**, an error banner, a **Problems** block listing up to three syntax, luacheck, or language-server findings, and an **Inspector** button for owned symbols.
- **Built-in Interactive Guides & Settings (`GuidePage.qml`, `SettingsDialog.qml`)**:
  - Cell focus follows stable cell IDs through row insertions, moves, and removals. Dock snippets target the active expanded Math cell or create a new Math cell.
  - **Help** menu opens `GuidePage` directly to the **SMaxPlus Guide**, **Maxima Guide**, **Gnuplot Guide**, or **Lua Tools Guide** tabs; the **Lua Tools** tab documents the Lua checking layers and how to install them, the first guides feature clickable **Try in Notebook** / **Add Plot Cell** examples and external links to official Maxima and Gnuplot documentation, alongside **Configure SMaxPlus… (`Ctrl+,`)** and **About SMaxPlus** (`Kirigami.AboutPage`).

---

## 6. Embedded MCP Server (`src/mcp/`)

SMaxPlus exposes an opt-in Model Context Protocol (JSON-RPC 2.0, tools-only) server directly inside the GUI process so AI agents operate on the live `WorkspaceManager` and `NotebookDocument` instances:

```mermaid
flowchart LR
    Client["MCP Client"] -- "stdio (NDJSON)" --> Bridge["smaxplus --mcp\n(QCoreApplication)"]
    Bridge -- "QLocalSocket\n(per-user socket)" --> Server["McpServer\n(QLocalServer in GUI)"]
    Server --> Protocol["McpProtocol\nJSON-RPC 2.0"]
    Protocol --> Tools["McpTools\nTool Registry"]
    Tools --> WS["WorkspaceManager"]
    Tools --> Doc["NotebookDocument"]
    Tools --> Settings["AppSettings"]
    Tools --> Ref["MaximaReference"]
```

- **`McpBridge` (`src/mcp/McpBridge.h/.cpp`)**: Detected early in `main()` before `QApplication` is constructed; runs on a lightweight `QCoreApplication`, connects to `dk.insanitysmp.smaxplus.mcp-<user>`, auto-launches the GUI detached (up to 15 s) if MCP is enabled and no server is listening, and relays NDJSON lines between `stdin`/`stdout` and `QLocalSocket`. Never bypasses the Settings opt-in toggle.
- **`McpServer` (`src/mcp/McpServer.h/.cpp`)**: Manages the `QLocalServer` lifecycle from `AppSettings::mcpEnabled`, allows one active client at a time (rejecting extra clients with JSON-RPC `-32000`), caps incoming buffers, detects if another SMaxPlus window already holds the socket, and exposes live connection status and a copyable config snippet to QML.
- **`McpProtocol` (`src/mcp/McpProtocol.h/.cpp`)**: Transport-free JSON-RPC 2.0 dispatcher for `initialize`, `notifications/initialized`, `ping`, `tools/list`, and `tools/call`, emitting `notifications/tools/list_changed` when `AppSettings::mcpAllowSettingsChanges` toggles.
- **`McpTools` (`src/mcp/McpTools.h/.cpp`)**: Implements tools across workspace management, page management (`list_pages`, `add_page`, `rename_page`, `delete_page`, `move_page`, `select_page`, `move_cell_to_page`), cell CRUD (addressed by stable `notebook_id` / `cell_id` and resolved across pages, with prevalidated edits and undoable moves), Math and Lua evaluation (request-specific asynchronous results with `timeout_ms` and cancellation on cell removal or session restart, plus ad-hoc `evaluate_expression` and per-page `evaluate_all`), shared symbol inspection (`symbols` on cells, `shared_symbols` on `get_symbols`, `lua_running`/`lua_busy` state), Gnuplot rendering (returning PNG `image` content), session inspection, export (all pages or the current page), Maxima reference lookup, and preference settings (with executable paths permanently read-only).

---

## 7. Build System & Cross-Platform Details (`CMakeLists.txt`)

- Uses standard Qt6/KF6 CMake `find_package(...)` calls per KF6 framework (`KF6CoreAddons`, `KF6I18n`, `KF6Config`, `KF6IconThemes`, `KF6Kirigami`, `KF6SyntaxHighlighting`) without requiring Extra CMake Modules (ECM), so it builds cleanly across Arch Linux, Ubuntu 26.04, and Windows MSYS2 UCRT64.
- `include(cmake/BundleLua.cmake)` builds the vendored Lua 5.4.9 sources under `third_party/lua-5.4.9/` into the static `smaxplus_lua` target linked by `smaxplus_core`; `SMAX_LUA_SOURCE_DIR` overrides the source tree and `FetchContent` is a fallback. The project enables both C and C++ languages for the Lua sources.
- Uses `qt_policy(SET QTP0004 NEW)` and `QT_RESOURCE_ALIAS` so QML files in `src/qml/` register cleanly under the `dk.insanitysmp.smaxplus` QML module root.
- Windows portability:
  - `WIN32_EXECUTABLE TRUE` suppresses an extra console window on Windows.
  - Local SVG image paths normalize to `file:///C:/...` on Windows and `file:///...` on Unix.
  - POSIX `SIGINT` interrupt code is guarded with `#ifdef Q_OS_UNIX`.
- Installs binary (`smaxplus`), `.desktop`, AppStream `.metainfo.xml`, and scalable SVG icon under `GNUInstallDirs`.

---

## 8. Automated Testing (`tests/`)

Run the QtTest suites with `QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure`.
The [performance audit](PERFORMANCE.md) describes the separate Linux benchmarks and the workloads they cover.

| Suite | File | What It Verifies |
| --- | --- | --- |
| `tst_latexparser` | `tests/tst_latexparser.cpp` | `\over` & `\frac`, `\sqrt`, Maxima conditional `\ifx\endpmatrix` matrices, `\int`/Greek bounds, unknown macro detection |
| `tst_latexengine` | `tests/tst_latexengine.cpp` | LaTeX source classification, document assembly, error reporting, math-delimiter fallback, and live `pdflatex`/`dvisvgm` rendering |
| `tst_maximasymbolformatter` | `tests/tst_maximasymbolformatter.cpp` | Maxima constants and Greek names, alignment of multiline math output, and Gnuplot label formatting |
| `tst_gnuplotengine` | `tests/tst_gnuplotengine.cpp` | `^`/`%pi`/`%e` conversion, expression splitting, Breeze (System/Light/Dark) vs Classic Gnuplot styling, Maxima `plot2d`/`plot3d`/parametric/discrete parsing, override injection, and live Gnuplot SVG rendering |
| `tst_recovery` | `tests/tst_recovery.cpp` | Forced exit, recovery copies, failed calculations, conflicts, retries and cleanup |
| `tst_notebookio` | `tests/tst_notebookio.cpp` | `.smax` JSON round-trip (including plot config, binding, collapse, and Lua cell state), title-based save filename and local-file URL suggestions, exporters, Lua/Maxima export behavior, Maxima plot extraction/unbind/delete lifecycle, export-style SVG rendering, and `AppSettings` panel layout & plotting defaults |
| `tst_notebookexporter` | `tests/tst_notebookexporter.cpp` | LaTeX URL escaping and Markdown link sanitization, Markdown/LaTeX recursion bounds, image path validation (symlinks, spoofed embedded images, unlisted HTML images), bounded SVG rasterization, and atomic PDF export |
| `tst_maximasession` | `tests/tst_maximasession.cpp` | Expression normalization, live Maxima symbolic integration, variable/function symbol inspection, `1/0` error recovery, and inline `plot2d` Gnuplot script capture (auto-skips live part when `maxima` is absent) |
| `tst_maximareference` | `tests/tst_maximareference.cpp` | Prefix/calltip parsing, completion ranking/insertion modes, and non-interactive Maxima `describe()` manual lookups |
| `tst_undo` | `tests/tst_undo.cpp` | Per-notebook undo/redo for add/remove/move cells, coalesced text edits, plot config/view changes, Maxima plot extract/unbind/delete binding restoration, Lua symbol snapshot restore on cell/page delete, clear outputs, macros, and clean/dirty state sync |
| `tst_mcpprotocol` | `tests/tst_mcpprotocol.cpp` | MCP `initialize`/`ping`/`tools/list`, `tools/list_changed` notification on toggle, JSON-RPC error codes, and guard rails (dirty close, overwrite, read-only executable paths) |
| `tst_mcptools` | `tests/tst_mcptools.cpp` | Stable-ID workspace and cell CRUD, save/open round-trip, reference lookup, settings updates, live Maxima evaluation + ad-hoc `evaluate_expression`, Lua `add_cell`/`evaluate_cell`/`evaluate_all` and shared symbol payloads, page-scoped `evaluate_all` stability across reorders/removals, and live Gnuplot PNG image rendering |
| `tst_mcpbridge` | `tests/tst_mcpbridge.cpp` | `QLocalServer` ↔ `QLocalSocket` round-trip, disabled-server error, single-client slot rejection, and large multi-line NDJSON payloads |
| `tst_startuplog` | `tests/tst_startuplog.cpp` | Startup-log level mapping, UTC/PID line format, private file permissions, unusable-location rejection, and 1 MiB rotation |
| `tst_plottoolbar` | `tests/tst_plottoolbar.cpp` | Responsive plot controls and math output visibility when switching views and collapsing cells |
| `tst_cellmodel` | `tests/tst_cellmodel.cpp` | Cell model roles, insert/remove/move, plot-field application and clamping, summaries, Lua type/roles/summary, undo delegation |
| `tst_symbolregistry` | `tests/tst_symbolregistry.cpp` | Identifier validation, per-cell staging/fallback, last-writer-wins, snapshot/restore, origin clearing, formatting, and `${...}` substitution |
| `tst_luasession` | `tests/tst_luasession.cpp` | Bundled Lua runtime: lazy start, formatting, output capture, sandboxing, `smax` API, bare-global staging, errors, cancellation, restart, and interrupt |
| `tst_luasyntaxchecker` | `tests/tst_luasyntaxchecker.cpp` | Syntax diagnostics, expression/statement detection, bytecode rejection, line numbers, CRLF, size cap, concurrency |
| `tst_luacellfiles` | `tests/tst_luacellfiles.cpp` | Safe cell ids/editor arguments, atomic writes, marker+lock ownership, pruning, sweep guards, permissions |
| `tst_luacelllint` | `tests/tst_luacelllint.cpp` | Config escaping and isolation flags, plain-formatter parsing, expression column shifts, stdin/exit-code contract |
| `tst_lualanguageclient` | `tests/tst_lualanguageclient.cpp` | Framing bounds, URI normalisation, expression wrapping, workspace config, fake/live LSP lifecycle and degradation |
| `tst_toolpackageinstaller` | `tests/tst_toolpackageinstaller.cpp` | Pinned table, mandatory SHA-256, archive listing checks, links/bombs rejection, staging swap and failure preservation |
| `tst_appsettings` | `tests/tst_appsettings.cpp` | Defaults/reset, clamping, KConfig round-trip, tool resolution, Lua cell-file paths/URLs, color schemes, panel layout |
| `tst_toolinstaller` | `tests/tst_toolinstaller.cpp` | Linux and Windows commands, registered installations, missing tools, partial failures, async downloads, cancellation and retries |
| `tst_notebookdocument` | `tests/tst_notebookdocument.cpp` | Plot zoom/pan/rotate/reset, image helpers and clipboard, LaTeX fallback, help queries, Lua evaluation and symbols, Math `${...}` substitution and Maxima variable sync, registry-first Plot resolution, sequential Lua→Math→Plot evaluation, and interrupt handling |
| `tst_qml_cells` | `tests/tst_qml_cells.cpp` | EditorFocus.js, cell cards (including `LuaCellCard`), cell title editor, drag handle, Plot placeholder chips |
| `tst_pages` | `tests/tst_pages.cpp` | Page CRUD/duplicate/move, PageModel and OutlineModel (including multi-row `dataChanged` fan-out), page undo/redo, cross-page cell moves, shared Maxima session and Evaluate Page/All |
| `tst_interactivemath` | `tests/tst_interactivemath.cpp` | Slider persistence, dependency detection, live updates and plot tracing |
| `tst_qml_dockviews` | `tests/tst_qml_dockviews.cpp` | DockPanel and the six dock tool views, including Pages, the collapsible Outline, its Move to Page filtering/one-page guard, and inline-rename reset |
| `tst_qml_app` | `tests/tst_qml_app.cpp` | Notebook/Settings dialogs, GuidePage, NotebookPage, Main window integration |

---

## 9. CI/CD & Release Automation (`.github/`)

All three build workflows set `GIT_DEFAULT_HASH: sha256` (matching the SHA-256 GitHub repository), pin all third-party GitHub Actions to commit SHAs (with `actions/checkout` using `persist-credentials: false`), and build with `-DCMAKE_BUILD_TYPE=Release` into `build/` so PR, `main`, and release jobs share unified ccache and package caches via two local composite actions. `main-build.yml` and `release.yml` upload build artifacts via `actions/upload-artifact` (`v7`), and `release.yml` downloads them via `actions/download-artifact` (`v8`):

- **Shared Setup Actions (`.github/actions/`)**:
  - **`setup-linux/action.yml`** (`ubuntu:26.04` container): Switches APT to `azure.archive.ubuntu.com`, disables APT translations and `dpkg` fsyncs (`force-unsafe-io`), shares one unified `/var/cache/apt/archives` cache keyed by the action file across all workflows, installs the minimal Qt6/KF6/Maxima/Gnuplot/ccache toolchain, and restores/saves a unified Release `ccache` (`CCACHE_NOHASHDIR=true`, falling back to `main`'s cache on PRs and tags).
  - **`setup-windows/action.yml`** (`windows-latest` + `msys2/setup-msys2` `v2`, `UCRT64`): Adds Windows Defender path/process exclusions for MSYS2, temp, and workspace directories, restores/saves a unified Release `ccache`, and installs an identical UCRT64 package set across all workflows so MSYS2's pacman package cache is shared everywhere.
- **Pull Request Testing (`.github/workflows/pr-test.yml`)**:
  - **`test-linux`** & **`test-windows`**: Run full Release builds (warming from `main`'s ccache), execute all CTest suites under `QT_QPA_PLATFORM=offscreen`, and run the offscreen QML startup smoke test on both platforms.
- **Main Branch Builds (`.github/workflows/main-build.yml`)**:
  - Triggered on `push` to `main` touching build/source/packaging paths including `cmake/**` and `third_party/**` (plus manual `workflow_dispatch`).
  - Runs the full Linux (`ubuntu:26.04`) and Windows (`UCRT64`) Release builds, CTest suites, ELF COPY relocation check, and offscreen QML startup smoke test, packages Linux `.tar.gz` (with `README.md`, `LICENSE.txt`, and `THIRD_PARTY_LICENSES.md`) and Windows `.zip` (via batched `cp -t` + multi-threaded `7z`), verifies the staged Windows bundle contains every required KDE QML module and passes a smoke test with MSYS2's KDE QML path hidden, and uploads `smaxplus-linux-x86_64` and `smaxplus-windows-x86_64` build artifacts (retained for 90 days) for `scripts/install.sh` / `scripts/install.ps1` (`--main` / `--commit` and `-Main` / `-Commit`).
- **Release Testing & Packaging (`.github/workflows/release.yml`)**:
  - Triggered on `release: [published]` (plus manual `workflow_dispatch`). Workflow-level permissions are `contents: read`; `contents: write` is scoped solely to the `publish-release` job.
  - Restores `main`'s ccache read-only (`save-ccache: 'false'`), builds and tests both **`build-linux`** and **`build-windows`**, packages `.tar.gz` / `.zip` (including `LICENSE.txt` and `THIRD_PARTY_LICENSES.md`) + `.sha256` checksums (with the packaged-bundle Windows smoke test), and attaches all assets to the GitHub Release in **`publish-release`**.
- **OpenWiki Updates (`.github/workflows/openwiki-update.yml`)**:
  - Scheduled daily (plus `workflow_dispatch`) workflow using SHA-pinned actions to run `openwiki code --update` and open/update a pull request with refreshed `openwiki/` documentation.
- **macOS Note**: Not currently included in CI because Homebrew does not provide prebuilt bottles for the full KF6/Kirigami stack; adding macOS packaging cleanly would require a KDE Craft build pipeline.
