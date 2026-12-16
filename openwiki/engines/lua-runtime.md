---
type: architecture
title: Lua Runtime, Tooling, and Shared Symbols
description: The embedded Lua 5.4 engine, sandbox and smax symbol bridge, interruptible worker execution, editor assistance layers, external .lua cell files, and optional helper tool installation.
tags: [engine, lua, symbols, diagnostics, tooling]
verified:
  - by: openwiki/0.9.0
    at: 2026-12-16T10:12:01.383Z
sources:
  - id: openwiki-source-34cfdf4a77858f308a5714e6
    resource: repo://src/app/LuaCellFileStore.h
  - id: openwiki-source-421e7c030f5b9b5ab2a8ad30
    resource: repo://src/app/NotebookDocument.cpp
  - id: openwiki-source-faeec8b9a6e87871bbd998f5
    resource: repo://src/app/ToolInstaller.h
  - id: openwiki-source-1556a7b8205a8a55c574b164
    resource: repo://src/app/ToolPackageInstaller.h
  - id: openwiki-source-c122335937414a3aa0d9afa4
    resource: repo://src/engine/LuaLanguageClient.h
  - id: openwiki-source-3d4d5990de0479c1b74b1d99
    resource: repo://src/engine/LuaLinter.h
  - id: openwiki-source-f3471cd0fecac8101f01ada9
    resource: repo://src/engine/LuaSession.cpp
  - id: openwiki-source-17f6a53d9bf90eed2c381779
    resource: repo://src/engine/LuaSession.h
  - id: openwiki-source-a04bc32b5b5162115928bacb
    resource: repo://src/engine/LuaSyntaxChecker.h
  - id: openwiki-source-5258f739328b492f1714e462
    resource: repo://tests/tst_luacellfiles.cpp
  - id: openwiki-source-ffb30ec56bac7362fc49e8c5
    resource: repo://tests/tst_luacelllint.cpp
  - id: openwiki-source-ab4138b6690040f9e5212fab
    resource: repo://tests/tst_lualanguageclient.cpp
  - id: openwiki-source-6be5f44a2f4e9f077ebc48ec
    resource: repo://tests/tst_luasession.cpp
  - id: openwiki-source-04a8fcf29c73da9793fba6de
    resource: repo://tests/tst_luasyntaxchecker.cpp
generated: { by: "pi", at: "2026-12-16T10:12:01.383Z" }
---

# Lua Runtime, Tooling, and Shared Symbols

## LuaSession worker model and execution

Each `NotebookDocument` owns a `LuaSession`, a per-notebook embedded Lua 5.4 runtime. The `lua_State` and worker `QThread` are created lazily on the first non-empty `evaluate()` call, so an idle notebook pays nothing. `evaluate(cellId, source, registrySnapshot, requestId, countExecution)` enqueues a `PendingEval`; a single `LuaWorker` runs one chunk at a time on its thread while the GUI thread remains responsive. Empty source completes immediately without starting the worker.

A cell is first compiled as `return <source>` (expression-cell shape) and, if that fails to compile, as a plain statement chunk. Compilation errors are formatted as `line N: message` via the shared `LuaSyntaxChecker::parseLocation`, matching inline syntax diagnostics. The evaluation compiles inside a persistent proxied cell environment and sets a count hook (`LUA_MASKCOUNT`, every 4096 instructions). The hook enforces both cooperative interruption (`__SMAX_INTERRUPTED__` → `interrupted = true`, "Interrupted.") and a 30-second timeout (`__SMAX_TIMEOUT__` → "Lua evaluation timed out after 30 seconds.").

`LuaEvalResult` carries success, output, return value metadata (`hasReturnValue`, `returnValue`, `returnIsString`), execution count, error message, interrupted flag, staged symbols, and request ID. Output combines captured `print`/`io.write` stdout, stderr, a `[output truncated]` marker beyond 4 MiB, and tab-joined formatted return values. `formatValue` renders tables/scalars safely with cycle tracking. A single finite numeric/string/boolean return is exposed as the cell's scalar return value so `${f(args)}` placeholder calls can substitute it into Math/Plot input.

