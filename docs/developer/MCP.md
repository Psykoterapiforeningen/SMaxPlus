# Embedded MCP Server (`src/mcp/`)

SMaxPlus can expose an opt-in **Model Context Protocol (MCP)** server directly inside the
running GUI process. It speaks JSON-RPC 2.0 over newline-delimited JSON (NDJSON), offers
**tools only** (no resources, prompts, or sampling), and mutates the same live
`WorkspaceManager` / `NotebookDocument` objects that the QML UI uses. An agent connected to
it sees and edits the user's open notebooks immediately.

This document describes the four classes in [`../../src/mcp/`](../../src/mcp/), the CLI and
settings that enable them, the transport, the protocol surface, the complete tool catalog,
and the guardrails. For subsystem context see [ARCHITECTURE.md](ARCHITECTURE.md) §6; for
build targets see [BUILDING.md](BUILDING.md); for term definitions see the
[Glossary](../GLOSSARY.md) §11. Settings keys, clamps, and tool resolution are documented in
[SETTINGS.md](SETTINGS.md) and are not repeated here. Notebook/cell identity is defined in
[DATA_MODEL.md](DATA_MODEL.md) and [WORKSPACE.md](WORKSPACE.md); report and plot export are
covered in [EXPORT.md](EXPORT.md) and [GNUPLOT_ENGINE.md](GNUPLOT_ENGINE.md).

Authoritative sources:

- [`../../src/mcp/McpBridge.h`](../../src/mcp/McpBridge.h) / [`../../src/mcp/McpBridge.cpp`](../../src/mcp/McpBridge.cpp)
- [`../../src/mcp/McpServer.h`](../../src/mcp/McpServer.h) / [`../../src/mcp/McpServer.cpp`](../../src/mcp/McpServer.cpp)
- [`../../src/mcp/McpProtocol.h`](../../src/mcp/McpProtocol.h) / [`../../src/mcp/McpProtocol.cpp`](../../src/mcp/McpProtocol.cpp)
- [`../../src/mcp/McpTools.h`](../../src/mcp/McpTools.h) / [`../../src/mcp/McpTools.cpp`](../../src/mcp/McpTools.cpp)
- [`../../src/main.cpp`](../../src/main.cpp) — early `--mcp` detection and process wiring
- [`../../src/app/AppSettings.h`](../../src/app/AppSettings.h) — `mcpEnabled`, `mcpAllowSettingsChanges`
- [`../../src/qml/SettingsDialog.qml`](../../src/qml/SettingsDialog.qml) — the **AI / MCP Server** settings section
- [`../../src/qml/Main.qml`](../../src/qml/Main.qml) — the MCP status indicator
- [`../../tests/tst_mcpprotocol.cpp`](../../tests/tst_mcpprotocol.cpp),
  [`../../tests/tst_mcptools.cpp`](../../tests/tst_mcptools.cpp),
  [`../../tests/tst_mcpbridge.cpp`](../../tests/tst_mcpbridge.cpp)

All four sources compile into the `smaxplus_core` static library (`CMakeLists.txt`,
`add_library(smaxplus_core STATIC ...)`), which is linked by both the `smaxplus` executable
and the three MCP test targets (`tests/CMakeLists.txt`).

---

## 1. Purpose & Responsibility

| Component | Responsibility | Not responsible for |
| --- | --- | --- |
| `McpBridge` | Stdio ↔ local-socket relay run by `smaxplus --mcp` on a bare `QCoreApplication`; optionally launches the GUI and retries for up to 15 s. | Parsing JSON-RPC, validating requests, knowing about notebooks. |
| `McpServer` | Owns the `QLocalServer`, the one-client slot, the NDJSON read buffer, and the status/config strings exposed to QML; starts/stops from `AppSettings::mcpEnabled`. | Tool semantics; protocol dispatch. |
| `McpProtocol` | Transport-free JSON-RPC 2.0 dispatcher: `initialize`, `notifications/initialized`, `ping`, `tools/list`, `tools/call`; error frames; `tools/list_changed` notifications; per-connection session generation. | Executing tools. |
| `McpTools` | Registry of 42 tools; argument validation; serialization; asynchronous waits for Maxima/Gnuplot/LaTeX; page and cell resolution; settings and reference access. | Transport, framing, connection lifecycle. |

Process shape:

```text
MCP client ──stdio (NDJSON)──> smaxplus --mcp (McpBridge, QCoreApplication)
                                          │ QLocalSocket
                                          ▼
                             GUI process: McpServer (QLocalServer)
                                          │
                                   McpProtocol (JSON-RPC)
                                          │
                              McpTools → WorkspaceManager / NotebookDocument
                                        → AppSettings / MaximaReference
```

`main.cpp` builds the GUI objects once and hands pointers to `McpServer`; the bridge never
links a second workspace. There is no network listener, no HTTP transport, and no
authentication beyond filesystem socket permissions (see §3.11).

---

## 2. Command Line, Socket, and Settings

### 2.1 Flags

`main.cpp` scans `argv` **before** constructing any Qt application, so `--mcp` never
initializes Qt GUI, KDE Breeze, or QML.

| Flag | Parsed by | Default | Behavior |
| --- | --- | --- | --- |
| `--mcp` | Manual early scan and `QCommandLineParser` (help text only) | off | Run `McpBridge` instead of the GUI. The process exits with the bridge's return code. |
| `--mcp-socket <name>` | Manual early scan only; **not** listed in `--help` | `McpServer::defaultSocketName()` | Overrides the local socket name. The scanner consumes the next argv token unconditionally. |
| `--mcp-no-launch` | Manual early scan only; **not** listed in `--help` | off | Passes launch timeout `0`, so the bridge never auto-launches the GUI (it still tries to connect). |
| `[files...]` | `QCommandLineParser` | — | Ignored in `--mcp` mode; in GUI mode each is a `.smax` file opened at startup. |

Exact wiring ([`../../src/main.cpp`](../../src/main.cpp)):

```cpp
if (mcpMode) {
    QCoreApplication app(argc, argv);
    const int timeoutMs = mcpNoLaunch ? 0 : McpBridge::DefaultLaunchTimeoutMs;
    return McpBridge::run(mcpSocketOverride, QCoreApplication::applicationFilePath(), timeoutMs);
}
```

Consequences:

- In `--mcp` mode the `QCommandLineParser` is never run, so `--help`, `--version`, and KDE
  about-data options are not handled by the bridge.
- The GUI executable launched by the bridge receives **no arguments**
  (`QProcess::startDetached(guiExecutable, QStringList())`); it starts normally and creates
  its usual Welcome Notebook.
- `--mcp-socket` and `--mcp-no-launch` are consumed by the early scan, but they are not
  registered with `QCommandLineParser`. In a normal GUI launch (no `--mcp`) they are unknown
  options and `parser.process()` rejects them with an error; they are meaningful only in
  `--mcp` mode, where the parser never runs.

### 2.2 Socket naming

`McpServer::defaultSocketName()` returns:

```text
dk.insanitysmp.smaxplus.mcp-<user-token>
```

`<user-token>` is derived in `McpServer.cpp`:

1. `USER`, else `USERNAME`, else the literal `default`.
2. Every character outside `[A-Za-z0-9_-]` becomes `_`.
3. Truncated to 48 characters.

On Linux/macOS this is a Unix domain socket managed by `QLocalServer`; on Windows it is a
named pipe (class comment in [`../../src/mcp/McpServer.h`](../../src/mcp/McpServer.h)).
`--mcp-socket` overrides the name on **both** sides only when the same override is given to
the bridge and the GUI — the GUI's own listener name comes from `McpServer`'s constructor
argument (defaulting to the per-user name). The production GUI in `main.cpp` always uses the
per-user default, so a custom socket is mainly useful for tests and embedders that construct
`McpServer` with an explicit name (the test suites do this).

`start()` calls `QLocalServer::removeServer(name)` before listening, which cleans up a stale
socket from a crashed instance. `setSocketOptions(QLocalServer::UserAccessOption)` restricts
access to the same user.

### 2.3 Auto-launch

`McpBridge::connectToServer()`:

1. Tries `connectToServer(target)` and `waitForConnected(250)`; success returns immediately.
2. Reads **`smaxplusrc`** directly (`KConfig(QStringLiteral("smaxplusrc"))`, group `MCP`, key
   `Enabled`, default `false`), because the bridge runs before the GUI sets the KDE
   application name.
