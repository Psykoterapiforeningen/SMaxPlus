# SMaxPlus WebAssembly Plan

> **Provenance / review gate:** This plan was written by open-weights Qwen4 (in a
> chat session with web-research assistance) and **must be verified by a frontier
> model — neon, astra, or fable — before implementation starts.** All factual
> claims were checked against the SMaxPlus repo and public sources as of
> 2026-12-10; the reviewer's job is to re-check the load-bearing ones (marked
> "verified" vs "believed, unverified" in the files below) and the estimates.

Plan for adding a WebAssembly (browser) target to SMaxPlus while keeping one
codebase for desktop and web. Status: **pre-implementation**, Phase 0 research
complete, Phase 1 spike not started.

The [verification review](09-verification.md) identifies corrections to the
architecture and proposes revised Phase 1 acceptance tests before implementation.

## Verified facts this plan rests on

- The Maxima Emscripten port exists and is active: `gitlab.com/mgerbershagen/maxima`
  (default branch `emscripten-port-deployed`, builds track Maxima 5.50.0, last
  commits Nov 2026, 0 open issues), with prebuilt artifacts published to
  `gitlab.com/mgerbershagen/maxima-on-wasm` (branch `build/5.50.0-88-g81ab11aba`).
  Live demo: maxima-on-wasm.pages.dev. `describe()` works in the demo (user-tested).
- `maxima.wasm` is 23 MB (user-measured); the share tree and module FASL files
  lazy-load via `FS.createLazyFile`.
- Desktop Qt is **6.12.1** (from `build/CMakeCache.txt` / `qmake --version`).
- Qt 6.12.1 ships prebuilt wasm packages (`qt.qt6.6121.wasm_multithread`,
  version string `6.12.1-0-202611180426`, published 2026-11-18). Qt's official
  toolchain table lists **emsdk 5.0.5** for Qt 6.12.
- The port's worker protocol (`wasm/maxima_thread.js`): input via
  SharedArrayBuffer + `Atomics.wait`, output via postMessage events
  (`output`, `displayOutput` with plain+TeX, `displaySVG`, `checkForInterrupt`,
  `waitingForInput`). The worker hardcodes `location.origin + "/maxima.js"`
  and `/share_files.js` — files must be served at the origin root or the worker
  must be patched for a configurable base URL.
- SMaxPlus side: `MaximaSession` is already async (pending-request queue with
  `requestId`); `QProcess` use is confined to `src/engine/` + `src/mcp/McpBridge.cpp`;
  PrintSupport has exactly 1 call site (`NotebookExporter.cpp` `QPdfWriter`);
  QuickDialogs2 `FileDialog` has 10 instances across `Main.qml`, `NotebookPage.qml`,
  `InspectorView.qml`, all URL-based; Kirigami is imported in 16 QML files,
  SyntaxHighlighting in 5; `AppSettings` uses KConfig (13 refs).
- License: SMaxPlus GPLv3; Maxima GPLv2+; ECL GPLv3-compatible stack; MathJax
  Apache-2.0 (runtime asset, not linked). Compatible.

## Document map

| File | Contents |
|---|---|
| `01-architecture.md` | Dual-target architecture: KernelBackend, capability model, `#ifdef` allowlist rule |
| `02-toolchain.md` | Qt/emsdk pairing, module availability, local dev server, hosting |
| `03-kernel-backend.md` | The KernelBackend interface and its extraction from MaximaSession |
| `04-wasm-kernel-bridge.md` | EM_JS bridge design: worker protocol, SAB, message pump, result mapping |
| `05-platform-services.md` | Persistence (IDBFS), file dialogs, PDF export, MCP, symbols, plots, LaTeX |
| `06-feature-parity.md` | The parity table: every feature, desktop vs web, deltas in one sentence |
| `07-cmake-ci.md` | CMake split, CI shape, artifact vendoring |
| `08-phases-risks.md` | Phase plan, kill criteria, open questions, estimate |

## Key decisions already made (with the user)

1. Full app on web, kernel client-side via the Emscripten port. No kernel server,
   no auth, no ops project. Server is static file hosting (nginx preferred).
2. Multiple concurrent users, independent sessions; no shared state.
3. Features must be addable once and work on both platforms → capability model,
   not `#ifdef` soup (enforced by CI allowlist check).
4. Web may look different from desktop (user accepted). Fallback if KF6 does not
   cross-compile: "Option B-lite" — cross-compile KI18n + KConfig + KCoreAddons
   only; drop Kirigami/IconThemes/SyntaxHighlighting on web (see 05).
5. MCP disabled on web. LaTeX cells hidden initially, revisit via
   `MathFormulaRenderer` (in-process, works both platforms) before considering
   KaTeX. `describe()`/Reference strategy: decide later.
6. Persistence must survive browser reload (IDBFS), atomic writes required.
7. Desktop and web need not be byte-identical but must retain the same behavior,
   formalized as the parity table in `06-feature-parity.md`.
