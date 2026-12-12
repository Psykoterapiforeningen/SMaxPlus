# AGENTS.md

See `docs/developer/BUILDING.md` for build/run commands and `docs/developer/ARCHITECTURE.md` for architecture, CI, and cross-platform details.

## Verification

Run tests headless:

```bash
QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure
```

After editing `src/main.cpp`, QML files, or QML-exposed C++ APIs, run the offscreen QML startup smoke test (exit code `124` from `timeout` means clean startup):

```bash
XDG_RUNTIME_DIR=/tmp/xdg-runtime QT_QPA_PLATFORM=offscreen bash -c '
  mkdir -p "$XDG_RUNTIME_DIR" && chmod 700 "$XDG_RUNTIME_DIR"
  timeout 3 ./build/smaxplus
  test $? -eq 124
'
```

## Project-Specific Rules & Gotchas

- Make sure to read CONTRIBUTING.md
- **Documentation**: ALWAYS read the relevant documentation (`docs/`, `README.md`, `src/qml/GuidePage.qml`, etc.) before making changes, and ALWAYS update or write documentation after making changes. Keep `README.md`, `docs/developer/ARCHITECTURE.md`, `docs/developer/BUILDING.md`, and the built-in `src/qml/GuidePage.qml` updated whenever adding, changing, or removing user-facing features, settings, shortcuts, or architectural subsystems.
- **CMake / QML**: Add non-`main.cpp` C++ files to `smaxplus_core` (so test targets link them). Add QML files to `SMAX_QML_FILES` rather than directly to `qt_add_qml_module` so the `QT_RESOURCE_ALIAS` loop exposes them at the module root.
- **Maxima manual lookups (ECL)**: Non-interactive `describe()` calls in `MaximaReference` must bind `*standard-input*` and `*query-io*` to in-memory string streams via `--batch-string` instead of piping stdin—ECL's `clear-input` flushes buffered OS pipe input and triggers EOF.
- **Dock views**: Adding or renaming a view requires updating `AppSettings::allKnownViews()`, `DockPanel.qml`, `Main.qml`, and `tests/tst_notebookio.cpp`. In QML helpers like `isViewCurrentlyShown()`, explicitly read the reactive `AppSettings` properties so bindings re-evaluate on `panelLayoutChanged`.
- **i18n**: Wrap all user-facing strings in `i18n()` / `i18nc()`.
- Don't write or change anything on GitHub without user approval
- Avoid user-facing excessive technical jargon.
- **Contributing** Follow the guidelines in `CONTRIBUTING.md`.
- Agents should not coauthor commits.
- User suggestions may sometimes be incorrect, so please first verify the problem itself. Ask before diverging from specific user instructions.
- **Tests**:
  - Register new suites with `smax_add_test()` in `tests/CMakeLists.txt`.
  - Windows CI does not install `maxima`: check `QStandardPaths::findExecutable("maxima")` and `QSKIP(...)` when absent.
  - Isolate tests touching `AppSettings`/KConfig with `QStandardPaths::setTestModeEnabled(true)`.

## Code Style

- **C++20 / Qt**: `#pragma once`, `Q_SIGNALS` / `Q_SLOTS` (not `signals` / `slots`), `QStringLiteral(...)`, `m_` member prefix. Keep pure parsing/formatting/script-building helpers `static` so they can be tested without spawning processes.
- **QML**: Qt 6 versionless imports with `import QtQuick.Controls as Controls` and `import org.kde.kirigami as Kirigami`.