3. If enabled, a GUI executable is known, `launchTimeoutMs > 0`, and
   `QProcess::startDetached` succeeds, it retries every 150 ms (each attempt waits up to
   250 ms) until `launchTimeoutMs` elapses. `McpBridge::DefaultLaunchTimeoutMs` is **15000 ms**.
4. Otherwise it fills `errorOut` with:
   `SMaxPlus MCP server is not running. Enable the MCP server in SMaxPlus Settings (Settings -> AI / MCP) and try again.`

The bridge therefore **never bypasses the Settings opt-in**: with MCP disabled it will not
launch the GUI and cannot connect.

### 2.4 Settings opt-in and server lifecycle

| Setting | KConfig | Default | Effect |
| --- | --- | --- | --- |
| `mcpEnabled` | `[MCP] Enabled` | `false` | `McpServer` listens only while true. Setting it persists immediately. |
| `mcpAllowSettingsChanges` | `[MCP] AllowSettingsChanges` | `false` | Publishes `update_settings` in `tools/list` and permits it. Both toggles and all executable paths stay read-only to MCP. |

See [SETTINGS.md](SETTINGS.md) §5.5 for the storage details.

Lifecycle:

1. `McpServer` is constructed in `main.cpp` after `WorkspaceManager`, with pointers to the
   workspace, settings, and `MaximaReference`.
2. The constructor connects `AppSettings::mcpSettingsChanged → syncWithSettings()` and calls
   `syncWithSettings()` once, so a server enabled before launch starts during startup.
3. `syncWithSettings()` starts the server if `mcpEnabled` and not already listening, and stops
   it otherwise. It is a no-op when the settings pointer is null.
4. `stop()` (destructor, or when `mcpEnabled` becomes false) drops the client socket, clears
   the read buffer and client name, calls `McpProtocol::resetSession()`, closes the listener,
   and sets the status text to `Disabled`. A plain client disconnect uses
   `handleClientDisconnected()` and keeps the listener open.
5. A client disconnect keeps the listener open: status returns to
   `Listening (no client connected)`.
6. If another SMaxPlus window already serves the socket, `start()` probes it for 150 ms and
   refuses with status `MCP server already active in another window`. This check runs only on
   start attempts (settings change or process start), not on a timer; a later hand-over
   requires another settings change or a restart. `[NEEDS REVIEW: confirm that no automatic
   takeover after the other window exits is intended.]`

### 2.5 Status surface

`McpServer` exposes read-only QML properties (all `NOTIFY statusChanged` except the two
`CONSTANT` ones): `listening`, `clientConnected`, `clientName`, `socketName`,
`statusText`, `clientConfigSnippet`. `main.cpp` exposes the object as the root context
property `McpServer` ([`../../src/main.cpp`](../../src/main.cpp)). The tab strip shows a
focusable indicator when `AppSettings.mcpEnabled`
([`../../src/qml/Main.qml`](../../src/qml/Main.qml)): green when a client is connected, blue
while listening, red otherwise. The Settings dialog shows the same `statusText` and the
client configuration snippet ([`../../src/qml/SettingsDialog.qml`](../../src/qml/SettingsDialog.qml)).

Status strings produced by `McpServer.cpp`:

| Condition | `statusText` |
| --- | --- |
| Disabled / stopped | `Disabled` |
| Listening, no client | `Listening (no client connected)` |
| Client accepted (before `initialize`) | `Connected (MCP client)` |
| Client identified by `initialize` | `Connected (<name> <version>)` or `Connected (<name>)` |
| Socket held by another window | `MCP server already active in another window` |
| Listen failure | `Failed to listen: <QLocalServer::errorString()>` |

`setStatusText()` emits `statusChanged()` even when the text is unchanged (it returns after
emitting in the equal case), so QML re-reads the property on every call.

---

## 3. Public API

### 3.1 `McpBridge` — stdio relay

```cpp
class McpBridge
{
public:
    static constexpr int DefaultLaunchTimeoutMs = 15000;

    static bool connectToServer(QLocalSocket *socket,
                                const QString &socketName,
                                const QString &guiExecutable,
                                int launchTimeoutMs = DefaultLaunchTimeoutMs,
                                QString *errorOut = nullptr);

    static int run(const QString &socketName = QString(),
                   const QString &guiExecutable = QString(),
                   int launchTimeoutMs = DefaultLaunchTimeoutMs);

    static int runWithInput(std::istream &input,
                            const QString &socketName = QString(),
                            const QString &guiExecutable = QString(),
                            int launchTimeoutMs = DefaultLaunchTimeoutMs);
};
```

| Member | Parameters | Returns | Behavior |
| --- | --- | --- | --- |
| `connectToServer` | `socket` (non-null), `socketName` (empty → default name), `guiExecutable` (empty → `QCoreApplication::applicationFilePath()`; used only for launch), `launchTimeoutMs` (default 15000; `0` disables launch), `errorOut` (optional, may be null) | `true` when connected | Connects, optionally launches, retries as in §2.3. On failure sets `errorOut` (or `Invalid socket.` for a null socket). |
| `run` | Same defaults as above | `int` | On Windows switches stdin/stdout to binary mode, then delegates to `runWithInput(std::cin, ...)`. Returns `0` on clean shutdown, `1` if the server could not be reached. |
| `runWithInput` | `input` (any `std::istream`), plus the same parameters | `int` | Requires an existing `QCoreApplication`; otherwise prints an error to stderr and returns `1`. Runs the relay event loop until stdin EOF or socket disconnect. |

Relay semantics ([`../../src/mcp/McpBridge.cpp`](../../src/mcp/McpBridge.cpp)):

- A worker thread reads `std::getline` lines, strips a trailing `\r`, appends `\n`, and queues
  the write onto the GUI thread via `QMetaObject::invokeMethod(..., Qt::QueuedConnection)`.
- Socket → stdout is a raw byte relay: `readyRead` writes `socket.readAll()` to stdout and
  flushes. Multiple NDJSON frames may therefore arrive in one chunk, and the bridge does not
  parse or split responses.
- Socket disconnect sets the app to quit and flushes stdout.
- Stdin EOF disconnects the socket and quits.
- A `BridgeState` shared pointer plus a mutex lets a detached reader thread observe teardown
  without touching destroyed stack objects; if the server closed first, the reader is
  detached so a blocked `std::getline` cannot delay process exit. This exact race is covered
  by `tests/tst_mcpbridge.cpp::testServerDisconnectWhileStdinBlockedNoUseAfterFree`.

### 3.2 `McpServer` — local listener and connection lifecycle

```cpp
class McpServer : public QObject
{
    Q_OBJECT

    Q_PROPERTY(bool listening READ isListening NOTIFY statusChanged)
    Q_PROPERTY(bool clientConnected READ isClientConnected NOTIFY statusChanged)
    Q_PROPERTY(QString clientName READ clientName NOTIFY statusChanged)
    Q_PROPERTY(QString socketName READ socketName CONSTANT)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusChanged)
    Q_PROPERTY(QString clientConfigSnippet READ clientConfigSnippet CONSTANT)

public:
    McpServer(WorkspaceManager *workspace,
              AppSettings *settings,
              MaximaReference *reference = nullptr,
              const QString &socketName = QString(),
              QObject *parent = nullptr);
    ~McpServer() override;

    static QString defaultSocketName();

    bool isListening() const;
    bool isClientConnected() const;
    QString clientName() const;
    QString socketName() const;
    QString statusText() const;
    QString clientConfigSnippet() const;

    bool start();
    void stop();

    McpTools *tools();
    McpProtocol *protocol();

Q_SIGNALS:
    void statusChanged();
};
```

| Member | Returns | Behavior |
| --- | --- | --- |
| Constructor | — | Creates the owned `McpTools` (`m_tools`) and `McpProtocol` (`m_protocol`) by value, wires `newConnection`, `sendMessage`, and `clientIdentified`, then syncs with settings. |
| `defaultSocketName` | `QString` | Per-user name described in §2.2. |
| `start` | `bool` | Idempotent. Probes for another listener (150 ms), removes a stale server, sets `UserAccessOption`, listens. On success status `Listening (no client connected)`. |
| `stop` | — | Tears down client/read buffer/session and closes the listener; status `Disabled`. |
| `isListening` / `isClientConnected` | `bool` | `QLocalServer::isListening()` / `m_client != nullptr`. |
| `clientName` | `QString` | Last name reported by `initialize`, else empty. |
| `socketName` | `QString` | Name from the constructor or the per-user default. |
| `clientConfigSnippet` | `QString` | Indented JSON built from `QCoreApplication::applicationFilePath()` (or the literal `smaxplus` if empty) with `mcpServers → smaxplus → {args:["--mcp"], command:"<exe>"}`. `QJsonObject` key order puts `args` before `command`. |
| `tools` / `protocol` | pointers | Access to the owned objects (used by tests). |

