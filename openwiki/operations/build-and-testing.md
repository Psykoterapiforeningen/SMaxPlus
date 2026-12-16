---
title: Build System, Testing, and CI
type: "Reference"
openwiki_generated: true
verified:
  - by: openwiki/0.9.0
    at: 2026-12-16T10:12:01.383Z
sources:
  - id: openwiki-source-8a888debf56ad4ba6ced58c3
    resource: repo://.github/actions/setup-linux/action.yml
  - id: openwiki-source-4b3d08bb4be39f00a1f5fb6f
    resource: repo://.github/actions/setup-windows/action.yml
  - id: openwiki-source-1261ba2b3ea71226aaec8a40
    resource: repo://.github/workflows/main-build.yml
  - id: openwiki-source-2310216b95cb27eb8e295a8c
    resource: repo://.github/workflows/pr-test.yml
  - id: openwiki-source-4d1d392666be6dfdd7a91a2e
    resource: repo://.github/workflows/release.yml
  - id: openwiki-source-cbbf2346ce1cdc45348251f1
    resource: repo://cmake/BundleLua.cmake
  - id: openwiki-source-d44494ef3e497fea81240ef8
    resource: repo://CMakeLists.txt
  - id: openwiki-source-aaff315f1c68e5c9cf410f1e
    resource: repo://docs/developer/BUILDING.md
  - id: openwiki-source-7abfe34a4c368cd8dcd02d07
    resource: repo://docs/developer/TESTING.md
  - id: openwiki-source-fa68239bf614d837d7e5522c
    resource: repo://tests/CMakeLists.txt
  - id: openwiki-source-8de3b1579cde160a3f47ab93
    resource: repo://tests/QmlTestHelper.h
  - id: openwiki-source-1fb4a0ebda0927d25d112cb7
    resource: repo://tests/tst_mcptools.cpp
generated: { by: "pi", at: "2026-12-16T10:12:01.383Z" }
---

SMaxPlus is a CMake/C++20/Qt 6/Kirigami 6 application with a static internal core library, a bundled Lua runtime, a QML module, and a CTest-based QtTest suite. The same CMake configuration and test commands are used on Linux and Windows.

## Configure, Build, and Run

Requirements are CMake 3.24 or newer, a C++20 compiler, Qt 6.6 or newer with Core, Concurrent, Gui, Network, Widgets, Qml, Quick, QuickControls2, QuickDialogs2, Svg, PrintSupport, and Test, and KDE Frameworks 6 components (CoreAddons, I18n, Config, IconThemes, Kirigami, SyntaxHighlighting, plus runtime QQC2DesktopStyle and Breeze Icons). `maxima` and `gnuplot` are runtime dependencies; `pdflatex`/`dvisvgm` and `minted`/Pygments are optional for LaTeX and exported TeX reports.

```bash
cmake -B build -G Ninja -DBUILD_TESTING=ON
cmake --build build -j$(nproc)
./build/smaxplus
```

`SMAXPLUS_BUILD_VERSION` can override the version label used by the About dialog, `--version`, and MCP; it must match `^[A-Za-z0-9][A-Za-z0-9._+-]*$`. Builds default to the project version in `CMakeLists.txt`. On Linux the configure step probes compiler flags that avoid ELF COPY relocations so binaries remain portable across Qt6 distributions. On Windows the executable is built as a GUI application.

Lua 5.4.9 is bundled as the static `smaxplus_lua` target so no system Lua package or network access is required. `cmake/BundleLua.cmake` prefers the vendored `third_party/lua-5.4.9/src` tree, accepts `-DSMAX_LUA_SOURCE_DIR=/path/to/lua` for another extracted tree, and falls back to FetchContent from lua.org only if the vendored sources are removed. `LUA_USE_POSIX` is enabled on Unix without readline.

## CMake Structure and Resources

The root build creates the static `smaxplus_core` library from all non-`main.cpp` application, engine, math, and MCP sources, then links tests against it. The `smaxplus` executable links `smaxplus_core` and QuickDialogs2. QML and JavaScript files listed in `SMAX_QML_FILES` are given `QT_RESOURCE_ALIAS` names and added through `qt_add_qml_module` with URI `dk.insanitysmp.smaxplus`, version 1.0, and resource prefix `/qt/qml`; the application icon is also a resource. Install rules place the executable, desktop file, metainfo, MIME package, and scalable icon in standard `GNUInstallDirs` locations. `BUILD_TESTING` enables the `tests/` subdirectory and QtTest.

## Automated Tests

Tests are CTest/QtTest executables under `tests/`. `smax_add_test(target source)` creates an executable, links it privately against `smaxplus_core` and `Qt6::Test`, and registers a same-named CTest test. QML suites additionally call `smax_attach_qml_resources`, which compiles all `SMAX_QML_FILES` into that test binary with prefix `/qt/qml/dk/insanitysmp/smaxplus` and defines `SMAXPLUS_QML_URL`; compiling resources per test avoids linker dead-stripping on MinGW/Windows, and Windows tests set `QT_FORCE_STDERR_LOGGING=1`.

There are 29 registered suites spanning LaTeX parsing/rendering and engines, Gnuplot, notebook I/O and recovery, Maxima sessions and reference, undo, MCP protocol/tools/bridge, cell and symbol models, Lua runtime/syntax/linting/LSP/cell files, settings, tool installation, notebook documents, interactive math, pages, plot toolbar, QML cells, QML dock views, and the QML application. `tests/QmlTestHelper.h` registers QML types, provides localized context and test `AppSettings`/`Workspace`/`McpServer` properties, waits for components to load, and creates QML objects for suites. Tests touching KConfig call `QStandardPaths::setTestModeEnabled(true)`; suites requiring Maxima, Gnuplot, or LaTeX locate the executable with `QStandardPaths::findExecutable()` and `QSKIP` when unavailable. Linux also defines an opt-in `bench_performance` target excluded from normal builds and CI.

Run the suite headless:

```bash
QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure
```

For the offscreen startup smoke test, `timeout 3 ./build/smaxplus` should be terminated by the timeout with exit code 124 after creating a private runtime directory:

```bash
XDG_RUNTIME_DIR=/tmp/xdg-runtime QT_QPA_PLATFORM=offscreen bash -c '
  mkdir -p "$XDG_RUNTIME_DIR" && chmod 700 "$XDG_RUNTIME_DIR"
  timeout 3 ./build/smaxplus
  test $? -eq 124
'
```

## CI and Packaging

GitHub Actions has three build pipelines plus a separate OpenWiki update workflow. `pr-test.yml` runs on pull requests and manual dispatch, builds Release configuration on Ubuntu 26.04 with Ninja and ccache and on Windows UCRT64 with MSYS2, runs CTest, and runs the Linux offscreen startup smoke test. `main-build.yml` runs on pushes to `main` (for source/build-related paths) and manual dispatch; it tests, verifies the version and absence of Linux ELF COPY relocations, runs the smoke test, installs into a staging directory, creates versioned Linux `.tar.gz` and Windows `.zip` archives with SHA-256 files, and uploads `smaxplus-linux-x86_64` and `smaxplus-windows-x86_64` artifacts. `release.yml` runs on published releases or manual dispatch, builds and tests versioned packages, uploads them as workflow artifacts, and a publish job attaches them to the GitHub Release.

The composite actions `setup-linux` and `setup-windows` centralize dependency installation and caching. Linux uses Ubuntu APT with ccache and installs Qt6/KF6, Maxima, Gnuplot, and build tools; Windows uses MSYS2 UCRT64 packages, Defender exclusions, and ccache. Release builds disable saving ccache.
