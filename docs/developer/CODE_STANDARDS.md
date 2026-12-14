# SMaxPlus Coding, Documentation & Test-Registration Standards

**Scope:** repository-wide rules for C++, QML, CMake, tests, and developer
documentation. This document consolidates the normative rules in
[`AGENTS.md`](../../AGENTS.md) and [`CONTRIBUTING.md`](../../CONTRIBUTING.md), and
verifies them against the actual build files and source tree.

**Terminology:** use the canonical terms in the [Glossary](../GLOSSARY.md)
(*cell*, *cell ID*, *dock panel*, *tool view*, *active view*, *hidden view*,
*captured plot*, *bound Plot cell*, etc.). Code spellings are authoritative; UI
labels are translations of them.

**Related documents:** [ARCHITECTURE.md](ARCHITECTURE.md) for subsystem and CI
overview, [BUILDING.md](BUILDING.md) for dependencies and build commands,
[DATA_MODEL.md](DATA_MODEL.md) for `CellModel` / `NotebookDocument`,
[QML_UI.md](QML_UI.md) for the QML layer, and [TESTING.md](TESTING.md) *(planned;
not present in `docs/developer/` yet)* for a future dedicated testing guide.

---

## 1. Purpose & Responsibility

This document answers one question: **what must a change to SMaxPlus update, and
which conventions must it follow?** It is the entry point for contributors and
agents before touching source, QML, CMake, tests, or developer documentation.

### 1.1 What this document owns

| Area | Rules covered here |
| --- | --- |
| C++ | C++20/Qt conventions, Qt signal/slot spelling, literal construction, member naming, ownership, testable static helpers |
| QML | Versionless Qt 6 imports, `Controls` / `Kirigami` aliases, module-root registration, i18n and mnemonic rules |
| CMake | `smaxplus_core` membership, `SMAX_QML_FILES`, `QT_RESOURCE_ALIAS`, `qt_add_qml_module`, `BUILD_TESTING` |
| Tests | `smax_add_test()`, suite naming, `QTEST_MAIN`, KConfig isolation, external-tool skips, async waits, offscreen runs |
| Dock views | The complete add/rename checklist across `AppSettings`, `DockPanel.qml`, `Main.qml`, and `tests/tst_notebookio.cpp` |
| Documentation | Which user/developer documents must be updated when behavior changes |
| Collaboration | Commit, PR, GitHub-approval, and project-board rules |

### 1.2 What this document does not own

- **Architecture and data flow:** [ARCHITECTURE.md](ARCHITECTURE.md),
  [DATA_MODEL.md](DATA_MODEL.md), [WORKSPACE.md](WORKSPACE.md),
  [PERSISTENCE.md](PERSISTENCE.md), [EXPORT.md](EXPORT.md).
- **Build prerequisites, installers, and CI commands:** [BUILDING.md](BUILDING.md).
- **QML component-by-component behavior:** [QML_UI.md](QML_UI.md).
- **Settings and dock-layout internals:** [SETTINGS.md](SETTINGS.md).
- **Engine details:** [MAXIMA_ENGINE.md](MAXIMA_ENGINE.md),
  [GNUPLOT_ENGINE.md](GNUPLOT_ENGINE.md), [LATEX_ENGINE.md](LATEX_ENGINE.md),
  [MATH_RENDERING.md](MATH_RENDERING.md), [MCP.md](MCP.md).
- **Term definitions:** [Glossary](../GLOSSARY.md). Do not invent synonyms; add a
  new term to the glossary first, then use it consistently.

### 1.3 Authority and verification

1. [`AGENTS.md`](../../AGENTS.md) and [`CONTRIBUTING.md`](../../CONTRIBUTING.md)
   are the written repository rules.
2. `CMakeLists.txt`, `tests/CMakeLists.txt`, and the referenced headers/sources
   are ground truth for what the build and code actually do.
3. If a document and the code disagree, treat the code/build file as correct and
   update the document. Mark unresolved behavior with
   `[NEEDS REVIEW: <reason>]` rather than guessing.

**Verified toolchain baseline** (from [`CMakeLists.txt`](../../CMakeLists.txt)):

| Item | Value |
| --- | --- |
| CMake minimum | `3.24` |
| C++ standard | `20`, required, compiler extensions off |
| Qt minimum | `6.6` |
| KDE Frameworks minimum | `6.0` |
| QML module URI | `dk.insanitysmp.smaxplus`, version `1.0` |

---

## 2. Public API & Registration Contract

SMaxPlus does not expose a versioned library API for third parties. The
*enforcement surface* for these standards is the set of CMake functions, test
helpers, QML registrations, and Qt contracts that every new file must use. The
exact declarations and defaults follow.

### 2.1 Build targets and CMake functions

**Target split** in [`CMakeLists.txt`](../../CMakeLists.txt):

| Surface | Exact declaration / behavior | Rule |
| --- | --- | --- |
| Core library | `add_library(smaxplus_core STATIC ...)` | Every non-`main.cpp` C++ source/header under `src/app`, `src/engine`, `src/math`, and `src/mcp` goes here so tests link it. |
| Application target | `qt_add_executable(smaxplus src/main.cpp)` | `main.cpp` is the only application source. |
| Core include path | `target_include_directories(smaxplus_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)` | Includes are written as `app/...`, `engine/...`, `math/...`, `mcp/...`. |
| Core compile definition | `target_compile_definitions(smaxplus_core PUBLIC SMAXPLUS_VERSION="${SMAXPLUS_BUILD_VERSION}")` | Shared with the app and tests. |
| Test hook | `if(BUILD_TESTING) find_package(Qt6 REQUIRED COMPONENTS Test) add_subdirectory(tests) endif()` | No test targets are created when `BUILD_TESTING` is off. |

