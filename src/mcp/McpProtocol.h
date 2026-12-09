#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QObject>
#include <QPointer>
#include <QString>

class McpTools;

// Transport-independent JSON-RPC 2.0 / MCP protocol handler.
//
// Handles initialize, notifications/initialized, ping, tools/list, tools/call, and
// emits notifications/tools/list_changed whenever the available tool set changes.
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
    ~McpProtocol() override;

    // Resets per-connection handshake state (call when a client disconnects).
    void resetSession();

    bool isInitialized() const;
    QString clientName() const;

    // Processes one raw JSON-RPC message (UTF-8 bytes, without framing newline).
    void handleMessage(const QByteArray &rawMessage);

    // Helper to build a JSON-RPC error frame (used by McpServer for busy-slot rejection).
    static QByteArray makeErrorFrame(const QJsonValue &id, int code, const QString &message);

Q_SIGNALS:
    // Emitted with compact UTF-8 JSON bytes (no trailing newline) to send to the client.
    void sendMessage(const QByteArray &jsonBytes);
    // Emitted after initialize when the client identifies itself.
    void clientIdentified(const QString &name);

private:
    void handleRequest(const QJsonValue &id, const QString &method, const QJsonValue &params);
    void handleNotification(const QString &method, const QJsonValue &params);
    void sendResult(const QJsonValue &id, const QJsonObject &result);
    void sendError(const QJsonValue &id, int code, const QString &message);
    void sendNotification(const QString &method, const QJsonObject &params = {});
    void emitJson(const QJsonObject &obj);

    QPointer<McpTools> m_tools;
    bool m_initialized = false;
    QString m_clientName;
    quint64 m_sessionGeneration = 0;
};
