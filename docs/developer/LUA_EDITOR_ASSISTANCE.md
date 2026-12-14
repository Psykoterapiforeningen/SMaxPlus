# Lua Editor Assistance — Survey, Cell Files, and Syntax Diagnostics

**Scope:** how a Lua cell in SMaxPlus could gain editor assistance: the syntax highlighting that
already exists, optional external linting, and an optional Language Server Protocol client. The
document records the verified current state, compares the options with effort and risk, and then
describes the four work packages that were implemented from it — **P2**, a persistent Lua cell-file
workspace with an external-editor handoff, **P3**, in-process Lua 5.4 syntax diagnostics, **P4**,
luacheck linting (survey option B), and **P5**, a diagnostics-only lua-language-server client (survey
option E).

**Authority:** [`ARCHITECTURE.md`](ARCHITECTURE.md) owns the subsystem map and the file tree.
[`QML_UI.md`](QML_UI.md) owns the cell-card surface, [`DATA_MODEL.md`](DATA_MODEL.md) owns
`NotebookCell` and the model roles, [`SETTINGS.md`](SETTINGS.md) owns the KConfig keys, and
[`TESTING.md`](TESTING.md) owns the suite matrix. This document defers to those and links rather
than restating them.

**Terminology:** [Glossary](../GLOSSARY.md). *Cell*, *cell ID*, *cell type*, and *tool view* carry
their glossary meaning throughout.

**Authoritative sources:** [`src/qml/LuaCellCard.qml`](../../src/qml/LuaCellCard.qml),
[`src/engine/LuaSession.h`](../../src/engine/LuaSession.h),
[`src/engine/LuaSession.cpp`](../../src/engine/LuaSession.cpp),
[`src/app/CellModel.h`](../../src/app/CellModel.h),
[`src/app/NotebookDocument.cpp`](../../src/app/NotebookDocument.cpp),
[`src/app/AppSettings.cpp`](../../src/app/AppSettings.cpp),
[`src/engine/LuaSyntaxChecker.h`](../../src/engine/LuaSyntaxChecker.h),
[`src/app/LuaCellFileStore.h`](../../src/app/LuaCellFileStore.h),
[`tests/tst_luasyntaxchecker.cpp`](../../tests/tst_luasyntaxchecker.cpp), and
[`tests/tst_luacellfiles.cpp`](../../tests/tst_luacellfiles.cpp).

**Related documents:** [`QML_UI.md`](QML_UI.md) (cell cards and the QML ↔ C++ boundary),
[`SETTINGS.md`](SETTINGS.md) (`CellFiles` and `Engines` groups), [`ARCHITECTURE.md`](ARCHITECTURE.md)
(file map), [`TESTING.md`](TESTING.md) (the suites this work added),
[`../user/USER_GUIDE.md`](../user/USER_GUIDE.md) (the user-facing side of P2 and P3).

---

## 1. Purpose and Bound

Before the work packages in §6, a Lua cell was a `Controls.TextArea` with syntax colouring and
nothing else: no error marking before evaluation, no completion, no hover, and no way to hand the
snippet to an editor that had those things. This document answers three questions in that order:

1. **What exists today?** Verified against the tree, with `file:line` citations (§2).
2. **What could be added, and at what cost?** Three layers — highlighting (§3), linting (§4), and
   an LSP client (§5) — each as an option matrix with dependencies, strengths, weaknesses, and an
   effort band (§7).
3. **What was actually built?** P3 syntax diagnostics (§6.1) and P2 cell files (§6.2) with no new
   dependency, then P4 luacheck linting (§6.3) and P5 lua-language-server diagnostics (§6.4), both
   optional and both degrading to P3 when their tool is absent.

Out of bound for every option: changing evaluation semantics, the sandbox, the symbol registry, the
`.smax` schema, or the export formats. Nothing in this document bundles a third-party binary.

---

## 2. Verified Current State

Every row is a claim about the current tree and names the file and line it rests on.

