#include "McpServer.h"

#include "app/AppSettings.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QRegularExpression>
#include <QTimer>

#include <memory>

namespace {

constexpr qsizetype MaxBufferBytes = 16 * 1024 * 1024; // 16 MiB safety cap

QString currentUserToken()
{
    QString user = qEnvironmentVariable("USER");
    if (user.isEmpty()) {
        user = qEnvironmentVariable("USERNAME");
    }
    if (user.isEmpty()) {
        user = QStringLiteral("default");
    }
    static const QRegularExpression nonSafeRe(QStringLiteral("[^A-Za-z0-9_-]"));
    user.replace(nonSafeRe, QStringLiteral("_"));
    return user.left(48);
}

} // namespace

QString McpServer::defaultSocketName()
{
    return QStringLiteral("dk.insanitysmp.smaxplus.mcp-%1").arg(currentUserToken());
}

McpServer::McpServer(WorkspaceManager *workspace,
                     AppSettings *settings,
                     MaximaReference *reference,
                     const QString &socketName,
                     QObject *parent)
    : QObject(parent)
    , m_settings(settings)
    , m_socketName(socketName.isEmpty() ? defaultSocketName() : socketName)
    , m_tools(workspace, settings, reference, this)
    , m_protocol(&m_tools, this)
    , m_server(this)
{
    connect(&m_server, &QLocalServer::newConnection, this, &McpServer::handleNewConnection);
    connect(&m_protocol, &McpProtocol::sendMessage, this, &McpServer::sendToClient);
    connect(&m_protocol, &McpProtocol::clientIdentified, this, [this](const QString &name) {
        m_clientName = name;
        setStatusText(QStringLiteral("Connected (%1)").arg(m_clientName));
    });

    if (m_settings) {
        connect(m_settings, &AppSettings::mcpSettingsChanged, this, &McpServer::syncWithSettings);
        syncWithSettings();
    }
}

McpServer::~McpServer()
{
    stop();
}

bool McpServer::isListening() const { return m_server.isListening(); }
bool McpServer::isClientConnected() const { return m_client != nullptr; }
QString McpServer::clientName() const { return m_clientName; }
QString McpServer::socketName() const { return m_socketName; }
QString McpServer::statusText() const { return m_statusText; }

QString McpServer::clientConfigSnippet() const
{
    const QString exe = QCoreApplication::applicationFilePath();
    const QString cmd = exe.isEmpty() ? QStringLiteral("smaxplus") : exe;
    const QJsonObject snippet{
        {QStringLiteral("mcpServers"), QJsonObject{
            {QStringLiteral("smaxplus"), QJsonObject{
                {QStringLiteral("command"), cmd},
                {QStringLiteral("args"), QJsonArray{QStringLiteral("--mcp")}},
            }},
        }},
    };
    return QString::fromUtf8(QJsonDocument(snippet).toJson(QJsonDocument::Indented)).trimmed();
}

McpTools *McpServer::tools() { return &m_tools; }
McpProtocol *McpServer::protocol() { return &m_protocol; }

void McpServer::setStatusText(const QString &text)
{
    if (m_statusText == text) {
        Q_EMIT statusChanged();
        return;
    }
    m_statusText = text;
    Q_EMIT statusChanged();
}

void McpServer::syncWithSettings()
{
    if (!m_settings) {
        return;
    }
    if (m_settings->mcpEnabled()) {
        if (!m_server.isListening()) {
            start();
        }
    } else {
        stop();
    }
}

bool McpServer::start()
{
    if (m_server.isListening()) {
        return true;
    }

    // Check whether another SMaxPlus window is already serving MCP on this socket.
    QLocalSocket probe;
    probe.connectToServer(m_socketName);
    if (probe.waitForConnected(150)) {
        probe.abort();
        setStatusText(QStringLiteral("MCP server already active in another window"));
        return false;
    }

    // Clean up any stale socket left behind by a crashed instance.
    QLocalServer::removeServer(m_socketName);
    m_server.setSocketOptions(QLocalServer::UserAccessOption);

    if (!m_server.listen(m_socketName)) {
        setStatusText(QStringLiteral("Failed to listen: %1").arg(m_server.errorString()));
        return false;
    }

    setStatusText(QStringLiteral("Listening (no client connected)"));
    return true;
}

void McpServer::stop()
{
    if (m_client) {
        QLocalSocket *sock = m_client;
        m_client = nullptr;
        disconnect(sock, nullptr, this, nullptr);
        sock->disconnectFromServer();
        sock->deleteLater();
    }
    m_readBuffer.clear();
    m_clientName.clear();
    m_protocol.resetSession();

    if (m_server.isListening()) {
        m_server.close();
    }
    setStatusText(QStringLiteral("Disabled"));
}