Connection handling:

- **One active client.** Additional pending connections go to `rejectExtraClient()`, which
  reads until the first newline (or up to the 16 MiB cap) to recover the request `id`, then
  writes a JSON-RPC error frame with code **`-32000`** and message
  `Another MCP client is already connected to SMaxPlus.`, followed by `\n`, and disconnects.
  If the extra client stays silent, a single-shot 2 s timer sends the same error with
  `id: null` and closes. An already-unconnected extra socket is deleted silently.
- **Buffer cap.** `MaxBufferBytes = 16 * 1024 * 1024` (16 MiB). The server socket uses
  `setReadBufferSize(16 MiB + 1)`. If the accumulated line buffer grows past 16 MiB, the
  server clears it, stops reading, sends an `ErrorInvalidRequest` frame with message
  `Incoming message exceeded maximum size.` and disconnects the client.
- **Session reset.** Each accepted connection calls `McpProtocol::resetSession()`; so does
  each disconnect.
- **Disconnect.** `handleClientDisconnected()` clears client/buffer/name and restores the
  listening status. Pending async tool callbacks are dropped by the protocol's session
  generation check.

### 3.3 `McpProtocol` — JSON-RPC dispatcher

```cpp
class McpProtocol : public QObject
{
    Q_OBJECT

public:
    static constexpr const char *ProtocolVersion = "2025-03-26";
    static constexpr int ErrorParse = -32700;
    static constexpr int ErrorInvalidRequest = -32600;
    static constexpr int ErrorMethodNotFound = -32601;
    static constexpr int ErrorInvalidParams = -32602;
    static constexpr int ErrorInternal = -32603;

    explicit McpProtocol(McpTools *tools, QObject *parent = nullptr);

    void resetSession();
    bool isInitialized() const;
    QString clientName() const;
    void handleMessage(const QByteArray &rawMessage);

    static QByteArray makeErrorFrame(const QJsonValue &id, int code, const QString &message);

Q_SIGNALS:
    void sendMessage(const QByteArray &jsonBytes);
    void clientIdentified(const QString &name);
};
```

`handleMessage()` takes **one** frame without the framing newline, trims it, and dispatches.
Empty input is ignored. Output frames are compact UTF-8 JSON without a trailing newline; the
server adds the newline.

#### Requests and notifications