| Concern | State today | Evidence |
| --- | --- | --- |
| Lua cell editor | `Controls.TextArea`, fixed-width font, wrap, undo/redo routing, Shift+Enter to evaluate | [`LuaCellCard.qml`](../../src/qml/LuaCellCard.qml), [`EditorFocus.js`](../../src/qml/EditorFocus.js) |
| Highlighting | KSyntaxHighlighting QML highlighter with `definition: "Lua"`; the same pattern is used for Maxima, Markdown, and Gnuplot | [`LuaCellCard.qml`](../../src/qml/LuaCellCard.qml) lines 243–245, [`MathCellCard.qml`](../../src/qml/MathCellCard.qml) 538–541, [`MarkdownCellCard.qml`](../../src/qml/MarkdownCellCard.qml) 222–225, [`PlotCellCard.qml`](../../src/qml/PlotCellCard.qml) 710–713 |
| Definition availability | A `Lua` definition ships bundled with KSyntaxHighlighting (`syntax-bundled/lua.xml`) on the inspected machine | local inspection of `/usr/share/org.kde.syntax-highlighting/syntax-bundled/` |
| Highlighter QML API | `textEdit`, `definition`, `theme`, `repository`; `Repository.defaultTheme(LightTheme/DarkTheme)` | installed `kquicksyntaxhighlightingplugin.qmltypes` |
| Theme binding | None of the four editors sets `theme` | search for `SyntaxHighlighter` under `src/qml` |
| Formats the library sets | foreground, background, bold, italic, underline, strike-through | KF6 `src/lib/syntaxhighlighter.cpp` (`initTextFormat`) |
| Diagnostics, lint, LSP (as surveyed) | Absent at the time of this survey; only the evaluation error string was shown. P3, P4, and P5 now provide one diagnostic list (§6.1, §6.3, §6.4) | [`LuaCellCard.qml`](../../src/qml/LuaCellCard.qml), [`CellModel.h`](../../src/app/CellModel.h) 134–138, [`NotebookDocument.cpp`](../../src/app/NotebookDocument.cpp) 2680–2721 |
| Editor-assistance precedent | Ghost text, completion popup, calltips, F1 lookup through `MaximaReference` | [`MathCellCard.qml`](../../src/qml/MathCellCard.qml) 385–560, [`MaximaReference.h`](../../src/engine/MaximaReference.h) |
| External-tool precedent | `resolveExecutable(configuredPath, defaultName)` plus a `*Available` flag and `toolStatusChanged` | [`AppSettings.cpp`](../../src/app/AppSettings.cpp) 41–100, [`AppSettings.h`](../../src/app/AppSettings.h) 19–27 |
| Settings-UI precedent | One `TextField` plus an availability icon per tool | [`SettingsDialog.qml`](../../src/qml/SettingsDialog.qml) 44–100 |
| Lua evaluation model | Worker thread, lazy start, `return <src>` first and raw source second, 30 s timeout, interrupt hook | [`LuaSession.h`](../../src/engine/LuaSession.h), [`LuaSession.cpp`](../../src/engine/LuaSession.cpp) 840–960 |
| Lua result plumbing | `handleLuaFinished` writes output, value, and error, then emits `cellEvaluationFinished` | [`NotebookDocument.cpp`](../../src/app/NotebookDocument.cpp) 2680–2721 |
| Error-message parsing | `LuaSession::formatLuaError` rewrites `chunk:line: msg` to `line N: msg` with one regex | [`LuaSession.cpp`](../../src/engine/LuaSession.cpp) 1127–1145, [`tst_luasession.cpp`](../../tests/tst_luasession.cpp) 165, 337 |
| Concurrency facility | `Qt6::Concurrent` is found and linked to `smaxplus_core` | [`CMakeLists.txt`](../../CMakeLists.txt) 36, 140 |
| Cell-text edit funnel | Editor, undo, and MCP all reach `CellModel::setData(InputRole)` → `handleCellInputEdit` | [`NotebookDocument.cpp`](../../src/app/NotebookDocument.cpp) 94–103, [`McpTools.cpp`](../../src/mcp/McpTools.cpp) 1375, 1505 |
| Programmatic edits are undoable | `updateInput` → `setData(InputRole)` → `EditCellInputCommand`, so a C++-initiated text change pushes an undo entry | [`CellModel.cpp`](../../src/app/CellModel.cpp) 180–197, 599–602, [`NotebookDocument.cpp`](../../src/app/NotebookDocument.cpp) 375–385 |
| Single-instance guard | None: `QLockFile` and `QSharedMemory` do not appear in `main.cpp`, so several instances can run at once | [`main.cpp`](../../src/main.cpp) (search, no matches) |
| Lock-file support | `QLockFile` detects stale locks by PID and process name, with `setStaleLockTime` as a time-based fallback; Qt documents a Windows caveat for non-ASCII hostnames | Qt 6.6 `QLockFile` documentation |
| Document teardown | `~NotebookDocument` stops the Lua and Maxima workers; `WorkspaceManager` closes documents; no `aboutToQuit` hook | [`NotebookDocument.cpp`](../../src/app/NotebookDocument.cpp) 79–86, [`WorkspaceManager.cpp`](../../src/app/WorkspaceManager.cpp) 365, 401 |
| Atomic-write precedent | `QSaveFile` for notebooks and exports | [`NotebookSerializer.cpp`](../../src/app/NotebookSerializer.cpp) 655, 721, [`NotebookExporter.cpp`](../../src/app/NotebookExporter.cpp) 38 |
| Temporary-directory precedent | `QTemporaryDir` for plot assets, PDF assets, and the Maxima temp directory | [`NotebookDocument.h`](../../src/app/NotebookDocument.h) 438, [`WorkspaceManager.cpp`](../../src/app/WorkspaceManager.cpp) 767, 1195, [`MaximaSession.h`](../../src/engine/MaximaSession.h) 152 |
| Persistent app-data precedent | `AppLocalDataLocation` plus `QDir().mkpath()` for generated colour schemes | [`AppSettings.cpp`](../../src/app/AppSettings.cpp) 1195–1215 |
| Folder picker | `QtQuick.Dialogs.FolderDialog` exists in Qt 6.6; `FileDialog` is already used in five QML files | Qt 6.6 documentation, [`Main.qml`](../../src/qml/Main.qml) 1310, [`NotebookPage.qml`](../../src/qml/NotebookPage.qml) 19 |
| Error surface | `NotebookDocument::lastError` property; `WorkspaceManager` holds a notification text/type pair whose setter is private | [`NotebookDocument.h`](../../src/app/NotebookDocument.h) 90, 219, [`WorkspaceManager.h`](../../src/app/WorkspaceManager.h) 28–29, 136 |
| Project licence | GPL-3.0 | [`LICENSE.txt`](../../LICENSE.txt) |

---

## 3. Layer 1 — Syntax Highlighting

Highlighting already exists. Four gaps are worth naming, because they are cheap and independent of
everything else in this document.

1. **Theme correctness.** The highlighter exposes `theme`, and
   `Repository.defaultTheme(DefaultTheme)` is the intended source. [`Main.qml`](../../src/qml/Main.qml)
   tracks `Kirigami.Theme.colorSet` and `AppSettings.colorScheme` (lines 58–82), but nothing binds the
   highlighter, so colours follow whatever default the plugin picks and need not match the window in
   both schemes. Fix: bind `theme` to
   `Repository.defaultTheme(colorSet === Dark ? Repository.DarkTheme : Repository.LightTheme)` and
   check both schemes visually.
   `[NEEDS REVIEW: the default theme's appearance in Breeze Light and Dark was not verified visually;
   the proposed binding needs a screenshot check in both schemes before it is trusted.]`
2. **String-based definition lookup.** `definition: "Lua"` degrades silently to uncoloured text if a
   KSyntaxHighlighting build lacks the bundled definition. A guarded
   `Repository.definitionForName("Lua")` with a plain-text fallback would make the failure visible.