**Test registration helper** in [`tests/CMakeLists.txt`](../../tests/CMakeLists.txt),
verbatim:

```cmake
function(smax_add_test target source)
    add_executable(${target} ${source})
    target_link_libraries(${target} PRIVATE smaxplus_core Qt6::Test)
    add_test(NAME ${target} COMMAND ${target})
endfunction()
```

- Takes exactly **two** arguments: `target` and `source`.
- Returns nothing.
- Always links `smaxplus_core` and `Qt6::Test` privately.
- Registers a CTest test whose name is the target name.

Register a suite with one line, matching the existing pattern:

```cmake
smax_add_test(tst_latexparser tst_latexparser.cpp)
```

If a test needs extra compile definitions, add them **after** `smax_add_test()`.
The QML test precedent is:

```cmake
smax_add_test(tst_plottoolbar tst_plottoolbar.cpp)
target_compile_definitions(tst_plottoolbar PRIVATE
    SMAXPLUS_QML_DIR="${PROJECT_SOURCE_DIR}/src/qml"
)
```

**QML file registration** in [`CMakeLists.txt`](../../CMakeLists.txt), verbatim
loop:

```cmake
foreach(qml_file IN LISTS SMAX_QML_FILES)
    get_filename_component(qml_name "${qml_file}" NAME)
    set_source_files_properties("${qml_file}" PROPERTIES QT_RESOURCE_ALIAS "${qml_name}")
endforeach()
```

Then the module is declared as:

```cmake
qt_add_qml_module(smaxplus
    URI dk.insanitysmp.smaxplus
    VERSION 1.0
    RESOURCE_PREFIX /qt/qml
    QML_FILES ${SMAX_QML_FILES}
    RESOURCES
        icons/dk.insanitysmp.smaxplus.svg
)
```

Rules:

- Add QML **and** `.js` files to `SMAX_QML_FILES`, never directly to
  `QML_FILES` inside `qt_add_qml_module`. `EditorFocus.js` is registered this way
  and imported as `import "EditorFocus.js" as EditorFocus`.
- The alias loop uses the **basename**, so files appear at the module root. This
  is why `import dk.insanitysmp.smaxplus 1.0` exposes `NotebookPage`,
  `DockPanel`, `PlotToolbar`, etc. directly.
- QML files are resources of the `smaxplus` target, not `smaxplus_core`. QML tests
  therefore load components from `SMAXPLUS_QML_DIR` rather than linking the app
  target.

### 2.2 C++ conventions and exact signatures

The rules in [`AGENTS.md`](../../AGENTS.md) are verified across the tree:

| Rule | Verified example | Where |
| --- | --- | --- |
| `#pragma once` in every header | All 24 headers under `src/` use it; there are no include guards | `src/**/*.h` |
| `Q_OBJECT` on QObject subclasses | `class AppSettings : public QObject { Q_OBJECT ... }` | `src/app/AppSettings.h` |
| `Q_SIGNALS`, not `signals` | `Q_SIGNALS:` precedes every signal block | `src/app/AppSettings.h`, `src/app/CellModel.h`, `src/engine/MaximaSession.h`, `src/mcp/McpProtocol.h` |
| `Q_SLOTS`, not `slots` | Tests declare `private Q_SLOTS:`; no lowercase `signals:` / `slots:` exist in `src/` or `tests/` | `tests/*.cpp` |
| `QStringLiteral(...)` for literal `QString`s | `return QStringLiteral("math");`, `QStringLiteral("palette")` | `src/app/CellModel.cpp`, `src/app/AppSettings.cpp` |
| `m_` member prefix | `QString m_maximaPath;`, `std::vector<NotebookPage> m_pages;` | `src/app/AppSettings.h`, `src/app/NotebookDocument.h` |
| `explicit` constructors with a QObject parent | `explicit AppSettings(QObject *parent = nullptr);` | `src/app/AppSettings.h` |
| `Q_PROPERTY` with `READ` + `NOTIFY` (and `WRITE` when settable) | `Q_PROPERTY(QString maximaPath READ maximaPath WRITE setMaximaPath NOTIFY maximaPathChanged)`; read-only example: `Q_PROPERTY(QString activeUiStyle READ activeUiStyle NOTIFY activeUiStyleChanged)` | `src/app/AppSettings.h` |
| `Q_INVOKABLE` for QML-callable methods | `Q_INVOKABLE void moveViewToPanel(const QString &viewId, const QString &targetPanel, int targetIndex = -1);` | `src/app/AppSettings.h` |
| `Q_ENUM` for QML-visible enums | `Q_ENUM(Roles)` | `src/app/CellModel.h` |
| `static constexpr` for shared constants | `static constexpr qsizetype kMaxStdoutBytes = 16 * 1024 * 1024;`, `static constexpr int DefaultTimeoutMs = 30000;` | `src/engine/MaximaSession.h`, `src/mcp/McpTools.h` |
| `#ifdef Q_OS_UNIX` around POSIX-only code | `SIGINT` interrupt path | `src/engine/MaximaSession.cpp` |

**Keep pure helpers static and testable.** The rule from
[`AGENTS.md`](../../AGENTS.md) is: *“Keep pure parsing/formatting/script-building
helpers `static` so they can be tested without spawning processes.”* Existing
examples with exact signatures:

