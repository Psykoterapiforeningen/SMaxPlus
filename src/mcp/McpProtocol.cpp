#include "McpProtocol.h"

#include <KLocalizedString>
#include "McpTools.h"

#include <QJsonDocument>
#include <QJsonParseError>

namespace {

QString negotiateProtocolVersion(const QString &requested)
{
    static const QStringList supported = {
        QStringLiteral("2025-06-18"),
        QStringLiteral("2025-03-26"),
        QStringLiteral("2024-11-05"),
    };
    if (supported.contains(requested)) {
        return requested;
    }
    return QString::fromLatin1(McpProtocol::ProtocolVersion);
}

} // namespace

McpProtocol::McpProtocol(McpTools *tools, QObject *parent)
    : QObject(parent)
    , m_tools(tools)
{
    if (m_tools) {
        connect(m_tools, &McpTools::toolsChanged, this, [this]() {
            if (m_initialized) {
                sendNotification(QStringLiteral("notifications/tools/list_changed"));
            }
        });
    }
}

McpProtocol::~McpProtocol() = default;

void McpProtocol::resetSession()
{
    m_initialized = false;
    m_clientName.clear();
    ++m_sessionGeneration;
}

bool McpProtocol::isInitialized() const { return m_initialized; }
QString McpProtocol::clientName() const { return m_clientName; }

