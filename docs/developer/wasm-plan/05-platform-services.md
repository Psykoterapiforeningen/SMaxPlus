# 05 — Platform Services

Everything below is web-side service work, Phase 4 unless noted.

## Persistence (highest data-loss risk — test hardest)

- Mount **IDBFS** over the app-local-data path; point `QStandardPaths`/
  KConfig at it so `AppSettings` keeps its existing API (KConfig on a virtual
  filesystem — one of the reasons KConfig is in the Option B-lite cross-compile
  list).
- Flush policy: debounced `FS.syncfs` after every notebook mutation, on a ~30 s
  timer, and on `visibilitychange`/`pagehide`.
- **Atomic writes:** write-temp-then-rename semantics in `NotebookDocument`
  saves. Verify current desktop behavior; if it writes in place, fix it
  desktop-side too (one change, both platforms).
- Explicit "storage unavailable" UI state — never silent failure.
- Origin-scoped IndexedDB = shared across browser profiles on one machine.
  Acceptable for "users not together"; document in the parity table.
- **Undo history is memory-only** → lost on reload. Accepted delta, documented.

## File dialogs (QuickDialogs2)

- 10 `FileDialog` instances (`Main.qml` ×4, `NotebookPage.qml` ×3,
  `InspectorView.qml` ×3), all URL-based handlers (`Workspace.openNotebookUrl`,
  `saveDocumentAs`, `exportCurrentNotebook`, `exportCellPlotUrl`,
  `setImageFromUrl`, `convertImageToLinkedUrl`, `exportCellImageUrl`).
- Expectation: Qt's JS-based wasm dialog backend works with zero QML changes
  (believed, unverified — Phase 1 probe B).
- Residual work if needed: save dialogs map to "download with suggested
  filename" (correct browser semantic); audit that the ~4 `Workspace` functions
  don't assume writable local paths; open dialogs return blob/object URLs —
  add a URL-scheme adapter. `NotebookSerializer` already works on bytes, so
  this is small.

## PDF export (PrintSupport)

- Exactly one call site: `NotebookExporter.cpp` `QPdfWriter` (600 DPI A4).
- Expectation: Qt wasm QPdfWriter backend triggers a browser download
  (believed, unverified — Phase 1 probe A). If broken: capability-gate the
  export menu's PDF entry at the single `WorkspaceManager` call site.

## MCP

- `McpServer` is a TCP listener — impossible in a browser. Disable in the
  allowlisted platform init in `main.cpp`; **also hide its settings/menu
  toggles** (disabling the server without hiding UI is a parity bug).
- No WebSocket re-transport (separate project, out of scope).

## Settings UI

- The settings dialog exposes maxima/gnuplot/pdflatex **executable path fields**
  — meaningless on web. Hide via capability flags.
- `WorkspaceManager` has 3 `findExecutable("gnuplot")` sites — gate them so
  plotting routes to the worker on web.

## Plots

- Desktop: `GnuplotEngine` produces plot files / `capturedPlotScript`.
  Web: port's bundled gnuplot → `displaySVG` SVG strings.
- `PlotCellCard` expects a path/URL on desktop, SVG data on web → needs an
  adapter (e.g. write SVG to a temp FS file and hand `PlotCellCard` a path, or
  teach it an SVG-data mode). Not free; Phase 3 item.
- `MaximaEvalResult.capturedPlotScript` is not applicable on web.

## Symbol discovery

- `SymbolsView` feeds off `document.variables` ← `MaximaEvalResult` fields ←
  symbol-query evals. On web these must be **additional evals routed through
  the worker** (slower: each refresh = more round-trips). If broken, the dock
  stays empty — parity regression. Verify in Phase 3; consider debouncing or
  refreshing symbols less aggressively on web.

## LaTeX cells

- `LatexEngine` (pdflatex + dvisvgm via QProcess) is dead on web.
- Decision: **hide LaTeX cells initially** (capability gate).
- Revisit order: (1) reuse `MathFormulaRenderer`/`LatexParser` — pure in-process
  C++ → QImage, already works on both platforms, zero new web code, but subset
  coverage of LaTeX; (2) KaTeX only if `MathFormulaRenderer` coverage fails in
  real usage — accepted as a documented web-only delta (new JS path, fonts need
  same-origin hosting). MathJax is the weakest option (heaviest, async queues,
  and the Qt app doesn't get it for free — the worker only emits TeX strings).

## Reference / describe()

- Desktop: `MaximaReference` ECL `--batch-string` hack (AGENTS.md gotcha) —
  stays desktop-only, untouched.
- Web: the port ships `help.doc` + `doc/` and `describe()` works in the demo
  (user-verified). Two routes, **decision deferred**:
  - Live through the kernel: shares the eval queue — a slow `describe` blocks
    cells. Simple, always current.
  - Prebuilt lookup DB generated at build time: fast, no queue blocking, but
    stale until re-pin.
- `MaximaReference` disk cache (if any) → IDBFS or skip on web.

## i18n / KF6 strategy (Option B-lite)

- Full Option B (all KF6 cross-compiled) is the ideal but expensive: Kirigami
  (16 QML files), SyntaxHighlighting (5 editor files), KConfig, KI18n/I18nQml,
  KCoreAddons, IconThemes — none have wasm builds anywhere.
- **Option B-lite (user-accepted fallback):** cross-compile only the
  behavior-critical set — **KI18n (+KI18nQml for `i18n()` in QML), KConfig
  (AppSettings), KCoreAddons (`KLocalizedContext`)**; KI18n `.mo` files embedded
  via qrc + `QTranslator` (KI18n otherwise looks on disk, which doesn't exist).
  Drop on web: Kirigami → Controls.Basic styling, IconThemes → bundled qrc icon
  subset, SyntaxHighlighting → plain editors (or a later BasicSyntaxHighlighter
  pass).
- User accepted "looks different" on web, so this is the pragmatic default;
  attempt full Kirigami only as a Phase 1 stretch goal, never as a blocker.
- Option A (hand-rolled i18n shim) remains the last resort: must implement
  `i18n`/`i18nc` **with plural forms** or rarely-hit paths blow up at runtime.

## Misc deltas

- **Shortcuts:** browser-colliding keys (Ctrl+S/W/T/Tab, F11) remapped or
  disabled; policy documented in parity table + GuidePage.
- **Clipboard:** partially supported in cells on wasm; test in Phase 1, gate if
  broken.
- **Fonts:** no fontconfig on wasm; screenshot-diff UI early (Phase 1).