```cpp
// src/math/LatexParser.h — no process required
static MathAst::ParseResult parse(const QString &latex);

// src/engine/MaximaSession.h — pure request construction / response parsing
static QString normalizeExpression(const QString &expr);
static QString buildEvalCommand(const QString &expression,
                                const QString &token,
                                const QString &plotFilePath,
                                bool preferFloat,
                                int precision,
                                bool querySymbols);

// src/engine/GnuplotEngine.h — pure script building
static QString buildScript(const PlotSpec &spec,
                           const GnuplotTheme &theme,
                           const QString &outputPath,
                           const QString &format = QStringLiteral("svg"),
                           int width = 760,
                           int height = 440);

// src/engine/LatexEngine.h — explicitly labelled
// "Pure helpers (unit-testable without spawning processes)"
static bool isLikelyBareMath(const QString &source);
```

**Ownership rules in practice:**

- A QObject that owns another QObject passes `this` as parent. `WorkspaceManager`
  creates documents with `new NotebookDocument(m_settings, this)`
  (`src/app/WorkspaceManager.cpp`) and removes them with `doc->deleteLater()`.
- `NotebookDocument` owns its collaborators as value members constructed with
  `this`: `PageModel m_pageModel`, `OutlineModel m_outlineModel`, `QUndoStack m_undoStack`,
  `MaximaSession m_maxima`, `GnuplotEngine m_gnuplot`, `LatexEngine m_latex`
  (`src/app/NotebookDocument.cpp` initializer list). Each `NotebookPage` owns its
  `std::unique_ptr<CellModel>`.
- Application-level objects are stack objects in `main()` (`AppSettings settings;
  WorkspaceManager workspace(&settings); MaximaReference maximaRef; McpServer
  mcpServer(...)`) and are exposed to QML as context properties.
- QML types `CellModel` and `NotebookDocument` are registered as **uncreatable**
  with ownership messages; `MathFormulaItem` is creatable. Exact calls in
  `src/main.cpp`:

```cpp
qmlRegisterType<MathFormulaItem>("dk.insanitysmp.smaxplus", 1, 0, "MathFormulaItem");
qmlRegisterUncreatableType<CellModel>("dk.insanitysmp.smaxplus", 1, 0, "CellModel",
                                      QStringLiteral("Owned by NotebookDocument"));
qmlRegisterUncreatableType<NotebookDocument>("dk.insanitysmp.smaxplus", 1, 0, "NotebookDocument",
                                             QStringLiteral("Owned by WorkspaceManager"));
```

### 2.3 QML conventions and registration

Every QML file uses **versionless Qt 6 imports**. Qt Quick Controls are aliased as
`Controls` wherever that module is imported, and Kirigami is aliased as
`Kirigami`. The canonical import block is from
[`src/qml/Main.qml`](../../src/qml/Main.qml):

```qml
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import dk.insanitysmp.smaxplus 1.0
```

Rules:

| Rule | Verified detail |
| --- | --- |
| No versioned Qt/KF imports | No `import QtQuick 2.x` or `import org.kde.kirigami 2.x` exists in `src/qml/`. |
| `Controls` alias | 20 of 22 QML files use `import QtQuick.Controls as Controls`; `PlotToolbar.qml` imports only `QtQuick` and `Kirigami`, and `CellPageMoveButton.qml` imports Controls without Layouts. Use `Controls.Button`, `Controls.Menu`, `Controls.Action`, etc. |
| `Kirigami` alias | All 22 QML files use `import org.kde.kirigami as Kirigami`; use `Kirigami.ApplicationWindow`, `Kirigami.Units`, `Kirigami.Theme`, etc. |
| App module import | `import dk.insanitysmp.smaxplus 1.0` — `1.0` is the QML module version from `qt_add_qml_module(... VERSION 1.0)`, not a Qt version. |
| No C++ includes in QML | QML reaches C++ through context properties (`AppSettings`, `Workspace`, `MaximaRef`, `McpServer`, `AboutData`) and registered types (`MathFormulaItem`, `CellModel` enums, `NotebookDocument` properties). |
| Module-root names | Because of `QT_RESOURCE_ALIAS`, components are imported by bare name (`NotebookPage`, `DockPanel`, `PlotToolbar`), not by a nested path. |

`Main.qml`, `SettingsDialog.qml`, and the cell cards follow this structure; for
example `SettingsDialog.qml` imports `QtQuick`, `QtQuick.Controls as Controls`,
`QtQuick.Layouts`, and `org.kde.kirigami as Kirigami`, then uses
`Kirigami.Dialog`, `Kirigami.FormLayout`, and `Controls.TextField`.

### 2.4 i18n and mnemonic rules

**Mechanism.** In C++ (`src/main.cpp`):

```cpp
KLocalizedString::setApplicationDomain(QByteArrayLiteral("smaxplus"));
KLocalization::setupLocalizedContext(&engine);
```

- C++ user-facing strings use `i18n()` / `i18nc()` from `<KLocalizedString>`.
- QML user-facing strings use `i18n()` / `i18nc()`; they are available because
  `KLocalization::setupLocalizedContext(&engine)` is called before the engine
  loads `Main`.
- `i18nc()` supplies translator context, for example
  `i18nc("@title", "SMaxPlus")` in `src/main.cpp`.
- Every user-facing string must be wrapped; this includes menu text, dialog
  titles, buttons, tooltips, undo-command labels, and cell summaries
  (`i18n("Add Math Cell")`, `i18n("Delete Cell")`, etc.).

**Ampersands and mnemonics.** The rule from
[`ARCHITECTURE.md`](ARCHITECTURE.md) §5 is:

> Menu actions use distinct mnemonics within each English menu. Literal ampersands
> in menu actions and button text use `&&`.

Verified examples:

| Context | Exact source | Meaning |
| --- | --- | --- |
| Menu title mnemonic | `title: i18n("&File")` | `F` is the mnemonic |
| Menu action mnemonic | `text: i18n("&Save")` | `S` is the mnemonic |
| Literal ampersand + mnemonic | `text: i18n("Variables && &Symbols")` | Displays **Variables & Symbols**; `S` is the mnemonic |
| Literal ampersand in a button | `text: i18n("Apply && Plot")` | Displays **Apply & Plot** with no mnemonic |
| Plain label, no mnemonic parsing | `i18n("Apply & Plot to display the chart.")` in a `Controls.Label` | Single `&` is safe outside menu/button text |

Distinct mnemonics are required **within each English menu**, not globally. The
**View** menu, for example, uses `L`, `R`, `P`, `O`, `I`, `S`, `F`, and `Y` across
`Show &Left Panel`, `Show &Right Panel`, `Math &Palette`, `Document &Outline`,
`&Inspector`, `Variables && &Symbols`, `Maxima Re&ference`, and
`Reset Panel La&yout`.

**Writing rules.** Keep user-facing strings free of excessive technical jargon
([`AGENTS.md`](../../AGENTS.md)). Use the glossary’s canonical code terms in
developer text, and translate UI labels rather than inventing new synonyms.

### 2.5 Test harness contract

A new test suite must follow the existing shape:

| Requirement | Verified convention |
| --- | --- |
| File name | `tests/tst_<module>.cpp` |
| Class | `class Test<Module> : public QObject` with `Q_OBJECT` |
| Test slots | `private Q_SLOTS:` |
| Main macro | `QTEST_MAIN(Test<Module>)` |
| Moc include | `#include "tst_<module>.moc"` at the end |
| Registration | Exactly one `smax_add_test(<target> <source>)` line in `tests/CMakeLists.txt` |
| Linkage | The helper links `smaxplus_core` and `Qt6::Test`; tests do not link the `smaxplus` app target |
| Headless run | `QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure` |
| Filtering | `ctest --test-dir build -R tst_latexparser --output-on-failure` |

**KConfig isolation.** Tests that construct `AppSettings` or otherwise touch
KConfig must call:

```cpp
QStandardPaths::setTestModeEnabled(true);
```

before the first `AppSettings` instance. Existing suites do this either in
`initTestCase()` (for example `tests/tst_latexengine.cpp`) or at the start of each
slot that constructs `AppSettings` (for example `tests/tst_notebookio.cpp`). This
keeps the test away from the user’s real KConfig files
(`KSharedConfig::openConfig()`).

**External tools.** Never assume `maxima`, `gnuplot`, `pdflatex`, or `dvisvgm` is
installed. Resolve it and skip:

```cpp
const QString maxima = QStandardPaths::findExecutable(QStringLiteral("maxima"));
if (maxima.isEmpty()) {
    QSKIP("maxima not installed");
}
```

This is mandatory for Windows CI, where `maxima` is not installed (see
[`AGENTS.md`](../../AGENTS.md)). POSIX-only helper tests also use
`QSKIP(...)` on non-Unix platforms.

**Asynchronous work.** Use `QTRY_VERIFY`, `QTRY_COMPARE`, or
`QTRY_COMPARE_WITH_TIMEOUT` rather than arbitrary sleeps. Existing exporter and
engine tests use timeouts such as `15000` ms.

**QML tests.** `tests/tst_plottoolbar.cpp` is the precedent for testing QML
components directly:

- It loads components from `SMAXPLUS_QML_DIR`, supplied by the target compile
  definition in `tests/CMakeLists.txt`.
- It constructs `QQmlEngine` / `QQuickWindow` and calls
  `QStandardPaths::setTestModeEnabled(true)` before creating `AppSettings`.
- It installs `AppSettings` as a context property when the component needs it.

**CMake configuration options and environment variables used by these rules:**

| Option / variable | Where | Effect |
| --- | --- | --- |
| `-DBUILD_TESTING=ON` | CMake configure | Enables the `if(BUILD_TESTING)` block and `add_subdirectory(tests)`. `BUILDING.md` uses this in its example. |
| `SMAXPLUS_QML_DIR` | `tests/CMakeLists.txt` only, for `tst_plottoolbar` | Absolute source path to `src/qml`, used by the QML test loader. |
| `QT_QPA_PLATFORM=offscreen` | CTest / smoke-test environment | Runs Qt without a display server. |
| `XDG_RUNTIME_DIR=/tmp/xdg-runtime` | QML startup smoke test | Gives Qt a writable runtime directory. |
| `-R <regex>` | `ctest` | Runs a subset of suites. |
| `SMAXPLUS_VERSION` | `smaxplus_core` PUBLIC definition | Package label from `SMAXPLUS_BUILD_VERSION`, defaulting to `PROJECT_VERSION`. |

---

## 3. Key Data Flows & Dependencies

### 3.1 Build and registration flow

```text
src/main.cpp ───────────────────────────────► smaxplus (qt_add_executable)
                                                   ▲
src/app, src/engine, src/math, src/mcp ──► smaxplus_core (STATIC) ──┘
                                                   ▲
tests/tst_*.cpp ──► smax_add_test ──► tst_* ───────┘  (+ Qt6::Test)

SMAX_QML_FILES ──► QT_RESOURCE_ALIAS loop ──► qt_add_qml_module ──► QML module root
```

- The core library is compiled once and linked by both the application and every
  test target. This is why a new C++ source used by tests **must** be added to
  `smaxplus_core`, not only to `qt_add_executable(smaxplus ...)`.