Queue and lifecycle behavior: `cancelQueued(cellId)` removes not-yet-started evaluations, `interrupt()` sets the atomic interrupt flag and drains queued work by emitting interrupted results for each, `stop()`/restart tears down the worker thread (waiting 5 s before terminating), and `restart()` resets the execution counter. A monotonically increasing worker generation prevents stale results arriving after a stop/restart from being delivered. Re-entrant enqueue from a finished signal is supported.

## Sandbox and `smax` symbol bridge

The worker opens standard Lua libraries (`table`, `io`, `os`, `string`, `utf8`, `math`) but overrides dangerous/interactive behavior: `os.exit()` is disabled, and `io.read`, `io.stdin:read/lines`, and no-argument `io.lines()` raise explicit "not supported in non-interactive SMaxPlus Lua cells" errors. `print` and `io.write` are routed into the captured output buffer with chaining/flush behavior. `pairs` over the cell environment is implemented by `__pairs` over a backing globals table.

The cell environment is a persistent proxy:

- Reads of an undefined global resolve through `smax.get(name)`, returning values from the registry snapshot passed into the evaluation. Numbers/booleans/strings are converted to native Lua types; function entries are compiled back from their captured source.
- Writes to valid non-builtin global identifiers are recorded and staged as symbol writes (bare-global staging), without mutating the registry until evaluation completes successfully.
- `smax.set(name, value)` accepts finite numbers (integers preserved, floats formatted with 15 significant digits), booleans, strings, or Lua functions. Invalid identifiers and unsupported types raise Lua errors. Function values are serialized to source text and marked `isFunction`; closures capturing locals are rejected so reconstructed source cannot silently change meaning.
- `smax.origin(name)` reports `"lua"` for values staged explicitly in the current cell, otherwise the origin of the snapshot entry (Maxima/Lua), or nil if absent.

On success, `collectStagedSymbols` returns sorted `SymbolStagedWrite` items; `NotebookDocument` commits them to the document's `SymbolRegistry` for that cell. Because `SymbolRegistry` is revision-based and ownership-aware, re-evaluating a Lua cell replaces its symbol set, and deleting it restores earlier writers rather than erasing shared names. Undo of a Lua cell or page deletion restores snapshot symbols.

## Editor assistance layers

Three optional layers share the `LuaDiagnostic` type (`line` 1-based, optional 1-based `column`, display-ready `message`) so the Lua card renders one combined list:

1. **In-process syntax check (`LuaSyntaxChecker`)** — compiles the cell with a private `lua_State`, executes nothing, opens no libraries, and is safe from any thread. It reports whether the source is valid as a statement or expression (`Result.expression`) and caps input at 512 KiB (`kMaxCheckBytes`) to avoid parser stack exhaustion. `parseLocation` normalizes Lua's `cell:12: message` forms and is shared with runtime error formatting.
2. **luacheck linter (`LuaLinter`)** — runs the external `luacheck` over the cell via stdin with a generated `luacheckrc` passed using `--config`, so no cell file is written and the user's own config is never read. The generated config uses `lua54`, declares the injected sandbox globals (e.g. `smax`), and can hide formatting warnings (6xx whitespace/line-length). Output parsing preserves codes such as `(W211) unused variable 'x'`. Missing binary, temp-dir errors, hangs (20 s timeout), or unexpected exits return `ran = false`, leaving existing diagnostics untouched. Cells over 512 KiB are skipped. Arguments put stdin marker `-` last because `--globals` swallows following arguments.
3. **lua-language-server client (`LuaLanguageClient`)** — best-effort LSP client that starts the server on demand in a dedicated synthetic workspace directory (separate from cell-file storage to prevent stale files shadowing synthetic documents). `prepareWorkspace` creates `.luarc.json` declaring sandbox globals and optional formatting-warning hiding. Cells are opened as synthetic `file://` URIs whose text travels in `didOpen` (never written to disk), expression cells are wrapped as `return <source>`, and `publishDiagnostics` positions are converted from LSP 0-based to editor 1-based with line-1 column adjustment for the wrapper. Timeouts (start 5 s, init 8 s, diagnostics 5 s, shutdown/exit 2 s) and frame limits (4 MiB frame, 64 KiB header) degrade to `ran = false`, keeping syntax/lint diagnostics.

