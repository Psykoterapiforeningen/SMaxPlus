---
title: MCP Server
type: "Reference"
openwiki_generated: true
verified:
  - by: openwiki/0.9.0
    at: 2026-12-16T10:12:01.383Z
sources:
  - id: openwiki-source-3a574f4a76b02bfa788fe795
    resource: repo://src/app/CellModel.cpp
  - id: openwiki-source-421e7c030f5b9b5ab2a8ad30
    resource: repo://src/app/NotebookDocument.cpp
  - id: openwiki-source-d364d949938a433276255c32
    resource: repo://src/main.cpp
  - id: openwiki-source-d0dab0de6369ab36b94bba09
    resource: repo://src/mcp/McpBridge.cpp
  - id: openwiki-source-b51c587877d7784e80e767dd
    resource: repo://src/mcp/McpBridge.h
  - id: openwiki-source-a61f32dc0215f1f85fe7e9aa
    resource: repo://src/mcp/McpProtocol.cpp
  - id: openwiki-source-ca07e247116c5603ddde2d6e
    resource: repo://src/mcp/McpProtocol.h
  - id: openwiki-source-7455bccc801af2d364cc74c1
    resource: repo://src/mcp/McpServer.cpp
  - id: openwiki-source-3bd202d39f1efa24d74df345
    resource: repo://src/mcp/McpServer.h
  - id: openwiki-source-8a8f0a29f69fef834219cbac
    resource: repo://src/mcp/McpTools.cpp
  - id: openwiki-source-2f2e246962fc7889a3bc8873
    resource: repo://src/mcp/McpTools.h
  - id: openwiki-source-38af25effa1cea8600ff0f9a
    resource: repo://src/qml/Main.qml
  - id: openwiki-source-23f4faeb55be0bc48509a619
    resource: repo://src/qml/SettingsDialog.qml
  - id: openwiki-source-7b9d0cce9c44d2f72d8f1c32
    resource: repo://tests/tst_mcpbridge.cpp
  - id: openwiki-source-3e7a1bd0e8a2365cef3e05a8
    resource: repo://tests/tst_mcpprotocol.cpp
  - id: openwiki-source-1fb4a0ebda0927d25d112cb7
    resource: repo://tests/tst_mcptools.cpp
generated: { by: "pi", at: "2026-12-16T10:12:01.383Z" }
---

The application ships an optional Model Context Protocol (MCP) server that lets local MCP clients inspect and edit notebooks, evaluate cells, manage plots, and read application settings. The server runs inside the Qt GUI process so all tools operate on the same documents and UI state the user sees.

## Starting and Connecting

The server is off by default. Enable it from Settings (`MCP/Enabled`) or launch the application with `--mcp`; the `--mcp-socket <name>` option selects an explicit socket name and `--mcp-no-launch` prevents auto-launching the GUI from the CLI bridge. The Settings dialog shows connection status and a ready-to-copy JSON client configuration snippet under `mcpServers`, with command set to the SMaxPlus executable and argument `--mcp`.

On Linux/macOS the server listens on a local Unix domain socket in the user runtime directory; the default socket name is derived from the user name (`dk.insanitysmp.smaxplus.mcp-<user>`), sanitized to `[A-Za-z0-9_-]` and truncated to 48 characters. Only one client may connect at a time. If the socket is already served by another window, the second instance reports that the MCP server is already active rather than taking over; stale socket files are removed before listening.

Clients normally use the `smaxplus --mcp` bridge rather than speaking to the socket directly. The bridge checks `MCP/Enabled` in the user's `smaxplusrc`, starts or attaches to the GUI, waits for the socket to become available, forwards newline-delimited JSON-RPC between stdin/stdout and the socket, and resets its connection if the server goes away. The `--mcp-no-launch` flag lets a caller run the bridge without launching a GUI.

## Protocol

The MCP transport uses newline-delimited JSON-RPC 2.0 over the socket. Clients send requests and notifications; the server replies with JSON-RPC responses and may push `notifications/tools/list_changed` when tools become available or unavailable.

The implementation negotiates protocol versions `2025-06-18`, `2025-03-26`, and `2024-11-05`, defaulting to `2025-03-26`. `initialize` returns the negotiated protocol version, `tools` capability with `listChanged: true`, and server information (`smaxplus`, title `SMaxPlus`). The `notifications/initialized` notification marks the session ready. Supported requests are `ping`, `tools/list`, and `tools/call`; unknown methods return JSON-RPC `-32601` and malformed requests return the standard parse/invalid-request/invalid-params/internal error codes. Disconnecting resets the session state so the next client starts uninitialized.

## Tools

With permission to change settings, the server registers 42 tools; when `MCP/AllowSettingsChanges` is off, `update_settings` is omitted and 41 tools are listed. Tool results use MCP content blocks: a compact JSON text block mirrors structured content, and errors set `isError: true` with a human-readable message. Cell, page, and notebook identifiers are stable UUID strings without braces.

Tool categories include:

- **Workspace and notebooks**: list, inspect, create, open, save, save-as, close, activate, and update notebook configuration.
- **Pages**: list, add, rename, delete, move, select, and move cells between pages.
- **Cells**: list, get, add, update, delete, move, undo, and redo. Add supports Math, Plot, Markdown, LaTeX, Lua, and Image cells.
- **Evaluation and session**: evaluate a cell, evaluate all cells, evaluate an expression, interrupt or restart Maxima, clear outputs, read session state and symbols, and look up Maxima reference documentation.
- **Plots**: render a plot cell and zoom, pan, rotate, or reset a dedicated plot cell.
- **Export and settings**: export notebooks or plots, read settings, and update permitted settings.

Long-running operations are asynchronous. Evaluate and plot tools complete when the relevant signal fires or their timeout expires; a timeout returns `timed_out: true` and `still_running: true` instead of hanging. The default timeout is 30 seconds and callers may request 100 ms to 600,000 ms. Plot results include metadata and a base64 PNG rendered from the generated SVG; plot view controls only apply to dedicated Plot cells.

The server enforces safety checks on mutating tools: file paths must be absolute, overwrite is refused unless `overwrite: true`, dirty notebooks cannot be closed without `discard_changes: true`, and executable-path settings plus the MCP enable/allow-settings switches cannot be changed through `update_settings`. Settings updates are also disabled unless the user has enabled `MCP/AllowSettingsChanges`.

## Implementation and Tests

The server and protocol live in `src/mcp/`. `McpBridge` provides the CLI bridge and socket forwarding; `McpServer` owns the local socket and client lifecycle; `McpProtocol` parses JSON-RPC and negotiates capabilities; `McpTools` registers and dispatches all tools against `WorkspaceManager`, `NotebookDocument`, and `MaximaReference`. The Settings dialog and main window expose enable/status controls and client configuration.

Tests cover the bridge, protocol, and tools separately. Bridge tests use a unique socket name in test mode and exercise round trips, large multiline messages, connection conflicts, extra-client rejection, disconnect cleanup, and the blocking-stdin teardown race. Protocol tests cover initialization, ping, tool-list change notifications, malformed requests, and safety guard rails. Tool tests cover workspace and cell CRUD, pages, undo, settings, evaluation concurrency and interruption, plots, exports, symbol lookup, and tool registry counts. Tests that need Maxima or Gnuplot skip when those executables are absent.