3. **No diagnostics channel.** KSyntaxHighlighting assigns formats to token classes only; marking a
   range as erroneous needs new UI (P3) or a geometry overlay.
4. **No code-editor affordances.** No line numbers, current-line highlight, bracket matching, or Lua
   completion. Math cells are the in-repo proof that richer assistance is possible — they host ghost
   text, a completion popup, calltips, and F1 lookup backed by `MaximaReference`.

**Underline caveat.** The KF6 library sets `QTextCharFormat::setFontUnderline` from the theme, but
whether `QQuickTextEdit` paints an underline supplied by an externally installed
`QSyntaxHighlighter` could not be verified.
`[NEEDS REVIEW: two fetches of kquicksyntaxhighlighter.cpp from the KDE mirrors returned 404, so
external-char-format underline painting is unconfirmed.]`
Diagnostic rendering therefore does **not** rely on character formats; it uses
`TextEdit.positionToRectangle()` and `positionAt()`, both documented for Qt 6.6.

---

## 4. Layer 2 — Linting

Every linting option has to answer the same three questions.

- **Snippet semantics.** A Lua cell is often an expression, not a program. Lint `return <source>`
  first and the raw source second, exactly as
  [`LuaSession.cpp`](../../src/engine/LuaSession.cpp) lines 858–866 do, or every expression cell
  reports a false syntax error.
- **Sandbox API and shared globals.** `smax.get/set/origin` and the current `SymbolRegistry` names
  must be declared as globals, or undefined-global warnings flood the cell.
- **There is no file.** Cells are model rows. After P2 this is partly moot: an external linter can
  read the materialised `<cellId>.lua` files instead of inventing a second temporary store.

| Option | Mechanism | Dependencies and platforms | Strengths | Weaknesses | Effort |
| --- | --- | --- | --- | --- | --- |
| **A — in-process syntax check** *(implemented as P3)* | A throwaway `lua_State`, `luaL_loadbufferx` tried twice, `chunk:line: msg` mapped to `{line, message}`; nothing is executed | None. Vendored Lua 5.4.9 is already linked (`cmake/BundleLua.cmake`) | No dependency, offline, the same parser evaluation uses, microseconds, pure-function testing | Syntax only, no columns, no undefined-global or unused-variable warnings | **S** (~1–2 dev-days) |
| **B — luacheck** *(implemented as P4; §6.3 records the deviation)* | `luacheck --no-color --formatter plain --codes --no-default-config --config <generated> -`, parsing `file:line:col: (CODE) message` | 0.78–0.84 MB standalone binary per OS, or LuaRocks (MIT) | Mature, reports columns, configurable globals | Extra install, a process per run, globals boilerplate | **S/M** (~2–3 dev-days) |
| **D — LuaLS `--check`** | Write cells into a workspace, run `--check <dir> --checklevel=Warning --logpath <tmp>`, read `check.json` | LuaLS install (MIT) | Same engine as the LSP, semantic and type checks without writing a client | Startup cost, semi-stable report format, duplicates most of option E's setup | **M** (~3–4 dev-days) |

`[RESOLVED for the language server: diagnostics.globals is correct in a workspace .luarc.json and was
verified against 3.19.2 (§6.4); the same key is ineffective in initializationOptions.]`

### 4.1 Verified tool footprint

Release metadata read from the GitHub release API and Arch Linux package metadata on 2026-12-14.

| Tool | Latest release | Licence | Download (archive) | Installed size | Notes |
| --- | --- | --- | --- | --- | --- |
| lua-language-server | 3.19.4 | **MIT** | linux-x64 3.55 MB, linux-arm64 2.51 MB, darwin-arm64 3.16 MB, darwin-x64 2.23 MB, win32-x64 4.30 MB, win32-ia32 4.07 MB | **19.5 MB** (Arch `extra/x86_64`) | Ships a `bin/` + `meta/` tree, not a bare binary |
| luacheck | v1.2.0 | **MIT** | standalone `luacheck` 0.80 MB, `luacheck.exe` 0.78 MB, `luacheck32.exe` 0.84 MB, `src.rock` 0.26 MB | **404.8 KB** (Arch `extra/any`) | The LuaRocks route needs a system Lua and a rocks tree; the standalone builds bundle Lua |

**Distribution packaging** (checked 2026-12-14, and what `ToolInstaller` maps to):

| System | luacheck | lua-language-server |
| --- | --- | --- |
| Arch Linux | `extra/luacheck` | `extra/lua-language-server` |
| Debian / Ubuntu | `lua-check` (1.2.0-1) | not packaged in trixie (a package search returns no results) |
| Fedora / openSUSE | not in the official repositories (LuaRocks only) | COPR only, which is unofficial |
| Windows | no verified winget identifier | `LuaLS.lua-language-server` |

`ToolInstaller` therefore asks pacman for both tools, apt for `lua-check` only, winget for the language
server only, and dnf/zypper for neither; a tool the active manager has no package for is offered as a
pinned download instead of being skipped silently.

Installed sizes are Arch package metadata. Bundling both tools would cost roughly 20 MB installed
(19.5 + 0.4) before any definition cache or log; LuaLS alone is about 19.5 MB.
`[NEEDS REVIEW: Windows and macOS extraction sizes were not measured and can differ by a few MB;
LuaLS resident memory was not measured either, so no memory figure is claimed for any option.]`

**Licence compatibility.** The project is GPL-3.0. Both tools are MIT-licensed, which is compatible
with GPLv3. That is a statement about licences, not a packaging decision: **this work bundles
nothing**. Any future bundling must add notices to `THIRD_PARTY_LICENSES.md` and be confirmed against
project policy.

---

## 5. Layer 3 — Language Server Protocol

LuaLS is a stdio LSP server by default; `--socket=<port>` is the TCP alternative, and `--check`,
`--checklevel`, and `--logpath` drive batch diagnosis into `check.json`
(luals.github.io/wiki/usage, /wiki/diagnosis-report). No Qt 6.6 module provides an LSP client and the
build has no KTextEditor dependency ([`CMakeLists.txt`](../../CMakeLists.txt) 39–55), so a client
would be hand-written.

