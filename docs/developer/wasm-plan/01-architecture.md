# 01 — Dual-Target Architecture

## Goal

One codebase, two kernels, capability-gated UI. A feature added once should work
on desktop and web without per-platform rewrites. `#ifdef __EMSCRIPTEN__` is
confined to a small allowlisted shim layer; everything else branches on runtime
capabilities.

```
                    ┌─────────────────────────────┐
                    │  QML UI (unchanged shape)   │
                    └──────────────┬──────────────┘
                                   │ capabilities
                    ┌──────────────▼──────────────┐
                    │   KernelBackend (interface) │  ← extracted from
                    │  start/stop/interrupt/eval  │    MaximaSession's public API
                    └──┬───────────────────────┬──┘
             desktop   │                       │  web
          ┌────────────▼──────────┐   ┌────────▼───────────────────┐
          │ MaximaSession (ECL    │   │ WasmKernelBridge            │
          │ via QProcess)         │   │ EM_JS glue → worker protocol │
          └───────────────────────┘   └────────┬───────────────────┘
                                               │ postMessage/SharedArrayBuffer
                                      ┌────────▼───────────────────┐
                                      │ maxima-on-wasm worker       │
                                      │ (ECL + Maxima in browser)   │
                                      └─────────────────────────────┘
```

## KernelBackend

Interface extracted from `MaximaSession`'s existing public surface (it is already
async: `PendingRequest` queue, `requestId`, `evaluationStarted`/`evaluationFinished`
signals). It must cover: `start`, `stop`, `restart`, `interrupt`,
`cancelQueuedCellEvaluations`, `evaluate(cellId, expression, preferFloat,
precision, requestId)`, `formatSymbols`, `timeout`, `statusText`, plus
`capabilities()` (see 03-kernel-backend.md).

Desktop impl: the existing `MaximaSession` (renamed/wrapped). Web impl:
`WasmKernelBridge` (see 04). Transport-independent static helpers
(`parseEvalBlock`, marker scanning, `normalizeExpression`, token generation)
stay shared and are reused by the web bridge — the worker path feeds them the
same token-wrapped command and streamed text, then enriches results from
structured `displayOutput`/`displaySVG` messages instead of scraping.

## Capability model

`Kernel::Capability` flags, at minimum: `LocalProcess`, `Cancellation`,
`OfflineManual`, `GraphicsBackend`, `PersistentStorage`, `FilePicker`,
`PdfExport`, `McpServer`. UI reads capabilities and hides/greys out unavailable
features with a visible reason. The known deltas (file access model, shortcut
collisions, latency UI states, MCP off, LaTeX cells off initially) live in
`06-feature-parity.md` and nowhere else.

## `#ifdef` allowlist rule (enforced)

- Allowed files for `__EMSCRIPTEN__`/`EMSCRIPTEN` conditionals: platform init in
  `main.cpp`, the wasm bridge/shim files, icon-theme setup, file-dialog/PDF
  fallback shims. Everything else is capability-driven.
- A ~20-line CI script fails the build if `__EMSCRIPTEN__` appears outside the
  allowlist. This check runs in the fast PR gate.
- CMake guards on `CMAKE_SYSTEM_NAME STREQUAL "Emscripten"`, never the bare
  `EMSCRIPTEN` variable (which only exists if the toolchain file sets it).
- Separate out-of-source build directories: `build-desktop`, `build-wasm`.

## What is NOT in the architecture

- No kernel server, no WebSocket protocol, no auth/sandboxing — the kernel runs
  in each user's browser. Server = static hosting only.
- No per-user server sessions. Origin-scoped IndexedDB is shared across browser
  profiles on one machine; documented as an accepted delta (users are
  independent, "not together").
