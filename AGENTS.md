# AGENTS.md

See `CONTRIBUTING.md` for contribution guidelines, `docs/developer/BUILDING.md` for build/run commands, and `docs/developer/ARCHITECTURE.md` for architecture, CI, and cross-platform details.

## Workflow & Guidelines

- **Contributing**: Read and follow `CONTRIBUTING.md`.
- **Verify First**: User suggestions may sometimes be incorrect—verify the underlying problem first, and ask before diverging from specific user instructions.
- **Git & GitHub**: Do not write to or modify anything on GitHub without user approval. Do not co-author commits.
- **Documentation**: Read relevant documentation (`docs/`, `README.md`, `src/qml/GuidePage.qml`, etc.) before making changes, and update it afterward whenever adding, changing, or removing user-facing features, settings, shortcuts, or architectural subsystems.
- **User-Facing Copy & i18n**: Wrap all user-facing strings in `i18n()` / `i18nc()`, and avoid excessive technical jargon.

## Project Skills

Repo-local agent skills live in `.agents/skills/` and are only available in this repository. They are vendored from [`theqtcompanyrnd/agent-skills`](https://github.com/theqtcompanyrnd/agent-skills): `qt-qml`, `qt-qml-review`, `qt-qml-test`, `qt-qml-test-run`, `qt-qml-profiler`, `qt-qml-docs`, `qt-cpp-review`, `qt-cpp-docs`, `qt-cmake-project`, and `qt-ui-design`.

- Refresh one with `npx skills add theqtcompanyrnd/agent-skills@<skill> -a opencode` from the repo root.
- General workflow skills (`code-review`, `to-spec`, `to-tickets`, `implement`, `tdd`, `domain-modeling`, `grilling`, etc.) are installed globally and are deliberately not tracked here.
- `qt-canvas2d` (Qt 6.12+) and `qt-widgets-to-quick` are excluded because the project targets Qt 6.6 and uses no QtWidgets.

## Verification

All changes made by OpenAI GPT 6.3 Astra must be audited by literally any other model before merging. No other model requires this audit step.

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

## Technical Gotchas

- **CMake / QML**: Add non-`main.cpp` C++ files to `smaxplus_core` so test targets link them. Add QML files to `SMAX_QML_FILES` (not directly to `qt_add_qml_module`) so the `QT_RESOURCE_ALIAS` loop exposes them at the module root.
- **Maxima manual lookups (ECL)**: Non-interactive `describe()` calls in `MaximaReference` must bind `*standard-input*` and `*query-io*` to in-memory string streams via `--batch-string` instead of piping stdin—ECL's `clear-input` flushes buffered OS pipe input and triggers EOF.
- **Dock views**: Adding or renaming a view requires updating `AppSettings::allKnownViews()`, `DockPanel.qml`, `Main.qml`, and `tests/tst_notebookio.cpp`. In QML helpers like `isViewCurrentlyShown()`, explicitly read the reactive `AppSettings` properties so bindings re-evaluate on `panelLayoutChanged`.
- **Tests**:
  - Register new suites with `smax_add_test()` in `tests/CMakeLists.txt`.
  - Windows CI does not install `maxima`: check `QStandardPaths::findExecutable("maxima")` and `QSKIP(...)` when absent.
  - Isolate tests touching `AppSettings`/KConfig with `QStandardPaths::setTestModeEnabled(true)`.

## Code Style

- **C++20 / Qt**: `#pragma once`, `Q_SIGNALS` / `Q_SLOTS` (not `signals` / `slots`), `QStringLiteral(...)`, `m_` member prefix. Keep pure parsing/formatting/script-building helpers `static` so they can be tested without spawning processes.
- **QML**: Qt 6 versionless imports with `import QtQuick.Controls as Controls` and `import org.kde.kirigami as Kirigami`.

## New features

When asked to implement new features:
- begin by reviewing existing relevant code and tests
- write comprehensive tests first (expecting that these will initially fail)
- and then iterate on the implementation until the tests pass.
- tests should account for both Linux and windows. 