QByteArray McpProtocol::makeErrorFrame(const QJsonValue &id, int code, const QString &message)
{
    QJsonObject obj{
        {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
        {QStringLiteral("id"), id.isUndefined() ? QJsonValue(QJsonValue::Null) : id},
        {QStringLiteral("error"), QJsonObject{
            {QStringLiteral("code"), code},
            {QStringLiteral("message"), message},
        }},
    };
    return QJsonDocument(obj).toJson(QJsonDocument::Compact);
}

void McpProtocol::handleMessage(const QByteArray &rawMessage)
{
    const QByteArray trimmed = rawMessage.trimmed();
    if (trimmed.isEmpty()) {
        return;
    }

    QJsonParseError parseErr;
    const QJsonDocument doc = QJsonDocument::fromJson(trimmed, &parseErr);
    if (parseErr.error != QJsonParseError::NoError) {
        // QJsonDocument accepts only objects and arrays on supported Qt versions.
        // A valid primitive is JSON too, but cannot be a JSON-RPC request.
        const QJsonDocument wrapped = QJsonDocument::fromJson('[' + trimmed + ']');
        if (wrapped.isArray() && wrapped.array().size() == 1) {
            sendError(QJsonValue::Null, ErrorInvalidRequest, QStringLiteral("Invalid Request: expected an object."));
        } else {
            sendError(QJsonValue::Null, ErrorParse,
                      QStringLiteral("Parse error: %1").arg(parseErr.errorString()));
        }
        return;
    }
    if (!doc.isObject()) {
        sendError(QJsonValue::Null, ErrorInvalidRequest, QStringLiteral("Invalid Request: expected an object."));
        return;
    }

    const QJsonObject obj = doc.object();
    const QJsonValue id = obj.value(QStringLiteral("id"));
    if (!id.isUndefined() && !id.isString() && !id.isDouble() && !id.isNull()) {
        sendError(QJsonValue::Null, ErrorInvalidRequest,
                  QStringLiteral("Invalid Request: id must be a string, number, or null."));
        return;
    }
    if (obj.value(QStringLiteral("jsonrpc")).toString() != QStringLiteral("2.0")) {
        sendError(id, ErrorInvalidRequest,
                  QStringLiteral("Invalid Request: missing or unsupported jsonrpc version."));
        return;
    }

    const QJsonValue methodVal = obj.value(QStringLiteral("method"));
    if (!methodVal.isString() || methodVal.toString().isEmpty()) {
        // Ignore responses if a client ever sends one; otherwise invalid request.
        if (obj.contains(QStringLiteral("result")) || obj.contains(QStringLiteral("error"))) {
            return;
        }
        sendError(id, ErrorInvalidRequest,
                  QStringLiteral("Invalid Request: missing method."));
        return;
    }

    const QString method = methodVal.toString();
    const QJsonValue params = obj.value(QStringLiteral("params"));

    if (id.isUndefined()) {
        handleNotification(method, params);
        return;
    }

    handleRequest(id, method, params);
}

void McpProtocol::handleNotification(const QString &method, const QJsonValue &)
{
    if (method == QStringLiteral("notifications/initialized")) {
        m_initialized = true;
    }
    // Other notifications (e.g. notifications/cancelled) require no reply.
}

void McpProtocol::handleRequest(const QJsonValue &id, const QString &method, const QJsonValue &params)
{
    if (method == QStringLiteral("initialize")) {
        const QJsonObject p = params.isObject() ? params.toObject() : QJsonObject();
        const QString requestedVersion = p.value(QStringLiteral("protocolVersion")).toString();
        const QJsonObject clientInfo = p.value(QStringLiteral("clientInfo")).toObject();
        const QString name = clientInfo.value(QStringLiteral("name")).toString().trimmed();
        const QString version = clientInfo.value(QStringLiteral("version")).toString().trimmed();
        if (!name.isEmpty()) {
            m_clientName = version.isEmpty() ? name : QStringLiteral("%1 %2").arg(name, version);
        } else {
            m_clientName = QStringLiteral("MCP client");
        }
        Q_EMIT clientIdentified(m_clientName);

        const QJsonObject result{
            {QStringLiteral("protocolVersion"), negotiateProtocolVersion(requestedVersion)},
            {QStringLiteral("capabilities"), QJsonObject{
                {QStringLiteral("tools"), QJsonObject{
                    {QStringLiteral("listChanged"), true},
                }},
            }},
            {QStringLiteral("serverInfo"), QJsonObject{
                {QStringLiteral("name"), QStringLiteral("smaxplus")},
                {QStringLiteral("title"), QStringLiteral("SMaxPlus")},
                {QStringLiteral("version"), QStringLiteral(SMAXPLUS_VERSION)},
            }},
            {QStringLiteral("instructions"),
             i18n("SMaxPlus mathematical notebook server. Use list_notebooks or get_notebook to inspect open tabs. "
                  "Use add_cell or update_cell with Math, Plot, Markdown, LaTeX, and Image cells. "
                  "Use evaluate_cell or evaluate_expression to run Maxima, and render_plot to view Gnuplot plots.")},
        };
        sendResult(id, result);
        return;
    }

    if (method == QStringLiteral("ping")) {
        sendResult(id, QJsonObject{});
        return;
    }

    if (method == QStringLiteral("tools/list")) {
        if (!m_tools) {
            sendError(id, ErrorInternal, QStringLiteral("Tool registry is not initialized."));
            return;
        }
        sendResult(id, QJsonObject{
            {QStringLiteral("tools"), m_tools->listTools()},
        });
        return;
    }

    if (method == QStringLiteral("tools/call")) {
        if (!m_tools) {
            sendError(id, ErrorInternal, QStringLiteral("Tool registry is not initialized."));
            return;
        }
        if (!params.isObject()) {
            sendError(id, ErrorInvalidParams, QStringLiteral("tools/call requires an object params."));
            return;
        }
        const QJsonObject p = params.toObject();
        const QString toolName = p.value(QStringLiteral("name")).toString();
        if (toolName.isEmpty()) {
            sendError(id, ErrorInvalidParams, QStringLiteral("tools/call requires a non-empty tool 'name'."));
            return;
        }
        if (!m_tools->hasTool(toolName)) {
            sendError(id, ErrorInvalidParams, QStringLiteral("Unknown tool: %1").arg(toolName));
            return;
        }
        const QJsonValue argsVal = p.value(QStringLiteral("arguments"));
        if (!argsVal.isUndefined() && !argsVal.isNull() && !argsVal.isObject()) {
            sendError(id, ErrorInvalidParams, QStringLiteral("tools/call 'arguments' must be an object."));
            return;
        }
        const QJsonObject args = argsVal.isObject() ? argsVal.toObject() : QJsonObject();

        const quint64 gen = m_sessionGeneration;
        QPointer<McpProtocol> self(this);
        m_tools->callTool(toolName, args, [self, gen, id](const QJsonObject &result) {
            if (!self || self->m_sessionGeneration != gen) {
                return; // Client disconnected before async tool finished.
            }
            self->sendResult(id, result);
        });
        return;
    }

    sendError(id, ErrorMethodNotFound, QStringLiteral("Method not found: %1").arg(method));
}

void McpProtocol::sendResult(const QJsonValue &id, const QJsonObject &result)
{
    emitJson(QJsonObject{
        {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
        {QStringLiteral("id"), id},
        {QStringLiteral("result"), result},
    });
}

void McpProtocol::sendError(const QJsonValue &id, int code, const QString &message)
{
    Q_EMIT sendMessage(makeErrorFrame(id, code, message));
}

void McpProtocol::sendNotification(const QString &method, const QJsonObject &params)
{
    QJsonObject obj{
        {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
        {QStringLiteral("method"), method},
    };
    if (!params.isEmpty()) {
        obj.insert(QStringLiteral("params"), params);
    }
    emitJson(obj);
}

void McpProtocol::emitJson(const QJsonObject &obj)
{
    Q_EMIT sendMessage(QJsonDocument(obj).toJson(QJsonDocument::Compact));
}
