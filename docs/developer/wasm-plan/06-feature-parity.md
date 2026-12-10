# 06 — Feature Parity

One row per feature. "Same" = identical behavior, enforced by a conformance
test where feasible. "Delta" = must be one sentence, and must appear here.
This table is the maintenance contract: **every feature PR that changes user-
facing behavior updates it** (AGENTS.md doc mandate).

| Feature | Desktop | Web | Status |
|---|---|---|---|
| Cell evaluation | ECL process via `MaximaSession` | worker via `WasmKernelBridge`, same token protocol | Same (async, request IDs) |
| Cell results (plain/TeX/2D) | `parseEvalBlock` scraping | same parsing + `displayOutput` enrichment | Same |
| Plots | `GnuplotEngine` → local render | bundled gnuplot → `displaySVG` | **Delta:** SVG adapter in `PlotCellCard`; `capturedPlotScript` n/a on web |
| LaTeX cells | pdflatex + dvisvgm | hidden initially; revisit via `MathFormulaRenderer`, then KaTeX | **Delta:** gated by capability |
| `describe()` / reference | ECL `--batch-string` hack | kernel's own `describe()` (live or prebuilt DB — TBD) | **Delta:** route TBD; desktop hack untouched |
| Symbols dock | symbol-query evals via process | symbol-query evals via worker (slower) | Same behavior, **Delta:** latency; debounce if needed |
| MCP server | TCP listener | disabled; UI toggles hidden | **Delta:** capability-gated |
| Settings | KConfig on disk | KConfig on IDBFS-backed path | Same API; executable-path fields hidden on web |
| Notebooks | files on disk | IndexedDB (IDBFS), atomic writes, debounced sync | Same behavior; **Delta:** flush timing, storage-unavailable state |
| Undo history | in-memory | in-memory, lost on reload | **Delta:** documented |
| File open/save | native dialogs | JS-backed `FileDialog` (probe B); download-on-save semantic | Same UX intent; **Delta:** URL-scheme adapter possibly |
| PDF export | `QPdfWriter` | Qt wasm QPdfWriter → download (probe A); else gated | **Delta if probe fails:** one call site |
| i18n | KI18n + QM on disk | KI18n + QM from qrc (Option B-lite) | Same if B-lite lands; else English-only (Option A shim) |
| Styling | Kirigami + org.kde.desktop | Controls.Basic (or Kirigami if stretch goal lands) | **Delta:** looks different (accepted) |
| Syntax highlighting | KF6 SyntaxHighlighting (5 editor files) | plain editors (or BasicSyntaxHighlighter later) | **Delta:** cosmetic |
| Icons | Breeze via KF6 | bundled qrc subset | **Delta:** cosmetic |
| Shortcuts | full map | browser-colliding keys remapped/disabled | **Delta:** policy in GuidePage |
| Clipboard | full | partial in cells (probe) | **Delta if probe fails:** gate |
| Fonts | fontconfig/system | browser defaults | **Delta:** screenshot-diff in Phase 1 |
| Restart kernel | `MaximaSession::restart` | worker terminate + respawn | Same |
| Interrupt | process signal path | SAB notify → `checkForInterrupt` | Same |
| Timeout | `QTimer` + fail | same timer + interrupt | Same |
| Offline manual docs | ECL `help.doc`/info | port's `doc/` + `help.doc` shipped | Same if describe works (user-verified in demo) |
| Multi-user | N/A (local) | independent users, origin-scoped storage | **Delta:** shared browser profile shares data; documented |
| Supported browsers | all desktop | desktop Chrome/Firefox/Safari/Edge; **mobile explicitly out** (SAB + isolation unreliable) | **Delta:** stated support matrix |

## Enforcement

- "Same" rows get conformance tests where feasible (same notebook evaluates,
  same symbols discovered, same result fields).
- "Delta" rows must stay one sentence here; anything longer is a sign the
  feature is diverging rather than degrading gracefully.
- The `__EMSCRIPTEN__` allowlist check (07-cmake-ci.md) is the mechanical
  enforcement that platform conditionals stay in the shim layer.
