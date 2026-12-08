# SMaxPlus Architecture

**Application ID:** `dk.insanitysmp.smaxplus`  
**Stack:** C++20, CMake (Ninja), Qt 6, KDE Frameworks 6 (Kirigami, QQC2DesktopStyle / Breeze, KConfig, KI18n, KCoreAddons, KIconThemes, KSyntaxHighlighting), Maxima, Gnuplot

---

## 1. Overview & Design Goals

SMaxPlus is a desktop-first mathematical notebook application built with **KDE Kirigami** following the [KDE Human Interface Guidelines](https://develop.kde.org/hig/) and styled with **KDE Breeze** (`org.kde.desktop`). It combines:

- **Ordered notebook worksheets** with three cell types: **Math (Maxima)**, **Plot (Gnuplot)**, and **Markdown notes**.
- **Persistent per-notebook Maxima CAS sessions** retaining variables, user functions, assumptions, and `%` history across evaluations.
- **Native Qt/C++ 2D mathematical typesetting** rendered directly from Maxima's `tex1()` output using `Kirigami.Theme` Breeze colors, with automatic fallback to Maxima's 2D Unicode pretty-print.
- **Integrated Gnuplot plotting** supporting dedicated structured/script Plot cells, automatic inline capture of Maxima `plot2d`/`plot3d` calls, and a live interactive Plot Workbench.
- **Symmetric dockable side panels** (Left and Right) that can be resized, hidden, and freely reconfigured by moving tool views (`Palette`, `Outline`, `Plot`, `Symbols`) between panels.
- **Native persistence & multi-format export**: `.smax` JSON notebooks, plus export to PDF, LaTeX (`.tex`), Markdown (`.md`), and Maxima script (`.mac`).

---

## 2. High-Level Architecture

```mermaid
flowchart TB
    subgraph UI["Kirigami / QML UI Layer (src/qml/)"]
        Main["Main.qml\nUnified MenuBar + Window Controls\nNotebook TabBar + SplitView"]
        LeftDock["DockPanel (Left)\nMovable Tool Views"]
        RightDock["DockPanel (Right)\nMovable Tool Views"]
        NBPage["NotebookPage.qml\nMath / Plot / Markdown Cell Cards"]
        Views["Tool Views\nPaletteView · OutlineView\nPlotWorkbenchView · SymbolsView"]
        Dialogs["GuidePage · SettingsDialog · AboutPage"]
    end

    subgraph App["Application & Document Layer (src/app/)"]
        WS["WorkspaceManager\nOpen Tabs · File Dialog Actions\nBreeze Theme Sync · Clipboard"]
        Doc["NotebookDocument\nPer-Tab Coordinator"]
        Model["CellModel\nQAbstractListModel of NotebookCell"]
        Settings["AppSettings\nKConfig Persistence\nTool Detection · Panel Layout"]
        IO["NotebookSerializer (.smax JSON)\nNotebookExporter (.pdf/.tex/.md/.mac)"]
    end

    subgraph Math["Native 2D Math Renderer (src/math/)"]
        Parser["LatexParser\nMaxima tex1() -> MathAst"]
        Formula["MathFormulaItem\nQQuickPaintedItem + QPainter"]
    end

    subgraph Engines["External CAS & Plotting Engines (src/engine/)"]
        Maxima["MaximaSession\nPersistent QProcess (maxima --very-quiet)"]
        Gnuplot["GnuplotEngine\nScript Builder · Maxima .gp Restyler\nAsync SVG / Sync PNG+SVG Runner"]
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
    Doc --> Maxima
    Doc --> Gnuplot
    Doc --> Settings
```

---

## 3. Repository Structure

```text
SMaxPlusAI/
├── CMakeLists.txt                       # Qt6/KF6 build, QML module, install rules, CTest hookup
├── README.md                            # Feature summary and build/install instructions
├── .gitignore                           # Ignores build/, dist/, artifacts/, .ccache/
├── dk.insanitysmp.smaxplus.desktop      # XDG desktop entry
├── dk.insanitysmp.smaxplus.metainfo.xml # AppStream metadata
├── icons/
│   └── dk.insanitysmp.smaxplus.svg      # Breeze-styled scalable app icon
├── docs/
│   └── ARCHITECTURE.md                  # This architecture document
├── .github/workflows/
│   ├── pr-test.yml                      # PR CI: Ubuntu 26.04 + Windows UCRT64 tests + caching
│   └── release.yml                      # Release CI: Test + Linux/Windows packaging + GH Release upload
├── src/
│   ├── main.cpp                         # Breeze style setup, KAboutData, CLI parsing, QML registration
│   ├── app/
│   │   ├── AppSettings.h / .cpp         # KConfig settings, tool detection, dock panel layout state
│   │   ├── CellModel.h / .cpp           # QAbstractListModel for Math, Plot, and Markdown cells
│   │   ├── NotebookDocument.h / .cpp    # Per-notebook controller (CellModel + Maxima + Gnuplot)
│   │   ├── NotebookSerializer.h / .cpp  # Native .smax JSON v1 read/write
│   │   ├── NotebookExporter.h / .cpp    # Export to Markdown, LaTeX, Maxima script, and PDF
│   │   └── WorkspaceManager.h / .cpp    # Multi-tab document manager, welcome notebook, notifications
│   ├── engine/
│   │   ├── MaximaSession.h / .cpp       # Persistent Maxima QProcess session & protocol framing
│   │   └── GnuplotEngine.h / .cpp       # Gnuplot script builder, Breeze restyler, async/sync runner
│   ├── math/
│   │   ├── MathAst.h                    # Math AST node definitions
│   │   ├── LatexParser.h / .cpp         # Recursive-descent parser for Maxima tex1() LaTeX
│   │   └── MathFormulaItem.h / .cpp     # Native QQuickPaintedItem 2D math box layout & painter
│   └── qml/
│       ├── Main.qml                     # ApplicationWindow, unified header/MenuBar, SplitView
│       ├── NotebookPage.qml             # Scrollable cell list, action toolbar, status banners
│       ├── MathCellCard.qml             # Syntax-highlighted Maxima input, 2D/text/linear/LaTeX output
│       ├── PlotCellCard.qml             # Structured/script Gnuplot controls, SVG view, zoom/pan/export
│       ├── MarkdownCellCard.qml         # Toggleable rendered Markdown / syntax-highlighted editor
│       ├── DockPanel.qml                # Symmetric Left/Right dock panel with draggable tabs
│       ├── PaletteView.qml              # Greek symbols, calculus, algebra & matrix quick-insert
│       ├── OutlineView.qml              # Live cell navigation outline
│       ├── PlotWorkbenchView.qml        # Large interactive plot inspector & Gnuplot script view
│       ├── SymbolsView.qml              # Live Maxima variables & functions inspector
│       ├── GuidePage.qml                # Built-in SMaxPlus/Maxima/Gnuplot guides + interactive examples
│       └── SettingsDialog.qml           # Kirigami.FormLayout settings dialog
└── tests/
    ├── CMakeLists.txt                   # QtTest target definitions
    ├── tst_latexparser.cpp              # LaTeX AST & Maxima matrix parsing tests
    ├── tst_gnuplotengine.cpp            # Gnuplot script generation & Maxima .gp restyling tests
    ├── tst_notebookio.cpp               # .smax JSON round-trip, exporters, & dock layout state tests
    └── tst_maximasession.cpp            # Live Maxima evaluation, symbols, error recovery & plot2d tests
```

---

## 4. Core Subsystems

### 4.1 Application Bootstrap & Breeze Styling (`src/main.cpp`)
- Calls `KIconTheme::initTheme()` before `QApplication` initialization so Breeze icons resolve cleanly even outside Plasma (e.g., Hyprland/Wayland or Windows).
- Enforces KDE Breeze in Kirigami by setting `QQuickStyle::setStyle("org.kde.desktop")` (when `QT_QUICK_CONTROLS_STYLE` is unset) and `QApplication::setStyle("Breeze")` when available.
- Configures `KAboutData` (`dk.insanitysmp.smaxplus`, GPLv3) and `KLocalization::setupLocalizedContext(&engine)` from `KF6::I18nQml`.
- Parses positional CLI arguments to open `.smax` notebooks on startup; otherwise creates a sample Welcome Notebook via `WorkspaceManager::createWelcomeNotebook()`.
- Registers `MathFormulaItem` under `dk.insanitysmp.smaxplus 1.0` and exposes `AppSettings`, `Workspace`, and `AboutData` as QML root context properties.

### 4.2 Settings & Dock Layout Persistence (`AppSettings`)
Persists all user preferences in `KSharedConfig::openConfig()` across four groups:
- **`Engines`**: `MaximaPath`, `GnuplotPath`, `NumericPrecision` (4–64), `PreferFloatOutput` (`numer`).
- **`Appearance`**: `EditorFontSize`, `DefaultOutputView` (`math2d`, `unicode2d`, `linear`, `latex`).
- **`Plotting`**: `PlotWidth`, `PlotHeight`, `SyncPlotThemeWithBreeze`.
- **`PanelLayout`**: `LeftPanelViews`, `RightPanelViews`, `HiddenViews`, `LeftPanelVisible`, `RightPanelVisible`, `LeftPanelWidth`, `RightPanelWidth`, `ActiveLeftView`, `ActiveRightView`.

Provides auto-detection of `maxima` and `gnuplot` via `QStandardPaths::findExecutable`, exposing `maximaAvailable` / `gnuplotAvailable` so the UI displays non-blocking `Kirigami.InlineMessage` guidance when a binary is missing. Also centralizes dock-layout transitions (`toggleView`, `showAndFocusView`, `moveViewToPanel`, `resetPanelLayout`) with invariant validation (`ensureValidLayout`) so every known tool view always belongs to exactly one panel.

### 4.3 Workspace & Document Model (`WorkspaceManager`, `NotebookDocument`, `CellModel`)
- **`WorkspaceManager`** owns the list of open `NotebookDocument*` tabs, tracks `currentIndex` and `inspectorCellId`, handles Save / Open / Export URLs, clipboard copies, transient notifications, and propagates live `Kirigami.Theme` colors (`background`, `foreground`, `gridColor`, `accentColor`) to every open document for Breeze-matched Gnuplot rendering.
- **`NotebookDocument`** owns one `CellModel`, one dedicated `MaximaSession`, one `GnuplotEngine`, and a per-document `QTemporaryDir` for rendered SVG plots. It orchestrates cell evaluation, sequential `evaluateAll()`, plot zoom/pan/3D-rotation/reset, high-DPI SVG/PNG export, and session interrupt/restart.
- **`CellModel`** is a `QAbstractListModel` exposing 40+ QML roles covering `CellType::Math`, `CellType::Plot` (with `PlotSpec`), and `CellType::Markdown`, plus cell add/remove/reorder and summary generation for the Document Outline.

### 4.4 Persistent Maxima Engine (`MaximaSession`)
- Maintains a long-lived `QProcess` running `maxima --very-quiet` per notebook tab.
- Uses a FIFO `QQueue<PendingRequest>` so multi-cell **Evaluate All** runs deterministically without prompt interleaving.
- **`normalizeExpression()`** strips trailing `;`/`$` terminators and converts multi-statement cells (outside strings, comments, parentheses, and brackets) into Maxima compound expressions `(stmt1, stmt2, ...)`.
- **Resilient self-contained protocol**: Each evaluation sends a self-contained `block([__smax_p, __smax_r, ...], ...)` with unique per-request markers (`@@SMAX_BEGIN_<tok>@@`, `@@SMAX_TEX_<tok>@@`, `@@SMAX_LIN_<tok>@@`, `@@SMAX_2D_<tok>@@`, `@@SMAX_VARS_<tok>@@`, `@@SMAX_FUNCS_<tok>@@`, `@@SMAX_ERR_<tok>@@`, `@@SMAX_END_<tok>@@`):
  - Survives user calls to `kill(all)` without losing framing logic.
  - Wraps execution in `errcatch(eval_string(...))` so Maxima errors report cleanly without crashing or desynchronizing the session.
  - Returns `__smax_r` from the top-level block so Maxima's `%` (previous output) works naturally across cells.
  - Extracts user-defined `values` and `functions` (via `apply(fundef, [op(...)])`) while filtering internal `__smax_*` locals.
- **Inline Maxima Plot Capture**: Before each evaluation, configures `set_plot_option([plot_format, gnuplot])`, `[run_viewer, false]`, and `[gnuplot_out_file, "<temp>/maxima_plot.gp"]`. If Maxima's `plot2d`/`plot3d`/`contour_plot` writes to that file, `MaximaSession` reads the generated `.gp` script into `MaximaEvalResult::capturedPlotScript`, and `NotebookDocument` immediately restyles and renders it inline via `GnuplotEngine`.
- **Interrupt & Recovery**: Sends `SIGINT` on Unix (`#ifdef Q_OS_UNIX`) and cleanly restarts the session, plus enforces a 30-second per-evaluation watchdog timer.

### 4.5 Gnuplot Rendering Engine (`GnuplotEngine`)
- **`buildScript()`** generates complete Gnuplot scripts for five modes:
  1. `plot2d`: multi-curve Cartesian `plot` with KDE Breeze palette line colors (`#3daee9`, `#27ae60`, `#f67400`, `#9b59b6`, `#da4453`, `#1abc9c`, `#fdbc4b`).
  2. `plot3d`: `splot` with `pm3d depthorder`, `hidden3d`, Breeze gradient palette, and configurable `set view rotX, rotZ`.
  3. `parametric`: `set parametric`, `set trange`, equal aspect ratio, paired `(x(t), y(t))` curves.
  4. `polar`: `set polar`, polar grid, `r = f(t)` curves.
  5. `script`: raw user Gnuplot script wrapped with Breeze terminal/output preamble.
- **`convertPowersToGnuplot()`** translates `^` → `**` (outside quotes) and Maxima constants `%pi` → `pi`, `%e` → `exp(1)` in structured modes.
- **`restyleMaximaPlotScript()`** strips Maxima's `set term GNUTERM` and hardcoded white background rectangle, injecting Breeze Light/Dark terminal colors and accent curves while preserving Maxima's sampled inline data.
- Runs `gnuplot` asynchronously (`renderScriptAsync`, cancelling any superseded render for the same cell) for non-blocking UI updates, and synchronously (`renderScriptSync`) for SVG/PNG file export.

### 4.6 Native 2D Math Renderer (`src/math/`)
- **`LatexParser`**:
  - Preprocesses Maxima `tex1()` quirks (stripping outer `$$`/`\[`, normalizing Maxima's conditional `\ifx\endpmatrix\undefined\pmatrix{\else\begin{pmatrix}\fi ...` wrappers into standard `\begin{pmatrix}...\end{pmatrix}`).
  - Recursive-descent parser producing a typed `MathAst::Node` tree supporting `Fraction` (`\frac` and TeX infix `\over`), `Sqrt` (square and nth roots), `Script` (`_`, `^`, primes `'`), `BigOp` (`\int`, `\iint`, `\sum`, `\prod`, `\lim` with bounds), `Delimited` (`\left` / `\right`), `Matrix` (`pmatrix`, `bmatrix`, `vmatrix`, `matrix`, `array`, `cases`), Greek letters, math operators, known functions, font styles (`\it`, `\rm`, `\bf`, `\mathrm`, `\mathbf`), and spacing commands.
  - Tracks `unknownCommandCount` so unsupported TeX macros trigger `fallbackRecommended`.
- **`MathFormulaItem`** (`QQuickPaintedItem`):
  - Two-pass box-metrics measurement (`width`, `ascent`, `descent`) and antialiased `QPainter` rendering using serif math fonts (`STIX Two Math` / `DejaVu Serif` / `Liberation Serif` / `Noto Serif`), vector-drawn stretching delimiters (`( ) [ ] { } | ‖`), vector radical signs, and fraction bars colored from `Kirigami.Theme.textColor`.
  - Automatically exposes `implicitWidth` / `implicitHeight` for horizontal flicking in wide formulas.

### 4.7 Persistence & Export (`NotebookSerializer`, `NotebookExporter`)
- **`.smax` Native Format (`NotebookSerializer`)**: Indented JSON (`format: "dk.insanitysmp.smaxplus.notebook"`, `version: 1`) preserving document title, cell order, inputs, cached math outputs, view modes, captured Maxima plot scripts, and full `PlotSpec` configurations.
- **Exporters (`NotebookExporter`)**:
  - **Markdown (`.md`)**: Fenced `maxima`/`gnuplot` blocks and `$$...$$` display math.
  - **LaTeX (`.tex`)**: Standalone `article` document using `amsmath`/`amssymb` with escaped prose and `\[ ... \]` equations.
  - **Maxima Script (`.mac`)**: Runnable Maxima batch file with Markdown notes as `/* ... */` comments and plot cells converted to `plot2d`/`plot3d` calls.
  - **PDF (`.pdf`)**: High-resolution A4 PDF generated via `QPrinter` + `QTextDocument` with styled HTML cells and embedded SVG plot previews.

---

## 5. Kirigami Breeze UI Architecture (`src/qml/`)

- **Unified Non-Overlapping Window Header (`Main.qml`)**:
  - Stacked inside `Kirigami.ApplicationWindow.header` (avoiding `Kirigami.ApplicationWindow.menuBar` overlay collisions):
    - **Row 1 (Slim 28px Breeze MenuBar & Titlebar)**: Standard `Controls.MenuBar` (`File`, `Cell`, `Maxima`, `View`, `Help`), a true window-centered title overlay (`anchors.centerIn: parent` independent of left/right control widths), draggable empty area (`startSystemMove()` + double-click maximize/restore), and standard top-right symbolic Breeze window buttons (**Minimize**, **Maximize/Restore**, **Close** with explicit `Kirigami.Icon` `contentItem` so `KF6QQC2DesktopStyle` never drops the icon when painting the red hover background).
    - **Row 2 (Notebook Tabs)**: Custom `RowLayout` `TabButton` delegates (icon + left-aligned eliding label without mnemonic underlines + compact `window-close-symbolic` close button), `+` new tab button, and Maxima session status badge.
- **Symmetric Dockable Side Panels (`Main.qml`, `DockPanel.qml`)**:
  - Central `Kirigami.Page` hosts a horizontal `Controls.SplitView` containing `[Left DockPanel | NotebookPage | Right DockPanel]` with Breeze-styled split handles and debounced width persistence to `AppSettings`.
  - Four standalone tool views—`PaletteView`, `OutlineView`, `PlotWorkbenchView`, and `SymbolsView`—can be docked in either panel, toggled on/off from `View`, and moved between panels via:
    1. **Drag-and-drop** of tab headers (with a floating Breeze ghost chip in `dragOverlay`, target panel drop highlight, and edge drop strips when the opposite panel is hidden).
    2. **One-click arrow button** (`go-next` / `go-previous`) in the panel tab strip.
    3. **Tab context menu** or **View → Move View to Panel**.
- **Notebook Cell Cards (`NotebookPage.qml`, `MathCellCard.qml`, `PlotCellCard.qml`, `MarkdownCellCard.qml`)**:
  - Uses `org.kde.syntaxhighlighting` `SyntaxHighlighter` with `"Maxima"`, `"Gnuplot"`, and `"Markdown"` definitions.
  - `Shift+Enter` evaluates the active Math/Plot cell or renders the active Markdown cell; `Ctrl+Shift+Enter` evaluates all cells; `Esc` interrupts Maxima.
  - `MathCellCard` lets users switch between **2D Math**, **2D Text**, **Linear**, and **LaTeX** views, copy LaTeX/Maxima to clipboard, and inspect captured Maxima plots inline or in the Plot Workbench.
- **Built-in Interactive Guides & Settings (`GuidePage.qml`, `SettingsDialog.qml`)**:
  - **Help** menu opens `GuidePage` directly to the **SMaxPlus Guide**, **Maxima Guide**, or **Gnuplot Guide** tabs, featuring clickable **Try in Notebook** / **Add Plot Cell** examples and external links to official Maxima, Gnuplot, and KDE HIG documentation, alongside **Configure SMaxPlus… (`Ctrl+,`)** and **About SMaxPlus** (`Kirigami.AboutPage`).

---

## 6. Build System & Cross-Platform Details (`CMakeLists.txt`)

- Uses standard Qt6/KF6 CMake `find_package(...)` calls per KF6 framework (`KF6CoreAddons`, `KF6I18n`, `KF6Config`, `KF6IconThemes`, `KF6Kirigami`, `KF6SyntaxHighlighting`) without requiring Extra CMake Modules (ECM), so it builds cleanly across Arch Linux, Ubuntu 26.04, and Windows MSYS2 UCRT64.
- Uses `qt_policy(SET QTP0004 NEW)` and `QT_RESOURCE_ALIAS` so QML files in `src/qml/` register cleanly under the `dk.insanitysmp.smaxplus` QML module root.
- Windows portability:
  - `WIN32_EXECUTABLE TRUE` suppresses an extra console window on Windows.
  - Local SVG image paths normalize to `file:///C:/...` on Windows and `file:///...` on Unix.
  - POSIX `SIGINT` interrupt code is guarded with `#ifdef Q_OS_UNIX`.
- Installs binary (`smaxplus`), `.desktop`, AppStream `.metainfo.xml`, and scalable SVG icon under `GNUInstallDirs`.

---

## 7. Automated Testing (`tests/`)

Four QtTest suites run via `ctest --test-dir build --output-on-failure`:

| Suite | File | What It Verifies |
| --- | --- | --- |
| `tst_latexparser` | `tests/tst_latexparser.cpp` | `\over` & `\frac`, `\sqrt`, Maxima conditional `\ifx\endpmatrix` matrices, `\int`/Greek bounds, unknown macro detection |
| `tst_gnuplotengine` | `tests/tst_gnuplotengine.cpp` | `^`/`%pi`/`%e` conversion (preserving quoted strings), top-level expression splitting, 2D/3D Breeze-themed scripts, Maxima `.gp` restyling |
| `tst_notebookio` | `tests/tst_notebookio.cpp` | `.smax` JSON round-trip, Markdown/LaTeX/Maxima exporters, and `AppSettings` dock panel layout operations (`moveViewToPanel`, `toggleView`, `showAndFocusView`, `resetPanelLayout`) |
| `tst_maximasession` | `tests/tst_maximasession.cpp` | Expression normalization, live Maxima symbolic integration, variable/function symbol inspection, `1/0` error recovery, and inline `plot2d` Gnuplot script capture (auto-skips live part when `maxima` is absent) |

---

## 8. CI/CD & Release Automation (`.github/workflows/`)

Both workflows set `GIT_DEFAULT_HASH: sha256` (matching the SHA-256 GitHub repository) and use `actions/checkout@v5`, `actions/cache@v6`, and `actions/upload-artifact@v7`:

- **Pull Request Testing (`.github/workflows/pr-test.yml`)**:
  - **`test-linux`** (`ubuntu:26.04` container): Caches `/var/cache/apt/archives` and `/tmp/smax-ccache`, installs Qt6/KF6 (`libkirigami-dev`, `libkf6*`, `qml6-module-org-kde-*`), `maxima`, `maxima-share`, `gnuplot-nox`, and `ccache`; builds with Ninja, runs all 4 CTest suites under `QT_QPA_PLATFORM=offscreen`, and runs an offscreen QML startup smoke test.
  - **`test-windows`** (`windows-latest` + `msys2/setup-msys2@v2` `UCRT64` with `cache: true`): Caches MSYS2 pacman packages and `ccache`, builds with Ninja, and runs CTest under `QT_QPA_PLATFORM=offscreen`.
- **Release Testing & Packaging (`.github/workflows/release.yml`)**:
  - Triggered on `release: [published]` (plus manual `workflow_dispatch`).
  - Gates packaging behind `test-linux` and `test-windows`.
  - **`build-linux`**: Builds `Release`, stages `DESTDIR=... cmake --install`, packages `smaxplus-<version>-linux-x86_64.tar.gz` + `.sha256`, and attaches to the GitHub Release.
  - **`build-windows`**: Builds `Release`, runs `windeployqt6 --qmldir src/qml`, bundles KDE QML modules, `breeze-icons.rcc`, and transitive UCRT64 DLLs via `ldd`, packages `smaxplus-<version>-windows-x86_64.zip` + `.sha256`, and attaches to the GitHub Release.
- **macOS Note**: Not currently included in CI because Homebrew does not provide prebuilt bottles for the full KF6/Kirigami stack; adding macOS packaging cleanly would require a KDE Craft build pipeline.