void McpServer::handleNewConnection()
{
    while (m_server.hasPendingConnections()) {
        QLocalSocket *sock = m_server.nextPendingConnection();
        if (!sock) {
            continue;
        }
        if (m_client) {
            rejectExtraClient(sock);
            continue;
        }

        sock->setReadBufferSize(MaxBufferBytes + 1);
        m_client = sock;
        m_readBuffer.clear();
        m_clientName = QStringLiteral("MCP client");
        m_protocol.resetSession();

        connect(sock, &QLocalSocket::readyRead, this, &McpServer::handleClientReadyRead);
        connect(sock, &QLocalSocket::disconnected, this, &McpServer::handleClientDisconnected);
        connect(sock, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError) {
            if (m_client && m_client->state() == QLocalSocket::UnconnectedState) {
                handleClientDisconnected();
            }
        });

        setStatusText(QStringLiteral("Connected (%1)").arg(m_clientName));
    }
}

void McpServer::rejectExtraClient(QLocalSocket *extra)
{
    if (extra->state() == QLocalSocket::UnconnectedState) {
        extra->deleteLater();
        return;
    }
    extra->setReadBufferSize(MaxBufferBytes + 1);
    auto *timer = new QTimer(extra);
    timer->setSingleShot(true);

    const auto sendRejectionAndClose = [extra, timer](const QJsonValue &id) {
        timer->stop();
        disconnect(extra, &QLocalSocket::readyRead, nullptr, nullptr);
        const QByteArray frame = McpProtocol::makeErrorFrame(
            id,
            -32000,
            QStringLiteral("Another MCP client is already connected to SMaxPlus."));
        extra->write(frame);
        extra->write("\n");
        extra->flush();
        extra->disconnectFromServer();
    };

    connect(extra, &QLocalSocket::disconnected, extra, &QObject::deleteLater);
    auto buffer = std::make_shared<QByteArray>();
    const auto readRequest = [extra, buffer, sendRejectionAndClose]() {
        const qsizetype start = buffer->size();
        buffer->append(extra->read(MaxBufferBytes + 1 - buffer->size()));
        const qsizetype nl = buffer->indexOf('\n', start);
        if (nl < 0 && buffer->size() <= MaxBufferBytes) {
            return;
        }
        QJsonValue id = QJsonValue::Null;
        if (nl >= 0 && nl < MaxBufferBytes) {
            const QJsonDocument doc = QJsonDocument::fromJson(buffer->left(nl).trimmed());
            if (doc.isObject() && doc.object().contains(QStringLiteral("id"))) {
                id = doc.object().value(QStringLiteral("id"));
            }
        }
        buffer->clear();
        sendRejectionAndClose(id);
    };
    connect(extra, &QLocalSocket::readyRead, extra, readRequest);
    connect(timer, &QTimer::timeout, extra, [sendRejectionAndClose]() {
        sendRejectionAndClose(QJsonValue::Null);
    });
    timer->start(2000);
    if (extra->bytesAvailable() > 0) {
        readRequest();
    }
}

void McpServer::handleClientReadyRead()
{
    if (!m_client) {
        return;
    }
    // A previous readyRead already checked the partial line for a delimiter.
    qsizetype scanFrom = m_readBuffer.size();
    m_readBuffer.append(m_client->read(MaxBufferBytes + 1 - m_readBuffer.size()));
    if (m_readBuffer.size() > MaxBufferBytes) {
        m_readBuffer.clear();
        disconnect(m_client, &QLocalSocket::readyRead, this, &McpServer::handleClientReadyRead);
        sendToClient(McpProtocol::makeErrorFrame(
            QJsonValue::Null,
            McpProtocol::ErrorInvalidRequest,
            QStringLiteral("Incoming message exceeded maximum size.")));
        m_client->disconnectFromServer();
        return;
    }

    while (true) {
        const qsizetype nl = m_readBuffer.indexOf('\n', scanFrom);
        if (nl < 0) {
            break;
        }
        QByteArray line = m_readBuffer.left(nl);
        m_readBuffer.remove(0, nl + 1);
        scanFrom = 0;
        if (line.endsWith('\r')) {
            line.chop(1);
        }
        if (!QByteArrayView(line).trimmed().isEmpty()) {
            m_protocol.handleMessage(line);
        }
    }
}

void McpServer::handleClientDisconnected()
{
    if (m_client) {
        QLocalSocket *sock = m_client;
        m_client = nullptr;
        disconnect(sock, nullptr, this, nullptr);
        sock->deleteLater();
    }
    m_readBuffer.clear();
    m_clientName.clear();
    m_protocol.resetSession();

    if (m_server.isListening()) {
        setStatusText(QStringLiteral("Listening (no client connected)"));
    } else {
        setStatusText(QStringLiteral("Disabled"));
    }
}

void McpServer::sendToClient(const QByteArray &jsonBytes)
{
    if (!m_client || m_client->state() != QLocalSocket::ConnectedState) {
        return;
    }
    m_client->write(jsonBytes);
    m_client->write("\n");
    m_client->flush();
}
