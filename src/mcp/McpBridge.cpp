#include "McpBridge.h"
#include "McpServer.h"

#include <KConfig>
#include <KConfigGroup>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QLocalSocket>
#include <QMetaObject>
#include <QProcess>
#include <QThread>

#include <cstdio>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#ifdef Q_OS_WIN
#include <fcntl.h>
#include <io.h>
#endif

bool McpBridge::connectToServer(QLocalSocket *socket,
                                const QString &socketName,
                                const QString &guiExecutable,
                                int launchTimeoutMs,
                                QString *errorOut)
{
    if (!socket) {
        if (errorOut) *errorOut = QStringLiteral("Invalid socket.");
        return false;
    }
    const QString target = socketName.isEmpty() ? McpServer::defaultSocketName() : socketName;

    socket->connectToServer(target);
    if (socket->waitForConnected(250)) {
        return true;
    }
    socket->abort();

    // The bridge runs before the GUI sets its KDE application name.
    const KConfig config(QStringLiteral("smaxplusrc"));
    const bool enabled = config.group(QStringLiteral("MCP")).readEntry(QStringLiteral("Enabled"), false);
    if (enabled && !guiExecutable.isEmpty() && launchTimeoutMs > 0
        && QProcess::startDetached(guiExecutable, QStringList())) {

        QElapsedTimer elapsed;
        elapsed.start();
        while (elapsed.elapsed() < launchTimeoutMs) {
            QThread::msleep(150);
            socket->connectToServer(target);
            if (socket->waitForConnected(250)) {
                return true;
            }
            socket->abort();
        }
    }

    if (errorOut) {
        *errorOut = QStringLiteral(
            "SMaxPlus MCP server is not running. Enable the MCP server in SMaxPlus Settings "
            "(Settings -> AI / MCP) and try again.");
    }
    return false;
}

int McpBridge::run(const QString &socketName,
                   const QString &guiExecutable,
                   int launchTimeoutMs)
{
#ifdef Q_OS_WIN
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    return runWithInput(std::cin, socketName, guiExecutable, launchTimeoutMs);
}

int McpBridge::runWithInput(std::istream &input,
                            const QString &socketName,
                            const QString &guiExecutable,
                            int launchTimeoutMs)
{
    QCoreApplication *app = QCoreApplication::instance();
    if (!app) {
        std::fprintf(stderr, "McpBridge requires a QCoreApplication instance.\n");
        std::fflush(stderr);
        return 1;
    }

    const QString target = socketName.isEmpty() ? McpServer::defaultSocketName() : socketName;
    const QString guiExe = guiExecutable.isEmpty() ? QCoreApplication::applicationFilePath() : guiExecutable;

    QLocalSocket socket;
    QString err;
    if (!connectToServer(&socket, target, guiExe, launchTimeoutMs, &err)) {
        std::fprintf(stderr, "%s\n", err.toUtf8().constData());
        std::fflush(stderr);
        return 1;
    }

    struct BridgeState {
        std::mutex mutex;
        bool alive = true;
        bool clientEof = false;
        bool serverClosed = false;
        bool inputDone = false;
        QCoreApplication *app = nullptr;
        QLocalSocket *socket = nullptr;
    };
    auto state = std::make_shared<BridgeState>();
    state->app = app;
    state->socket = &socket;

    QObject::connect(&socket, &QLocalSocket::readyRead, app, [&socket]() {
        const QByteArray data = socket.readAll();
        if (!data.isEmpty()) {
            std::fwrite(data.constData(), 1, static_cast<size_t>(data.size()), stdout);
            std::fflush(stdout);
        }
    });

    QObject::connect(&socket, &QLocalSocket::disconnected, app, [app, state]() {
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (!state->clientEof) {
                state->serverClosed = true;
            }
        }
        std::fflush(stdout);
        app->quit();
    });

    // Read NDJSON lines from input on a worker thread (portable across Linux/macOS/Windows pipes).
    std::thread reader([state, &input]() {
        std::string line;
        while (std::getline(input, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            QByteArray payload(line.data(), static_cast<qsizetype>(line.size()));
            payload.append('\n');

            std::lock_guard<std::mutex> lock(state->mutex);
            if (!state->alive || !state->socket) {
                return;
            }
            QMetaObject::invokeMethod(
                state->socket,
                [state, payload]() {
                    std::lock_guard<std::mutex> innerLock(state->mutex);
                    if (!state->alive || !state->socket) {
                        return;
                    }
                    if (state->socket->state() == QLocalSocket::ConnectedState) {
                        state->socket->write(payload);
                        state->socket->flush();
                    }
                },
                Qt::QueuedConnection);
        }

        std::lock_guard<std::mutex> lock(state->mutex);
        state->inputDone = true;
        if (!state->alive || !state->app) {
            return;
        }
        QMetaObject::invokeMethod(
            state->app,
            [state]() {
                QLocalSocket *sock = nullptr;
                QCoreApplication *coreApp = nullptr;
                {
                    std::lock_guard<std::mutex> innerLock(state->mutex);
                    if (!state->alive || !state->app) {
                        return;
                    }
                    state->clientEof = true;
                    sock = state->socket;
                    coreApp = state->app;
                }
                if (sock && sock->state() == QLocalSocket::ConnectedState) {
                    sock->disconnectFromServer();
                }
                coreApp->quit();
            },
            Qt::QueuedConnection);
    });

    app->exec();

    bool shouldJoin = true;
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        state->alive = false;
        state->socket = nullptr;
        state->app = nullptr;
        shouldJoin = state->inputDone || !state->serverClosed;
    }

    if (!shouldJoin) {
        // Input may still be blocked in std::getline; detach so process exits promptly.
        // BridgeState ensures the detached thread never touches destroyed stack objects.
        reader.detach();
    } else if (reader.joinable()) {
        reader.join();
    }

    std::fflush(stdout);
    return 0;
}