- QML files are resources of the `smaxplus` target. The QML test target does not
  link QML resources; it reads them from the source tree through
  `SMAXPLUS_QML_DIR`.
- CTest only exists when `BUILD_TESTING` is enabled at configure time.

### 3.2 QML ↔ C++ dependency direction

`src/qml` → `src/app` → `src/engine`, `src/math`; `src/mcp` depends on `src/app`
and `src/engine`; `src/main.cpp` wires everything. Nothing in `src/engine` or
`src/math` includes QML. QML never includes C++ headers. See
[ARCHITECTURE.md](ARCHITECTURE.md) §2 and [Glossary](../GLOSSARY.md) §13.

### 3.3 Documentation dependency flow

```text
code change
  ├─ user-facing? ──► README.md + src/qml/GuidePage.qml
  ├─ architecture/subsystem? ──► docs/developer/ARCHITECTURE.md
  ├─ build/test command? ──► docs/developer/BUILDING.md
  ├─ new term? ──► docs/GLOSSARY.md first
  └─ subsystem detail? ──► the matching docs/developer/*.md
```

Do not copy detailed content from [ARCHITECTURE.md](ARCHITECTURE.md),
[BUILDING.md](BUILDING.md), [DATA_MODEL.md](DATA_MODEL.md),
[QML_UI.md](QML_UI.md), or the [Glossary](../GLOSSARY.md); link to them instead.

### 3.4 Change-to-file matrix

| Change | Required registration / update |
| --- | --- |
| New C++ source/header under `src/app`, `src/engine`, `src/math`, `src/mcp` | Add to `smaxplus_core` in `CMakeLists.txt` (header and `.cpp`). |
| New `main.cpp`-only behavior | `src/main.cpp` only; still run the QML smoke test. |
| New QML or JS file | Add to `SMAX_QML_FILES` in `CMakeLists.txt`; do not edit `qt_add_qml_module(QML_FILES ...)` directly. |
| New QML-exposed C++ type | Register in `src/main.cpp` with `qmlRegisterType` / `qmlRegisterUncreatableType`, following the existing `MathFormulaItem` / `CellModel` / `NotebookDocument` pattern. |
| New test suite | Add `smax_add_test(<target> <source>)` to `tests/CMakeLists.txt`; add `SMAXPLUS_QML_DIR` only if it is a QML test. |
| New or renamed dock view | Complete the checklist in §4.3. |
| New user-facing feature/setting/shortcut | Update `README.md`, `docs/developer/ARCHITECTURE.md`, `docs/developer/BUILDING.md`, and `src/qml/GuidePage.qml` per [`AGENTS.md`](../../AGENTS.md). |
| New term | Add it to `docs/GLOSSARY.md` before using it in code, tests, or UI. |

### 3.5 Verified documentation inconsistencies

These are observations from the current tree, not instructions to change files in
this task:

- `ARCHITECTURE.md` §8 says “eleven QtTest suites” and its table lists 11, but
  [`tests/CMakeLists.txt`](../../tests/CMakeLists.txt) registers **12** targets:
  the 11 listed plus `tst_plottoolbar`. `ARCHITECTURE.md` §9 also says “9 CTest
  suites” in the CI description.
  `[NEEDS REVIEW: update the suite count/table in ARCHITECTURE.md; this document
  treats tests/CMakeLists.txt as authoritative.]`
- `ARCHITECTURE.md` §3’s repository tree lists only `ARCHITECTURE.md` and
  `BUILDING.md` under `docs/developer/`, while the directory now also contains
  `DATA_MODEL.md`, `EXPORT.md`, `GNUPLOT_ENGINE.md`, `LATEX_ENGINE.md`,
  `MATH_RENDERING.md`, `MAXIMA_ENGINE.md`, `MCP.md`, `PERSISTENCE.md`,
  `QML_UI.md`, `SETTINGS.md`, `WORKSPACE.md`, and this file.
  `[NEEDS REVIEW: the file map is stale.]`
- `TESTING.md` is referenced here as planned because it does not exist yet;
  current test command documentation lives in [BUILDING.md](BUILDING.md) and the
  suite table lives in [ARCHITECTURE.md](ARCHITECTURE.md) §8.

---

## 4. Checklists

### 4.1 C++ change checklist

- [ ] Header starts with `#pragma once`.
- [ ] QObject subclasses declare `Q_OBJECT`.
- [ ] Signals are under `Q_SIGNALS:`; test slots are under `private Q_SLOTS:`.
- [ ] Literal `QString`s use `QStringLiteral(...)`.
- [ ] Members use the `m_` prefix.
- [ ] Constructors taking a parent are `explicit` and default `parent` to
      `nullptr` where the class follows that pattern.
- [ ] QML-facing methods are `Q_INVOKABLE`; properties use `Q_PROPERTY` with
      `READ` + `NOTIFY`, and `WRITE` when they are settable.
- [ ] Pure parsing/formatting/script-building code is `static` and covered by a
      test that does not spawn a process.
- [ ] Ownership is explicit: QObject parent, value member, or documented
      stack lifetime in `main()`.
- [ ] POSIX-only code is guarded with `#ifdef Q_OS_UNIX`.
- [ ] New non-`main.cpp` files are added to `smaxplus_core` in `CMakeLists.txt`.
- [ ] User-facing strings are wrapped in `i18n()` / `i18nc()`.

### 4.2 QML change checklist