| Option | Feature set | Effort | Main risks |
| --- | --- | --- | --- |
| **E — diagnostics only** *(implemented as P5; §6.4)* | `initialize` → `didOpen`/`didChange`/`didClose` → `publishDiagnostics` | **L** (~5–8 dev-days) | A new transport and lifecycle subsystem; URI ↔ cell mapping; false positives; latency and memory; graceful degradation |
| **F — full integration** | E plus `completion`, `signatureHelp`, `hover`, `definition`, `formatting`, `semanticTokens` | **XL** (~15–25 dev-days) | Everything in E, plus popup UI, ranking, snippet insertion, and formatting versus undo |

Both estimates are planning ranges, not measurements.

### 5.1 Architecture sketch (E and F)

1. `src/engine/LuaLanguageClient.{h,cpp}` in `smaxplus_core`: one `QProcess` per notebook and a
   generation counter. `LuaSession` is the model for cancellation discipline, `MaximaReference` for
   process timeouts and partial output, `McpProtocol` for JSON-RPC plumbing — but LSP needs
   `Content-Length` framing, so the framer must be written for LSP and not borrowed from MCP's
   newline framing.
2. Resolution through `AppSettings`: a configured path, a resolved path, and an availability flag via
   `resolveExecutable(path, "lua-language-server")`, with a `SettingsDialog` row like Maxima's.
   LuaLS is a directory install, so PATH and packaged installs are the realistic targets.
3. Workspace: reuse the **P2** per-notebook directory — one store, not two — and add a generated
   `.luarc.json` (`Lua.runtime.version = "Lua 5.4"`, `Lua.diagnostics.globals = [<registry names>,
   "smax"]`), refreshed when the registry changes.
4. Flow: `initialize` → `initialized` → `didOpen` per cell → debounced full-text `didChange` →
   `publishDiagnostics` → `$/cancelRequest` for superseded requests → `shutdown`/`exit` on close.
   The only debounce in the tree today is 80 ms
   ([`NotebookDocument.cpp`](../../src/app/NotebookDocument.cpp) 53–54); P3 uses 300 ms.
5. State: `QHash<QString, QVector<LuaDiagnostic>>` on the document, mirrored to the
   `CellModel::LuaDiagnosticsRole` that P3 introduces, and passed to `LuaCellCard` the way
   `luaOutput`, `luaHasValue`, and `errorMessage` already are. Never serialised into `.smax`.
6. Positions: LSP `character` offsets count UTF-16 units, which matches `QString`; a static offset
   helper keeps the mapping unit-testable.
7. Rendering: thin underlines positioned with `TextEdit.positionToRectangle()`, plus a compact list
   and a header count, with severity colours from `Kirigami.Theme`. This avoids the unverified
   character-format path noted in §3.
8. Degradation: a missing binary, a failed handshake, or a timeout falls back to option A silently
   with one log line; the Settings row shows the state; typing and evaluation never block.
9. Windows: the path comes from settings; tests `QSKIP` when the executable is absent.

---

## 6. Work Packages Implemented From This Survey

### 6.1 P3 — in-process Lua syntax diagnostics (survey option A)

**Requirement.** Show syntax errors in a Lua cell immediately, without evaluating it and without
installing anything.

**Design.**

- [`src/engine/LuaSyntaxChecker.h`](../../src/engine/LuaSyntaxChecker.h) declares
  `struct LuaDiagnostic { int line; QString message; }` — syntax errors only, and `line` stays an
  integer because Lua 5.4 parser messages carry no column — plus a pure, thread-safe
  `static QVector<LuaDiagnostic> check(const QString &source)`.
- `check()` creates a private `lua_State` with `luaL_newstate()` and opens **no** libraries, tries
  `luaL_loadbufferx(L, "return " + source, "=cell", nullptr)`, falls back to the raw source, and
  reports the **raw** attempt's error when both fail. That is the same pair and the same precedence as
  [`LuaSession::evaluate`](../../src/engine/LuaSession.cpp) lines 858–866, so `2 + 2` yields no
  diagnostic and reported lines match what evaluation would say.
- Error parsing is shared with the runtime: `parseLuaLocation(rawError, &line, &message)` owns the
  regex that `LuaSession::formatLuaError` used to inline, and `formatLuaError` delegates to it with
  unchanged public output. There is no second copy of the pattern.
- RAII closes the state. Nothing is executed, there is no instruction hook and no timeout, and the
  checker never touches globals, the sandbox, or the symbol registry, so it cannot interfere with the
  `LuaSession` worker.
- Input is normalised CRLF→LF before checking so line numbers match the editor, and input above
  512 KB is skipped with one log line rather than a bogus diagnostic.
- Threading: `QtConcurrent::run` with a per-document generation counter and a 300 ms debounce.
  Results are applied on the GUI thread and dropped when stale or when the cell or document is gone.
- Storage: `QVector<LuaDiagnostic> luaDiagnostics` on `NotebookCell` behind a new
  `CellModel::LuaDiagnosticsRole`, returned to QML as a `QVariantList` of maps. Ephemeral, never
  serialised, cleared when input changes, re-emitted through the ordinary change notification.
- Triggers: `handleCellInputEdit` (which covers typing, undo/redo, and MCP `update_cell`), Lua cell
  creation, notebook load, and a successful reload from a cell file.
- Rendering: a **Problems** block under the editor listing at most three `Line N: message` rows
  (P4 and P5 later added the column: `Line N, column M: message`), an error
  icon in the card header, and an error-coloured accent rail — never a character format, because of
  the §3 caveat.

**Effort.** **S**, about 1–2 developer days including tests. Risk is low: no columns are reported, and
the 512 KB cap plus a pool thread bound the parser-depth risk.

### 6.2 P2 — Lua cell files and the external-editor handoff

