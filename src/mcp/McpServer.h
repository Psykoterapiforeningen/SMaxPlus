#pragma once

#include "McpProtocol.h"
#include "McpTools.h"

#include <QByteArray>
#include <QLocalServer>
#include <QLocalSocket>
#include <QObject>
#include <QPointer>
#include <QString>

class AppSettings;
class MaximaReference;
class WorkspaceManager;

// Embedded MCP server living inside the running SMaxPlus GUI process.
//
// Listens on a per-user QLocalServer (Unix domain socket on Linux/macOS, named pipe on
// Windows) when AppSettings::mcpEnabled is true. Serves one active MCP client at a time
// over newline-delimited JSON-RPC 2.0.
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

private:
    void syncWithSettings();
    void handleNewConnection();
    void rejectExtraClient(QLocalSocket *extra);
    void handleClientReadyRead();
    void handleClientDisconnected();
    void rejectOversizedClient();
    void sendToClient(const QByteArray &jsonBytes);
    void setStatusText(const QString &text);

    QPointer<AppSettings> m_settings;
    QString m_socketName;
    McpTools m_tools;
    McpProtocol m_protocol;
    QLocalServer m_server;
    QPointer<QLocalSocket> m_client;
    QByteArray m_readBuffer;
    QString m_clientName;
    QString m_statusText = QStringLiteral("Disabled");
};
