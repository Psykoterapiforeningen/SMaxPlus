---
type: architecture
title: Maxima Engine and Reference Lookup
description: Persistent Maxima QProcess protocol, marker-based result parsing, plot capture, failure recovery, and the MaximaReference catalog/completion/live manual lookup layer.
tags: [engine, maxima, process, reference, completion]
verified:
  - by: openwiki/0.9.0
    at: 2026-12-16T10:12:01.383Z
sources:
  - id: openwiki-source-ec15db3c5378f8925121c371
    resource: repo://src/engine/MaximaReference.cpp
  - id: openwiki-source-27a605d8fc77b0c8647c6d67
    resource: repo://src/engine/MaximaReference.h
  - id: openwiki-source-fc5ec3e33f76d2003095740e
    resource: repo://src/engine/MaximaSession.cpp
  - id: openwiki-source-ed47997f3dfd7bc9bfd0522a
    resource: repo://src/engine/MaximaSession.h
  - id: openwiki-source-9f1c062ddf7e4ff5763608d2
    resource: repo://tests/tst_maximareference.cpp
  - id: openwiki-source-85d3973107cccfcf2645814b
    resource: repo://tests/tst_maximasession.cpp
generated: { by: "pi", at: "2026-12-16T10:12:01.383Z" }
---

# Maxima Engine and Reference Lookup

## Persistent Maxima session

`MaximaSession` owns a persistent `maxima --very-quiet` `QProcess` per notebook (started lazily when evaluation is requested). Requests (`PendingRequest`: cell ID, expression, request ID, float/precision preference, random token, execution count, symbol-query flag, internal flag) are queued and executed one at a time. `start()` reports missing executable/session errors, starts with a 4-second start timeout, and on `started` writes initialization commands: `linel: 96`, `display2d: false`, `file_output_append: false`, Gnuplot plot format with `run_viewer: false`, a temporary plot output file, `nticks: 200`, `adapt_depth: 8`, `grid: 50, 50`, and a Lisp override of Maxima's `retrieve`.

The `retrieve` override intercepts interactive questions (`asksign`, `askinteger`, `askequal`) and converts them into an immediate error tagged `@@SMAX_PROMPT@@` instead of hanging until timeout; `parseEvalBlock` formats these via `formatInteractivePromptError`. Output/stderr buffers are bounded (`kMaxStdoutBytes` 16 MiB, `kMaxStderrBytes` 1 MiB). Exceeding stdout cancels the request/queue, emits an error result, and restarts the process.

## Evaluation protocol and parsing

Every evaluation generates a random 64-bit hex token and sends a self-contained Maxima `block(...)` command (single-pass `.arg()` formatting so placeholders like `%6` inside user input are not rescanned). The block sets float precision and `numer`, configures Gnuplot output, evaluates the expression inside `errcatch(eval_string(...))`, and prints line-anchored markers carrying the token:

- `@@SMAX_BEGIN_<token>@@`
- `@@SMAX_ERR_<token>@@` + `errormsg()` on failure, else
- `@@SMAX_TEX_<token>@@` (TeX via `tex1`), `@@SMAX_LIN_<token>@@` (`string`), `@@SMAX_2D_<token>@@` (`disp`), variable and function record sections (`@@SMAX_REC_<token>@@name@@SMAX_EQ_<token>@@value`), optional `@@SMAX_SYMS_<token>@@` (`apropos("")`), and
- `@@SMAX_END_<token>@@`

The special `preserveLastResult` internal form evaluates without clobbering Maxima's `%` (used when resolving plot placeholders). `buildBatchEvalExpression` and `parseBatchEvalResult(linearOutput, expressions, separator, ...)` embed multiple expressions in one Maxima call and parse `OK:`/`ERR:` records separated by a caller-chosen delimiter; this powers batch placeholder resolution while distinguishing individual failures.

Incremental stdout scanning uses `findLineAnchoredMarker` so markers split across UTF-8 chunks are still detected only at line starts; the buffer retains an overlap window and decodes complete blocks as UTF-8. `parseEvalBlock(rawBlock, stderrText, token, cellId, execCount, formatSymbols)` extracts LaTeX, linear text, pretty 2D text (trimmed/dedented and optionally passed through `MaximaSymbolFormatter::format2DText`), variables, functions, discovered symbols, and errors. Error selection (`selectErrorMessage`) chooses the most useful text among pre-error block output, post-error block output, Maxima interactive prompts, and stderr. Multi-line variable/function values use framed key/value records. If the temporary plot file exists after a successful evaluation, its Gnuplot script is read into `capturedPlotScript` and removed.

`MaximaEvalResult` returns cell ID, execution count, success, latex/linear/pretty2D output, error message, captured plot script, variables/functions lists, `symbolsRefreshed`/`discoveredSymbols`, and request ID. `MaximaSession` exposes `running`/`busy`/`statusText` properties and `evaluationStarted`/`evaluationFinished`/`sessionError` signals.

## Failure, interruption, and lifecycle handling

