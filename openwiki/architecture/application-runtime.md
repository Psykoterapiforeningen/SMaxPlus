---
type: architecture
title: Application Runtime and Workspace Orchestration
description: How SMaxPlus boots either the GUI or the MCP stdio bridge, constructs shared services, and orchestrates notebooks through WorkspaceManager.
tags: [architecture, startup, workspace, qml, mcp]
verified:
  - by: openwiki/0.9.0
    at: 2026-12-16T10:12:01.383Z
sources:
  - id: openwiki-source-eadc21ac16c630d1d1e28fae
    resource: repo://src/app/WorkspaceManager.cpp
  - id: openwiki-source-d364d949938a433276255c32
    resource: repo://src/main.cpp
  - id: openwiki-source-7455bccc801af2d364cc74c1
    resource: repo://src/mcp/McpServer.cpp
  - id: openwiki-source-7870e8338c446a0d085000d1
    resource: repo://tests/tst_qml_app.cpp
generated: { by: "pi", at: "2026-12-16T10:12:01.383Z" }
---

# Application Runtime and Workspace Orchestration

## Process bootstrap and two startup paths

`main()` deliberately branches before creating a GUI application. It scans the raw command line for `--mcp` (plus `--mcp-socket` and `--mcp-no-launch`); when found, it creates a lightweight `QCoreApplication` and returns `McpBridge::run(...)`, avoiding KDE Breeze, QML, and GUI initialization. Otherwise it initializes `KIconTheme`, creates the `QApplication`, sets the localized application domain, and configures `KAboutData`.

The GUI path constructs the long-lived services as stack objects in dependency order:

1. `AppSettings settings` — persistent configuration and tool paths.
2. `ToolInstaller toolInstaller(settings)` — Maxima/Gnuplot installation workflows.
3. `MaximaReference maximaRef` — manual lookup, kept in sync with `AppSettings::toolStatusChanged`.
4. `WorkspaceManager workspace(&settings)` — tab/document orchestration.
5. `McpServer mcpServer(&workspace, &settings, &maximaRef)` — local MCP endpoint for the GUI.

Before opening notebooks, `WorkspaceManager::startRecovery` is pointed at the per-user `AppLocalDataLocation/recovery` directory and `LuaCellFileStore::sweepStale` removes directories left by dead Lua cell-file sessions. Positional `.smax` arguments are opened as URLs; if none open, a welcome notebook is created.

## QML engine and exposed services

The runtime registers `MathFormulaItem` as a creatable QML type and registers `CellModel`, `PageModel`, `OutlineModel`, and `NotebookDocument` as uncreatable types owned by the C++ layer. It also creates `QQmlApplicationEngine`, prefers a bundled `qml/` import directory when present, resolves the Quick Controls style (`org.kde.desktop` Breeze or Fusion), and applies the configured color scheme.

The root QML context receives `AppSettings`, `ToolInstaller`, `Workspace`, `MaximaRef`, `McpServer`, and `AboutData` as context properties. `Main.qml` is then loaded from the `dk.insanitysmp.smaxplus` module. This keeps QML declarative while C++ objects remain the single owners of document state, settings, and process lifecycles. A failed object creation exits the application with `-1`.

## WorkspaceManager responsibilities

`WorkspaceManager` owns the open-document list, the active tab, recovery tracking, inspector selection, notifications, reference-request state, and export/plot background jobs. It exposes both QML-invokable methods and a programmatic API used by MCP and tests (`createNotebook`, `openNotebookFile`, `saveNotebook`, `exportNotebook`, `exportNotebookAsync`, `closeDocument`, and document lookup by ID).

When a document is attached, `WorkspaceManager` starts tracking it with `NotebookRecovery` and connects document signals:

- `helpLookupRequested` forwards to `openReference`.
- `notificationRequested` forwards to the shared notification banner state.
- `activePageChanged` and `contentModified` refresh inspector state while resolving the inspected cell's row across pages, so the inspector follows a cell even after it moves pages.

Destruction waits for outstanding `QFutureWatcherBase` jobs (such as background exports and plot copies) and disconnects their signals, preventing callbacks into a destroyed workspace.

## Export and recovery orchestration

Synchronous and asynchronous notebook exports share path reservation and snapshotting. For `md` and `tex`, an `*_assets` directory is reserved alongside the target file; a pending-path set rejects overlapping exports to the same path. Async exports copy an `ExportSnapshot` and run `writeNotebookExport` via `QtConcurrent::run`, then report completion through the notification system and an optional callback. Plot exports and clipboard plot rendering use the same watcher pattern.

Recovery is delegated to `NotebookRecovery`: the workspace forwards start, autosave, finish, discard, and recovers entries by loading a serialized notebook and adding it back as an unsaved document.

## MCP server wiring

`McpServer` is constructed eagerly with the workspace, settings, and reference services, but starts listening only when `AppSettings` enables MCP. It reacts to `mcpSettingsChanged`, checks whether another instance already owns the socket before listening, and tears down on destruction. The stdio bridge path in `main()` uses the same server naming convention and is covered separately in the MCP integration page.

## Verification

`tests/tst_qml_app.cpp` instantiates real `WorkspaceManager`, `AppSettings`, and `Main.qml` under an offscreen QML test harness to exercise window-level integration, recovery prompts, settings dialogs, and slider playback. MCP wiring has dedicated protocol, server/bridge, and tool tests; persistence and recovery behavior is covered by `tst_recovery` and notebook I/O tests.
