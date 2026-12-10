# 02 — Toolchain

## Qt and Emscripten pairing

- **Desktop Qt: 6.12.1** (system install, from `build/CMakeCache.txt`). Web must
  match the same minor version to avoid desktop/web drift.
- **Qt wasm package:** `qt.qt6.6121.wasm_multithread`, version string
  `6.12.1-0-202611180426`, published 2026-11-18, extract path
  `6.12.1/wasm_multithread`. Install via the Qt online installer (WebAssembly
  platform filter) or `aqtinstall` (`--arch wasm_multithread`, host `all_os`).
- **Emscripten: 5.0.5** — from Qt's official "Qt 6.12 Tools and Versions" wiki
  table. Emscripten does not guarantee ABI compatibility between versions, so
  the app must be built with exactly this version:
  `./emsdk install 5.0.5 && ./emsdk activate 5.0.5 && source emsdk_env.sh`.
  Pin in CI and in `docs/developer/BUILDING.md`.
- **The Maxima port's emsdk 4.0.10 is irrelevant to the Qt app.** The port ships
  prebuilt modules (`maxima.js`/`maxima.wasm`); the Qt app is a separate module.
  They communicate only via postMessage/SharedArrayBuffer and never share an
  ABI. Only rebuilding Maxima yourself requires emsdk 4.0.10.
- **Variant choice:** `wasm_multithread` is the default pick (most-tested
  variant; Qt threads available). Correction to an earlier claim in this plan's
  history: SharedArrayBuffer availability is gated by **cross-origin isolation
  (COOP/COEP headers)**, not by Emscripten's pthreads flag — a singlethread build
  on an isolated page can also construct SAB for the bridge. Verify in the spike;
  don't treat multithread as a hard requirement, but don't fight it either.
- **Freshness caution:** 6.12.1 wasm packages are three weeks old at planning
  time. If the spike hits a Qt-wasm bug in hello-world, consider falling back to
  6.11.3 (published 2026-10-22) despite the minor-version mismatch.

## Module availability (verify, don't assume)

Qt's published "Supported Qt Modules" list for wasm (6.9 edition — **the 6.12
list must be checked directly; doc.qt.io blocked fetching at planning time**)
tests: Core, GUI, Network, Widgets, Qml, Quick, Quick Controls, Quick Layouts,
Qt5Compat, Image Formats, OpenGL, SVG, WebSockets.

Not on that list but required by SMaxPlus:

- **PrintSupport** — 1 call site (`NotebookExporter.cpp` `QPdfWriter`). Believed
  (unverified) that Qt's wasm port has a QPdfWriter backend that renders
  in-memory and triggers a browser download. Phase 1 probe: instantiate,
  draw a rect, finish, confirm a download fires. If broken: one capability gate
  at `WorkspaceManager.cpp` export call site.
- **QuickDialogs2** — 10 `FileDialog` instances, all URL-based. Believed
  (unverified) that Qt 6.5+ has a JS-based file dialog backend for wasm that
  `FileDialog` picks up automatically. Phase 1 probe: open a `FileDialog` in the
  browser, confirm the picker appears. If broken: JS picker fallback + URL-scheme
  adapters in ~4 `Workspace` functions.
- Check findability after install: `ls $QT/6.12.1/wasm_multithread/lib/cmake/`
  should show `Qt6PrintSupport`, `Qt6QuickDialogs2`, `Qt6Svg`, `Qt6QuickControls2`.

## Local development server

- The app **cannot** run from `file://`. A web server sending COOP/COEP headers
  is required:
  - `Cross-Origin-Opener-Policy: same-origin`
  - `Cross-Origin-Embedder-Policy: require-corp`
- Dev options: Qt ships `qtwasmserver`
  (`python $QT/6.12.1/wasm_multithread/util/wasm/qtwasmserver/qtwasmserver.py`)
  which sets the headers automatically; or a local nginx. **`python -m http.server`
  does NOT send the headers** — SharedArrayBuffer will be undefined; don't debug
  that.
- Confirm SAB: open devtools, evaluate `typeof SharedArrayBuffer` →
  `"object"`.

## Production hosting (nginx)

- Self-host the vendored Maxima artifacts **on the same origin** as the Qt app.
  Do not hotlink maxima-on-wasm.pages.dev (COEP `require-corp` + their cache
  policies + their CI token expires yearly = hostage situation).
- nginx config essentials: the two COOP/COEP headers site-wide; brotli/gzip for
  `.wasm`/`.js` (precompressed assets or `ngx_brotli`); `Cache-Control:
  immutable` on versioned asset paths; correct MIME for `.wasm`.
- **Origin-root constraint:** the port's `maxima_thread.js` hardcodes
  `importScripts(location.origin + "/maxima.js")` and `/share_files.js`. Either
  serve the Maxima files at the origin root, or patch the worker to take a
  configurable base URL (preferred if the Qt app shares the origin). Decide in
  the spike; noted in 04.
- The port's `coi-serviceworker.js` fallback is unnecessary when you control the
  server; drop it from the served copy.

## Support matrix

- **Target: desktop browsers only** (Chrome, Firefox, Safari, Edge with WebGL2
  preferred). Qt wasm runs on mobile browsers, but SAB + cross-origin isolation
  on mobile is unreliable; explicitly out of scope until proven otherwise.
- Qt requires WebGL even for non-3D apps; browsers blacklisting GPUs will fail.