- `cancelQueuedCellEvaluations(cellId)` removes unfinished queued requests for that cell.
- A per-request timeout (default 30 s, configurable minimum 100 ms) triggers `abortAndRestart`: on Unix it sends `SIGINT` to the process PID, fails the current and queued requests with distinct messages, restarts Maxima cleanly, and emits all results. Manual `interrupt()` uses the same path with "Evaluation interrupted."/"previous evaluation was interrupted." wording.
- `stop()` fails all pending requests as stopped; `restart()` stops, starts a fresh process, and fails pending requests as restarted; `retireProcess()` detaches old processes to reap asynchronously and kills starting/running ones, avoiding blocking tab close.
- `handleProcessFinished`/`handleProcessError` deal with unexpected exits/failed starts and release all queued evaluations with useful errors; `processNext` fails requests immediately if Maxima cannot start.

Because the persistent process preserves Maxima state across Math cells, `kill(all)` is handled by making each evaluation block self-contained. `normalizeExpression`, `extractAssignedVariableNames`, and `escapeForMaximaString` are pure helpers used for input normalization, assignment detection (for symbol/dirty tracking), and embedding user text into Maxima strings.

## MaximaReference: completion, help, and manual lookup

`MaximaReference` is the C++ context object backing the Reference dock, completion popups, and calltips. It combines:

1. A curated in-memory catalog (`initCatalog`) of Maxima functions/constants/variables/keywords with category, signatures, parameters, summary, details, examples, and see-also links. Canonical kinds include function/constant/variable/keyword, and categories include Calculus, Algebra, Simplification, Matrices, Functions, Plotting, Programming, and Constants. This catalog works without a Maxima executable.
2. User session variables/functions supplied by QML plus symbols discovered from the live Maxima session (`refreshSymbolIndex` via `apropos("")`). `lookupEntry` prioritizes curated entries, then user-defined functions/variables, then a fallback `source: "indexed"` topic to be filled asynchronously from the Maxima manual.
3. Asynchronous live manual lookup (`fetchManualEntry(topic)` using `maxima --very-quiet --batch-string=...`) with a `QCache` (4 MiB, including negative lookups), timeout, and cancellation of previous in-flight lookups. The batch string invokes `describe(topic, exact)` in Lisp while binding `*standard-input*` and `*query-io*` to in-memory string streams containing `all` so multi-entry `describe()` prompts work reliably across Lisp backends including ECL. This avoids piping stdin: in non-interactive calls ECL's `clear-input` flushes buffered OS pipe input and triggers EOF. Failures, timeouts, missing executable, or empty cleaned output populate `currentManualError` and emit `manualStateChanged`.

`cleanDescribeOutput` removes Maxima banner/prompt noise, normalizes Texinfo cross-reference syntax, and preserves quoted prompt examples; `parseManualBlocks` splits cleaned text into display blocks. `parseAproposOutput` converts `apropos` listings into symbols, preserving case-sensitive dedup handling. `MaximaReference` exposes `categories`, `indexedSymbolCount`, manual state properties (`manualLoading`, `currentManualTopic/Text/Blocks/Error`), and invokables:

- `extractTokenAtCursor` / `parseHelpQuery` identify identifiers and help query forms (`describe(...)`, `?topic`, `??topic`, exact vs substring) while ignoring strings/comments.
- `completions` and `ghostCompletion` merge curated/session/indexed candidates with prefix/substring ranking, insertion modes (e.g. parentheses), and line/column positions.
- `calltipContext` builds parameter calltips for user-defined functions.
- `searchReference` and `lookupEntry` return filtered/ranked reference results.
- `fetchManualEntry` and `refreshSymbolIndex` launch the asynchronous processes described above; results are cached and timed out using `m_processTimeoutMs` (default 15 s).

The index refresh uses `apropos("")` with `display2d:false` via `--batch-string`; manual lookups use the Lisp `describe` batch string. Both are independent QProcesses so they never disturb the evaluation session.

## Platform and test constraints

Live Maxima tests check `QStandardPaths::findExecutable("maxima")` and `QSKIP` when absent (notably Windows CI without Maxima). Live manual lookup tests additionally skip when Maxima info documentation (`maxima-doc`) is not installed. Mock-executable tests using POSIX shell scripts skip on non-Unix platforms.

- `tst_maximasession` covers expression normalization/assignment extraction/string escaping, interactive prompt formatting and error selection, single-pass command building, token randomness, line-anchored markers/UTF-8 chunking, multi-line/error block parsing, live evaluation/recovery, start failure/queued release, unexpected-exit/timeout/interrupt behavior, plot sampling, batch placeholder parsing/preserving `%`, properties/cancel helpers, and string-view marker helpers.
- `tst_maximareference` covers limited-result ranking, token extraction, ghost-completion modes/prefix rules, completion line positions, session-symbol priority, calltips, help-query parsing/lookup, manual-block parsing (including no-hang example), quoted prompt cleaning, case-sensitive dedup, cache/failure recovery, live describe/index, nested comments, timeouts/executable refresh, and apropos/category/search behavior.
