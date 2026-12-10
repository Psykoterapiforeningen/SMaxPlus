# 07 — CMake, CI, Hosting

## CMake split

- Guard on **`if(CMAKE_SYSTEM_NAME STREQUAL "Emscripten")`**, not `EMSCRIPTEN`
  (that variable only exists if the toolchain file sets it).
- **Separate out-of-source dirs**: `build-desktop/`, `build-wasm/`; never share
  a cache. Wasm build uses `qt-cmake` from the Qt 6.12.1 wasm install (02).
- **`smaxplus_core` stays one library, gated at runtime**, not split per
  platform: exclude only sources that literally cannot compile or would bloat
  the binary (candidate: `McpServer*`). Everything else compiles for both and
  is gated by `KernelBackend::capabilities()`. Rationale: per-platform source
  lists kill the "one change works on both" property.
- `qt_add_qml_module` file list is **identical** for both targets (same QML,
  capability-driven visibility).
- Desktop-only block (inside the `NOT Emscripten` guard): install rules,
  `.desktop`, metainfo, MIME package, icon install, `KAboutData` init in
  `main.cpp`.
- Web-only additions: bundled icon subset via qrc; KI18n `.mo` files via qrc
  + `QTranslator` (Option B-lite); vendored Maxima artifacts copied into the
  served directory by the build/deploy step.
- **`#ifdef __EMSCRIPTEN__` allowlist:** platform init in `main.cpp`, the
  `WasmKernelBridge` files, storage/dialog shims. A ~20-line script fails the
  build if the macro appears outside the allowlist; runs in the **fast PR gate**.
  This is the enforcement mechanism for single-change features.

## CI shape

- **PR gate (unchanged + allowlist):** desktop ctest (`QT_QPA_PLATFORM=offscreen
cmake --build build && ctest`) + offscreen QML smoke test (AGENTS.md commands)
  + `__EMSCRIPTEN__` allowlist check. Must stay green throughout Phase 2 —
  that's the safety net for "same behavior."
- **Nightly + release-gated wasm job:**
  - Install Qt 6.12.1 `wasm_multithread` via `aqtinstall` (scripted, cacheable)
    + emsdk **5.0.5** (cached; pin in the job, never `latest`).
  - Build wasm target; publish artifacts (app + vendored Maxima files) as a
    CI artifact or to a directory the deploy step picks up.
  - **Playwright smoke test** against a locally served build (nginx or
    `qtwasmserver` with COOP/COEP headers): boots with no JS console errors,
    `1+1` round-trips through the worker, a notebook saves and reloads
    (IDBFS round-trip), interrupt works.
  - Expect flakiness for the first month; budget for it. Do **not** put the
    wasm build in the PR gate (3 h-class builds otherwise; even Qt-only builds
    are slow).
- **Artifact pinning (Maxima port):** vendor the pinned
  `maxima-on-wasm` `build/5.50.0-88-g81ab11aba` artifacts (or a checksummed
  copy in the repo / an artifact store) + the small `maxima_thread.js` base-URL
  patch. Track upstream Maxima releases so a new port build is a deliberate
  re-pin, not a surprise. Do **not** hotlink `maxima-on-wasm.pages.dev`.

## Hosting (nginx)

- Static serving of: Qt app files (`app.html`, `qtloader.js`, `app.js`,
  `app.wasm`), vendored Maxima files (`maxima.js`, `maxima.wasm`,
  `libecl.so`, `share_files.js`, FASL modules, `share/`, `doc/`, MathJax).
- **Required headers** (cross-origin isolation → SharedArrayBuffer):
  - `Cross-Origin-Opener-Policy: same-origin`
  - `Cross-Origin-Embedder-Policy: require-corp`
- `maxima.wasm` is 23 MB raw: serve with **brotli** (`ngx_brotli` module or
  precompressed `.br` files) and `Cache-Control: immutable` on versioned
  assets; the share tree lazy-loads so first paint is gated only by the
  wasm/ecl/js download.
- The port's `coi-serviceworker.js` fallback is **dropped** (nginx sets real
  headers; the service worker is unnecessary complexity).
- Same-origin serving also satisfies `require-corp` for the MathJax/doc assets
  without CORP headers on third parties (there are none — everything is
  vendored).

## Local dev loop

- `qtwasmserver` (Qt's dev server, sets COOP/COEP, mkcert for https) or a
  local nginx with the two headers. `python -m http.server` does **not** work
  (no headers → SAB undefined). Document in BUILDING.md when Phase 5 lands.