**Requirements.** Lua cells can be opened as files in a temporary location; a button opens the cell in
an external editor; the **location** persists across sessions and the **files** do not.

**Directories.**

- Root: `AppSettings::resolvedLuaCellFilesDirectory()`, defaulting to
  `QStandardPaths::AppLocalDataLocation + "/lua-cells"`, overridable in Settings and persisted in the
  `CellFiles` group ([`SETTINGS.md`](SETTINGS.md)). Created lazily with mode 0700 and never deleted.
- [`src/app/LuaCellFileStore.h`](../../src/app/LuaCellFileStore.h) owns the whole surface below.
  Per-notebook subdirectory
  `<sanitized stem>-<key8>`: the stem is the notebook base name reduced to
  `[A-Za-z0-9._-]` and truncated to 40 characters, and `key8` is the first eight hex digits of the
  SHA-256 of the absolute notebook path — or of the document UUID when the notebook is unsaved. A saved
  notebook therefore keeps the same subdirectory across sessions.
- Files are `<cellId>.lua`. A UUID is safe on Windows, avoids reserved device names, and is stable
  while the cell exists; titles are user content and change too often to appear in a file name.
- Ownership: each subdirectory is created by SMaxPlus with a dedicated ownership marker
  (`.smaxplus-owned`) and a sibling `QLockFile` (`.<directory>.owner.lock` in the root, never inside
  the directory) acquired before the first write and held while the document is open. Keeping the
  lock beside the directory means an open lock handle cannot block `rename()` or
  `removeRecursively()` on Windows. Existing foreign directories are never claimed, hidden/system
  entries and symlinks are ignored, and the sweep refuses empty paths, the home directory, all
  filesystem/drive roots, and symlinks to any of them. Cell ids from untrusted `.smax` files must
  match `[A-Za-z0-9_-]+` (and not a Windows device name) before becoming `<cellId>.lua`, and
  resolved paths are checked to stay inside the managed directory.

**Content and write policy.** UTF-8 with LF endings, exactly the cell text plus one trailing newline if
absent — no metadata header, so line numbers match the editor and any lint tool. Writes are atomic via
`QSaveFile`, files are 0600 on Unix, and directories 0700.

**Lifecycle.**

1. First "Open in external editor" for a cell: acquire the directory lock → prune files whose cell
   id is not a live Lua cell of that document (marker and lock files exempt) → write the cell →
   record its fingerprint → mark it tracked → open the file.
2. While tracked, each `handleCellInputEdit` schedules a 400 ms single-shot write, which also covers
   undo/redo and MCP `update_cell` because they funnel through the same handler. A non-owning
   document never assigns the directory, so closing it cannot delete another window's files.
3. Removing a cell deletes its file; renaming or moving a notebook changes the key and leaves the old
   subdirectory for the sweep. Removing a page and loading replacement pages forget the removed
   cells' files and tracking state as well.
4. Closing a document releases the lock and removes its subdirectory while keeping the root.
5. At startup `sweepStale` refuses empty paths, the home directory, all filesystem/drive roots,
   and symlinks, using canonical paths for the guard, then walks only non-hidden, non-system,
   non-symlink children carrying `.smaxplus-owned`. It also reclaims hidden
   `.<name>.delete-<uuid>` tombstones left by interrupted deletions. For each owned child it tries
   the sibling lock with a zero timeout while holding it through deletion: an unreachable lock means
   another live instance owns the directory and it is left untouched. This check is required, not
   optional, because there is no single-instance guard in [`main.cpp`](../../src/main.cpp).
6. "Clear files now" in Settings runs the same static sweep, removing every stale owned directory
   and never touching a foreign or live one.

**External open.** A configured command wins, the system handler is the fallback. When
`CellFiles/LuaCellExternalEditorCommand` is set, the template is first split with
`QProcess::splitCommand`; then `%f` is replaced inside each resulting argument (or the file path is
appended as one argument when no placeholder is present), so paths with spaces stay intact and a
crafted cell id cannot inject extra editor flags. The process is started with
`QProcess::startDetached` — no shell, so a notebook can never inject a command and only user
configuration is executed. Otherwise `QDesktopServices::openUrl(QUrl::fromLocalFile(path))` runs
behind an injectable opener, so tests never launch anything. If both fail, `lastError` is set, the
call returns `false`, and the card re-enables its button.

**Write-through must not clobber external edits.** Each write records a hash of the exact bytes it
wrote. Before a debounced write, a fingerprint mismatch means the write is skipped and the in-app text
stays authoritative until the user reloads; the reload action stays available because the file exists.
An explicit "Open in external editor" always rewrites the file, because handing over that cell's current
text is the point of the action — only the automatic write-through refuses.

**Sync back is manual and conflict-aware.** Reload normalises CRLF line endings, reads the file, and
is a no-op when the text matches while still refreshing its fingerprint and tracking state. If the
cell text changed since the last write, the call refuses unless `force` is true and reports a conflict
distinct from missing/unreadable files, so QML asks for confirmation only for a real conflict. An
accepted reload acquires the directory lock, suppresses the debounced write-through for its own edit,
and goes through `CellModel::updateInput`, so Undo restores the previous text and the document becomes
dirty normally. The file is not rewritten during reload, so its bytes, inode, and mtime stay intact
and a concurrent external save is not clobbered; a successful reload clears any previous `lastError`.
There is no file watcher and no automatic import in v1: an external edit that is never reloaded is
lost by design, and the user guide says so.

**Ownership and concurrency.** One `LuaCellFileStore` per `NotebookDocument`, all I/O on the GUI
thread, the debounce timer owned by the document and cancelled on destruction, and a generation counter
that drops writes queued after a close or a cell deletion. `LuaWorker` never touches files.

**Reactivity.** QML bindings do not re-evaluate on a plain `Q_INVOKABLE` call, so file-existence-
dependent UI reads the notifying `luaCellFilesRevision` property instead of calling
`luaCellFileExists()` inside a binding.