- [ ] Imports are versionless: `import QtQuick`, not `import QtQuick 2.x`.
- [ ] Qt Quick Controls use `import QtQuick.Controls as Controls`.
- [ ] Kirigami uses `import org.kde.kirigami as Kirigami`.
- [ ] The file is listed in `SMAX_QML_FILES` (QML and `.js`).
- [ ] Do not add the file directly to `qt_add_qml_module(QML_FILES ...)`; the
      alias loop exposes it at the module root.
- [ ] Custom types are referenced through `import dk.insanitysmp.smaxplus 1.0`.
- [ ] No C++ headers are included; use context properties and registered types.
- [ ] User-facing strings use `i18n()` / `i18nc()`.
- [ ] Menu actions use distinct mnemonics within their English menu; literal
      ampersands in menu/button text are written `&&`.
- [ ] Bindings that must react to `AppSettings` layout changes read the reactive
      properties explicitly (see `isViewCurrentlyShown()` in §6.2).
- [ ] Run the offscreen QML startup smoke test after the change.

### 4.3 Dock-view add/rename checklist

Adding or renaming a tool view requires **all four** of these updates, plus the
view implementation itself:

| File | Required update | Verified location / detail |
| --- | --- | --- |
| `src/app/AppSettings.cpp` / `.h` | Add the ID to the private `static QStringList allKnownViews()`; keep `ensureValidLayout()` migration behavior correct. | `allKnownViews()` currently returns `palette`, `outline`, `pages`, `inspector`, `symbols`, `reference`. `ensureValidLayout()` drops IDs not in this list, appends unassigned views to the left panel (`palette`/`outline`/`pages`) or right panel, and hides a newly introduced `reference` view. |
| `src/qml/DockPanel.qml` | Add/rename the ID in `viewTitle(id)`, `viewIcon(id)`, and the `viewLoader.sourceComponent` mapping; add the component instance if it is new. | `viewTitle()` and `viewIcon()` fall back to the raw ID / `view-list-details` for unknown IDs. The loader maps `palette`, `outline`, `pages`, `inspector`, `symbols`, `reference` to components. |
| `src/qml/Main.qml` | Add/rename the **View** menu toggle action, the **Move View to Panel** entries, and any panel wiring or helper checks. | The View menu uses `root.isViewCurrentlyShown(viewId)` for check state and `AppSettings.toggleView(...)` for toggling; the Move View submenu calls `AppSettings.moveViewToPanel(...)`. |
| `tests/tst_notebookio.cpp` and `tests/tst_appsettings.cpp` | Extend `testDockPanelLayoutOperations()`, `testPagesViewDefaultsAndMigration()`, and `testReopenPanelWithOnlyHiddenViews()` with defaults, reorder, cross-panel move, toggle, reset, and migration expectations. | The existing tests also cover the legacy `plot` → `inspector` migration and the visible-by-default `pages` view. |

Additional rules:

- Dock view IDs are persisted under the `PanelLayout` KConfig group. Renaming an
  ID without a migration path breaks existing layouts. Follow the existing
  `plot` → `inspector` migration precedent and test it.
- In `Main.qml`, helpers such as `isViewCurrentlyShown()` must explicitly read
  `AppSettings.visibleLeftPanelViews`, `visibleRightPanelViews`,
  `leftPanelVisible`, and `rightPanelVisible`; otherwise QML bindings do not
  re-evaluate on `panelLayoutChanged`.
- Update user-facing documentation (`README.md`, `GuidePage.qml`, and relevant
  developer docs) when the view is user-visible.
- `AppSettings::allKnownViews()` is private; exercise view behavior through the
  public `Q_INVOKABLE` methods (`toggleView`, `showAndFocusView`,
  `moveViewToPanel`, `resetPanelLayout`) in tests.

Exact public signatures involved:

```cpp
Q_INVOKABLE bool isViewShown(const QString &viewId) const;
Q_INVOKABLE QString panelForView(const QString &viewId) const;
Q_INVOKABLE void toggleView(const QString &viewId);
Q_INVOKABLE void showAndFocusView(const QString &viewId);
Q_INVOKABLE void moveViewToPanel(const QString &viewId, const QString &targetPanel,
                                 int targetIndex = -1);
Q_INVOKABLE void resetPanelLayout();
```

`targetPanel` is `"left"` or `"right"`; `targetIndex = -1` means append/default
placement.

### 4.4 Test-registration checklist

- [ ] Create `tests/tst_<module>.cpp`.
- [ ] Use `class Test<Module> : public QObject` with `Q_OBJECT`.
- [ ] Put test functions under `private Q_SLOTS:`.
- [ ] End with `QTEST_MAIN(Test<Module>)` and `#include "tst_<module>.moc"`.
- [ ] Add exactly one `smax_add_test(<target> <source>)` line in
      `tests/CMakeLists.txt`.
- [ ] If the test loads QML, add `SMAXPLUS_QML_DIR` via
      `target_compile_definitions(...)` after `smax_add_test()`.
- [ ] Call `QStandardPaths::setTestModeEnabled(true)` before the first
      `AppSettings` construction.
- [ ] Guard every external-tool test with
      `QStandardPaths::findExecutable(...)` + `QSKIP(...)`.
- [ ] Use `QTRY_*` for asynchronous results, not fixed sleeps.
- [ ] Use `QTemporaryDir` for file outputs.
- [ ] Run the suite with `QT_QPA_PLATFORM=offscreen ctest --test-dir build
      --output-on-failure` (optionally `-R <suite>`).
- [ ] Add the suite to developer documentation when `TESTING.md` exists; until
      then, the suite table in [ARCHITECTURE.md](ARCHITECTURE.md) §8 is the
      reference (see §3.5 for its current count inconsistency).

### 4.5 Documentation-update checklist

The authoritative list from [`AGENTS.md`](../../AGENTS.md):

