# WebAssembly plan verification

Reviewed on 2026-12-11 against SMaxPlus commit `06f7a50`.

**Revise Phase 1 before implementation.** The Qt toolchain checks out and the upstream Maxima browser demo exists. A hello-world QML window evaluating `1+1` leaves three important questions open. Can the actual notebook UI load with the selected KDE dependencies? Can the worker complete SMaxPlus requests with desktop semantics? Can a user recover a saved edit after reload?

## Findings

| Area | Evidence | Required change to the plan |
|---|---|---|
| QML and native engines | The root of `Main.qml` is `Kirigami.ApplicationWindow`. Five editor components instantiate a KDE syntax highlighter. `NotebookDocument` owns concrete Maxima, Gnuplot and LaTeX engines by value. | Ship the required QML modules or supply replacements for the types the app imports. Select native and browser engine implementations at build time. Test startup with the real window and a math cell. |
| Evaluation | Running the current wrapper on native Maxima with `1+1` produced `2` in the TeX, linear and 2D sections. The wrapper ends in `$`, suppressing normal top-level display. It already prints variables and functions in the same request. | Feed the actual wrapper through the pinned worker, record its events, and complete each request exactly once. Use the existing symbol sections and verify an assignment in the Symbols view. |
| Interrupt and timeout | Both desktop paths fail the active and queued requests and restart the session. | Interrupt a long evaluation with a second cell queued. Verify that both request IDs receive one failure each, a subsequent cell succeeds, and stale worker output cannot complete it. Repeat for timeout. |
| Plots | The wrapper sets `run_viewer: false` and supplies a Gnuplot output filename. Extraction, binding updates and export use the captured script. | Exercise an inline `plot2d`, extract it, edit the source cell and export the updated plot. Define how the script survives that sequence. Test standalone Gnuplot script cells separately. |
| Persistence | Notebook saves already use `QSaveFile::commit()`. Flushing IDBFS only persists data that has reached the virtual filesystem. Same-origin tabs in a browser profile can share that storage. Separate browser profiles have separate stores. | Await initial `FS.syncfs(true, …)` before loading settings or notebooks. Serialize edits before flushing and confirm the flush before reporting a durable save. Test reload, a failed flush and two tabs saving the same notebook. |
| Files and PDF | The ten QML file dialogs exist. `QPdfWriter` belongs to QtGui. A native QtGui-only probe wrote a 3,145-byte PDF to a `QBuffer`. | Verify that a downloaded PDF opens and that an imported `.smax` notebook survives export and re-import. Test a Markdown or TeX export with companion assets. Qt provides content-based open and save APIs for browser file transfers. |

Repository evidence: [main window](../../../src/qml/Main.qml), [engine ownership](../../../src/app/NotebookDocument.h), [evaluation wrapper and cancellation](../../../src/engine/MaximaSession.cpp), [plot extraction and updates](../../../src/app/NotebookDocument.cpp), [atomic notebook save](../../../src/app/NotebookSerializer.cpp), and [PDF export](../../../src/app/NotebookExporter.cpp).

## Toolchain and remaining uncertainties

The local Qt reports **6.12.1**. Qt publishes the matching multithreaded WASM package and specifies **Emscripten 5.0.5** for the 6.12 series. In the deployed page, check `crossOriginIsolated` and `typeof SharedArrayBuffer === "function"`. The reviewed checkout registers **11** desktop test suites. [Qt for WebAssembly](https://doc.qt.io/qt-6.12/wasm.html) · [Qt package index](https://download.qt.io/online/qtsdkrepository/all_os/wasm/qt6_6121/qt6_6121_wasm_multithread/) · [Test registration](../../../tests/CMakeLists.txt)

The exact pinned worker artifact could not be retrieved during this review. Its interrupt handshake, event ordering, and cold-start performance with Qt remain unverified. Run the revised Phase 1 against a checksummed artifact and record the browser, hardware, cache state, time to usable UI, and time to first evaluation. Revisit the 7–11 week estimate with those results. [Upstream demo](https://maxima-on-wasm.pages.dev/)

API references: [Maxima input terminators](https://maxima.sourceforge.io/docs/manual/Command-Line.html), [IDBFS synchronization](https://emscripten.org/docs/api_reference/Filesystem-API.html#FS.syncfs), [QPdfWriter](https://doc.qt.io/qt-6/qpdfwriter.html), and [QFileDialog content APIs](https://doc.qt.io/qt-6/qfiledialog.html).
