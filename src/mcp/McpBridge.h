#pragma once

#include <QString>
#include <iosfwd>

class QLocalSocket;

// Stdio <-> QLocalSocket relay executed by `smaxplus --mcp`.
//
// Runs on a QCoreApplication without initializing Qt GUI or KDE Breeze. If no running
// SMaxPlus GUI is listening on the per-user local socket, it launches the GUI detached
// and retries for up to launchTimeoutMs. The opt-in toggle in Settings is never bypassed.
class McpBridge
{
public:
    static constexpr int DefaultLaunchTimeoutMs = 15000;

    // Connects socket to the running SMaxPlus MCP server, optionally auto-launching the
    // GUI executable if not already listening.
    static bool connectToServer(QLocalSocket *socket,
                                const QString &socketName,
                                const QString &guiExecutable,
                                int launchTimeoutMs = DefaultLaunchTimeoutMs,
                                QString *errorOut = nullptr);

    // Runs the stdio <-> QLocalSocket relay loop until EOF or server disconnect.
    // Returns 0 on clean shutdown, 1 if the server could not be reached.
    static int run(const QString &socketName = QString(),
                   const QString &guiExecutable = QString(),
                   int launchTimeoutMs = DefaultLaunchTimeoutMs);

    // Same as run(), reading NDJSON lines from an arbitrary input stream (for testing).
    static int runWithInput(std::istream &input,
                            const QString &socketName = QString(),
                            const QString &guiExecutable = QString(),
                            int launchTimeoutMs = DefaultLaunchTimeoutMs);
};
