# SMaxPlus Automated Testing

**Scope:** the automated test system under [`tests/`](../../tests): its CMake
registration helper, the 31 CTest suites, the shared QML test harness, runtime
requirements, tool-skip behavior, the offscreen startup smoke test, and how to add
a suite.

**Authoritative sources:** [`tests/CMakeLists.txt`](../../tests/CMakeLists.txt)
(registration and suite list), [`CMakeLists.txt`](../../CMakeLists.txt)
(`smaxplus_core`, `BUILD_TESTING`, QML resources), every `tests/tst_*.cpp`, and the
CI workflow files under [`.github/`](../../.github). When this document and those
files disagree, the files win.

**Count note:** the registered count is **31** suites: the original 12 backend and
QML suites plus `tst_recovery`, `tst_cellmodel`, `tst_appsettings`, `tst_toolinstaller`,
`tst_toolpackageinstaller`, `tst_notebookdocument`, `tst_pages`, `tst_qml_cells`,
`tst_qml_dockviews`, `tst_qml_app`, `tst_plottoolbar`, `tst_luasyntaxchecker`,
`tst_luacellfiles`, `tst_luacelllint`, `tst_lualanguageclient`, `tst_notebookexporter`, and `tst_startuplog`.
See [§10](#10-documentation-consistency-notes).
---

## 1. Purpose & Responsibility

The test system is the repository’s regression safety net for the C++ core, the
QML layer, persistence/export, the Maxima/Gnuplot/LaTeX engines, undo behavior,
and the embedded MCP server. It is built only when `BUILD_TESTING` is enabled and
is driven by CTest; each suite is a standalone QtTest executable.

### 1.1 What this subsystem owns

| Area | Responsibility | Authoritative file |
| --- | --- | --- |
| Registration | Turn one `tst_*.cpp` file into an executable plus a CTest test | [`tests/CMakeLists.txt`](../../tests/CMakeLists.txt) (`smax_add_test`) |
| Test linkage | Give every suite access to the production C++ core and QtTest | [`tests/CMakeLists.txt`](../../tests/CMakeLists.txt), [`CMakeLists.txt`](../../CMakeLists.txt) (`smaxplus_core`, `BUILD_TESTING`) |
| QML test loading | Let a QtTest suite load QML components from the embedded QML module | [`tests/CMakeLists.txt`](../../tests/CMakeLists.txt) (`smax_attach_qml_resources`, `SMAXPLUS_QML_URL`), [`tests/QmlTestHelper.h`](../../tests/QmlTestHelper.h) |
| Isolation | Keep tests away from the user’s real KConfig state | `QStandardPaths::setTestModeEnabled(true)` in the suites |
| Optional engines | Detect external binaries and skip live slots cleanly | `QStandardPaths::findExecutable()` + `QSKIP()` in the suites |
| Headless execution | Run GUI-linked tests without a display server | `QT_QPA_PLATFORM=offscreen` in [`BUILDING.md`](BUILDING.md), [`AGENTS.md`](../../AGENTS.md), CI workflows |

### 1.2 What this document does not own

- **Architecture and subsystem layout:** [ARCHITECTURE.md](ARCHITECTURE.md).
- **Build prerequisites, dependencies, and installers:** [BUILDING.md](BUILDING.md).
- **Coding and test-registration conventions:** [CODE_STANDARDS.md](CODE_STANDARDS.md), especially §2.5 and §4.4.
- **CI/CD narrative:** [ARCHITECTURE.md](ARCHITECTURE.md) §9 and the workflows under [`.github/workflows/`](../../.github/workflows).
- **Terminology:** [Glossary](../GLOSSARY.md). Use its canonical terms (*cell*, *cell ID*, *captured plot*, *bound Plot cell*, *tool view*, etc.).
- **CI detail document:** [CI.md](CI.md).

---

## 2. Public Registration API

### 2.1 `smax_add_test(target source)`

Defined verbatim in [`tests/CMakeLists.txt`](../../tests/CMakeLists.txt):

```cmake
function(smax_add_test target source)
    add_executable(${target} ${source})
    target_link_libraries(${target} PRIVATE smaxplus_core Qt6::Test)
    add_test(NAME ${target} COMMAND ${target})
endfunction()
```

#### Parameters

| Parameter | Type | Required | Default | Meaning |
| --- | --- | --- | --- | --- |
| `target` | CMake target name (string) | Yes | — | Name of the test executable **and** the CTest test name. Existing names are `tst_<module>`. |
| `source` | Source path (string) | Yes | — | One `.cpp` file, relative to `tests/`. The helper compiles exactly this one source; it does not consume extra arguments. |

#### Return value

None. The function returns no CMake value and sets no output variable.

#### Exact effects

| Call | Effect |
| --- | --- |
| `add_executable(${target} ${source})` | Creates one executable target named `${target}` from the supplied source. |
| `target_link_libraries(${target} PRIVATE smaxplus_core Qt6::Test)` | Links the static production core and QtTest privately. The test therefore sees every non-`main.cpp` source in `smaxplus_core`, its `PUBLIC` include directory (`src/`), and its `PUBLIC` `SMAXPLUS_VERSION` definition. Tests do **not** link the `smaxplus` application target. |
| `add_test(NAME ${target} COMMAND ${target})` | Registers a CTest test with the same name as the target. When `COMMAND` names a CMake target, CTest runs that executable. |

The helper does **not** set a working directory, timeout, labels, environment
variables, or extra compile definitions. QML-specific definitions are added by the
caller after the helper (see §2.2), and runtime environment such as
`QT_QPA_PLATFORM` is supplied by whoever invokes CTest.

#### Why the core link matters

[`CMakeLists.txt`](../../CMakeLists.txt) builds `smaxplus_core` from every
non-`main.cpp` C++ source under `src/app`, `src/engine`, `src/math`, and `src/mcp`,
and gives it:

```cmake
target_compile_definitions(smaxplus_core PUBLIC
    SMAXPLUS_VERSION="${SMAXPLUS_BUILD_VERSION}"
)

target_include_directories(smaxplus_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)
```

A new production source used by a test must be added to `smaxplus_core`, not only
to `qt_add_executable(smaxplus src/main.cpp)`. See [CODE_STANDARDS.md](CODE_STANDARDS.md)
§2.1 and [`AGENTS.md`](../../AGENTS.md).

### 2.2 `smax_attach_qml_resources` and `SMAXPLUS_QML_URL`

QML test suites load production components through an embedded Qt resource
module. `smax_attach_qml_resources(target)` (in
[`tests/CMakeLists.txt`](../../tests/CMakeLists.txt)) calls
`qt_add_resources` for every file in `SMAX_QML_FILES`, using the same
`/qt/qml/dk/insanitysmp/smaxplus` prefix as the application, and defines
`SMAXPLUS_QML_URL="qrc:/qt/qml/dk/insanitysmp/smaxplus"`:

```cmake
function(smax_attach_qml_resources target)
    set(qml_prefix "/qt/qml/dk/insanitysmp/smaxplus")
    list(TRANSFORM SMAX_QML_FILES PREPEND "${PROJECT_SOURCE_DIR}/" OUTPUT_VARIABLE qml_files)
    qt_add_resources(${target} "qml_resources_${target}"
        PREFIX "${qml_prefix}"
        BASE "${PROJECT_SOURCE_DIR}/src/qml"
        FILES ${qml_files}
    )
    target_compile_definitions(${target} PRIVATE SMAXPLUS_QML_URL="qrc:${qml_prefix}")
endfunction()
```

| Item | Exact value / behavior |
| --- | --- |
| Macro | `SMAXPLUS_QML_URL` |
| Value | `qrc:/qt/qml/dk/insanitysmp/smaxplus` |
| Scope | Every QML suite: `tst_plottoolbar`, `tst_qml_cells`, `tst_qml_dockviews`, `tst_qml_app` (`PRIVATE`). |
| C++ consumption | `QUrl(QStringLiteral(SMAXPLUS_QML_URL "/") + fileName)` and inline `import "%1"` in [`tests/QmlTestHelper.h`](../../tests/QmlTestHelper.h). |
| Why per-target resources? | Compiling the QRC into each executable avoids linker dead-stripping of static-library resources on MinGW/Windows. |
| Shared helpers | [`tests/QmlTestHelper.h`](../../tests/QmlTestHelper.h) registers QML types, installs context properties and the `smaxplus` i18n domain, creates components, finds items, sends key events, and hosts QML roots in an RAII `WindowHost` (window and root die before the `QQmlEngine`). |

The resources are embedded at build time; rebuild a QML suite after editing any
file in `SMAX_QML_FILES`.

`SMAXPLUS_VERSION` is not test-specific: it is a `PUBLIC` definition on
`smaxplus_core` ([`CMakeLists.txt`](../../CMakeLists.txt)) and is consumed by
`TestMcpProtocol::testInitializePingAndToolsListToggle` to assert the server
version ([`tests/tst_mcpprotocol.cpp`](../../tests/tst_mcpprotocol.cpp)).

### 2.3 Build switch, environment, and CTest options

| Kind | Name | Exact use in this repository | Source |
| --- | --- | --- | --- |
| CMake option | `BUILD_TESTING` | The documented configure command passes `-DBUILD_TESTING=ON`. The root guards `find_package(Qt6 REQUIRED COMPONENTS Test)` and `add_subdirectory(tests)` behind `if(BUILD_TESTING)`. When off, no test targets or CTest tests exist. | [`CMakeLists.txt`](../../CMakeLists.txt) lines 198–201; [`BUILDING.md`](BUILDING.md) |
| Environment | `QT_QPA_PLATFORM=offscreen` | Headless Qt platform used for CTest and the startup smoke test. Because test executables link `smaxplus_core` (Gui/Widgets), `QTEST_MAIN` creates a GUI application that needs a QPA platform. | [`BUILDING.md`](BUILDING.md), [`AGENTS.md`](../../AGENTS.md), [`.github/workflows/`](../../.github/workflows) |
| Environment | `XDG_RUNTIME_DIR=/tmp/xdg-runtime` | Writable Qt runtime directory for the startup smoke test; CI also sets it for Linux CTest runs. The smoke command creates it with mode `700`. | [`BUILDING.md`](BUILDING.md), [`AGENTS.md`](../../AGENTS.md) |
| CTest option | `--test-dir build` | Selects the configured build tree. | [`BUILDING.md`](BUILDING.md) |
| CTest option | `--output-on-failure` | Prints failing test output. | [`BUILDING.md`](BUILDING.md) |
| CTest option | `-R <regex>` | Runs a subset by test name. The documented example is `-R tst_latexparser`. | [`BUILDING.md`](BUILDING.md), [CODE_STANDARDS.md](CODE_STANDARDS.md) §4.6 |
| Compile definition | `SMAXPLUS_QML_URL` | On every QML suite; `qrc:` URL of the embedded QML module. | [`tests/CMakeLists.txt`](../../tests/CMakeLists.txt) |
| Compile definition | `SMAXPLUS_VERSION` | `PUBLIC` on `smaxplus_core`; available to every test target. | [`CMakeLists.txt`](../../CMakeLists.txt), [`tests/tst_mcpprotocol.cpp`](../../tests/tst_mcpprotocol.cpp) |

CMake/CTest themselves do not inject `QT_QPA_PLATFORM` into the test processes;
it must be present in the invoking environment, as shown in every documented
command.

### 2.4 Expected Qt/KF6 runtime environment

The baseline comes from [`CMakeLists.txt`](../../CMakeLists.txt):

| Component | Requirement / expected runtime | Consequence for tests |
| --- | --- | --- |
| CMake | ≥ `3.24` | Configuration only. |
| C++ | C++20, extensions off | All suites compile as C++20. |
| Qt | ≥ `6.6` | `find_package(Qt6 6.6 REQUIRED ...)`; `Qt6::Test` is found separately when testing is enabled. |
| Qt modules | Core, Concurrent, Gui, Network, Widgets, Qml, Quick, QuickControls2, QuickDialogs2, Svg, PrintSupport | `smaxplus_core` links them `PUBLIC`; test executables inherit the link interface. |
| KDE Frameworks | ≥ `6.0` (`KF6CoreAddons`, `KF6I18n`, `KF6Config`, `KF6IconThemes`, `KF6Kirigami`, `KF6SyntaxHighlighting`) | `smaxplus_core` links `KF6::CoreAddons`, `KF6::I18n`, `KF6::I18nQml`, `KF6::ConfigCore`, `KF6::IconThemes`, `KF6::Kirigami`, `KF6::SyntaxHighlighting`. |
| QML runtime modules | `org.kde.kirigami` (and the Qt Quick modules imported by the loaded components) | Required by the QML suites, which load production components from `SMAXPLUS_QML_URL`. |
| QPA platform | `offscreen` for headless runs | Provides a GUI platform without X11/Wayland. |
| External tools | Optional: `maxima`, `gnuplot`, `pdflatex`, `dvisvgm`, `luacheck` | Live slots skip when a tool is absent; see §6. |

---

## 3. Registered Suites (31)

The suites are registered in [`tests/CMakeLists.txt`](../../tests/CMakeLists.txt). Each
row is one executable and one CTest test with the same name. “Slots” counts test
functions under `private Q_SLOTS:`, excluding `initTestCase`.

### 3.1 Summary table

| # | Suite | Source | Test class | Slots | Optional external tools | Primary production dependencies |
| --- | --- | --- | --- | --- | --- | --- |
| 1 | `tst_latexparser` | [`tests/tst_latexparser.cpp`](../../tests/tst_latexparser.cpp) | `TestLatexParser` | 20 | — | `math/LatexParser.h`, `math/MathFormulaRenderer.h`, `math/MathFormulaItem.h` |
| 2 | `tst_maximasymbolformatter` | [`tests/tst_maximasymbolformatter.cpp`](../../tests/tst_maximasymbolformatter.cpp) | `TestMaximaSymbolFormatter` | 6 | — | `math/MaximaSymbolFormatter.h` |
| 3 | `tst_latexengine` | [`tests/tst_latexengine.cpp`](../../tests/tst_latexengine.cpp) | `TestLatexEngine` | 12 | `pdflatex` + `dvisvgm` (5 live slots) | `engine/LatexEngine.h`, `app/AppSettings.h`, `app/NotebookDocument.h` |
| 4 | `tst_gnuplotengine` | [`tests/tst_gnuplotengine.cpp`](../../tests/tst_gnuplotengine.cpp) | `TestGnuplotEngine` | 23 | `gnuplot` (3 live slots) | `engine/GnuplotEngine.h` |
| 5 | `tst_notebookio` | [`tests/tst_notebookio.cpp`](../../tests/tst_notebookio.cpp) | `TestNotebookIO` | 39 | `gnuplot` (5 slots), `maxima` (2 slots) | `AppSettings`, `NotebookDocument`, `NotebookSerializer`, `NotebookExporter`, `WorkspaceManager`, `MathFormulaRenderer`, `SymbolRegistry` |
| 6 | `tst_maximasession` | [`tests/tst_maximasession.cpp`](../../tests/tst_maximasession.cpp) | `TestMaximaSession` | 15 | `maxima` (5 live slots) | `engine/MaximaSession.h` |
| 7 | `tst_maximareference` | [`tests/tst_maximareference.cpp`](../../tests/tst_maximareference.cpp) | `TestMaximaReference` | 16 | `maxima` (1 live slot); `maxima-doc` for manual assertions | `engine/MaximaReference.h` |
| 8 | `tst_undo` | [`tests/tst_undo.cpp`](../../tests/tst_undo.cpp) | `TestUndo` | 19 | — | `AppSettings`, `NotebookDocument`, `WorkspaceManager`, `CellModel`, `SymbolRegistry` |
| 9 | `tst_mcpprotocol` | [`tests/tst_mcpprotocol.cpp`](../../tests/tst_mcpprotocol.cpp) | `TestMcpProtocol` | 4 | — | `mcp/McpProtocol.h`, `mcp/McpTools.h`, `AppSettings`, `WorkspaceManager`, `MaximaReference` |
| 10 | `tst_mcptools` | [`tests/tst_mcptools.cpp`](../../tests/tst_mcptools.cpp) | `TestMcpTools` | 22 | `maxima` (7 slots), `gnuplot` (2 slots) | `mcp/McpTools.h`, `AppSettings`, `WorkspaceManager`, `MaximaReference`, `NotebookDocument`, `LuaSession`, `SymbolRegistry` |
| 11 | `tst_mcpbridge` | [`tests/tst_mcpbridge.cpp`](../../tests/tst_mcpbridge.cpp) | `TestMcpBridge` | 4 | — | `mcp/McpBridge.h`, `mcp/McpServer.h`, `AppSettings`, `WorkspaceManager` |
| 12 | `tst_plottoolbar` | [`tests/tst_plottoolbar.cpp`](../../tests/tst_plottoolbar.cpp) | `TestPlotToolbar` | 2 | — | QML `PlotToolbar.qml` / `PlotCellCard.qml`, `AppSettings`, `CellModel`, `NotebookDocument`; `SMAXPLUS_QML_URL` |
| 13 | `tst_cellmodel` | [`tests/tst_cellmodel.cpp`](../../tests/tst_cellmodel.cpp) | `TestCellModel` | 9 | — | `app/CellModel.h` |
| 14 | `tst_appsettings` | [`tests/tst_appsettings.cpp`](../../tests/tst_appsettings.cpp) | `TestAppSettings` | 11 | — | `app/AppSettings.h` (uses KConfig test mode) |
| 15 | `tst_notebookdocument` | [`tests/tst_notebookdocument.cpp`](../../tests/tst_notebookdocument.cpp) | `TestNotebookDocument` | 28 | `maxima` (3 live slots), `gnuplot` (3 live slots) | `app/NotebookDocument.h`, `app/CellModel.h`, `app/SymbolRegistry.h`, `engine/LuaSession.h` |
| 16 | `tst_pages` | [`tests/tst_pages.cpp`](../../tests/tst_pages.cpp) | `TestPages` | 24 | `maxima` (shared-session slot) | `app/NotebookDocument.h`, `app/PageModel.h`, `app/OutlineModel.h`, `app/UndoCommands.h`, `engine/LuaSession.h` |
| 17 | `tst_qml_cells` | [`tests/tst_qml_cells.cpp`](../../tests/tst_qml_cells.cpp) | `TestQmlCells` | 10 | — | `EditorFocus.js`, `CellDragHandle.qml`, `CellTitleEditor.qml`, cell cards (including `LuaCellCard.qml`), `SymbolRegistry`; `SMAXPLUS_QML_URL` |
| 18 | `tst_qml_dockviews` | [`tests/tst_qml_dockviews.cpp`](../../tests/tst_qml_dockviews.cpp) | `TestQmlDockViews` | 13 | `maxima` (live symbols slot) | `DockPanel.qml`, `PagesView.qml`, `OutlineView.qml`, `InspectorView.qml`, `SymbolsView.qml`, dock tool views; `SMAXPLUS_QML_URL` |
| 19 | `tst_qml_app` | [`tests/tst_qml_app.cpp`](../../tests/tst_qml_app.cpp) | `TestQmlApp` | 11 | — | dialogs, `ToolInstallMessage.qml`, `GuidePage.qml`, `NotebookPage.qml`, `Main.qml`; `SMAXPLUS_QML_URL` |
| 20 | `tst_recovery` | [`tests/tst_recovery.cpp`](../../tests/tst_recovery.cpp) | `TestRecovery` | 8 | — | autosave, process interruption, save conflicts, failed calculations and cleanup |
| 21 | `tst_toolinstaller` | [`tests/tst_toolinstaller.cpp`](../../tests/tst_toolinstaller.cpp) | `TestToolInstaller` | 18 | — (the download fetch is injected; absent tools use explicit nonexistent paths) | `ToolInstaller`, `ToolPackageInstaller`, `AppSettings`; progress rows, consent gate, managed-folder install |
| 22 | `tst_symbolregistry` | [`tests/tst_symbolregistry.cpp`](../../tests/tst_symbolregistry.cpp) | `TestSymbolRegistry` | 7 | — | `app/SymbolRegistry.h`, `engine/GnuplotEngine.h` |
| 23 | `tst_luasession` | [`tests/tst_luasession.cpp`](../../tests/tst_luasession.cpp) | `TestLuaSession` | 12 | — (Lua is bundled) | `engine/LuaSession.h`, `app/SymbolRegistry.h` |
| 24 | `tst_interactivemath` | [`tests/tst_interactivemath.cpp`](../../tests/tst_interactivemath.cpp) | `TestInteractiveMath` | 10 | `maxima`/`gnuplot` for live slider slots | slider validation, binding, dependency detection, playback and plot tracing |
| 25 | `tst_luasyntaxchecker` | [`tests/tst_luasyntaxchecker.cpp`](../../tests/tst_luasyntaxchecker.cpp) | `TestLuaSyntaxChecker` | 15 | — (Lua is bundled) | syntax diagnostics: wrapped-then-raw parse, bytecode rejection, line numbers, CRLF, size cap, concurrency |
| 26 | `tst_luacellfiles` | [`tests/tst_luacellfiles.cpp`](../../tests/tst_luacellfiles.cpp) | `TestLuaCellFiles` | 16 | Unix-only permission and symlink-root assertions (not run on Windows) | `app/LuaCellFileStore.h` safe ids/arguments, atomic writes, marker+sibling-lock ownership, prune, tombstone cleanup, guarded sweep |
| 27 | `tst_luacelllint` | [`tests/tst_luacelllint.cpp`](../../tests/tst_luacelllint.cpp) | `TestLuaCellLint` | 20 | Live `luacheck` slot skips when the binary is absent; the fake-linter slots `QSKIP` on Windows | `engine/LuaLinter.h` config generation/isolation, command line, plain-formatter parsing, expression columns, stdin/exit-code contract |
| 28 | `tst_lualanguageclient` | [`tests/tst_lualanguageclient.cpp`](../../tests/tst_lualanguageclient.cpp) | `TestLuaLanguageClient` | 22 | Live slot uses the installed `lua-language-server` and skips without it; the other slots fake the server by re-running the test binary under `SMAX_FAKE_LSP_MODE` | `engine/LuaLanguageClient.h` bounded framing, URI normalisation, expression wrapping, workspace `.luarc.json`, diagnostics mapping, null-version and queued-request handling, crash recovery, handshake/timeout degradation |
| 29 | `tst_toolpackageinstaller` | [`tests/tst_toolpackageinstaller.cpp`](../../tests/tst_toolpackageinstaller.cpp) | `TestToolPackageInstaller` | 17 | Needs `tar` for the archive slots (`QSKIP` otherwise); the symlink archive fixture `QSKIP`s on Windows; the one network slot runs only with `SMAX_LIVE_DOWNLOAD=1` | `app/ToolPackageInstaller.h` pinned table, mandatory digest, localized/CRC listing safety, staging swap, placement, progress |
| 30 | `tst_startuplog` | [`tests/tst_startuplog.cpp`](../../tests/tst_startuplog.cpp) | `TestStartupLog` | 5 | — | `app/StartupLog.h` startup log path resolution, private permissions, rotation, line formatting |
| 31 | `tst_notebookexporter` | [`tests/tst_notebookexporter.cpp`](../../tests/tst_notebookexporter.cpp) | `TestNotebookExporter` | 10 | — | `app/NotebookExporter.h` export escaping/sanitization, image path and symlink validation, bounded SVG rasterization, atomic PDF writing, `math/MathFormulaRenderer.h` render bounds |

### 3.2 Slot-level inventory

#### 3.2.1 `tst_latexparser` — `TestLatexParser`

Covers the native 2D math parser and renderer without external processes
([`tests/tst_latexparser.cpp`](../../tests/tst_latexparser.cpp)):

- `testFractionOverAndFrac` — TeX `\over`, `\frac`, nested `\sqrt`, zero unknown commands.
- `testMaximaMatrixPreprocessing` — Maxima’s conditional `\ifx\endpmatrix\undefined\pmatrix{...}` wrapper becomes a 2×2 `pmatrix` with parentheses.
- `testBigOpsAndGreek` — `\int` with lower/upper bounds and Greek symbols.
- `testUnknownCommandFlagged` — `\weirdmacro` increments `unknownCommandCount`.
- `testHandwrittenLatexExtensions` — `$...$` stripping, `\text`, `\mathbb`, `\vec`, `\hat`, `\bar`, `\binom`, `align*`.
- `testFractionalScriptsFitAroundBaseline` — fractional super/subscripts fit above/below the baseline.
- `testIntegralLimitsAndStretchingDelimiters` — `\int`/`\iint`/`\iiint`/`\oint` bounds; `\lfloor`/`\lceil`/`\langle` stretch in painted output.
- `testAlignmentAndSpacing` — aligned/`cases` alignment, unary signs, function scripts, negative spacing, nested matrices.
- `testMaximaBinomialAndDirectionalSymbols` — `\choose` binomial, `\downarrow`/`\uparrow` limits, matrix-power delimiters.
- `testAccentsAndEscapedText` — accents over `\mathbb`, scripted accents, `\mbox` escaped characters.
- `testPrimesAndBoldGroups` — prime/exponent ordering and `\mathbf` / `\bf` group styling.
- `testBracesAndDisplayBlocks` — unmatched brace failure; multiple `$$...$$` blocks, comments, and escaped `$`.
- `testNestingLimits` — `MathAst::kMaxNestingDepth` enforcement for groups, roots, and fractions.
- `testRendererNestingLimit` — over-deep AST lays out with zero width and paints transparent.
- `testPreparedLayoutCanBeRepainted` — `prepareLayout` size, font-size relayout, repaint in different colors without the parsed AST.
- `testFormulaItemRelayoutKeepsParserStatus` — `MathFormulaItem` keeps `fallbackRecommended` across font-size changes and does not re-emit `latexChanged`.
- `testUprightPiAndNonGreekSymbols` — `\pi`, `\infty`, `\partial` are upright; `\alpha` is italic.

#### 3.2.2 `tst_maximasymbolformatter` — `TestMaximaSymbolFormatter`

Covers Unicode symbol formatting ([`tests/tst_maximasymbolformatter.cpp`](../../tests/tst_maximasymbolformatter.cpp)):

- `testInlineConstantsAndGreek` — `%pi`, `%e`, `%i`, `%phi`, `%gamma`, `minf`/`inf`, Greek words; identifier boundaries and function names stay intact.
- `test2DTextSingleAndMultiLineAlignment` — compact single-line output and column-preserving multi-line fractions/exponents.
- `testCombiningMarksStayWithReplacements` — combining marks remain attached after symbol replacement.
- `testGnuplotScriptPreservesSyntax` — only quoted Gnuplot strings are formatted; escapes, line continuations, comments, and `%e` formats survive.
- `testGnuplotScriptStrings` — `set output`/`set format` stay untouched while labels and titles are formatted.

#### 3.2.3 `tst_latexengine` — `TestLatexEngine`

Covers document assembly, fallback classification, process arguments, and live
`pdflatex`/`dvisvgm` rendering ([`tests/tst_latexengine.cpp`](../../tests/tst_latexengine.cpp)):

- `initTestCase` — `QStandardPaths::setTestModeEnabled(true)`.
- `testBareMathDetection` — bare math vs prose, display delimiters, comments, `\text`/`\textbf`/`\texttt`, URLs, dates, escaped currency/percent.
- `testBuildDocument` — package preamble, user preamble ordering, `\definecolor`, display-math wrapping, user `xcolor` options/`\PassOptionsToPackage`.
- `testSanitizeJobNameAndPdflatexArgs` — collision-free ASCII job names and `-output-directory`, `-jobname`, trailing `.tex` argument.
- `testExtractLatexError` — extracts `! Undefined control sequence.` and the `l.<line>` context from a log.
- `testStripMathDelimiters` — strips `$$...$$`, `\[...\]`, `$...$`, `\(...\)` for fallback.
- `testConcurrentRenderLimitAndQueuedReplacement` — at most two processes, queued request replacement, successful SVG output, no stale output (skips without `pdflatex`/`dvisvgm`).
- `testConcurrentJobsUseSeparateDirectories` — two concurrent jobs get distinct `latex_*.tex` files and no leftover directories (skips without tools).
- `testLiveRenderSyncSpecialPathAndCleanup` — synchronous render in a path with spaces, `~1`, `%`, `#`, `$`; intermediate `.tex/.dvi/.aux/.log` cleanup (skips without tools).
- `testLiveRenderAsyncCancelAndCleanup` — async completion, request ID, cancellation with no signal and no leftovers (skips without tools).
- `testNotebookDocumentCancelsStaleLatexCallbacks` — clearing input, disabling `pdflatex`, and deleting a cell cancel stale callbacks/leave no error (skips without tools).
- `testTimeoutAndCancelProcessCleanup` — POSIX-only shell “hang” helper: async timeout, sync timeout, `cancelAll()`, and destruction complete promptly without signals.

#### 3.2.4 `tst_gnuplotengine` — `TestGnuplotEngine`

Covers script construction, style resolution, Maxima `.gp` parsing/restyling,
process lifecycle, and live rendering ([`tests/tst_gnuplotengine.cpp`](../../tests/tst_gnuplotengine.cpp)):

- `testPowerAndConstantConversion` — `^`→`**`, `%pi`→`pi`, `%e`→`exp(1)`; carets inside quotes untouched.
- `testSplitTopLevelExpressions` — splits top-level commas without breaking nested calls.
- `testBuild2DAnd3DScriptsWithBreezeTheme` — terminal size/background, accent line color, `x**2`, `splot ... with pm3d`.
- `testRestyleMaximaPlotScript` — removes `GNUTERM`, applies terminal/theme, preserves sampled data.
- `testDefaultGnuplotVsBreezeStyling` — `resolveUseBreezeStyle` / `resolvePlotStyle` / `resolveThemeForStyle` for `auto`, `breeze`, `breeze_light`, `breeze_dark`, `gnuplot`; Classic white canvas and native linetypes.
- `testParseMaximaPlotMetadata` — `plot2d`, multi-curve, `plot3d`, parametric, and discrete expressions; labels/ranges/grid/legend.
- `testExpressionQuotesAndConstantBoundaries` — constants inside strings/identifiers are not replaced; escaped quotes split correctly.
- `testMaximaPlotDomainOptions` — `plot3d` domain/option ordering, variable renaming to `x`/`y`, `contour_plot` handling.
- `testRestyleMaximaPlotWithOverrides` — title/labels/ranges/grid/legend/size overrides; strips inline ranges and `notitle`.
- `testRejectsUnsupportedRenderInput` — semicolon/newline expressions and unsupported script commands fail in sync and async paths.
- `testRenderDoesNotReusePreviousOutput` — failed render deletes a pre-existing output file and emits an error (skips without `gnuplot`).
- `testLiveGnuplotRenderStylesAndOverrides` — live Classic and Breeze renders of structured and restyled Maxima scripts (skips without `gnuplot`).
- `testLiveRenderMaximaSurface` — live `splot`/`pm3d` surface render (skips without `gnuplot`).
- `testRestyleContinuedPlotTitles` — continued title/plot lines keep syntax while symbols are formatted.
- `testMaximaSymbolFormattingInPlots` — formatted structured/script/restyled labels and the `formatSymbols = false` path.
- `testNestedCommentsInMaximaPlotCall` — nested Maxima comments do not confuse the plot parser.
- `testAsyncFailedToStartSingleEmission` — missing executable emits one `renderFinished` with a launch error.
- `testAsyncTimeoutSupersedeAndDestructorCleanup` — POSIX-only: timeout, supersede/reap, destructor cleanup.
- `testHighSampleResolution` — default `samples >= 1000`, high sampling, clamping to `30..20000`.

#### 3.2.5 `tst_notebookio` — `TestNotebookIO`

The largest suite: persistence, exporters, workspace, dock layout, clipboard,
image cells, and settings ([`tests/tst_notebookio.cpp`](../../tests/tst_notebookio.cpp)):

- `testBackgroundExportUsesNotebookSnapshot` — async Markdown/PDF export uses the snapshot, not later edits, after the tab closes.
- `testBackgroundPdfWithRenderedPlot` — PDF export with a rendered plot and LaTeX cell produces a non-trivial `%PDF` (skips without `gnuplot`).
- `testLatexTrustIsPerOpenNotebook` — opened notebooks are untrusted/fallback; trust lasts only for the open document.
- `testJsonRoundTrip` — `.smax` JSON round-trip for title, preamble, export options, math/plot/LaTeX cells, plotting config, binding, collapse, and custom fields; TeX/Markdown export smoke checks.
- `testCellTitleSerializationRoundTrip` — optional cell `title` round-trips through `toJson()`/`saveToFile()`/`loadFromFile()`/`saveRecovery()` for all six cell types; untitled cells omit the key; legacy files without `title` load with an empty title; streamed saves match `toJson()` byte-for-byte.
- `testMaximaPlotBindingLifecycle` — extract to bound Plot cell, linked ID, auto-update, style/size edits, unbind, discrete-script fallback, delete-detach.
- `testExportPlotUsesExportStyle` — export uses `gnuplot` while the editor uses `breeze_dark` (skips without `gnuplot`).
- `testWorkspaceExportsCapturedPlotAsPng` — workspace exports a captured plot as a PNG signature (skips without `gnuplot`).
- `testExports` — Markdown/TeX/Maxima export of math output modes and hidden input.
- `testMarkdownToLatexConversion` — headings, emphasis, code, links, inline/display math, lists, quotes, verbatim, horizontal rule, numbered vs unnumbered.
- `testReportExportsByOutputViewMode` — per-view-mode TeX/Markdown/PDF output, captured-plot artifact suppression, `math2dAsLatex`, asset PNGs, PDF frames, high-DPI math rendering.
- `testClosingOtherTabsKeepsActiveNotebookAndInspector` — closing inactive tabs preserves current tab and inspector cell; closing the active tab clears/advances.
- `testReferenceRequestsAreConsumedOnce` — pending Reference request is consumed once and trims its query.
- `testExportUnevaluatedMathWarning` — unevaluated-Math counting and success/warning notification types for TeX/PDF/Markdown.
- `testDockPanelLayoutOperations` — default/reordered/cross-panel moves, activation, panel auto-hide/show, reset, legacy `plot`→`inspector` migration, Reference default-hidden, plotting/editor-assistance/style/defaults validation.
- `testReopenPanelWithOnlyHiddenViews` — all views hidden, panels reopen, layout persists.
- `testDirectoryIsNotAnExecutable` — a directory path is not accepted as `maxima`.
- `testQuickControlsStyleFallback` — `org.kde.desktop` probing, Breeze→Fusion fallback, environment override, palette generation, color-scheme file materialization.
- `testCopyCellPlot` — SVG copy preserves vector MIME data and pastes into an Image cell; BMP rejected; PNG copy produces an image (skips without `gnuplot`).
- `testCopyCellOutput` — 2D Math renders a cropped image; 2D Text/Linear/LaTeX/Maxima copy text forms.
- `testImageCellSerializationAndExports` — embedded/linked PNG+SVG round-trip, conversion, relative-path rebase, missing-file error, Markdown/LaTeX/Maxima/PDF exports.
- `testExportPathsAndEscaping` — PDF HTML URLs for spaces/`#`/`?`/`&`/`%`, Markdown `<...>` destinations, sanitized LaTeX asset dirs, single-line `$$...$$`, 3D Maxima export escaping.
- `testCustomTitlePreservationAndDirty` — placeholder-title detection, filename-derived titles, custom-title preservation across Save As/open, clean/dirty state.
- `testSuggestedSaveUrl` — first-save filename suggestions for titles, existing `.smax`, Windows-invalid characters, empty title, existing path.
- `testRollbackSafeSaveAsAndAtomicSave` — failed Save As leaves document untouched; atomic overwrite; subdirectory rebase of linked images.
- `testFromJsonValidationAndExportWriteErrors` — rejects non-notebook JSON/null/wrong types; accepts empty `cells`; reports export write errors.
- `testWorkspaceDirtyCloseAndSaveHelpers` — `documentAt`/`containsDocument`, dirty set ordering, `saveDocument`/`saveDocumentAs`, activation, close/auto-create.
- `testEvaluateImageCellRefreshesWithoutDirtying` — linked image dimensions refresh without Maxima, dirty state, or evaluation signal.
- `testEvaluateImageCellPreservesMaximaSymbols` — evaluating an Image cell leaves Maxima variables/functions and dirty state unchanged (skips without `maxima`).

#### 3.2.6 `tst_maximasession` — `TestMaximaSession`

Covers request normalization, protocol framing, result parsing, and live Maxima
lifecycle ([`tests/tst_maximasession.cpp`](../../tests/tst_maximasession.cpp)):

- `testNormalizeExpression` — trailing `;`/`$`, multi-statement compound expressions, comments, `ev(...)` shorthand, commas inside sets/lists/strings/comments.
- `testEscapeForMaximaString` — escapes embedded quotes and backslashes while preserving newlines.
- `testFormatInteractivePromptError` — asksign prompts are rewritten with `assume`/`declare` guidance.
- `testSelectErrorMessage` — chooses real syntax diagnostics over generic `errcatch`, merges distinct errors, falls back to stderr/default.
- `testBuildEvalCommandSinglePassArg` — `%1`…`%6` in user input survive; plot path and symbol snippet are inserted once.
- `testRandomRequestToken` — 16 lowercase hex characters, unique per call.
- `testLineAnchoredMarkersAndUtf8Chunks` — spoofed inline markers rejected; incremental scanning across split UTF-8 bytes.
- `testParseEvalBlockMultilineAndErrors` — multiline variables/functions, record markers, error blocks preserve syntax diagnostics.
- `testLiveMaximaEvaluationAndRecovery` — symbolic integration, symbols, `1/0` recovery, syntax errors, `%6` input, multiline values, plot capture, 2D symbol formatting, comments/ev, asksign failure, session survival (skips without `maxima`).
- `testStartFailureReleasesAllEvaluations` — missing executable fails every queued request and clears busy state.
- `testUnexpectedExitReleasesQueuedCells` — `quit()` fails queued cells and auto-restarts for later work (skips without `maxima`).
- `testTimeoutReleasesQueuedCellsAndDistinguishesFromInterrupt` — timeout marks queued cells as timed out, restarts, and distinguishes timeout from interrupt (skips without `maxima`).
- `testManualInterruptReleasesQueuedCells` — manual interrupt fails active/queued cells, reports “Interrupted”, and restarts (skips without `maxima`).
- `testWideRangePlotSamplingQuality` — `plot2d` over `[0,1000]` has dense sampling; user `nticks` persists (skips without `maxima`).

#### 3.2.7 `tst_maximareference` — `TestMaximaReference`

Covers completion, calltips, manual parsing, cache behavior, and live `describe()`
([`tests/tst_maximareference.cpp`](../../tests/tst_maximareference.cpp)):

- `testTokenExtraction` — token prefix/positions, suppression in strings/comments, mid-word/open-paren flags.
- `testGhostCompletionModesAndPrefixRules` — short-prefix rules, `%p`→`%pi`, `name`/`parens`/`params` insertion modes, no duplicate parens.
- `testCompletionListCarriesLinePosition` — `restOfLineEmpty` reflects cursor position.
- `testUserSessionSymbolPriority` — session function wins and is marked `session`.
- `testCalltipContext` — argument index, nested calls, 4-argument integral overload, commas inside brackets.
- `testHelpQueryParsingAndLookup` — `?`/`??` parsing and symbol extraction at/after cursor.
- `testManualBlockParsing` — strips the disambiguation prompt and produces heading/signature/paragraph/code blocks.
- `testManualBlockParsingSixSpaceExampleNoHang` — regression for six-space example indentation (Issue #40) without hanging.
- `testCleanDescribeOutputPreservesQuotedPrompt` — quoted prompt inside the `describe` entry survives; a leading menu is stripped.
- `testCaseSensitiveSymbolDeduplication` — case-distinct symbols survive completions/search.
- `testManualCacheCaseSensitivityAndFailureRecovery` — POSIX-only mock Maxima: failed/no-match lookups do not poison the cache; transient failures retry.
- `testLiveMaximaDescribeAndIndex` — `apropos` symbol index > 500, live `integrate`, multi-entry `diff`, and `describe` (skips without `maxima`, and skips manual assertions without `maxima-doc`).
- `testNestedComments` — nested comment suppression for tokens and calltips.
- `testTimeoutsAndSetExecutableRefreshesIndex` — POSIX-only: manual timeout and re-indexing when the executable changes.

#### 3.2.8 `tst_undo` — `TestUndo`

Covers the per-notebook `QUndoStack` and dirty tracking
([`tests/tst_undo.cpp`](../../tests/tst_undo.cpp)):

- `initTestCase` — `QStandardPaths::setTestModeEnabled(true)`.
- `testMoveCellToUndoRedo` — drag moves and no-op/invalid moves.
- `testAddRemoveMoveCellUndoRedo` — add/move/delete undo/redo, input restoration.
- `testTextEditAndCoalescing` — character coalescing, newline/paste boundaries, undo/redo.
- `testCellTitleUndoRedoAndCoalescing` — title edits are undoable/redoable, single-character typing coalesces, returning to the original title restores the clean state, clearing/deleting/moving preserve titles, and `clearOutputs()` leaves titles untouched.
- `testPlotFieldAndViewUndoRedo` — plot-collapse is not undoable; title/zoom undo/redo; `plotCustomFields`.
- `testBoundPlotExtractUnbindAndDeleteUndoRedo` — extract/bind/unbind/delete restore linked IDs and scripts.
- `testClearOutputsUndoRedo` — clears and restores outputs/execution count.
- `testCleanDirtySyncAndMacros` — macro groups, clean/dirty sync across undo/redo/save.
- `testImageCellUndoRedo` — add/image/metadata undo/redo, preview restoration.
- `testInspectorCellRowTracksStructuralChanges` — inspector row follows move/insert/remove/reset; inactive documents do not signal; zero 3D angles persist.
- `testNonUndoableMetadataKeepsDirtyAcrossUndo` — title, preamble, export options, output mode, collapse, and plot collapse keep dirty after undo.
- `testImageMetadataUndoAfterSaveAsAndEmbeddedRebase` — Save As rebases linked paths; undo does not revert them; embedded→linked works.
- `testRemoveCellRedoRefreshesSnapshot` — redo/undo picks up re-evaluated outputs.
- `testImageMetadataEditsDoNotRewriteTempFile` — metadata edits/undo do not rewrite preview; replace/conversion updates/removes temp files.
- `testDeleteAndInsertUndoResetsRuntimeBusyFlags` — undo/redo clears `busy`, `plotBusy`, `latexBusy` flags.

#### 3.2.9 `tst_mcpprotocol` — `TestMcpProtocol`

Covers JSON-RPC dispatch and guard rails
([`tests/tst_mcpprotocol.cpp`](../../tests/tst_mcpprotocol.cpp)):

- `initTestCase` — `QStandardPaths::setTestModeEnabled(true)`.
- `testInitializePingAndToolsListToggle` — `initialize` client identity/server version, `notifications/initialized`, `ping`, `tools/list`, `update_settings` visibility and `notifications/tools/list_changed`.
- `testProtocolErrors` — parse error, invalid request variants, method not found, unknown tool, invalid `tools/call` arguments.
- `testGuardRails` — dirty close without discard, relative `save_notebook_as`, overwrite guards for save/export, and read-only executable paths.

#### 3.2.10 `tst_mcptools` — `TestMcpTools`

Covers the MCP tool registry against live workspace objects
([`tests/tst_mcptools.cpp`](../../tests/tst_mcptools.cpp)):

- `initTestCase` — `QStandardPaths::setTestModeEnabled(true)`.
- `testWorkspaceAndCellCrud` — notebook create/switch, add/get/update/move/undo/redo, save/close/open, reference lookup, settings update when allowed.
- `testCellTitleMcpTools` — `add_cell`/`update_cell` set and clear `title` across cell types, non-string titles are rejected without inserting or mutating, and `get_cell`/`list_cells` expose `title`.
- `testUndoCellMoves` — MCP move participates in the document undo stack.
- `testFailedCellEditsAreAtomic` — unknown plot fields and missing image files fail without partial changes or undo entries.
- `testSettingsSymbolFormatAndRequiredNotebookId` — missing `notebook_id` errors; symbol-format setting toggles when allowed.
- `testMaximaEvaluation` — cell evaluation, ad-hoc `evaluate_expression`, shared symbols, Image-cell evaluation without Maxima/dirty/symbol loss (skips without `maxima`).
- `testConcurrentEvaluationsAndDeletion` — repeated evaluations return ordered results; deletion fails pending calls; undo clears busy (skips without `maxima`).
- `testRestartAndInterruptCompleteQueuedExpressions` — restart/interrupt complete queued expressions with errors (skips without `maxima`).
- `testPlotDeletionFinishesRenderCall` — deleting a plot while rendering returns an error result (skips without `gnuplot`).
- `testGnuplotRender` — render returns a base64 PNG `image` content block (skips without `gnuplot`).
- `testLatexCellAndNotebookConfig` — notebook title/preamble, LaTeX cell add/evaluate with native fallback, `use_pdflatex` toggle, path rejection.
- `testImageCellTools` — embedded image metadata, convert to linked, invalid alignment/input rejection, refresh without dirty.
- `testEvaluateAllTool` — evaluates every nonempty Math cell in order and returns the evaluated cells (skips without `maxima`).
- `testEvaluateAllPageIdStableAcrossReorder` — a `page_id`-scoped evaluation keeps returning the original page and its cells after pages move during the run (skips without `maxima`).
- `testEvaluateAllPageIdSurvivesCellRemoval` — removing one cell from the target page is not mistaken for page removal (skips without `maxima`).
- `testEvaluateAllPageIdRemovedDuringRun` — deleting the target page during the run returns `Page was removed during evaluate_all.` (skips without `maxima`).

#### 3.2.11 `tst_mcpbridge` — `TestMcpBridge`

Covers the local socket bridge/server lifecycle
([`tests/tst_mcpbridge.cpp`](../../tests/tst_mcpbridge.cpp)):

- `initTestCase` — `QStandardPaths::setTestModeEnabled(true)`.
- `testDisabledServerReturnsClearError` — disabled MCP server cannot be connected to and reports “Enable the MCP server”.
- `testSocketRoundTripLargeAndMultilinePayloads` — initialize round-trip, >60 KB multiline Markdown, probe disconnect, second-client rejection (`-32000`), slot release.
- `testServerDisconnectWhileStdinBlockedNoUseAfterFree` — detached stdin reader sees a line/EOF after server disconnect and stack teardown without use-after-free.

#### 3.2.12 `tst_plottoolbar` — `TestPlotToolbar`

Covers QML toolbar layout and range-field keyboard behavior; loads components
through `SMAXPLUS_QML_URL` ([`tests/tst_plottoolbar.cpp`](../../tests/tst_plottoolbar.cpp)):

- `responsiveLayout` — at 600 px the leading/trailing groups share a row, controls are 32 px high with 8 px spacing; at 300 px the groups stack and height grows; at 150 px the trailing group wraps internally; at 330 px with an extra tall control the groups stack and height becomes 40 px; then return to one row/32 px.
- `rangeFieldShiftEnterRendersPlot` — loads `PlotCellCard`, focuses X/t min/max and Y min/max fields, sends `Shift+Return` / `Shift+Enter`, commits the range values, formats them to two decimals, and verifies `set xrange`/`set yrange` in the generated script. This slot calls `QStandardPaths::setTestModeEnabled(true)` and **skips on Windows** because offscreen key-event dispatch is unreliable.

---

#### 3.2.13 `tst_cellmodel` — `TestCellModel`

Pure `CellModel` coverage: default cells for all six types, role/`data()`/`setData()` behavior, cell-title role/`updateTitle()`/`applyTitleDirect()` and summary precedence/fallback for custom titles, insert/remove/move index integrity, bound-plot lookup, `findInspectableRow()` fallbacks, every `applyPlotFieldToCell()` field and clamp, summary text for all cell types, `getCellMap()`/restore helpers, and undo-handler delegation (including the `TitleEditHandler`).

#### 3.2.14 `tst_appsettings` — `TestAppSettings`

Defaults and `resetToDefaults()`, clamping and enum validation, KConfig round-trip across all groups, tool resolution and LaTeX flags, legacy `SyncPlotThemeWithBreeze` migration, color-scheme palettes/files, and panel-layout edge cases. Uses `QStandardPaths::setTestModeEnabled(true)`.

#### 3.2.15 `tst_notebookdocument` — `TestNotebookDocument`

Plot zoom/pan/rotate/reset with undo, image MIME/path static helpers, image errors and clipboard copy/paste, LaTeX fallback/trust/last-error, `?`/`??` help queries, markdown/empty-cell evaluation dispatch, expression-request IDs, `clearUndoStack()`, `removeCellDirect()`, and temporary assets.

#### 3.2.15a `tst_pages` — `TestPages`

Default-page invariant and last-page guard, page add/rename/duplicate/move/remove/select, `PageModel` roles and signals, `OutlineModel` flattening and live updates (including multi-row `dataChanged` fan-out to every outline row), page undo/redo (including restored cells, outputs, cross-page plot detachments, and busy-flag reset), cross-page cell moves and linked-plot resolution, `findCellById`/`snapshotPages`/`loadPages`, `activePageTitleChanged`, clear-outputs across pages, and a guarded live Maxima slot proving the shared session plus `Evaluate Page`/`Evaluate All` ordering.

#### 3.2.16 `tst_qml_cells` — `TestQmlCells`

`EditorFocus.js` tab/backtab behavior, Markdown/LaTeX/Image/Math/Plot cell cards (editing, collapse, header actions, JS formatting helpers, ghost completion and calltips, style colors and bound state), `CellTitleEditor` (add/rename via button, Enter commit with trimming, Escape cancel without an undo step, clearing to the summary fallback, and single-line display of multiline/padded titles), and `CellDragHandle.findList()` plus undoable moves.

#### 3.2.17 `tst_qml_dockviews` — `TestQmlDockViews`

`DockPanel` titles/icons/opposite side/loader tabs/hide signal, `PaletteView` snippet insertion, `OutlineView` empty and populated navigation including custom cell titles and expression/plot-title fallback when a title is cleared, plus the cell **Move to Page** menu (filtered by the cell's own page, hidden for one-page notebooks) and inline-rename cancel/reopen reset, `SymbolsView` empty-state counters/hints (`testSymbolsViewEmptyState`) and live variables/functions with delegate click and Reference-panel inspection (`testSymbolsViewLiveMaxima`, requires `maxima`), `ReferenceView` search/categories/topics/insertion/workspace requests, and `InspectorView` target selection, formatting helpers, role filters, apply/render, and the narrow-panel layout of the collapsible **Plot Configuration** header and its **Auto-update** toggle (`testInspectorNarrowHeaderKeepsAutoUpdateClear`).

#### 3.2.18 `tst_qml_app` — `TestQmlApp`

`NotebookConfigDialog` load/save/blank-title/reject behavior, `SettingsDialog` restart hint/clipboard/reset action plus Lua cell-file and tool progress controls, `ToolInstallMessage` install action, progress, errors, invalid path recovery, download links and dismissal with simulated context properties, `GuidePage` tab presets, `NotebookPage` insertion/active-cell/undo-macro/error-banner behavior, and `Main.qml` integration (title, reactive panels, examples, menu mnemonic audit, startup recovery prompt, and unsaved close flow).

#### 3.2.19 `tst_recovery` — `TestRecovery`

Uses temporary directories and a child process to check recovery after forced termination. Also covers simultaneous workspaces, interrupted saves, corrupt copies, linked images, undo and discard, failed Maxima startup, external edits and timer retries.

#### 3.2.20 `tst_toolinstaller` — `TestToolInstaller`

Tests Linux and WinGet commands, Windows installation locations, partial installs, bundled Gnuplot, cancellation and retries, the per-tool progress rows, the consent gate before a download, checksum refusal without touching disk, failed package-manager runs still offering a missing download, and failed-start rows not staying active. The suite runs its own executable as a fake installer, injects the download fetch, empties `PATH` where a case needs a tool to be missing, and creates temporary files. It never invokes a system package manager and never touches the network.

#### 3.2.21 `tst_toolpackageinstaller` — `TestToolPackageInstaller`

Covers the pinned asset table per platform (including unsupported OS/CPU combinations), mandatory SHA-256 matching, single-file placement with owner-only execute bits, empty/failed download and checksum refusal without touching disk, failed reinstall preserving the working installation, the size cap, progress reporting, archive unpacking, verbose-listing checks against links/special files/bombs, path guards (absolute, parent, Windows alias/stream, backslash/escape), a symlink archive fixture, and a missing expected executable. Each slot uses an isolated root; fetch is injected, archive slots build fixtures with the platform `tar`, and one opt-in live slot (`SMAX_LIVE_DOWNLOAD=1`) verifies the pinned luacheck digest.

#### 3.2.22 `tst_symbolregistry` — `TestSymbolRegistry`

Covers identifier validation, per-cell staging and fallback, last-writer-wins across Maxima and
Lua origins, remove/snapshot/restore/clearOrigin/removeSymbol, deterministic `describe()` output,
`formatForMaxima()` / `formatForGnuplot()`, and `${...}` substitution (escape, comments, unknown,
empty, invalid, and unclosed placeholders). No external tools are needed.

#### 3.2.23 `tst_luasession` — `TestLuaSession`

Covers the bundled Lua 5.4 runtime: lazy start, plain-text formatting (numbers, strings,
booleans, nil, multiple returns, sequence/map/cyclic tables, functions), output capture
(`print`, `io.write`, `io.stdout`, `io.stderr`), expression-first evaluation, exact `line N:`
errors, withheld `debug`, non-blocking `io.read` / `io.stdin` / `io.lines`, `os.exit` rejection,
`smax.get` / `smax.set` / `smax.origin`, bare-global staging, global function source capture,
callable retrieval and re-serialization, closure/multi-function guards, FIFO chunk source
eviction, `local`/table exclusion, error discard, queued cancellation, restart, and
interrupt-and-reuse. Lua is bundled, so this suite never skips. `tst_symbolregistry` and
`tst_notebookdocument` also cover evaluating published Lua function calls in `${f(args)}`
placeholders, rejecting `${f}`/`${f}(args)`, and propagating Lua call errors.

#### 3.2.24 `tst_luasyntaxchecker` — `TestLuaSyntaxChecker`

Covers statement/expression detection, binary-chunk rejection (`luaL_loadbufferx` text mode),
line numbers, CRLF equivalence, runtime error wording, oversized-input cap, independent repeated
calls, and concurrent calls on separate Lua states. Lua is bundled, so this suite never skips.

#### 3.2.25 `tst_luacellfiles` — `TestLuaCellFiles`

Covers path/notebook-key builders, cell-id validation and path containment, editor argument
splitting with spaces/injection attempts and template execution, newline normalisation, atomic
writes, pruning with marker/lock files, exclusive sibling locking, ownership checks before
deletion, CRLF/unsafe-id guards, marker-required sweep with foreign/hidden/root/symlink protections
and tombstone cleanup, injected openers, and Unix permission bits.

#### 3.2.26 `tst_luacelllint` — `TestLuaCellLint`

Covers generated luacheck config including control-character escaping and formatting toggles,
`--no-default-config` / `--no-config` / `--config` argv, plain-formatter parsing (including Windows
drive paths), expression wrapping and line-1 column shifts, stdin/exit-code contract, oversized
cells, missing binaries, and the live `luacheck` slot.

#### 3.2.27 `tst_lualanguageclient` — `TestLuaLanguageClient`

Covers `Content-Length` framing (including header/frame bounds, malformed bodies and oversized
lengths), initialize payload URI encoding, workspace `.luarc.json` sandbox/formatting toggles,
expression wrapping and versioning, synthetic URI validation and normalisation, diagnostic mapping
and expression column shifts, fake-server round trips and coalesced-close clears, null-version
publications, queued server-request answers, crash recovery, handshake and diagnostic timeouts,
missing binaries, and the live `lua-language-server` slot.

#### 3.2.28 `tst_startuplog` — `TestStartupLog`

Covers startup-log formatting and storage ([`tests/tst_startuplog.cpp`](../../tests/tst_startuplog.cpp)):

- `testMessageLevel` — maps every `QtMsgType` to its level label.
- `testFormatLine` — formats UTC timestamp, PID, level, and UTF-8 message as one line.
- `testInitializeCreatesPrivateLogFile` — `initialize(base)` creates `logs/smaxplus.log` with owner-only permissions on POSIX.
- `testInitializeRejectsUnusableBase` — empty or non-directory bases return an empty path instead of falling back to a predictable temp file.
- `testRotateIfNeeded` — rotates an oversized log to `smaxplus.log.1` and leaves smaller logs untouched.

## 4. Key Data Flows & Dependencies

### 4.1 Configure → compile → CTest

```text
cmake -B build -G Ninja -DBUILD_TESTING=ON
  └─ include(CTest)                        # root CMakeLists.txt
     └─ if(BUILD_TESTING)
        ├─ find_package(Qt6 ... COMPONENTS Test)
        └─ add_subdirectory(tests)
           └─ smax_add_test(tst_x tst_x.cpp)
              ├─ add_executable(tst_x)
              ├─ target_link_libraries(tst_x PRIVATE smaxplus_core Qt6::Test)
              └─ add_test(NAME tst_x COMMAND tst_x)

ctest --test-dir build
  └─ runs each registered executable; exit status and output are reported by CTest
```

Dependency direction:

```text
tests/tst_*.cpp ──► smax_add_test ──► tst_* executable
                                        ├─ smaxplus_core (src/app, src/engine, src/math, src/mcp)
                                        └─ Qt6::Test
src/main.cpp ─────────────────────────► smaxplus (application; not linked by tests)
src/qml/*.qml ──► SMAX_QML_FILES ──► qt_add_qml_module(smaxplus) (resources; not linked by tests)
```

Consequences:

- A test can exercise any production class that lives in `smaxplus_core`.
- A QML test embeds its own copy of `SMAX_QML_FILES` through
  `smax_attach_qml_resources` and loads them from `SMAXPLUS_QML_URL`.
- `SMAXPLUS_VERSION` and the `src/` include path propagate from
  `smaxplus_core`’s `PUBLIC` interface to every suite.
- No tests exist when the tree is configured with `BUILD_TESTING` off.

### 4.2 One QtTest run

```text
QTEST_MAIN(TestX)
  └─ constructs a QApplication/QGuiApplication (test targets link Gui/Widgets through smaxplus_core)
     └─ QtTest invokes each private slot in declaration order
        ├─ pure slots: no external process
        ├─ AppSettings/KConfig slots:
        │    QStandardPaths::setTestModeEnabled(true)
        │      └─ KSharedConfig::openConfig() uses the test-mode config location
        ├─ file/output slots:
        │    QTemporaryDir
        └─ live-tool slots:
             QStandardPaths::findExecutable("maxima" | "gnuplot" | "pdflatex" | "dvisvgm" | "luacheck")
               ├─ empty → QSKIP("... not found in PATH")
               └─ found → launch engine/process and assert with QTRY_* / QSignalSpy
```

Asynchronous suites use `QTRY_VERIFY`, `QTRY_COMPARE`,
`QTRY_COMPARE_WITH_TIMEOUT`, and `QSignalSpy` rather than fixed sleeps; timeouts
such as `15000` ms appear in exporter and engine tests.

### 4.3 QML test data flow

```text
tests/CMakeLists.txt
  smax_attach_qml_resources(tst_plottoolbar)
        └─ qt_add_resources(tst_plottoolbar ...) + SMAXPLUS_QML_URL
           └─ QStringLiteral(SMAXPLUS_QML_URL)
              └─ QUrl(QStringLiteral(SMAXPLUS_QML_URL "/") + file)
                 └─ QQmlComponent(
                        "import QtQuick\nimport \"<qml-dir>\"\nItem { ... }")
                    └─ QQuickWindow::show()
                       └─ offscreen QPA renders/lays out the items
```

`TestPlotToolbar::createToolbar` also uses `QQmlComponent::isLoading()` with an
event loop for asynchronous component loading and prints `component.errors()` on
failure. `TestPlotToolbar::rangeFieldShiftEnterRendersPlot` additionally:

- registers `CellModel` and `NotebookDocument` as uncreatable QML types;
- constructs `AppSettings` after `setTestModeEnabled(true)`;
- installs `AppSettings`, `testDoc`, `testCellRow`, and `testCellId` as context
  properties;
- calls `KLocalization::setupLocalizedContext(&engine)` so `i18n()` works in QML.

### 4.4 KConfig isolation

Suites that construct `AppSettings` or otherwise touch KConfig call:

```cpp
QStandardPaths::setTestModeEnabled(true);
```

before the first `AppSettings` instance. This redirects
`KSharedConfig::openConfig()` away from the user’s real configuration. The
placement varies:

| Suite | Placement |
| --- | --- |
| `tst_latexengine`, `tst_undo`, `tst_mcpprotocol`, `tst_mcptools`, `tst_mcpbridge`, `tst_toolinstaller` | `initTestCase()` (some slots repeat it). |
| `tst_notebookio` | At the start of most slots that construct `AppSettings`; slots without `AppSettings` (for example `testJsonRoundTrip`, `testExports`) do not. |
| `tst_plottoolbar` | Inside `rangeFieldShiftEnterRendersPlot` before `AppSettings`. |
| `tst_latexparser`, `tst_maximasymbolformatter`, `tst_gnuplotengine`, `tst_maximasession`, `tst_maximareference` | Not used; these suites do not construct `AppSettings`. |

---

## 5. Running the Tests

All commands below are the documented commands from
[`BUILDING.md`](BUILDING.md) and [`AGENTS.md`](../../AGENTS.md). Installer
material is intentionally not duplicated here; see
[BUILDING.md](BUILDING.md) for dependencies and installers.

### 5.1 Configure and build with tests

```bash
cmake -B build -G Ninja -DBUILD_TESTING=ON
cmake --build build -j$(nproc)
./build/smaxplus
```

`-DBUILD_TESTING=ON` is what creates the `tests/` targets and CTest tests.

### 5.2 Run all suites

```bash
QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure
```

All 31 registered tests should pass. Optional-tool slots may report **Skipped**
rather than failing.

### 5.3 Run one suite

[`BUILDING.md`](BUILDING.md) documents adding `-R tst_latexparser` to the test
command; the combined command is:

```bash
QT_QPA_PLATFORM=offscreen ctest --test-dir build -R tst_latexparser --output-on-failure
```

The same pattern works for any suite, for example the QML suite:

```bash
QT_QPA_PLATFORM=offscreen ctest --test-dir build -R tst_plottoolbar --output-on-failure
```

`-R` matches CTest test names, which are the target names from
[`tests/CMakeLists.txt`](../../tests/CMakeLists.txt).

### 5.4 Command and environment reference

| Goal | Command / environment | Notes |
| --- | --- | --- |
| Configure with tests | `cmake -B build -G Ninja -DBUILD_TESTING=ON` | Required before `ctest`. |
| Build | `cmake --build build -j$(nproc)` | Builds the app, core, and all test executables. |
| Run the app | `./build/smaxplus` | GUI launch; not a test. |
| Run all tests headless | `QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure` | Documented headless command. |
| Run one suite | `QT_QPA_PLATFORM=offscreen ctest --test-dir build -R <suite> --output-on-failure` | Example: `tst_latexparser`. |
| Run the smoke test | see §7.3 | Uses `XDG_RUNTIME_DIR` and `timeout 3`. |

---

## 6. Live-Tool Detection and `QSKIP`

### 6.1 The pattern

No suite assumes `maxima`, `gnuplot`, `pdflatex`, or `dvisvgm` is installed. The
verified pattern is:

```cpp
const QString maxima = QStandardPaths::findExecutable(QStringLiteral("maxima"));
if (maxima.isEmpty()) {
    QSKIP("maxima binary not found in PATH");
}
```

`QSKIP` marks the **current test function** as skipped and aborts that function;
it does not abort the rest of the suite. Slots that need two tools check both:

```cpp
const auto pdflatex = QStandardPaths::findExecutable(QStringLiteral("pdflatex"));
const auto dvisvgm = QStandardPaths::findExecutable(QStringLiteral("dvisvgm"));
if (pdflatex.isEmpty() || dvisvgm.isEmpty()) {
    QSKIP("pdflatex or dvisvgm not found in PATH");
}
```

### 6.2 Tool → suite matrix

| Tool | Suites with live slots | Slots | Example skip message in source | CI availability |
| --- | --- | --- | --- | --- |
| `maxima` | `tst_maximasession` | `testLiveMaximaEvaluationAndRecovery`, `testUnexpectedExitReleasesQueuedCells`, `testTimeoutReleasesQueuedCellsAndDistinguishesFromInterrupt`, `testManualInterruptReleasesQueuedCells`, `testWideRangePlotSamplingQuality` | `maxima binary not found in PATH` | Linux setup installs `maxima`, `maxima-share`, `maxima-doc`; Windows setup does **not** install `maxima`. |
| `maxima` | `tst_maximareference` | `testLiveMaximaDescribeAndIndex` | `maxima binary not found in PATH; skipping live manual lookup test` | Same as above; `maxima-doc` is installed on Linux. |
| `maxima` | `tst_mcptools` | `testMaximaEvaluation`, `testConcurrentEvaluationsAndDeletion`, `testRestartAndInterruptCompleteQueuedExpressions`, `testEvaluateAllTool`, `testEvaluateAllPageIdStableAcrossReorder`, `testEvaluateAllPageIdSurvivesCellRemoval`, `testEvaluateAllPageIdRemovedDuringRun` | `maxima binary not found in PATH` | Same as above. |
| `maxima` | `tst_notebookio` | `testEvaluateImageCellPreservesMaximaSymbols` | `maxima binary not found in PATH` | Same as above. |
| `gnuplot` | `tst_gnuplotengine` | `testRenderDoesNotReusePreviousOutput`, `testLiveGnuplotRenderStylesAndOverrides`, `testLiveRenderMaximaSurface` | `gnuplot binary not found in PATH` | Linux and Windows setups install Gnuplot. |
| `gnuplot` | `tst_notebookio` | `testBackgroundPdfWithRenderedPlot`, `testExportPlotUsesExportStyle`, `testWorkspaceExportsCapturedPlotAsPng`, `testCopyCellPlot` | `gnuplot not installed` (or `gnuplot binary not found in PATH` for the export-style slot) | Same as above. |
| `gnuplot` | `tst_mcptools` | `testPlotDeletionFinishesRenderCall`, `testGnuplotRender` | `gnuplot binary not found in PATH` | Same as above. |
| `pdflatex` + `dvisvgm` | `tst_latexengine` | `testConcurrentRenderLimitAndQueuedReplacement`, `testConcurrentJobsUseSeparateDirectories`, `testLiveRenderSyncSpecialPathAndCleanup`, `testLiveRenderAsyncCancelAndCleanup`, `testNotebookDocumentCancelsStaleLatexCallbacks` | `pdflatex or dvisvgm not found in PATH` (one slot says `... binary not found ...`) | Neither CI setup action installs LaTeX tooling, so these slots skip in CI; install both locally for LaTeX regressions. |

`maxima-doc` is a softer dependency: `testLiveMaximaDescribeAndIndex` detects an
empty manual result and skips only the live manual assertions:

```cpp
if (ref.currentManualText().isEmpty()) {
    QSKIP("Maxima info documentation (maxima-doc) not installed; skipping live describe assertions");
}
```

### 6.3 Platform-specific skips

| Guard | Suites / slots | Reason |
| --- | --- | --- |
| `#ifdef Q_OS_WIN QSKIP("POSIX shell helper script test is Unix-only")` | `tst_latexengine::testTimeoutAndCancelProcessCleanup`, `tst_gnuplotengine::testAsyncTimeoutSupersedeAndDestructorCleanup` | Uses `/bin/sh` helper scripts. |
| `#ifdef Q_OS_WIN QSKIP("The fake luacheck is a POSIX shell script.")` | Fake-linter slots in `tst_luacelllint` and `tst_notebookdocument` | The injected luacheck fixture is a `/bin/sh` script. |
| `#ifdef Q_OS_WIN QSKIP("Creating symlinks in archive fixtures needs extra privileges on Windows")` | `tst_toolpackageinstaller::archiveWithASymlinkIsRefused` | Symlink creation in a test archive needs extra privileges on Windows; the cross-platform verbose-listing parser check still covers link rejection. |
| `#ifdef Q_OS_WIN QSKIP("Offscreen Windows CI does not provide reliable QML range-field key-event dispatch")` | `tst_plottoolbar::rangeFieldShiftEnterRendersPlot` | Offscreen Windows does not reliably dispatch focus/key events into QML range fields. |
| `#ifndef Q_OS_UNIX QSKIP(...)` | `tst_maximareference::testManualCacheCaseSensitivityAndFailureRecovery`, `testTimeoutsAndSetExecutableRefreshesIndex` | Mock executables are POSIX shell scripts. |

Windows CI builds and runs the suites, but live `maxima` slots skip because
`maxima` is not installed. Parser, model, undo, MCP, and most export tests remain
executable without external tools.

---

## 7. GUI, Offscreen, and the Startup Smoke Test

### 7.1 Why offscreen is needed

Every test target links `smaxplus_core`, which links `Qt6::Gui` and
`Qt6::Widgets` ([`CMakeLists.txt`](../../CMakeLists.txt)). `QTEST_MAIN` therefore
constructs a GUI application that needs a QPA platform. The repository’s headless
choice is `QT_QPA_PLATFORM=offscreen`.

Specific GUI requirements in the suites:

| Suite / slot | GUI facility |
| --- | --- |
| `tst_plottoolbar::responsiveLayout` | `QQuickWindow`, `window.show()`, QML layout and item geometry. |
| `tst_plottoolbar::rangeFieldShiftEnterRendersPlot` | `QQuickWindow`, focus/key events, `KLocalization::setupLocalizedContext`. |
| `tst_notebookio::testCopyCellPlot` / `testCopyCellOutput` | `QGuiApplication::clipboard()`, `QMimeData`, `QClipboard::image()`. |
| `tst_notebookio` PDF/export slots | `QPrinter` / `QTextDocument` path used by `NotebookExporter`. |

Offscreen is not a display server; it is a Qt platform plugin that provides
window/clipboard services in-process. It is used by CI on both Linux and Windows;
Linux CI additionally sets `XDG_RUNTIME_DIR` for CTest and the smoke test.

### 7.2 Expected test outcome

- **PASS** — all assertions succeed.
- **SKIP** — a live-tool slot found its executable missing, or a platform guard
  applied. This is expected and is not a failure.
- **FAIL** — an assertion or crash. CTest returns non-zero and
  `--output-on-failure` prints the suite output.

### 7.3 Offscreen QML startup smoke test

Run this after editing `src/main.cpp`, QML files, or QML-exposed C++ APIs
([`AGENTS.md`](../../AGENTS.md), [`BUILDING.md`](BUILDING.md)):

```bash
XDG_RUNTIME_DIR=/tmp/xdg-runtime QT_QPA_PLATFORM=offscreen bash -c '
  mkdir -p "$XDG_RUNTIME_DIR" && chmod 700 "$XDG_RUNTIME_DIR"
  timeout 3 ./build/smaxplus
  test $? -eq 124
'
```

Interpretation:

| Exit code | Meaning |
| --- | --- |
| `124` | `timeout` stopped a still-running application after 3 seconds. This is the **clean startup** outcome the script accepts. |
| Anything else | The application exited or crashed before the timeout; the `test` command fails. |

The script uses the built binary at `./build/smaxplus`, so build first. It is a
startup smoke test, not a unit test, and it is separate from the 31 CTest suites.

### 7.4 CI execution

The workflows under [`.github/workflows/`](../../.github/workflows) set
`QT_QPA_PLATFORM=offscreen` and run:

```bash
ctest --test-dir build --output-on-failure
```

Linux jobs also set `XDG_RUNTIME_DIR=/tmp/xdg-runtime`; both Linux and Windows
jobs run the offscreen QML startup smoke test after CTest (Windows launches
`./build/smaxplus.exe`). The Windows packaging jobs in `main-build.yml` and
`release.yml` also smoke-test `$STAGE_DIR/smaxplus.exe` with MSYS2's KDE QML
modules hidden, after asserting every required `qml/org/kde/<module>` directory
is present in the staged bundle. Windows jobs run CTest with
`QT_QPA_PLATFORM=offscreen` and do not have `maxima` installed.

---

## 8. Adding a New Suite

The canonical checklist is [CODE_STANDARDS.md](CODE_STANDARDS.md) §4.4. The
module-specific procedure is:

1. **Create the test file** at `tests/tst_<module>.cpp`.
   Follow the existing shape:

   ```cpp
   #include "app/YourProductionHeader.h"

   #include <QtTest>

   class TestYourModule : public QObject
   {
       Q_OBJECT

   private Q_SLOTS:
       void testSomething()
       {
           // assertions
       }
   };

   QTEST_MAIN(TestYourModule)
   #include "tst_yourmodule.moc"
   ```

   Use `Q_OBJECT`, `private Q_SLOTS:`, `QTEST_MAIN`, and the generated
   `"tst_<module>.moc"` include. Do not use lowercase `slots`/`signals`.

2. **Add production sources to `smaxplus_core`** if the test needs new C++ code.
   Every non-`main.cpp` source under `src/app`, `src/engine`, `src/math`, and
   `src/mcp` belongs in the `add_library(smaxplus_core STATIC ...)` list in
   [`CMakeLists.txt`](../../CMakeLists.txt). Adding it only to the `smaxplus`
   executable will leave the test linker without the symbol.

3. **Register exactly one line** in [`tests/CMakeLists.txt`](../../tests/CMakeLists.txt):

   ```cmake
   smax_add_test(tst_yourmodule tst_yourmodule.cpp)
   ```

   The target name becomes the CTest test name.

4. **Add QML support only if the suite loads QML.** Call the helper after
   `smax_add_test()`:

   ```cmake
   smax_add_test(tst_yourqmlsuite tst_yourqmlsuite.cpp)
   smax_attach_qml_resources(tst_yourqmlsuite)
   ```

   Do not link the `smaxplus` app target and do not expect QML resources to be
   embedded in the test executable.

5. **Isolate KConfig.** Call `QStandardPaths::setTestModeEnabled(true)` before the
   first `AppSettings` construction, either in `initTestCase()` or at the start of
   each slot that uses `AppSettings`.

6. **Guard external tools.** Use
   `QStandardPaths::findExecutable(QStringLiteral("<tool>"))` and
   `QSKIP("<tool> not found in PATH")` for `maxima`, `gnuplot`, `pdflatex`, or
   `dvisvgm`. Guard POSIX-only helper scripts with `Q_OS_UNIX`/`Q_OS_WIN`.

7. **Use temporary storage and asynchronous waits.** Prefer `QTemporaryDir` for
   outputs and `QTRY_VERIFY` / `QTRY_COMPARE` / `QTRY_COMPARE_WITH_TIMEOUT` over
   fixed sleeps.

8. **Build and run**:

   ```bash
   cmake -B build -G Ninja -DBUILD_TESTING=ON
   cmake --build build -j$(nproc)
   QT_QPA_PLATFORM=offscreen ctest --test-dir build -R tst_yourmodule --output-on-failure
   ```

9. **Run the smoke test** if the change touches `src/main.cpp`, QML, or
   QML-exposed C++ APIs (see §7.3).

10. **Document the suite.** Add it to the summary table in §3.1 and, if it
    introduces a new dependency or skip rule, to the relevant tables in §2.4,
    §4.4, and §6. If the suite changes the total count, update the count note at
    the top of this file and the stale references listed in §10.

---

## 9. Verified Usage Examples

> **Provenance:** these are verified excerpts from the repository. The QtTest and
> QML examples are **adapted**, clearly labelled, and are not presented as new or
> existing files beyond the cited source. The registration line is an actual line
> from [`tests/CMakeLists.txt`](../../tests/CMakeLists.txt).

### 9.1 Actual `smax_add_test` registration

Existing line from [`tests/CMakeLists.txt`](../../tests/CMakeLists.txt) (verbatim):

```cmake
smax_add_test(tst_maximasymbolformatter tst_maximasymbolformatter.cpp)
```

For comparison, the QML suite’s actual pair is:

```cmake
smax_add_test(tst_plottoolbar tst_plottoolbar.cpp)
smax_attach_qml_resources(tst_plottoolbar)
```

### 9.2 Adapted minimal QtTest class

**Adapted excerpt** from [`tests/tst_maximasymbolformatter.cpp`](../../tests/tst_maximasymbolformatter.cpp).
The class and slot exist; the other four slots are omitted. This is not a new
suite and no file named below beyond the cited one is created.

```cpp
// Adapted excerpt from tests/tst_maximasymbolformatter.cpp
// Omitted: test2DTextSingleAndMultiLineAlignment,
//          testCombiningMarksStayWithReplacements,
//          testGnuplotScriptPreservesSyntax, testGnuplotScriptStrings.
#include "math/MaximaSymbolFormatter.h"

#include <QtTest>

class TestMaximaSymbolFormatter : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testInlineConstantsAndGreek()
    {
        QCOMPARE(MaximaSymbolFormatter::formatInline(QStringLiteral("%pi + %e^%i + %phi + %gamma")),
                 QStringLiteral("π + e^i + φ + γ"));
    }
};

QTEST_MAIN(TestMaximaSymbolFormatter)
#include "tst_maximasymbolformatter.moc"
```

Why this shape is the convention:

- The suite includes a production header through the `smaxplus_core` public include
  path (`math/...`).
- The class has `Q_OBJECT` and the slot lives under `private Q_SLOTS:`.
- It ends with `QTEST_MAIN(...)` and the generated moc include.
- The corresponding registration is the existing
  `smax_add_test(tst_maximasymbolformatter tst_maximasymbolformatter.cpp)`.
- It requires no external process, so it runs on every platform and CI job.

### 9.3 Adapted minimal QML harness

**Adapted excerpt** from [`tests/tst_plottoolbar.cpp`](../../tests/tst_plottoolbar.cpp)
(`TestPlotToolbar::createToolbar`). It omits window sizing, component error
handling, and all assertions. This is not a new test file.

```cpp
// Adapted excerpt from tests/tst_plottoolbar.cpp
const QString importUrl = QStringLiteral(SMAXPLUS_QML_URL);
const QString qml = QStringLiteral(R"(
    import QtQuick
    import "%1"

    Item {
        PlotToolbar {
            objectName: "toolbar"
            width: parent.width
        }
    }
)").arg(importUrl);

QQmlEngine engine;
QQmlComponent component(&engine);
component.setData(qml.toUtf8(),
                  QUrl(QStringLiteral("inmemory:/PlotToolbarTest.qml")));
// Omitted: wait for component.isLoading() to finish, check component.isError(),
// create the item, attach it to a QQuickWindow, show the window, and assert.
```

Why this is the QML convention:

- The component is loaded from `SMAXPLUS_QML_URL`, the same embedded module URL
  used by the real suites.
- `QQmlComponent::setData()` gives the in-memory QML a URL, so relative imports
  resolve.
- A `QQuickWindow` and `QT_QPA_PLATFORM=offscreen` provide layout and rendering
  without a display server.
- A new QML suite must call `smax_attach_qml_resources(<target>)` so the module
  files are embedded and `SMAXPLUS_QML_URL` is defined.

---

## 10. Documentation Consistency Notes

These are observations from the current tree. This document is grounded in
[`tests/CMakeLists.txt`](../../tests/CMakeLists.txt) and the companion developer
documents listed below.

| Observation | Verified detail | Follow-up |
| --- | --- | --- |
| Suite count in architecture | [`ARCHITECTURE.md`](ARCHITECTURE.md) §8 and this document both list 31 suites. | — |
| Test file map | [`ARCHITECTURE.md`](ARCHITECTURE.md) §3 lists the test files, including the QML and Lua suites. | — |
| QML suite mention | [`BUILDING.md`](BUILDING.md) names the QML suites and their `smax_attach_qml_resources` build step. | — |
| `TESTING.md` status | [`CODE_STANDARDS.md`](CODE_STANDARDS.md) links to `TESTING.md` and `smax_attach_qml_resources()`. | — |
| `CI.md` | [`CI.md`](CI.md) exists and is registered above. | — |
| CI suite counts | The workflows run `ctest` over whatever `tests/CMakeLists.txt` registers, currently 31. | — |

---

## 11. Related Documents

- [ARCHITECTURE.md](ARCHITECTURE.md) — subsystems, data flow, CI narrative, repository map.
- [BUILDING.md](BUILDING.md) — dependencies, build commands, run commands, installers.
- [CODE_STANDARDS.md](CODE_STANDARDS.md) — C++/QML/CMake conventions, test-registration checklist (§4.4), KConfig isolation, external-tool skips.
- [CI.md](CI.md) — CI workflows, composite actions, caching, packaging, artifacts, and checksums.
- [Glossary](../GLOSSARY.md) — canonical terms used by tests, code, and UI.
- [`.github/workflows/`](../../.github/workflows) — actual PR, main, and release test invocations.
- [`.github/actions/setup-linux/action.yml`](../../.github/actions/setup-linux/action.yml) and [`.github/actions/setup-windows/action.yml`](../../.github/actions/setup-windows/action.yml) — CI tool availability (`maxima`, `gnuplot`, LaTeX).