**Windows specifics.** UUID file names sidestep reserved names and illegal characters, the stem
sanitiser strips the colon from drive-qualified paths, the 40-character stem caps path length, and
`QSaveFile` reports a sharing violation when an editor holds the file, which surfaces as an ordinary
error. Permission assertions `QSKIP` off Unix.

**Effort.** **M**, about 3–5 developer days including tests and documentation. The risks are disclosure
of cell text to disk, stale files, and Windows locks.

---

### 6.3 P4 — luacheck linting (survey option B)

**Requirement.** Report what a parser cannot: unused variables and arguments, unreachable code,
shadowed locals, comparisons that can never be true — without writing the cell to disk and without a
second syntax opinion.

**Design as built** ([`src/engine/LuaLinter.h`](../../src/engine/LuaLinter.h)):

- The cell travels over stdin, so no cell file is involved and the P2 directory stays untouched.
- The globals travel in a generated config file passed with `--config`, not on the command line:
  `--globals` consumes every following non-option argument, which would swallow the stdin marker.
  The config is `std = "lua54"`, `globals = {"smax"}`, and an `ignore` list; `std` stays a named
  standard rather than a custom table so the whole Lua 5.4 library stays known.
- The argv is `--no-color --formatter plain --codes --no-default-config --config <file> -`, with the
  marker last (`--no-config` replaces `--config <file>` when no generated config is used).
  `--no-default-config` keeps a user's `~/.luacheckrc` / `%LOCALAPPDATA%\Luacheck\.luacheckrc` out of
  the run; `--codes` is required because the plain formatter drops the code without it, so the card
  would show "unused variable 'x'" instead of "(W211) unused variable 'x'". Global names in the
  generated config escape quotes, backslashes, and control characters.
- The embedded syntax checker passes `"t"` as `luaL_loadbufferx()`'s mode, so precompiled Lua bytecode
  is rejected instead of accepted as a cell.
- The whole 1xx global family is ignored: 111 (setting), 112 (mutating), and 113 (accessing) a
  non-standard global. Assigning a global is exactly how a cell publishes a shared symbol, and the
  notebook's globals persist across evaluations and cells, so a read of a name another cell assigned
  is legitimate but invisible to a single-chunk analysis. The 6xx formatting family — 611
  (only-whitespace line), 612–614 (trailing whitespace), 621 (mixed indentation), and 631 (line too
  long) — is ignored by default behind **Settings → Lua Tooling → Formatting warnings**
  (`LuaHideFormattingWarnings`, default `true`), since whitespace and line length do not matter in a
  notebook cell. Nothing else is muted — locals, branches, and read-only globals are still checked.
  Verified with luacheck 1.2.0: `x = 1` followed by `print(x)` is clean, while `local unused = 2`
  still reports W211, `math = 1` still reports W121, and `local value = 2   ` reports W211 but no
  W612 by default (both when the toggle is off).
- Only exit codes 0 and 1 are answers. 2 (syntax), 3 (a file could not be checked) and 4 (bad command
  line or config) report nothing at all, because a tool failure must never appear as a problem in the
  cell, and "no warnings" would hide a missing lint.
- Expression cells are linted as `return <source>`, the chunk the engine actually compiles, so `2 + 2`
  is not reported as a syntax error. `LuaSyntaxChecker::analyze()` reports which shape parsed, and
  luacheck columns on line 1 are shifted back by the 7-character prefix (clamped to column 1).
- `NotebookDocument` lints in the existing `QtConcurrent` pass, after the syntax check and only for a
  cell that passed it, and appends the findings to the same diagnostic list.

**Deviation from the survey.** The sketch in §4 used `--std lua54 --globals smax <file>.lua`. A
generated config file keeps the invocation deterministic (a user's own `.luacheckrc` is never read) and
avoids the positional-argument trap, while stdin keeps the privacy promise.

**Verification.** `tst_luacelllint` drives a fake luacheck shell script to prove the argv, the generated
config, the stdin payload and the exit-code policy, and runs the real tool when it is installed;
`tst_notebookdocument::testLuaLintFindingsReachTheModel` proves a finding reaches the model and that a
cell with a syntax error is never handed to the linter.

### 6.4 P5 — lua-language-server, diagnostics only (survey option E)

**Requirement.** Add the semantic checks luacheck cannot make, opt-in, and never at the cost of typing
or evaluation.

**Design as built** ([`src/engine/LuaLanguageClient.h`](../../src/engine/LuaLanguageClient.h)):

- One `QProcess` per check round, not per cell, started only when the toggle is on and the binary is
  resolved.
- `initialize` with the synthetic workspace as `rootUri` and one matching workspace folder, and no
  `initializationOptions` (see the verified behaviour below).
- Each cell is `textDocument/didOpen` with a synthetic `file://` URI under a folder of the server's
  own (`<AppLocalDataLocation>/lua-lsp`, not the P2 cell-file folder: on Linux both locations resolve to
  the same path, and a cell file on disk would shadow the text sent for it) and its text inside the
  notification; `didClose` follows the answer. No cell file is created. Expression cells get the same
  `return ` wrapper as the engine, and each open uses a monotonically increasing document version.
  Stale `publishDiagnostics` notifications from `didClose` or timed-out requests are drained and
  version-filtered so a reused client does not mistake a clear notification for the next answer.
- `Content-Length` framing written for LSP rather than borrowed from MCP's newline framing, with a
  pending message queue, bounded header/frame buffers, a write loop for large cells, and a null
  result for every server-initiated request. Workspace `.luarc.json` writes are atomic via `QSaveFile`.
- LSP counts lines and characters from zero; both are shifted to the editor's 1-based positions (with
  line-1 expression columns shifted by 7) and the diagnostic `code` is prefixed the way luacheck
  reports it. URI comparison normalises percent-encoding and drive-letter case; stderr is discarded so
  the server cannot block on a full pipe.
