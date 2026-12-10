# 08 — Phases, Estimates, Risks

Total: **~7–11 weeks part-time**, front-loaded so both kill-criteria spikes
happen in week two. Nothing here is load-bearing until Phase 1 passes.

## Phase 0 — Audit (DONE)

Verified: port is real/active (commits to Nov 2026, Maxima 5.50.0, 0 open
issues, live demo), `describe()` works, 23 MB `maxima.wasm`, worker protocol
read from source, desktop Qt = 6.12.1, wasm package + emsdk 5.0.5 confirmed,
PrintSupport = 1 call site, FileDialog = 10 URL-based dialogs, license
compatible. See README.md for the evidence table.

**Remaining Phase 0 items (user, ~15 min):** check the **Qt 6.12** supported-
modules page for PrintSupport/QuickDialogs2 (only the 6.9 list was
verifiable); confirm `aqtinstall` offers 6.12.1 wasm_multithread.

## Phase 1 — Spike (1–2 weeks, the gate)

1. Install Qt 6.12.1 `wasm_multithread` + emsdk **5.0.5**; verify module
dirs (`ls $QT/6.12.1/wasm_multithread/lib/cmake/`).
2. Local nginx (or `qtwasmserver`) with COOP/COEP; confirm SAB defined.
3. **Worker interop spike (the real gate):** minimal Qt app, `EM_JS` bridge to
   vendored `maxima_thread.js`, eval `1+1`, render `displayOutput`, interrupt.
   **Kill criterion: interop fails → stop or replan.**
4. **Probe A:** `QPdfWriter` → does a download fire on wasm?
   **Probe B:** `FileDialog` → does the JS picker appear?
5. **Probe C:** clipboard in a text field; **Probe D:** fonts (screenshot-diff
   against desktop expectations).
6. Measure cold start / memory / first paint on mid-range hardware.
   **Kill criteria: >8 s cold start, or incoherent rendering.**
7. *Stretch (not a gate):* Option B-lite cross-compile (KI18n + KConfig +
   KCoreAddons). Success = translated + persistent settings on web.

## Phase 2 — KernelBackend extraction (1–2 weeks)

Interface per 03-kernel-backend.md; `MaximaSession` becomes the desktop impl;
all static helpers shared; capability flags wired. **Desktop ctest (10 suites)
stays green — zero behavior change.** Valuable even if the web build never
ships. Do this before the bridge, or protocol code gets written against a shape
that's about to change.

## Phase 3 — WasmKernelBridge (2–3 weeks)

Worker glue per 04: SAB input, message pump, `parseEvalBlock` reuse +
`displayOutput` enrichment, **symbol discovery routing**, **SVG plot adapter**,
interrupt, timeout, `waitingForInput` policy, base-URL patch. Desktop untouched.

## Phase 4 — Platform services (1–2 weeks)

Per 05: IDBFS persistence + atomic writes + flush policy (highest data-loss
risk — test hardest: reload mid-edit, kill tab, quota), dialog URL-scheme
adapters, PDF export path per Probe A, MCP disabled + UI hidden, settings
executable fields hidden, LaTeX cells hidden, symbols debounce, cache routing.

## Phase 5 — Parity + docs (3–5 days)

Shortcut policy, `PLATFORM_PARITY.md` seeded from 06-feature-parity.md and
kept current, updates to README/ARCHITECTURE/BUILDING/GuidePage (AGENTS.md
mandate), support matrix (desktop browsers only) stated.

## Phase 6 — CI + deploy (3–5 days)

Per 07: allowlist check in PR gate, nightly wasm job (aqtinstall + emsdk 5.0.5,
cached), Playwright suite against served build, nginx config with COOP/COEP +
brotli + immutable caching, artifact pinning + checksums. **Nightly green for a
week before calling it done.**

## Risks (ranked)

| # | Risk | Likelihood | Impact | Mitigation |
|---|---|---|---|---|
| 1 | Qt-wasm ↔ maxima.js interop fails or is pathologically hard | med | project-killing | Phase 1 gate; failure = stop, not improvise |
| 2 | KF6 cross-compile (even B-lite) too painful | med | styling/i18n degraded | Option A shim fallback accepted by maintainer; cosmetic loss only |
| 3 | Data loss via IDBFS/flush gaps | med | user trust | Atomic writes, flush policy, reload tests, explicit error state |
| 4 | Port bus factor (single author, `-wip` branches, expiring CI tokens) | high (slow) | dependency risk | Vendor + pin + checksum artifacts; track upstream releases deliberately |
| 5 | Qt 6.12.1 wasm bugs (release is weeks old) | low-med | spike friction | Phase 1 surfaces them in hello-world; fallback to 6.11.3 at version-drift cost |
| 6 | Plot adapter divergence (SVG vs file path) | med | UI bugs | 05 §plot; conformance test on both platforms |
| 7 | Symbol discovery slow/broken via worker | med | Symbols dock empty | 05 §symbols; debounce; degrade gracefully |
| 8 | PrintSupport/QuickDialogs2 wasm backends missing | med | export/files gated | Probes A/B in Phase 1; capability gates; enumerated surfaces (1 + 10 call sites) |
| 9 | CI flakiness (wasm job) | high (early) | noise | Nightly-only, cached, interruptible; expect a month of flake |
| 10 | Mobile browsers attempted | low | broken UX | Support matrix says desktop-only |

## Open decisions (deferred, tracked)

- `describe()` route: live-through-kernel vs prebuilt DB (Phase 3/4).
- LaTeX cells: hidden → `MathFormulaRenderer` → KaTeX, in that order (Phase 4+).
- `waitingForInput` UX: surface prompts vs auto-answer (Phase 3).
- Singlethread vs multithread Qt: multithread default; SAB needs only the
  headers — verify in spike whether singlethread would suffice (Phase 1).
- Whether KF6 stretch (full Kirigami) is ever attempted (post-Phase 1, optional).