- [ ] `README.md` — user-facing overview, installation, and quick start.
- [ ] `docs/developer/ARCHITECTURE.md` — subsystem diagrams, file map, CI.
- [ ] `docs/developer/BUILDING.md` — dependencies, build/test commands, installers.
- [ ] `src/qml/GuidePage.qml` — built-in SMaxPlus / Maxima / Gnuplot guides.

Trigger this checklist whenever you **add, change, or remove user-facing
features, settings, shortcuts, or architectural subsystems**.

Companion updates for developer documentation:

- [ ] New term → add it to [`docs/GLOSSARY.md`](../GLOSSARY.md) **first**, then use
      it consistently in code, tests, UI strings, and docs.
- [ ] Model/data change → [DATA_MODEL.md](DATA_MODEL.md).
- [ ] QML/UI change → [QML_UI.md](QML_UI.md).
- [ ] Settings/dock layout change → [SETTINGS.md](SETTINGS.md).
- [ ] Workspace/tab/clipboard change → [WORKSPACE.md](WORKSPACE.md).
- [ ] `.smax` format or export change → [PERSISTENCE.md](PERSISTENCE.md) /
      [EXPORT.md](EXPORT.md).
- [ ] Engine change → [MAXIMA_ENGINE.md](MAXIMA_ENGINE.md),
      [GNUPLOT_ENGINE.md](GNUPLOT_ENGINE.md), or
      [LATEX_ENGINE.md](LATEX_ENGINE.md).
- [ ] Math renderer change → [MATH_RENDERING.md](MATH_RENDERING.md).
- [ ] MCP change → [MCP.md](MCP.md).

Documentation style in this repository:

- Use relative links from the document’s own directory (`[Glossary](../GLOSSARY.md)`,
  `[ARCHITECTURE.md](ARCHITECTURE.md)`).
- Cite the authoritative header/source path for API claims.
- Mark planned or unverified material explicitly, for example
  `[TESTING.md](TESTING.md) (planned)` or `[NEEDS REVIEW: <reason>]`.
- Add tables/checklists for registration points and update matrices rather than
  duplicating another document’s prose.

### 4.6 Verification before opening a PR

```bash
cmake -B build -G Ninja -DBUILD_TESTING=ON
cmake --build build -j$(nproc)
QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure
```

After editing `src/main.cpp`, QML files, or QML-exposed C++ APIs, also run the
offscreen QML startup smoke test (exit code `124` from `timeout` means clean
startup):

```bash
XDG_RUNTIME_DIR=/tmp/xdg-runtime QT_QPA_PLATFORM=offscreen bash -c '
  mkdir -p "$XDG_RUNTIME_DIR" && chmod 700 "$XDG_RUNTIME_DIR"
  timeout 3 ./build/smaxplus
  test $? -eq 124
'
```

For a focused parser/math run, use the documented filter:

```bash
QT_QPA_PLATFORM=offscreen ctest --test-dir build -R tst_latexparser --output-on-failure
```

---

## 5. Commit & PR Rules

The written rules from [`CONTRIBUTING.md`](../../CONTRIBUTING.md):

- **Minor issues** may be combined into larger PRs.
- **Major issues** should all be done in separate PRs.
- With the exception of very minor changes, **never push directly to the `main`
  branch**.