`NotebookDocument` schedules checks asynchronously through a concurrent check round: source/generation requests are snapshotted, tool settings are read on the GUI thread (never the pool thread), and one language server instance is reused for the whole round. It runs the syntax check first; linters and the language server only run when syntax succeeded and the source is non-empty, and only their `ran` results are appended. Language-server setup failures silently fall back to syntax/lint. Results are applied on the GUI thread only when generations match, storing derived `luaDiagnostics` directly on the cell without dirtying the document or touching undo.

## External `.lua` cell files

`LuaCellFileStore` materializes Lua cells as `.lua` files so a user can edit them in an external editor. The directory survives restarts, but files do not: each notebook owns a subdirectory guarded by a `QLockFile` plus an ownership marker, allowing the startup static `sweepStale()` to remove leftovers from crashed sessions without touching files of another running instance. Cell IDs come from untrusted `.smax` files, so `isValidCellId`/`fileNameForCell` only allow a conservative portable subset and unsafe IDs cannot escape the directory.

The store supports pure path builders (`sanitizedStem`, `notebookKey`, `notebookDirectoryName`, `fileNameForCell`, `buildEditorArguments`), write/read (normalizing newlines), prune-to-live-cells, per-notebook lock acquisition/release, ownership-checked removal, and opening via a configured editor command template (`%f` substituted per argument, or the path appended) with an injectable `UrlOpener` fallback to the system handler. `NotebookDocument` tracks whether a file changed on disk (`luaCellFileChangedOnDisk`), avoids overwriting edits made externally, detects reload conflicts, follows the notebook path, and cleans up files when cells/pages/documents are removed.

## Optional tooling and installation

Lua diagnostics depend on optional external tools configured through `AppSettings`: `luacheck` and `lua-language-server` paths plus availability/feature toggles and a formatting-warning setting. `NotebookDocument::luaToolSettings()` only enables a feature when its toggle is on and `resolved...Path()` is non-empty.

`ToolInstaller` manages missing tools through the system package manager where packages exist and through pinned downloads into `<AppLocalDataLocation>/tools` for portable tools. Downloads never start automatically: `installMissing()` installs package-managed tools, while portable downloads require explicit user consent. `ToolPackageInstaller` supports only two portable assets — `luacheck` and `lua-language-server`; Maxima/Gnuplot remain manual installers. Every asset is pinned by version, byte count, and SHA-256; mismatched digests are hard failures and nothing is written/extracted/executed. Downloads/extraction happen in a staging sibling directory and replace an existing install only after verification/unpacking succeed. Archives are validated (`entriesStayInside`, verbose listing of regular files/directories only, 256 MiB uncompressed cap, 10,000 entries, 64 MiB download cap) before extraction, with progress and cancellation callbacks.

## Focused tests

- `tst_luasession` covers lazy start, plain formatting/output capture, expression-first evaluation, error line numbers, sandbox restrictions, `smax.get/set/origin`, bare-global staging, function capture guards, chunk cache eviction, return metadata, queue cancellation, restart execution counts, interrupt draining/reuse, re-entrant enqueue, and bounded table formatting.
- `tst_luasyntaxchecker` covers statement/expression shapes, syntax errors/lines/CRLF, runtime wording agreement, location parsing, oversized-input skipping, and thread-safe concurrent calls.
- `tst_luacelllint` covers config generation (stdlib/sandbox globals/escaping), stdin arguments, output parsing including Windows paths/noise, expression wrapping/column shift, clean cells, failures/no-binary, oversized skip, and installed-luacheck execution.
- `tst_lualanguageclient` covers framing, workspace separation/config, initialize/didOpen helpers, URIs, diagnostics parsing, fake-server round trips, timeout/missing-server degradation, and installed-server discovery.
- `tst_luacellfiles` covers path sanitization/keys/file names, editor templates, round trips/newline normalization, pruning/locking, ownership checks, traversal safety, stale sweep, injected opener, and Unix permissions.
- `tst_toolpackageinstaller` verifies pinned package selection, digest/archive validation, staging/install behavior, failure handling, cancellation, and progress.