- Degradation: a missing binary, a failed start, an unanswered handshake (8 s), or a missing
  publication (5 s per cell) all report "no result", and the syntax check plus luacheck still apply.
  Nothing is shown in the UI about it.

**Verified against lua-language-server 3.19.2** (probed over stdio with a hand-written client, then
locked in by the live suite slot):

- With `rootUri: null` the server answers the handshake and then publishes **nothing at all**, so a
  synthetic document outside any workspace can never be diagnosed. The cells therefore get a workspace
  of their own under the application data directory, and that directory is the `rootUri`.
- `initializationOptions` (`runtime.version`, `diagnostics.globals`) is **ignored**: `smax` was still
  reported as an undefined global.
- A `workspace/didChangeConfiguration` push with `Lua.diagnostics.globals = ["smax"]` is also ignored
  when the client did not advertise `workspace.configuration`.
- A `.luarc.json` in the workspace root **is** read: `{"runtime": {"version": "Lua 5.4"},
  "diagnostics": {"globals": ["smax"]}}` stops the false positive while genuine problems (an unknown
  function) are still reported. `diagnostics.disable` is also read: by default the generated file
  disables style and formatting codes (`lowercase-global`, `trailing-space`, `codestyle-check`,
  `name-style-check`, `spell-check`, `newline-call`, `newfield-call`, and `global-element`), and the
  **Formatting warnings** toggle writes the base config without that list when turned off.
  Semantic checks such as `undefined-global` and the type-check family stay enabled either way.

`LuaLanguageClient::prepareWorkspace()` writes that file and returns the directory, and
`NotebookDocument` passes both to `open()`. The fake-server slots (this test binary re-executed under
`SMAX_FAKE_LSP_MODE`) cover framing, the handshake, the diagnostics mapping, and both timeout paths;
the live slot runs the installed server, checks that an unknown function is reported, that `smax`
and the default-hidden formatting findings are not, and skips when no binary is installed.

**Rejected for now.** Option F (completion, hover, formatting) stays out of scope: it needs popup UI,
ranking, and snippet insertion, and Math completion already has its own design.

### 6.5 P6 — installing the tools

**Requirement.** A missing tool must be installable from the app, with real feedback, and without
requiring a package the distribution does not carry.

Two routes, tried in that order for each missing tool:

1. **Package manager.** `ToolInstaller` asks the active manager (apt, dnf, pacman and zypper through
   `pkexec`, or winget on Windows) for the tool's package name. The manager's output is captured (the
   tail is kept) so a failure can quote it instead of guessing at a cause.
2. **Pinned download.** `ToolPackageInstaller` fetches the tool's own release into
   `<AppLocalDataLocation>/tools/<tool>/bin`, and only after the user allows that specific download.
   Every asset is pinned by version, byte count, and SHA-256, per operating system and architecture.

| Tool | Pin | Assets | Notes |
| --- | --- | --- | --- |
| luacheck | 1.2.0 | `luacheck` (Linux x86-64), `luacheck.exe` (Windows x86-64) | One static executable per platform; no macOS asset and no published digest, so both hashes were computed here |
| lua-language-server | 3.19.4 | Linux x64/arm64, macOS x64/arm64, Windows x64/ia32 | `.tar.gz` / `.zip` with the runtime next to the executable; every digest comes from the release API |
| Maxima, Gnuplot | — | — | Installers rather than portable files: manual install only |

Rules the implementation keeps:

- **Nothing leaves the machine uninvited.** `installMissing()` installs what the package manager has and
  then stops with `awaitingConfirmation`. Only `confirmDownloads()` fetches; `cancel()` leaves the
  tool to a manual install and cancels a running download. Downloads and extraction run off the GUI
  thread, have a transfer timeout, and check for cancellation and partial data. The offer names the
  version, the size, and the host before either happens.
- **A missing or mismatched checksum is a hard failure.** Nothing is written, extracted, or executed
  for an unverified payload. Downloads are verified and unpacked into a staging sibling directory and
  swapped into place only after success, so a failed reinstall keeps the working installation.
- **Archives are inspected before unpacking.** The verbose listing must contain only regular files
  and directories (no symlinks, hardlinks, or special files), with bounded entry count and total
  uncompressed size; names must stay inside the destination and reject absolute paths, `..`,
  backslash/escape forms, and Windows trailing dots/spaces or drive/stream colons. `QTemporaryFile`
  is closed before `tar` starts, and on Windows the system `%SystemRoot%\System32\tar.exe` is
  preferred because it reads both `.tar.gz` and `.zip`; a missing `tar` becomes an error message.
- **Resolution order** is a valid configured path, then the managed folder, then `PATH`. A configured
  path that no longer resolves falls back to a managed download (so a fresh install is not shadowed)
  but not to a different `PATH` binary.
- **Package-manager failures do not hide downloads.** Tools that did install are marked installed
  first, and a failed package-manager run still offers a pending download for a tool without a
  package. Failed-to-start installers clear the queue and mark rows failed instead of leaving them
  running.
- **Feedback is per tool.** `progress` rows carry a name, a state, a detail (source, size, placement,
  failure), and a download percentage; `activity` is the one-line summary for the banner. Labels
  showing tool output use plain text.

The suites cover this offline: `tst_toolpackageinstaller` injects the fetch and builds its archive
fixtures with the platform tar, and the `tst_toolinstaller` download slots inject the fetch and empty
`PATH` so a case can require a tool to be missing. Neither suite touches the network.

---

## 7. Effort and Risk Comparison