- Look at and update the [attached project](https://github.com/orgs/Psykoterapiforeningen/projects/1)
  before and after making changes.
- Read [`CONTRIBUTING.md`](../../CONTRIBUTING.md) before contributing.

The written rules from [`AGENTS.md`](../../AGENTS.md):

- **Do not write or change anything on GitHub without user approval.** This covers
  issues, pull requests, comments, reviews, releases, and repository settings.
- **Agents should not coauthor commits.** Do not add an agent co-author trailer.
- **Follow the guidelines in `CONTRIBUTING.md`.** This document is a consolidation,
  not a replacement.
- **Avoid user-facing excessive technical jargon.**

Observed, but not written as a formal rule in `CONTRIBUTING.md`:

- Branch names in history use `fix/...` and `feature/...` prefixes.
- Commit subjects are short and imperative, often with an issue/PR reference, for
  example `Center wrapped notebook footer buttons` and
  `Allow Shift+Enter in plot range fields to render plot (#116) (#120)`.
- PR CI builds Linux (`ubuntu:26.04`) and Windows (`UCRT64`) Release configurations,
  runs CTest under `QT_QPA_PLATFORM=offscreen`, and runs the Linux offscreen QML
  startup smoke test. See [ARCHITECTURE.md](ARCHITECTURE.md) §9.
- Windows CI does not install `maxima`; live Maxima tests must skip, and parser /
  model tests should remain executable without external tools.

PR checklist:

- [ ] Read `CONTRIBUTING.md` and this document.
- [ ] Run the full test suite and the QML smoke test.
- [ ] Register any new test suite with `smax_add_test()`.
- [ ] Complete the dock-view checklist if a view was added or renamed.
- [ ] Update all four documentation targets from §4.5 when behavior is
      user-facing.
- [ ] Do not push directly to `main` except for very minor changes.
- [ ] Do not perform GitHub writes without user approval.
- [ ] Do not add an agent co-author trailer.

---

## 6. Verified Usage Examples

> **These are adapted excerpts, not newly invented files.** Comments mark omitted
> code. Every identifier and call below appears in the cited source file.

### 6.1 C++ example — isolated QtTest with `AppSettings`

Adapted from `tests/tst_notebookio.cpp` (`class TestNotebookIO`,
`testDockPanelLayoutOperations`). The real slot additionally covers reordering,
cross-panel moves, legacy migration, and validation defaults; the excerpt below
shows the test skeleton and the verified dock-layout calls.

```cpp
#include "app/AppSettings.h"

#include <QStandardPaths>
#include <QtTest>

class TestNotebookIO : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testDockPanelLayoutOperations()
    {
        QStandardPaths::setTestModeEnabled(true);
        AppSettings settings;
        settings.resetPanelLayout();

        QCOMPARE(settings.visibleLeftPanelViews(),
                 QStringList({QStringLiteral("palette"), QStringLiteral("outline")}));
        QVERIFY(settings.isViewShown(QStringLiteral("palette")));

        // Reference is docked on the right but hidden by default.
        QCOMPARE(settings.panelForView(QStringLiteral("reference")),
                 QStringLiteral("right"));
        QVERIFY(!settings.isViewShown(QStringLiteral("reference")));
        settings.showAndFocusView(QStringLiteral("reference"));
        QVERIFY(settings.isViewShown(QStringLiteral("reference")));
    }
};

QTEST_MAIN(TestNotebookIO)
#include "tst_notebookio.moc"
```

Why this is the standard shape:

- `QStandardPaths::setTestModeEnabled(true)` precedes `AppSettings`.
- Literal strings use `QStringLiteral`.
- The test uses `private Q_SLOTS`, `QTEST_MAIN`, and the generated moc include.
- It exercises the public `Q_INVOKABLE` layout API rather than reaching into
  `AppSettings` internals.
- The suite is already registered in `tests/CMakeLists.txt` with
  `smax_add_test(tst_notebookio tst_notebookio.cpp)`.

### 6.2 QML example — reactive dock state and i18n

Adapted from `src/qml/Main.qml` (the `root.isViewCurrentlyShown()` helper and the
**View** menu’s Symbols action). This is a simplified adaptation for illustration;
the actual file places the `MenuBar` inside a styled header and has more menu
entries.

```qml
import QtQuick
import QtQuick.Controls as Controls
import org.kde.kirigami as Kirigami

Kirigami.ApplicationWindow {
    id: root

    function isViewCurrentlyShown(viewId) {
        // Touch reactive properties so QML re-evaluates on every layout change
        const _l = AppSettings.visibleLeftPanelViews
        const _r = AppSettings.visibleRightPanelViews
        const _lv = AppSettings.leftPanelVisible
        const _rv = AppSettings.rightPanelVisible
        if (_lv && _l.indexOf(viewId) !== -1) return true
        if (_rv && _r.indexOf(viewId) !== -1) return true
        return false
    }

    // Main.qml places the MenuBar inside a styled header; the menu/action below is verbatim.
    header: Controls.MenuBar {
        Controls.Menu {
            title: i18n("&View")
            Controls.Action {
                text: i18n("Variables && &Symbols")
                icon.name: "code-variable"
                checkable: true
                checked: root.isViewCurrentlyShown("symbols")
                onTriggered: AppSettings.toggleView("symbols")
            }
        }
    }
}
```

Why this is the standard shape:

- Versionless imports with the `Controls` and `Kirigami` aliases.
- The helper explicitly reads the reactive `AppSettings` properties so the menu
  check state updates when the panel layout changes.
- `i18n("Variables && &Symbols")` demonstrates the literal-ampersand rule: `&&`
  displays `&`, while the final `&` marks the `S` mnemonic.
- The action calls the public `AppSettings.toggleView("symbols")` API rather than
  mutating layout lists directly.

---

## 7. Related Documents

- [ARCHITECTURE.md](ARCHITECTURE.md) — subsystems, diagrams, CI, file map.
- [BUILDING.md](BUILDING.md) — dependencies, build/test commands, installers.
- [DATA_MODEL.md](DATA_MODEL.md) — `CellModel`, `NotebookDocument`, undo model.
- [QML_UI.md](QML_UI.md) — QML component hierarchy, dock panels, cell cards.
- [SETTINGS.md](SETTINGS.md) — KConfig groups, tool resolution, dock layout.
- [WORKSPACE.md](WORKSPACE.md) — tabs, documents, clipboard, notifications.
- [PERSISTENCE.md](PERSISTENCE.md) / [EXPORT.md](EXPORT.md) — `.smax` and reports.
- [MAXIMA_ENGINE.md](MAXIMA_ENGINE.md), [GNUPLOT_ENGINE.md](GNUPLOT_ENGINE.md),
  [LATEX_ENGINE.md](LATEX_ENGINE.md), [MATH_RENDERING.md](MATH_RENDERING.md).
- [MCP.md](MCP.md) — embedded MCP server and tools.
- [Glossary](../GLOSSARY.md) — canonical terms.
- [TESTING.md](TESTING.md) *(planned)* — future dedicated testing guide.

---

## 8. Document Status

- **Verified against:** `CMakeLists.txt`, `tests/CMakeLists.txt`, `src/main.cpp`,
  `src/app/AppSettings.h/.cpp`, `src/app/CellModel.h`, `src/app/NotebookDocument.h/.cpp`,
  `src/app/WorkspaceManager.h/.cpp`, `src/engine/MaximaSession.h`,
  `src/engine/GnuplotEngine.h`, `src/engine/LatexEngine.h`,
  `src/math/LatexParser.h`, `src/mcp/McpProtocol.h`, `src/qml/Main.qml`,
  `src/qml/SettingsDialog.qml`, `src/qml/DockPanel.qml`, and the test suites
  referenced above.
- **Known document-level follow-ups:** the test-count/file-map inconsistencies
  listed in §3.5, and the not-yet-created `TESTING.md`.