| Method | Kind | Handling |
| --- | --- | --- |
| `initialize` | request | Reads `protocolVersion` and `clientInfo.name` / `clientInfo.version`; stores `clientName` (`"<name> <version>"`, `"<name>"`, or `"MCP client"`) and emits `clientIdentified`. Returns `protocolVersion`, `capabilities.tools.listChanged = true`, `serverInfo {name:"smaxplus", title:"SMaxPlus", version:SMAXPLUS_VERSION}`, and a localized `instructions` string. |
| `notifications/initialized` | notification | Sets `m_initialized = true`. No reply. |
| `ping` | request | Returns an empty result object. |
| `tools/list` | request | Returns `{"tools": McpTools::listTools()}`. Not gated on initialization. |
| `tools/call` | request | Requires object `params`, a non-empty string `name`, a known/available tool, and optional object `arguments`; otherwise `-32602`. Calls the tool asynchronously and replies when its `Done` callback fires. |
| any other method | request | `-32601 Method not found: <method>`. |
| any other notification | notification | Ignored (for example `notifications/cancelled`). |
| response-shaped object | request-shaped | If a message has no `method` but has `result` or `error`, it is ignored (clients' responses are not processed). |

Handshake notes, grounded in the code:

- `tools/list` and `tools/call` are **not** rejected before `initialize`; the handshake state
  only controls whether `notifications/tools/list_changed` is emitted.
- `McpProtocol` emits `notifications/tools/list_changed` when `McpTools::toolsChanged`
  fires **and** `m_initialized` is true. `McpTools` re-emits `toolsChanged` from every
  `AppSettings::mcpSettingsChanged` (both MCP toggles); the one that actually changes the
  published list is `mcpAllowSettingsChanges`, which adds/removes `update_settings`.
- `resetSession()` clears `m_initialized` and the client name and increments
  `m_sessionGeneration`. Tool callbacks capture the generation and are silently dropped if
  the client disconnected before they completed.

#### Protocol version negotiation

`initialize` accepts the requested version when it is one of `2025-06-18`, `2025-03-26`, or
`2024-11-05`; anything else (including an empty value) falls back to `2025-03-26`
(`McpProtocol::ProtocolVersion`).

#### Error codes and messages

| Code | Constant | When | Exact message (English source string) |
| ---: | --- | --- | --- |
| `-32700` | `ErrorParse` | Body is not valid JSON (and not a single primitive) | `Parse error: <QJsonParseError::errorString()>` |
| `-32600` | `ErrorInvalidRequest` | Valid JSON but not an object or a single primitive; `id` not string/number/null; missing/wrong `jsonrpc`; missing `method` | `Invalid Request: expected an object.`, `Invalid Request: id must be a string, number, or null.`, `Invalid Request: missing or unsupported jsonrpc version.`, `Invalid Request: missing method.` |
| `-32601` | `ErrorMethodNotFound` | Unknown request method | `Method not found: <method>` |
| `-32602` | `ErrorInvalidParams` | Bad `tools/call` params: non-object params, empty `name`, unknown/unavailable tool, non-object `arguments` | `tools/call requires an object params.`, `tools/call requires a non-empty tool 'name'.`, `Unknown tool: <name>`, `tools/call 'arguments' must be an object.` |
| `-32603` | `ErrorInternal` | `tools/list` or `tools/call` with no tool registry | `Tool registry is not initialized.` |
| `-32000` | *(literal in `McpServer.cpp`, no constant)* | A second client connects while one is active | `Another MCP client is already connected to SMaxPlus.` |
| `-32600` | `ErrorInvalidRequest` | Incoming NDJSON exceeded 16 MiB | `Incoming message exceeded maximum size.` |

Tool-level failures are **not** JSON-RPC errors: they are `result.isError = true` with a text
content block (§3.8). Only framing, method, and parameter problems use the error object.
The busy-client `-32000` frame is built with `McpProtocol::makeErrorFrame()`, which maps an
undefined `id` to `null`.

### 3.4 `McpTools` — registry and execution

```cpp
class McpTools : public QObject
{
    Q_OBJECT

public:
    using Done = std::function<void(const QJsonObject &result)>;

    static constexpr int DefaultTimeoutMs = 30000;
    static constexpr int MaxTimeoutMs = 600000;

    McpTools(WorkspaceManager *workspace,
             AppSettings *settings,
             MaximaReference *reference = nullptr,
             QObject *parent = nullptr);
    ~McpTools() override;

    QJsonArray listTools() const;
    bool hasTool(const QString &name) const;
    QStringList toolNames() const;
    void callTool(const QString &name, const QJsonObject &arguments, const Done &done);

    static QJsonObject jsonResult(const QJsonObject &payload);
    static QJsonObject errorResult(const QString &message);

Q_SIGNALS:
    void toolsChanged();
};
```

| Member | Returns | Behavior |
| --- | --- | --- |
| Constructor | — | Runs `registerTools()`, then connects `AppSettings::mcpSettingsChanged → toolsChanged`. Holds `QPointer`s to the workspace, settings, and reference. |
| `listTools` | `QJsonArray` | Skips tools whose `available` predicate is false. Each entry has `name`, `description`, `inputSchema`, and `annotations {title, readOnlyHint, destructiveHint}` (all registered tools have a title). |
| `hasTool` / `findTool` | `bool` / pointer | A tool with a failing availability predicate is reported as absent. |
| `toolNames` | `QStringList` | Available tool names in registration order. |
| `callTool` | — | Unknown/unavailable name returns `errorResult("Unknown or unavailable tool: <name>")` synchronously; otherwise the handler is invoked. `done` is called exactly once. |
| `jsonResult` | `QJsonObject` | `{content:[{type:"text",text:<compact JSON of payload>}], structuredContent:<payload>, isError:false}`. |
| `errorResult` | `QJsonObject` | `{content:[{type:"text",text:<message>}], isError:true}`; no `structuredContent`. |

Argument helpers shared by many tools:

- Every document-scoped tool accepts an optional `notebook_id`. Omitted → the active tab;
  unknown ID → tool error `Notebook not found: <id>`; no active tab → `No active notebook.`
  (`resolveDocument`).
- Every cell-scoped tool requires `cell_id`, resolved with
  `CellModel::indexOfId()` (`resolveCellRow`). Missing → `Missing required argument: cell_id.`;
  unknown → `Cell not found: <id>`.
- `timeout_ms` is read by `timeoutFrom()`: absent → **30000**, otherwise clamped to
  **[100, 600000]**. A non-numeric value becomes the default via `QJsonValue::toInt(30000)`,
  then clamp.
- Absolute-path validation (`validateAbsolutePath`): empty → `Path must not be empty.`;
  relative → `Path must be absolute: <path>`.
- Cell/plot/image field validation is done **before** any mutation, so rejected edits are
  atomic (verified by `tests/tst_mcptools.cpp::testFailedCellEditsAreAtomic`).

### 3.5 NDJSON framing

| Direction | Producer | Rule |
| --- | --- | --- |
| Client → server | `McpBridge` | Each stdin line is one frame; a trailing `\r` is removed and `\n` is appended. |
| Client → server (direct socket) | any client | `\n` terminates a frame; one trailing `\r` is stripped; empty/whitespace lines are skipped; multiple frames per read chunk are processed in order. |
| Server → client | `McpServer::sendToClient` | `write(compactJson); write("\n"); flush()`. |
| Server → client (bridge) | `McpBridge` | Raw bytes copied from the socket to stdout, so a chunk may contain several NDJSON frames. |

Each frame is one complete JSON-RPC object; there are no length prefixes, batches, or
streaming partial results.

### 3.6 Tool catalog

The catalog is exactly the 42 tools registered by `registerTools()` in
[`../../src/mcp/McpTools.cpp`](../../src/mcp/McpTools.cpp) (workspace 9, cells 8, pages 7,
evaluation 6, plot 5, session 2, export 2, reference 1, settings 2). "R/D" is
`annotations.readOnlyHint` / `destructiveHint`.

#### Workspace

| Tool | R/D | Arguments (required in **bold**) | Side effects / notes |
| --- | --- | --- | --- |
| `list_notebooks` | `T/F` | — | Returns `notebooks[]` summaries and `active_notebook_id`. No mutation. |
| `get_notebook` | `T/F` | `notebook_id`?, `page_id`? | Summary (`page_count`, `active_page_id`, `pages[]`, `symbols[]`) plus a `pages[]` array where each page includes its cells, and a top-level `cells` array for the active (or requested) page. |
| `new_notebook` | `F/F` | `title`? | Creates and activates a tab (one blank Math cell), then applies the title with `loadTitle()` (does **not** mark dirty). Returns summary + cells. |
| `open_notebook` | `F/F` | **`path`** | Absolute `.smax` path; `WorkspaceManager::openNotebookFile()` creates a new untrusted tab (external LaTeX stays off until the user trusts it). Returns summary + cells. |
| `save_notebook` | `F/F` | `notebook_id`? | Saves in place; fails if the notebook was never saved (`save_notebook_as` required). Clears dirty. |
| `save_notebook_as` | `F/T` | **`path`**, `overwrite`? (default `false`) | Appends `.smax` when missing; refuses to overwrite unless `overwrite:true`. Re-targets the document and clears dirty. |
| `close_notebook` | `F/T` | `notebook_id`?, `discard_changes`? (default `false`) | Refuses dirty notebooks unless discarding. Closing the last tab makes the workspace create a fresh notebook. Returns closed and new active IDs. |
| `set_active_notebook` | `F/F` | **`notebook_id`** | Activates the tab; empty ID is rejected before resolution. Returns the summary. |
| `update_notebook_config` | `F/F` | `notebook_id`?, `title`, `latex_preamble`, `export_math2d_as_latex`, `export_pdf_cell_frames`, `export_tex_numbered_headings` | Each supplied setter marks the notebook dirty; `latex_preamble` re-renders LaTeX cells. Returns the summary. |

#### Cells

| Tool | R/D | Arguments | Side effects / notes |
| --- | --- | --- | --- |
| `list_cells` | `T/F` | `notebook_id`?, `page_id`?, `include_outputs`? (default `true`) | Returns `notebook_id`, `page_id`, `page_count`, and ordered `cells[]` for the active (or requested) page. |
| `get_cell` | `T/F` | **`cell_id`**, `notebook_id`? | One cell with outputs, `page_id`, and `notebook_id`; `cell_id` is resolved across all pages without changing the active page. |
| `add_cell` | `F/F` | **`type`** (`math`\|`plot`\|`markdown`\|`latex`\|`lua`\|`image`), `notebook_id`?, `page_id`?, `input`, `title`, `position`, `after_cell_id`, `plot` (object), `image` (object), `output_view` | Undoable insert into the active or requested page (the active page is restored afterward). `after_cell_id` wins over `position`; `position` must be `0..rowCount` of the target page. Markdown input closes the editor; LaTeX input renders; `output_view` applies only to Math. `title` sets the optional cell title and must be a string. Plot/Image objects are validated before insertion. Returns the new cell (including `symbols` for Math/Lua). |
| `update_cell` | `F/F` | **`cell_id`**, `notebook_id`?, `input`, `title`, `plot`, `image`, `output_view`, `editing` | Undoable. `input` is rejected for Plot/Image cells; `title` must be a string (empty clears it and falls back to the summary); `plot` only for Plot cells; `image` only for Image cells; `editing` applies only to Markdown/LaTeX (silently ignored elsewhere). All validation happens first. Returns the updated cell. |
| `delete_cell` | `F/T` | **`cell_id`**, `notebook_id`? | Undoable removal; bound Plot cells are detached and restored on undo. Returns `deleted_cell_id` and `cell_count`. |
| `move_cell` | `F/F` | **`cell_id`**, **`position`** | Undoable move; `position` must be `0..rowCount-1`. A same-row move is accepted but is a no-op (`NotebookDocument::moveCell` rejects it). Returns the cell **without** output fields. |
| `undo` | `F/F` | `notebook_id`? | Errors with `Nothing to undo.` when unavailable; adds `undone_action`. |
| `redo` | `F/F` | `notebook_id`? | Errors with `Nothing to redo.` when unavailable; adds `redone_action`. |

#### Pages

| Tool | R/D | Arguments | Side effects / notes |
| --- | --- | --- | --- |
| `list_pages` | `T/F` | `notebook_id`? | Returns `notebook_id`, `active_page_id`, and `pages[]` (`page_id`, `index`, `title`, `cell_count`, `active`). |
| `add_page` | `F/F` | `notebook_id`?, `title`?, `index`?, `with_math_cell`? (default `true`), `switch_to`? (default `true`) | Undoable insert at `index` (default append). Empty title uses the next unused `Page N`. Returns the new page summary. |
| `rename_page` | `F/F` | **`page_id`**, **`title`**, `notebook_id`? | Undoable; rejects an empty title. Returns the page summary. |
| `delete_page` | `F/T` | **`page_id`**, `notebook_id`? | Undoable; errors when only one page remains. Returns `deleted_page_id`, `page_count`, and `active_page_id`. |
| `move_page` | `F/F` | **`page_id`**, **`target_index`**, `notebook_id`? | Undoable reorder; keeps the active page ID stable. Returns the page summary. |
| `select_page` | `F/F` | **`page_id`**, `notebook_id`? | Activates the page; not undoable and does not dirty the notebook. Returns the page summary and `active_page_id`. |
| `move_cell_to_page` | `F/F` | **`cell_id`**, **`target_page_id`**, `notebook_id`?, `target_index`? | Undoable; keeps cross-page Maxima plot bindings. Returns `cell_id`, `page_id`, and `row`. |

#### Evaluation and session control

| Tool | R/D | Arguments | Side effects / notes |
| --- | --- | --- | --- |
| `evaluate_cell` | `F/F` | **`cell_id`**, `notebook_id`?, `timeout_ms`? | Math: submits with a fresh request UUID and waits for that request. Lua: submits to `LuaSession` and waits for the matching request. Plot: renders and returns text+PNG. LaTeX: renders and waits for `latexUpdated`. Markdown/Image: completes synchronously (`evaluateCell`). On timeout returns `timed_out:true` (+`still_running`) without cancelling. The result includes the cell's owned `symbols` for Math/Lua. |
| `evaluate_all` | `F/F` | `notebook_id`?, `page_id`?, `timeout_ms`? | Pre-scans cells; waits for all non-empty Math and Lua cells, Plot cells, and LaTeX cells to finish via one shared request ID; removed cells are dropped from the pending sets. With `page_id`, only that page is evaluated; otherwise every page runs in order. The scoped page id is resolved again when the wait completes, so reordering pages does not change the returned page; deleting that page during the run returns an error (`Page was removed during evaluate_all.`). If there is nothing to wait for, calls `evaluatePage()`/`evaluateAll()` and returns immediately. Returns `notebook_id`, `timed_out`, `cells[]` (flattened across pages, or just the requested page), and `page_id` when scoped. |
| `evaluate_expression` | `F/F` | **`code`**, `notebook_id`?, `timeout_ms`? | Ad-hoc evaluation in the tab's live Maxima session using a request ID prefixed `mcp-` (`NotebookDocument::isExpressionRequestId`). No cell is created, but session state (variables, `%`) changes. Returns `success`, `execution_count`, `output_linear`, `output_latex`, `output_2d`, `error`, `timed_out`, and `captured_plot_script` when present. |
| `interrupt_maxima` | `F/T` | `notebook_id`? | `NotebookDocument::interruptMaxima()` (SIGINT on Unix; `MaximaSession::interrupt()` aborts and restarts the process). The running request fails with `Evaluation interrupted.` and queued requests with `Evaluation cancelled (Maxima was interrupted).`, so MCP waits complete instead of hanging; the suite verifies queued `evaluate_expression` calls. Returns running/busy/status. |
| `restart_maxima` | `F/T` | `notebook_id`? | Replaces the session process and clears variables/functions/assumptions. `MaximaSession` fails pending/current requests (`Evaluation cancelled (Maxima was restarted)`). Returns running/busy/status. |
| `clear_outputs` | `F/T` | `notebook_id`? | Undoable removal of cached outputs/plot state; inputs stay. Returns `cleared:true`. |

#### Plot

All five wait for `NotebookDocument::plotUpdated` (or cell removal/notebook destruction) and
return `plotResult()`: a compact text metadata block **plus** a base64 `image/png` block when
the render produced no error. `render_plot` accepts a dedicated Plot cell **or** a Math cell
with a captured Maxima plot; the transform tools accept **dedicated Plot cells only**.

| Tool | R/D | Arguments | Side effects |
| --- | --- | --- | --- |
| `render_plot` | `F/F` | **`cell_id`**, `notebook_id`?, `timeout_ms`? | Re-renders the cell's plot; rejects cells that are neither Plot cells nor captured-plot Math cells. |
| `zoom_plot` | `F/F` | **`cell_id`**, **`factor`**, `notebook_id`?, `timeout_ms`? | Undoable zoom; `factor` must be `> 0` (`< 1` zooms in). Changes x range (and y when `autoY` is false). |
| `pan_plot` | `F/F` | **`cell_id`**, `notebook_id`?, `dx_fraction`? (default `0`), `dy_fraction`? (default `0`), `timeout_ms`? | Undoable pan by fractions of the current spans. |
| `rotate_plot` | `F/F` | **`cell_id`**, `notebook_id`?, `d_rot_x`? (default `0`), `d_rot_z`? (default `0`), `timeout_ms`? | Undoable 3D rotation delta; x clamped to `5..175`, z normalized to `0..360`. |
| `reset_plot_view` | `F/F` | **`cell_id`**, `notebook_id`?, `timeout_ms`? | Undoable reset of ranges/angles to defaults. Rejects captured-plot Math cells even though the UI reset accepts them. |

#### Session inspection

| Tool | R/D | Arguments | Returns |
| --- | --- | --- | --- |
| `get_session_state` | `T/F` | `notebook_id`? | `notebook_id`, `maxima_running`, `maxima_busy`, `lua_running`, `lua_busy`, `session_status`, `last_error`. |
| `get_symbols` | `T/F` | `notebook_id`? | `notebook_id`, `variables[]`, `functions[]`, `session_symbols[]`, `shared_symbols[]` (`name`, `value`, `origin`, `owner_cell_id`, `is_function`). |

#### Export

| Tool | R/D | Arguments | Behavior |
| --- | --- | --- | --- |
| `export_notebook` | `F/T` | **`path`**, **`format`** (`pdf`\|`tex`\|`md`\|`mac`), `notebook_id`?, `current_page_only`? (default `false`), `page_id`?, `overwrite`? (default `false`) | Absolute path; extension appended; overwrite guard. Exports all pages by default; `current_page_only` or `page_id` exports one page. Runs `WorkspaceManager::exportNotebookAsync()` on a snapshot (GUI thread callback). Returns `notebook_id`, `path`, `format`, and `page_id` when scoped. |
| `export_plot` | `F/T` | **`cell_id`**, **`path`**, **`format`** (`svg`\|`png`), `notebook_id`?, `overwrite`? (default `false`) | Absolute path; extension appended; overwrite guard. Runs `WorkspaceManager::exportPlotAsync()` — Plot cell or captured Maxima plot, using the notebook's **export** style; PNG is rendered at 2× (`PlotExport::render`). Returns `notebook_id`, `cell_id`, `path`, `format`. |

Report/plot export details and asset handling are in [EXPORT.md](EXPORT.md) §2.4–2.5 and
[GNUPLOT_ENGINE.md](GNUPLOT_ENGINE.md) §2.6.

#### Reference

| Tool | R/D | Arguments | Behavior |
| --- | --- | --- | --- |
| `lookup_reference` | `T/F` | **`query`**, `notebook_id`?, `exact`? (default `false`), `category`, `max_results`? (default `30`, clamped `1..200`) | With `exact:true`, returns `{query, exact:true, found, entry}` from `MaximaReference::lookupEntry(query, variables, functions)`. Otherwise returns `{query, exact:false, results[]}` from `MaximaReference::searchReference(query, category, variables, functions, sessionSymbols, maxResults)`. Uses the built-in catalog plus the tab's reported symbols; it does **not** call Maxima `describe()`. |

#### Settings

| Tool | R/D | Arguments | Behavior |
| --- | --- | --- | --- |
| `get_settings` | `T/F` | — | Full `settingsToJson()` snapshot: configured and resolved tool paths, availability flags, LaTeX gate, precision/float/font, plot size/styles/auto-update, output view, symbol formatting, completion settings, and the two MCP toggles. |
| `update_settings` | `F/F` | See §3.9 | **Only listed when `mcpAllowSettingsChanges` is true**; otherwise `tools/list` omits it and `tools/call` reports `Unknown tool`. Rejects executable paths, MCP toggles, and unknown keys. Returns the updated snapshot. |

### 3.7 Argument sub-schemas

`plotSpecSchema()` (object, `additionalProperties:false`; all keys optional; `PlotSpec`
defaults apply for keys omitted when updating, while a newly created Plot cell starts from
the seeded values in `CellModel::createDefaultCell()`):

| Key | Type / values | Notes |
| --- | --- | --- |
| `mode` | `plot2d`, `plot3d`, `parametric`, `polar`, `script` | Default `plot2d`. |
| `expressions` | string | Default seeded `sin(x), cos(x)` for a new cell. |
| `title`, `xLabel`, `yLabel`, `zLabel` | string | Labels default `x`/`y`/`z`. |
| `xMin`/`xMax`, `yMin`/`yMax`, `tMin`/`tMax` | number | Defaults `-10/10`, `-2/2`, `0/6.28318530718`. |
| `xMinExpr`/`xMaxExpr`, `yMinExpr`/`yMaxExpr`, `tMinExpr`/`tMaxExpr` | string | Standalone range expressions, including `${...}`. Assigning a number clears the corresponding expression. Use `render_plot` to evaluate Maxima expressions. |
| `autoX`/`autoY` | boolean | Defaults `false`/`true`. |
| `showGrid`/`showLegend` | boolean | Defaults `true`/`true`. |
| `samples` | integer | Documented `30–20000`; live edit clamps. |
| `viewRotX`/`viewRotZ` | number | Defaults `60`/`30`. |
| `width`/`height` | integer | `0` = app default. |
| `style` / `exportStyle` | `auto`, `breeze`, `breeze_light`, `breeze_dark`, `gnuplot` | `auto` defers to `AppSettings`. |
| `rawScript` | string | Used by `script` mode. |

`imageSpecSchema()` (object, `additionalProperties:false`):

| Key | Type / values | Default / validation |
| --- | --- | --- |
| `filePath` | absolute string | Required to load a new image; must be absolute. |
| `embed` | boolean | `true`. `false` without `filePath` on `add_cell` is an error (`A filePath is required for a linked image.`). |
| `caption` | string | empty. |
| `widthPercent` | integer `0..100` | `0`; non-zero must be `10..100`. |
| `alignment` | `left`, `center`, `right` | `center` (the `ImageSpec` default). |

`timeoutProp()`: integer `100..600000`, described default `30000`.

### 3.8 Tool result shapes

| Result kind | JSON shape |
| --- | --- |
| Standard success (`jsonResult`) | `{"content":[{"type":"text","text":"<compact payload JSON>"}],"structuredContent": <payload>, "isError": false}` |
| Tool failure (`errorResult`) | `{"content":[{"type":"text","text":"<message>"}], "isError": true}` — no `structuredContent` |
| Plot result (`plotResult`) | `{"content":[{"type":"text","text":"<compact metadata JSON>"},{"type":"image","data":"<base64 PNG>","mimeType":"image/png"}], "isError": <true only when the render finished with an error>}` — no `structuredContent`; the image block is omitted when the render errored or timed out, and a timeout is `isError:false` |

Plot PNG generation (`McpTools::renderSvgToPng`): loads the rendered SVG with
`QSvgRenderer`; uses its default size, falls back to `760×440`, caps the raster at
`1600×1200` preserving aspect ratio, paints onto a transparent `ARGB32` image, and encodes
PNG. It returns an empty byte array if the SVG is missing/invalid.

Cell JSON (`cellToJson`) fields:

- Common: `cell_id`, `row`, `type`, `title` (empty string when untitled).
- Math: `input`, `output_view`, `execution_count`, `busy`, `symbols[]`; with outputs also
  `output_linear`, `output_latex`, `output_2d`, `error`, `has_captured_plot`, and
  `captured_plot_error` when non-empty.
- Lua: `input`, `execution_count`, `busy`, `symbols[]`; with outputs also `output`
  (`luaOutput`), `has_value`, `error`.
- Plot: `plot` (full `PlotSpec` object), `busy`; with outputs also `has_rendered_plot`,
  `error`, `revision`.
- Markdown: `input`, `editing`.
- LaTeX: `input`, `editing`, `busy`; with outputs also `has_rendered_latex`,
  `fallback_native`, `error`, `revision`.
- Image: `image {embedded, mimeType, filePath, caption, widthPercent, alignment,
  hasContent, byteSize, naturalWidth, naturalHeight}`; with outputs also `error`,
  `revision`. Embedded bytes are never returned.

Notebook summary (`notebookSummary`): `notebook_id`, `index`, `active`, `title`,
`latex_preamble`, `export_math2d_as_latex`, `export_pdf_cell_frames`,
`export_tex_numbered_headings`, `file_path`, `dirty`, `cell_count`, `maxima_running`,
`maxima_busy`, `lua_running`, `lua_busy`, `session_status`, `can_undo`, `can_redo`,
`undo_text`, `redo_text`. `get_notebook` additionally returns `symbols[]` with the
document-wide shared symbols.

### 3.9 `update_settings` details

The tool is registered with an `available` predicate `m_settings && m_settings->mcpAllowSettingsChanges()`,
so it is absent from `tools/list` and rejected by `tools/call` while the toggle is off. The
handler re-checks the toggle before applying anything.

Allowed keys (all optional; values are clamped/normalized by the corresponding `AppSettings`
setter, see [SETTINGS.md](SETTINGS.md) §5):

| Key | Setter |
| --- | --- |
| `numeric_precision` | `setNumericPrecision()` (4–64) |
| `prefer_float_output` | `setPreferFloatOutput()` |
| `editor_font_size` | `setEditorFontSize()` (8–28) |
| `plot_width` / `plot_height` | `setPlotWidth()` (320–2400) / `setPlotHeight()` (200–1600) |
| `sync_plot_theme_with_breeze` | `setSyncPlotThemeWithBreeze()` (delegates to plot style) |
| `default_plot_style` / `default_export_plot_style` | `setDefaultPlotStyle()` / `setDefaultExportPlotStyle()` |
| `plot_config_auto_update` | `setPlotConfigAutoUpdate()` |
| `default_output_view` | `setDefaultOutputView()` (validated against the five view IDs before use) |
| `format_maxima_symbols` | `setFormatMaximaSymbols()` |
| `inline_completion_enabled` / `parameter_hints_enabled` | corresponding editor-assistance setters |
| `completion_min_prefix_length` | `setCompletionMinPrefixLength()` (1–4) |
| `completion_insert_mode` | `setCompletionInsertMode()` (validated `name`/`parens`/`params`) |
| `use_pdflatex` | `setUsePdflatex()` |

Permanently read-only keys, rejected with `Setting '<key>' is read-only to MCP.`:

```text
maxima_path, gnuplot_path, pdflatex_path, dvisvgm_path,
maximaPath, gnuplotPath, pdflatexPath, dvisvgmPath,
mcp_enabled, mcp_allow_settings_changes
```

Any other key is rejected with `Unknown or unsupported setting: <key>`. Invalid
`default_output_view` / `completion_insert_mode` values are rejected explicitly. The result
is the full `settingsToJson()` snapshot after the writes.

### 3.10 Reference lookups

`lookup_reference` uses the same catalog as the Reference dock and completion engine
([`../../src/engine/MaximaReference.h`](../../src/engine/MaximaReference.h)):

- `searchReference(query, category, userVariables, userFunctions, sessionSymbols, maxResults)`
  returns ranked `QVariantList` entries (converted directly to a JSON array).
- `lookupEntry(name, userVariables, userFunctions)` returns a `QVariantMap` entry, empty when
  not found; `found` reflects that.
- The tab's live `variables`, `functions`, and `sessionSymbols` are included, so symbols the
  user defined in Maxima can be found. If `notebook_id` is omitted and no tab is active,
  those lists are simply empty (resolution failure is not reported as a tool error).
- No Maxima process is started by this tool; the manual `describe()` path in
  `MaximaReference::fetchManualEntry()` is not used by MCP.
- If `McpServer`/`McpTools` was constructed without a `MaximaReference`, the tool returns the
  error `Maxima reference catalog is not available.`

### 3.11 Security and guardrails

| Guardrail | Implementation |
| --- | --- |
| Opt-in | Server listens only while `AppSettings::mcpEnabled` is true (default `false`); the bridge refuses to launch the GUI when `[MCP] Enabled` is false. |
| Per-user socket | Name includes a sanitized user token; `QLocalServer::UserAccessOption`; no TCP/HTTP listener. |
| One client | Extra connections get `-32000` and are closed (2 s grace to read the request `id`). |
| Message size | 16 MiB per-line/buffer cap; oversized input gets `-32600` and the connection is closed. |
| Path restriction | `open_notebook`, `save_notebook_as`, `export_notebook`, `export_plot`, and `image.filePath` require absolute paths. Beyond that the tools do not restrict which locations are opened or written; those operations run with the GUI user's filesystem permissions. |
| Overwrite guard | `save_notebook_as`, `export_notebook`, `export_plot` refuse existing files unless `overwrite:true` (default `false`). Note that `WorkspaceManager`'s own export path overwrites; the guard is in `McpTools`. |
| Dirty guard | `close_notebook` refuses when `dirty` unless `discard_changes:true`. |
| Settings gate | `update_settings` is unavailable/unauthorized unless `mcpAllowSettingsChanges`; executable paths and MCP toggles are always rejected. |
| LaTeX trust | `open_notebook` goes through `WorkspaceManager::openNotebookFile()`, so the new tab starts untrusted; external `pdflatex`/`dvisvgm` stays disabled until the user grants trust in the UI (see [WORKSPACE.md](WORKSPACE.md) §3.2 and the [Glossary](../GLOSSARY.md) §8). |
| Atomic edits | Plot/image/cell arguments are schema-validated before any mutation; failed edits leave the document and undo text unchanged (verified by `testFailedCellEditsAreAtomic`). |
| Hints, not enforcement | `readOnlyHint` / `destructiveHint` are advisory MCP annotations; the handler still validates. |

---

## 4. Key Data Flows & Dependencies

### 4.1 Wiring

```mermaid
flowchart LR
    MAIN["main.cpp\nAppSettings · MaximaReference\nWorkspaceManager · McpServer"]
    BR["McpBridge (separate process)\nsmaxplus --mcp"]
    S["McpServer\nQLocalServer · one client · 16 MiB"]
    P["McpProtocol\nJSON-RPC 2.0"]
    T["McpTools\n42 tools"]
    W["WorkspaceManager"]
    D["NotebookDocument"]
    A["AppSettings"]
    R["MaximaReference"]

    BR -- "NDJSON over QLocalSocket" --> S
    S --> P
    P -- "tools/list · tools/call" --> T
    T --> W
    T --> D
    T --> A
    T --> R
    W --> D
    MAIN --> S
```

Ownership: `McpServer` owns its `McpTools` and `McpProtocol` by value; `McpTools` holds
`QPointer`s so a destroyed workspace/settings/reference cannot be dereferenced. `McpBridge`
owns nothing from the GUI process and only knows `McpServer::defaultSocketName()`.

Dependency direction: `src/mcp` depends on `src/app` (`WorkspaceManager`,
`NotebookDocument`, `CellModel`, `AppSettings`) and `src/engine` (`MaximaReference`). Nothing
in `src/app`, `src/engine`, or `src/math` includes `src/mcp`; `main.cpp` is the only wiring
point ([ARCHITECTURE.md](ARCHITECTURE.md) §6).

### 4.2 Request flow (synchronous tools)

1. Client writes one NDJSON frame; the bridge (or a direct socket client) delivers it.
2. `McpServer::handleClientReadyRead()` splits on `\n`, strips `\r`, drops blank lines, and
   calls `McpProtocol::handleMessage(line)`.
3. `McpProtocol` validates framing, `jsonrpc`, `id`, and `method`, then dispatches
   `tools/list` or `tools/call`.
4. `McpTools::callTool()` resolves the tool, resolves `notebook_id` / `cell_id`, validates
   arguments, mutates the live document (through undo-command-backed methods where
   applicable), and calls `done()`.
5. `McpProtocol::sendResult()` emits `sendMessage(compactJson)`; `McpServer::sendToClient()`
   appends `\n` and flushes.

### 4.3 Asynchronous evaluation, rendering, and export

- **Math evaluation** (`evaluate_cell`): `McpTools` creates a UUID request ID, starts a
  single-shot `QTimer` (`timeout_ms`), connects to
  `NotebookDocument::cellEvaluationFinished(cellId, requestId, success)`,
  `cellRemoved`, and `QObject::destroyed`, then calls
  `NotebookDocument::evaluateCellForRequest(row, requestId)`. Completion re-resolves the row
  by stable `cell_id`; deletion or notebook destruction completes with an error. Multiple
  concurrent calls for one cell are supported because each has its own request ID
  (`testConcurrentEvaluationsAndDeletion`).
- **Ad-hoc evaluation** (`evaluate_expression`): request ID prefix `mcp-`; completion comes
  from `NotebookDocument::expressionEvaluated(MaximaEvalResult)`. Restart/interrupt make
  queued expressions fail with an error rather than hang
  (`testRestartAndInterruptCompleteQueuedExpressions`).
- **Plot transforms/render**: `waitForPlot()` connects `plotUpdated(cellId)`, `cellRemoved`,
  and `destroyed`, starts the timer, then runs the trigger. On completion it serializes the
  current cell and rasterizes the SVG to PNG.
- **LaTeX**: `evaluate_cell` on a LaTeX cell waits for `latexUpdated(cellId, success)`.
- **Exports**: `exportNotebookAsync()` / `exportPlotAsync()` snapshot the document and run on
  `QtConcurrent`; the `Done` callback executes on the GUI thread and only then does
  `McpTools` answer. The test suites wait for `QFutureWatcherBase` children to drain
  (`testGuardRails`).
- **Timeouts never cancel work.** A timed-out call returns the current state
  (`timed_out:true`, `still_running:true`) and the engine result still lands in the cell.
  Real cancellation comes from cell deletion, document destruction, session restart, or
  interrupt.
- `[NEEDS REVIEW: evaluate_all computes its pending Plot set from cells that currently exist.
  If a bound Plot cell has boundAutoUpdate == false, a Math evaluation may not emit
  plotUpdated for it, so evaluate_all may wait until timeout even though no work is running.]`

### 4.4 Stable notebook, page, and cell IDs

- `notebook_id` is `NotebookDocument::id()`, a per-process UUID that is **not** persisted in
  `.smax`; it changes when a file is reopened. All document-scoped tools accept it, and
  omitting it targets the active tab. Results echo it back.
- `cell_id` is `NotebookCell::id`, a UUID persisted in the `.smax` file and stable across
  inserts, moves, and deletes of other cells. Tools resolve rows with
  `CellModel::indexOfId()` on every call and return both `cell_id` and the current `row`.
  Rows in results are informational; agents should address cells by `cell_id`
  ([DATA_MODEL.md](DATA_MODEL.md) §2.5 and the [Glossary](../GLOSSARY.md) §2–3).

### 4.5 Export and Gnuplot image behavior

- `render_plot` / `zoom_plot` / `pan_plot` / `rotate_plot` / `reset_plot_view` and
  `evaluate_cell` on a Plot cell return the **editor** rendering (whatever
  `NotebookDocument::renderPlotCellById()` produces with the cell's editor style) as an SVG
  rasterized to PNG. They do not write files.
- `export_plot` writes SVG or PNG through `WorkspaceManager::exportPlotAsync()`, which uses
  the notebook's **export** style and 2× pixel scale for PNG
  ([EXPORT.md](EXPORT.md) §2.5, [GNUPLOT_ENGINE.md](GNUPLOT_ENGINE.md) §2.6).
- `export_notebook` supports `pdf`, `tex`, `md`, and `mac`, including the async asset
  pipeline (companion `<name>_assets/` for Markdown/LaTeX reports) described in
  [EXPORT.md](EXPORT.md) §3–4.

### 4.6 Build and tests

- Sources are part of `smaxplus_core` (`CMakeLists.txt` lines 60–99), so `McpBridge`'s KConfig
  dependency and the protocol/tools code link into the tests.
- `tests/CMakeLists.txt` registers `tst_mcpprotocol`, `tst_mcptools`, and `tst_mcpbridge`
  with `smax_add_test()`.
- Tests isolate KConfig with `QStandardPaths::setTestModeEnabled(true)` and skip live
  Maxima/Gnuplot portions when the binaries are absent
  (`QStandardPaths::findExecutable(...)` + `QSKIP`), per `AGENTS.md`.
- Headless run: `QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure`
  ([BUILDING.md](BUILDING.md)).

---

## 5. Verified Usage Example

> **Adapted, not an existing test.** The configuration below is the object produced by
> `McpServer::clientConfigSnippet()` and shown in [`../../README.md`](../../README.md). The
> transcript is assembled from the request handling in `McpProtocol.cpp`, the result shapes in
> `McpTools.cpp`, and the assertions in `tests/tst_mcpprotocol.cpp`,
> `tests/tst_mcpbridge.cpp`, and `tests/tst_mcptools.cpp`. Values in `<...>` are runtime
> values; JSON is shown pretty-printed (the wire format is compact, one object per line, with
> object keys sorted alphabetically). Live Maxima/Gnuplot steps require those binaries.

### 5.1 Client configuration

```json
{
  "mcpServers": {
    "smaxplus": {
      "command": "/path/to/smaxplus",
      "args": ["--mcp"]
    }
  }
}
```

`smaxplus` may be replaced by the executable name if it is on `PATH` (this is what the
README shows). The command must be able to start a GUI instance when MCP is enabled; if the
bridge cannot find a listener it launches the same executable (no arguments) and retries for
up to 15 s. Use `--mcp-no-launch` in the client's `args` when the GUI is started separately.

### 5.2 CLI

```bash
# GUI (MCP server starts only if enabled in Settings → AI / MCP)
smaxplus notebook.smax

# Stdio bridge for an MCP client
smaxplus --mcp

# Custom socket name (must match the listener's name) and no auto-launch
smaxplus --mcp --mcp-socket dk.insanitysmp.smaxplus.mcp-alice --mcp-no-launch
```

### 5.3 JSON-RPC transcript

Initialize (client `TestAgent` version `2.0`, as in `testInitializePingAndToolsListToggle`):

```json
{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-03-26","clientInfo":{"name":"TestAgent","version":"2.0"}}}
```

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "result": {
    "protocolVersion": "2025-03-26",
    "capabilities": { "tools": { "listChanged": true } },
    "serverInfo": { "name": "smaxplus", "title": "SMaxPlus", "version": "<SMAXPLUS_VERSION>" },
    "instructions": "SMaxPlus mathematical notebook server. Use list_notebooks or get_notebook to inspect open tabs. ..."
  }
}
```

The client then sends the notification (no reply):

```json
{"jsonrpc":"2.0","method":"notifications/initialized"}
```

`tools/list` returns entries of this shape (one tool shown, abbreviated):

```json
{
  "jsonrpc": "2.0",
  "id": 2,
  "result": {
    "tools": [
      {
        "name": "get_settings",
        "description": "Read SMaxPlus application settings (precision, float output, font size, plot dimensions, Breeze sync, completion options, tool availability).",
        "inputSchema": {
          "type": "object",
          "properties": {},
          "additionalProperties": false
        },
        "annotations": {
          "title": "Get Application Settings",
          "readOnlyHint": true,
          "destructiveHint": false
        }
      }
    ]
  }
}
```

Create a Math cell (`testWorkspaceAndCellCrud` / `testMaximaEvaluation` exercise this call):

```json
{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"add_cell","arguments":{"type":"math","input":"a: 6 * 7"}}}
```

```json
{
  "jsonrpc": "2.0",
  "id": 3,
  "result": {
    "content": [
      {
        "type": "text",
        "text": "{\"busy\":false,\"cell_id\":\"<cell-uuid>\",\"error\":\"\",\"execution_count\":0,\"has_captured_plot\":false,\"input\":\"a: 6 * 7\",\"notebook_id\":\"<notebook-uuid>\",\"output_2d\":\"\",\"output_latex\":\"\",\"output_linear\":\"\",\"output_view\":\"math2d\",\"row\":0,\"title\":\"\",\"type\":\"math\"}"
      }
    ],
    "structuredContent": {
      "notebook_id": "<notebook-uuid>",
      "cell_id": "<cell-uuid>",
      "row": 0,
      "type": "math",
      "title": "",
      "input": "a: 6 * 7",
      "output_view": "math2d",
      "execution_count": 0,
      "busy": false,
      "output_linear": "",
      "output_latex": "",
      "output_2d": "",
      "error": "",
      "has_captured_plot": false
    },
    "isError": false
  }
}
```

Evaluate it (requires `maxima`; `testMaximaEvaluation` asserts only `output_linear == "42"` —
the exact LaTeX and 2D strings are Maxima's):

```json
{"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"evaluate_cell","arguments":{"cell_id":"<cell-uuid>","timeout_ms":15000}}}
```

```json
{
  "jsonrpc": "2.0",
  "id": 4,
  "result": {
    "content": [
      { "type": "text", "text": "{\"busy\":false,\"cell_id\":\"<cell-uuid>\",...}" }
    ],
    "structuredContent": {
      "notebook_id": "<notebook-uuid>",
      "cell_id": "<cell-uuid>",
      "row": 0,
      "type": "math",
      "input": "a: 6 * 7",
      "output_view": "math2d",
      "execution_count": 1,
      "busy": false,
      "output_linear": "42",
      "output_latex": "42",
      "output_2d": "42",
      "error": "",
      "has_captured_plot": false,
      "timed_out": false
    },
    "isError": false
  }
}
```

Render a plot (requires `gnuplot`; `testGnuplotRender` asserts the second content block):

```json
{"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"render_plot","arguments":{"cell_id":"<plot-cell-uuid>","timeout_ms":15000}}}
```

```json
{
  "jsonrpc": "2.0",
  "id": 5,
  "result": {
    "content": [
      { "type": "text", "text": "{\"cell_id\":\"<plot-cell-uuid>\",\"notebook_id\":\"<notebook-uuid>\",\"timed_out\":false,...}" },
      { "type": "image", "data": "<base64 PNG starting with 0x89 0x50 0x4E 0x47>", "mimeType": "image/png" }
    ],
    "isError": false
  }
}
```

Note the plot result intentionally has **no** `structuredContent`; clients that need the
metadata parse `content[0].text`.

### 5.4 Error responses

Protocol-level errors (no `result` object):

```json
{"jsonrpc":"2.0","id":11,"error":{"code":-32602,"message":"Unknown tool: nonexistent_tool"}}
```

```json
{"jsonrpc":"2.0","id":99,"error":{"code":-32000,"message":"Another MCP client is already connected to SMaxPlus."}}
```

```json
{"jsonrpc":"2.0","id":null,"error":{"code":-32700,"message":"Parse error: <parser detail>"}}
```

`{"jsonrpc":"1.0","id":1,"method":"ping"}` yields `-32600` with
`Invalid Request: missing or unsupported jsonrpc version.`; `resources/list` yields `-32601`
with `Method not found: resources/list`.

Tool-level guard failures are successful JSON-RPC responses with `isError:true`
(`testGuardRails`), for example:

```json
{
  "jsonrpc": "2.0",
  "id": 6,
  "result": {
    "content": [{ "type": "text", "text": "Path must be absolute: relative/file.smax" }],
    "isError": true
  }
}
```

A dirty `close_notebook` without `discard_changes` returns
`Notebook '<title>' has unsaved changes. Save it first or pass discard_changes: true.`; an
existing destination without `overwrite` returns
`File already exists: <path>. Pass overwrite: true to replace it.`; and
`{"maxima_path":"/tmp/evil"}` returns `Setting 'maxima_path' is read-only to MCP.`

---

## 6. Source Map

| Concern | File and symbol |
| --- | --- |
| Early `--mcp*` detection, process choice | [`../../src/main.cpp`](../../src/main.cpp) (`main`) |
| Stdio relay, launch/retry, config check | [`../../src/mcp/McpBridge.cpp`](../../src/mcp/McpBridge.cpp) (`McpBridge::connectToServer`, `run`, `runWithInput`) |
| Per-user socket, listener, one-client slot, 16 MiB cap, status strings | [`../../src/mcp/McpServer.cpp`](../../src/mcp/McpServer.cpp) (`defaultSocketName`, `start`, `stop`, `handleNewConnection`, `rejectExtraClient`, `handleClientReadyRead`, `currentUserToken`, `MaxBufferBytes`) |
| JSON-RPC dispatch, version negotiation, errors, list-changed | [`../../src/mcp/McpProtocol.cpp`](../../src/mcp/McpProtocol.cpp) (`handleMessage`, `handleRequest`, `handleNotification`, `makeErrorFrame`, `negotiateProtocolVersion`) |
| Tool registration and handlers | [`../../src/mcp/McpTools.cpp`](../../src/mcp/McpTools.cpp) (`registerTools`, `register*Tools`, `callTool`, `jsonResult`, `errorResult`, `timeoutFrom`, `resolveDocument`, `resolveCellRow`, `waitForPlot`, `plotResult`, `renderSvgToPng`, `settingsToJson`, `cellToJson`, `notebookSummary`) |
| Settings toggle and read-only paths | [`../../src/app/AppSettings.h`](../../src/app/AppSettings.h) (`mcpEnabled`, `mcpAllowSettingsChanges`), [`../../src/mcp/McpTools.cpp`](../../src/mcp/McpTools.cpp) (`forbidden`, `allowed`) |
| Live workspace/document operations used by tools | [`../../src/app/WorkspaceManager.h`](../../src/app/WorkspaceManager.h), [`../../src/app/NotebookDocument.h`](../../src/app/NotebookDocument.h) |
| Reference catalog | [`../../src/engine/MaximaReference.h`](../../src/engine/MaximaReference.h) (`lookupEntry`, `searchReference`) |
| UI surface | [`../../src/qml/SettingsDialog.qml`](../../src/qml/SettingsDialog.qml), [`../../src/qml/Main.qml`](../../src/qml/Main.qml) |
| Verified behavior | [`../../tests/tst_mcpprotocol.cpp`](../../tests/tst_mcpprotocol.cpp), [`../../tests/tst_mcptools.cpp`](../../tests/tst_mcptools.cpp), [`../../tests/tst_mcpbridge.cpp`](../../tests/tst_mcpbridge.cpp) |

Related documents: [ARCHITECTURE.md](ARCHITECTURE.md) §6, [BUILDING.md](BUILDING.md),
[SETTINGS.md](SETTINGS.md) §5.5 and §9, [WORKSPACE.md](WORKSPACE.md) §2.2 and §3.2,
[DATA_MODEL.md](DATA_MODEL.md) §2.5, [EXPORT.md](EXPORT.md) §2.4–2.6,
[GNUPLOT_ENGINE.md](GNUPLOT_ENGINE.md) §2.6, [Glossary](../GLOSSARY.md) §11.