| Path | Dependencies | User-visible gain | Effort | Risk | Notes |
| --- | --- | --- | --- | --- | --- |
| Theme-correct highlighting | none | colours that fit Breeze Light and Dark | **XS** (~0.5 day) | low, needs a visual check | affects all four cards |
| **A** (implemented as P3) | none | instant syntax errors | **S** | low | best value with no dependency |
| A + **B** (luacheck) — implemented, P4 | 0.8 MB MIT binary | unused variables, undefined globals, columns | **S/M** | extra install | standalone Windows executable exists |
| **D** (LuaLS batch) | 3.5–4.3 MB MIT install | semantic and type diagnostics | **M** | report-format drift | discards most of the client work |
| **E** (LSP diagnostics) — implemented, P5 | LuaLS | the richest diagnostics | **L** | new subsystem | complements B rather than replacing it: both feed one list |
| **F** (full LSP) | LuaLS | completion, hover, formatting | **XL** | high | follows E |
| **P2** | none | cell files and external editor | **M** (~3–5 days) | medium: disclosure, stale files, Windows locks | independent of every lint option, and it is the workspace D and E would reuse |
| **P3** | none | inline syntax errors before evaluation | **S** (~1–2 days) | low: no columns, parser depth | survey option A, and the permanent fallback under any future LSP |

**Recommendation carried into this work.** Do the theme fix and option A; treat E as the strategic
target with A as its permanent fallback; take F only on request and D only if no client will ever be
written. P2 stands alone.

---

## 8. Decision Checklist

Use this when deciding whether to go beyond what exists now.

1. **Is a syntax error on the right line before evaluation enough?** If yes, P3 already covers it, and
   nothing further is needed.
2. **Are undefined globals, unused variables, or type errors the actual complaint?** Only then is B, C,
   D, or E worth its dependency.
3. **Will an external tool be allowed on the user's machine?** B–D and E each need one; the project's
   tool pattern (`resolveExecutable` plus a `*Available` flag plus `QSKIP` in tests) is the
   established way to degrade when it is absent.
4. **Is the shell involved?** It must not be. A configured editor command is split and started without a
   shell, so no document can inject one.
5. **Does the change touch `.smax`?** Nothing in this document may. Diagnostics are ephemeral and cell
   files are a mirror of model state, never a second source of truth.
6. **Is the licence path clear?** Both tools are MIT-licensed (compatible with GPL-3.0), but bundling
   still needs `THIRD_PARTY_LICENSES.md` entries and policy confirmation.

---

## 9. Unresolved Points

- **The language server is now observed live.** luacheck 1.2.0 and lua-language-server 3.19.2 are
  installed on the development machine, both live slots run, and the wire settings are settled (§6.4).
  CI has neither binary, so those slots skip there.
- **A downloaded tool is only as trustworthy as the pin.** luacheck publishes no digests, so its two
  hashes were computed from the release assets; a missing or mismatched SHA-256 refuses the install
  instead of executing an unverified binary (§6.5).
- **P3 reports lines, not columns.** Only a real analyzer supplies a column, so the card prints
  `Line N, column M` for luacheck and language-server findings and `Line N` for parser findings.
- **One language-server process per check round.** Startup costs roughly a second, so a round opens one
  server, diagnoses every pending cell, and shuts it down; a revision that arrives mid-round waits for
  the next round instead of queueing behind a long-lived server.
- **P3 parser depth.** A pathologically nested cell could stress the C parser stack; the 512 KB input cap
  is the mitigation, and a pool thread keeps any such stall off the GUI thread.
- **P2 discloses cell text to disk.** Cell content is written under `AppLocalDataLocation`, the user
  guide says so, and users who never press the button are unaffected. A "disable file mirroring" switch
  is not implemented.
- **P2 loses unreloaded external edits.** Accepted and documented; a watcher is a possible later
  increment. Write-through also refuses to overwrite a file changed on disk, so external work is not
  silently destroyed in either direction.
- **P2 multi-instance.** With no single-instance guard, the `QLockFile` ownership marker plus the
  lock-aware sweep is what stops two instances deleting each other's files. Qt documents a Windows
  caveat for non-ASCII hostnames, which the time-based stale fallback covers.
- **P2 unsaved notebooks are per-session.** An unsaved notebook has no persistent identity, so its
  directory cannot be stable across sessions. Persisting a notebook UUID would change the `.smax`
  schema, so this is documented rather than worked around.
- **P2 notebook rename or move.** A new subdirectory is created and the old one is swept; no migration is
  attempted.
- **P2 Windows file locks.** A write can fail while an external editor holds the file. That is reported
  as an error and retried on the next edit.
- **Diagnostics identity.** `<cellId>.lua` is the P2 convention, `findCellById` returns the first match
  across pages ([`NotebookDocument.cpp`](../../src/app/NotebookDocument.cpp) 497–516), and nothing
  enforces global id uniqueness — so an LSP URI scheme must either namespace by page or accept that
  assumption.
- **Server granularity and `.luarc.json` churn** — one LuaLS process per notebook or one per app, and
  how often to regenerate the globals list — remain open for E and F.

---

## 10. Sources

Repository sources are cited inline by `file:line` and are authoritative. External facts in §4.1 and
§5 come from the following, all read on 2026-12-14:

- LuaLS release metadata and `LICENSE`: the GitHub release API for `lua-language-server` 3.19.4.
- luacheck release metadata and `LICENSE`: the GitHub release API for `luacheck` v1.2.0.
- luacheck command line and configuration options: luacheck.readthedocs.io (CLI reference, exit codes,
  the `globals`/`std` config keys).
- Debian package names and availability: packages.debian.org package pages and search results for
  `lua-check` and `lua-language-server`.
- winget identifier for LuaLS: `LuaLS.lua-language-server`, verified against the winget manifest.
- Installed sizes: Arch Linux package metadata for `extra/x86_64` (lua-language-server) and
  `extra/any` (luacheck).
- LuaLS CLI and batch diagnosis: luals.github.io/wiki/usage and /wiki/diagnosis-report.
- `QLockFile`, `QProcess`, `QtQuick.Dialogs`, and `TextEdit.positionToRectangle()`: Qt 6.6
  reference documentation.
- Highlighter API and formats: the installed `kquicksyntaxhighlightingplugin.qmltypes` and KF6
  `src/lib/syntaxhighlighter.cpp`.

`[NEEDS REVIEW: two KDE mirror fetches of kquicksyntaxhighlighter.cpp returned 404, leaving underline
painting unverified.]`
