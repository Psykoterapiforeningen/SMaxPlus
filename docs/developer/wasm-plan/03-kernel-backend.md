# 03 — KernelBackend Interface

## Why first

Extracting `KernelBackend` from `MaximaSession` is the refactor that makes
"write a feature once, work on both platforms" possible. It is valuable even if
the web build never ships. Desktop ctest must stay green throughout — that is
the safety net for "same behavior."

## Interface sketch (design, not final code)

The interface mirrors `MaximaSession`'s existing public API, which is already
async (`PendingRequest` queue, `requestId`, `evaluationStarted`/`evaluationFinished`):

- `start()` / `stop()` / `restart()` — lifecycle; `running`/`busy`/`statusText`
  properties with change signals.
- `evaluate(cellId, expression, preferFloat, precision, requestId)` — queued;
  emits `evaluationStarted(cellId)` and `evaluationFinished(MaximaEvalResult)`.
- `cancelQueuedCellEvaluations(cellId)`.
- `interrupt()` — maps to the worker's `checkForInterrupt` protocol on web.
- `setTimeoutMs(int)` — desktop uses its timer; web must implement a
  timeout that posts an interrupt and fails the pending request (the port's
  `waitingForInput` message supports interactive prompts; timeout policy needs
  a decision — see open questions).
- `setFormatSymbols(bool)` — controls `querySymbols` in the eval command.
- `capabilities()` → `Kernel::Capability` flags (see 01-architecture.md).

`MaximaEvalResult` stays the shared result struct. The web bridge must fill
every field explicitly — mapping table below.

## MaximaEvalResult field mapping (web)

| Field | Desktop source | Web source |
|---|---|---|
| `latex` | parsed from eval block | `displayOutput` TeX result |
| `linear` | parsed from eval block | `displayOutput` plain result |
| `pretty2D` | parsed from eval block | derived from plain result (worker has no 2D pretty channel — verify what the port emits) |
| `errorMessage` | pre/post-err + stderr parsing | streamed text between markers + `output` events |
| `variables` / `functions` / `symbolsRefreshed` / `discoveredSymbols` | symbol-query evals via `buildEvalCommand(querySymbols)` | **must be routed through the worker as additional evals** — if this doesn't work, `SymbolsView` stays empty on web (parity regression). Phase 3 must verify. |
| `capturedPlotScript` | gnuplot script capture | not applicable; plots arrive as `displaySVG` payloads instead (see 05) |
| `requestId`, `cellId`, `executionCount` | local bookkeeping | identical — the queue stays in C++ |

## What stays shared (not abstracted)

- Static helpers in `MaximaSession`: `parseEvalBlock`, marker scanning
  (`findLineAnchoredMarker`), `normalizeExpression`, `escapeForMaximaString`,
  `buildEvalCommand`, token generation. The web bridge reuses these so the
  worker path produces identical command text and parses results identically.
  Keep them `static` per the repo code-style rule so tests keep covering them.
- `NotebookDocument`, `CellModel`, `WorkspaceManager` logic — platform-agnostic,
  untouched by the extraction.

## Extraction steps

1. Define `KernelBackend` (abstract QObject) with the surface above +
   `capabilities()`; move `MaximaEvalResult` to its own header if needed.
2. Make `MaximaSession` implement it **without behavior change**; all 10 test
   suites (`tst_maximasession` et al.) must pass unchanged.
3. Repoint call sites (`WorkspaceManager`, QML-exposed properties) at the
   interface. QML should see capability properties, not the concrete class.
4. Only then write `WasmKernelBridge` (04) as the second implementation.

## Capability flags (initial set)

`LocalProcess`, `Cancellation`, `OfflineManual`, `GraphicsBackend`,
`PersistentStorage`, `FilePicker`, `PdfExport`, `McpServer`.
UI reads these to hide/grey features with a visible reason — never silent.
