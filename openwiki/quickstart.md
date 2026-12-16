---
title: Quickstart
type: "Reference"
openwiki_generated: true
verified:
  - by: openwiki/0.9.0
    at: 2026-12-16T10:12:01.383Z
sources:
  - id: openwiki-source-8037e2358a2c4f9b2c722a11
    resource: repo://AGENTS.md
  - id: openwiki-source-d44494ef3e497fea81240ef8
    resource: repo://CMakeLists.txt
  - id: openwiki-source-3cb8b526cb0838e728a6580e
    resource: repo://docs/developer/ARCHITECTURE.md
  - id: openwiki-source-aaff315f1c68e5c9cf410f1e
    resource: repo://docs/developer/BUILDING.md
  - id: openwiki-source-23775c3de52f3ab95a13cb8b
    resource: repo://README.md
  - id: openwiki-source-fa68239bf614d837d7e5522c
    resource: repo://tests/CMakeLists.txt
generated: { by: "pi", at: "2026-12-16T10:12:01.383Z" }
---

SMaxPlus is a desktop mathematical notebook application built with **C++20, Qt 6, and KDE Frameworks 6 (Kirigami)**. It combines Maxima symbolic/numerical evaluation, Gnuplot 2D/3D plotting, Markdown notes, Lua cells with a bundled Lua 5.4 runtime, LaTeX cells with native fallback, and image cells in multi-page `.smax` notebooks. It also includes an optional local MCP server for AI assistants, disabled by default.

The project is licensed GPL-3.0. User-facing documentation lives in `README.md`; developer background is in `docs/developer/ARCHITECTURE.md` and `docs/developer/BUILDING.md`.

## Build, Run, and Test

Requirements: CMake ≥ 3.24, a C++20 compiler, Ninja (recommended), Qt 6 (Core, Concurrent, Gui, Network, Widgets, Qml, Quick, QuickControls2, QuickDialogs2, Svg, PrintSupport, Test), KDE Frameworks 6 (CoreAddons, I18n, Config, IconThemes, Kirigami, QQC2DesktopStyle, SyntaxHighlighting, Breeze Icons), and Lua 5.4.9. Lua is vendored under `third_party/lua-5.4.9/src` and built as the static `smaxplus_lua` target, so no system Lua package or network access is required; `SMAX_LUA_SOURCE_DIR` can point to another extracted Lua source tree.

At runtime, Maxima and Gnuplot are external executables; `pdflatex` and `dvisvgm` are optional. SMaxPlus can offer to install Maxima/Gnuplot on Linux or Windows, and executable paths can be overridden in Settings. Missing runtime tools cause related tests to skip rather than fail.

```bash
cmake -B build -G Ninja -DBUILD_TESTING=ON
cmake --build build -j$(nproc)
./build/smaxplus
```

Pass `-DSMAXPLUS_BUILD_VERSION=...` to reproduce a packaged version label. Install rules install the executable, desktop entry, AppStream metadata, MIME package, and icon.

Run the QtTest suite headless:

```bash
QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure
```

QML suites embed the production QML/JavaScript from `SMAX_QML_FILES` via `smax_attach_qml_resources`, so rebuild affected QML test targets after editing QML. To verify clean offscreen startup, `timeout 3 ./build/smaxplus` should exit with code `124`.

## Where to Go Next

| If you need to... | Read |
| --- | --- |
| Understand startup, CLI flags, process/application lifecycle, and top-level composition | [Application Runtime](architecture/application-runtime.md) |
| Learn the notebook, page/cell models, symbol registry, undo, and document coordination | [Notebook Model](architecture/notebook-model.md) |
| Work on QML cards, dialogs, Kirigami UI, shortcuts, or dock panels | [QML UI](architecture/qml-ui.md) |
| Understand persistence, `.smax` files, exports, Save As, and crash recovery | [Notebook Persistence, Workspace Files, and Recovery](persistence/workspace-and-recovery.md) |
| Work on settings, tool discovery/installation, or configuration keys | [Settings and Tooling](operations/settings-and-tooling.md) |
| Configure builds, tests, packaging, or CI behavior | [Build and Testing](operations/build-and-testing.md) |
| Change Maxima sessions, `describe()` reference lookup, or expression evaluation | [Maxima and Reference](engines/maxima-and-reference.md) |
| Change Lua execution, sandboxing, syntax checking, linting, or LSP support | [Lua Runtime](engines/lua-runtime.md) |
| Work on Gnuplot script generation, plot capture, tracing, or plot styling | [Plotting](engines/plotting.md) |
| Work on the native LaTeX parser/renderer or external LaTeX trust/fallback | [Math Parsing, Native Rendering, and LaTeX Cells](rendering/latex-and-math.md) |
| Change PDF/TeX/Markdown/Maxima-script exports | [Reports](export/reports.md) |
| Work on the local MCP server, protocol, bridge, or tool surface | [MCP Server](integration/mcp-server.md) |

## Contributor Pointers

- Read `CONTRIBUTING.md` before contributing. The project follows existing Qt/KDE conventions: versionless Qt 6 QML imports, `Q_SIGNALS`/`Q_SLOTS`, `m_` member prefixes, and `i18n()`/`i18nc()` for user-facing text.
- New core C++ sources belong in `smaxplus_core` so tests can link them. New QML files belong in `SMAX_QML_FILES` (not directly in `qt_add_qml_module`) so the resource-alias loop exposes them at the module root.
- Register new test suites with `smax_add_test()` in `tests/CMakeLists.txt`; QML suites also need `smax_attach_qml_resources()`.
- Tests touching settings or KConfig should enable `QStandardPaths::setTestModeEnabled(true)`. Tests requiring Maxima should check `QStandardPaths::findExecutable("maxima")` and `QSKIP` when absent.
- After changing QML, `src/main.cpp`, or QML-exposed C++ APIs, run the offscreen startup smoke test.
