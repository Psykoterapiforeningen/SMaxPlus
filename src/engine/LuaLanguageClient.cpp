#include "LuaLanguageClient.h"

#include "app/LuaCellFileStore.h"

#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>

#include <algorithm>
#include <utility>

namespace {

const QByteArray kContentLength = QByteArrayLiteral("content-length:");

QString normalizedUriForComparison(const QString &uri)
{
    const QUrl url(uri);
    if (url.isLocalFile()) {
        QString local = QDir::cleanPath(url.toLocalFile());
        if (local.size() >= 2 && local.at(1) == QLatin1Char(':')) {
            local[0] = local.at(0).toLower();
        }
#ifdef Q_OS_WIN
        return local.toLower();
#else
        return local;
#endif
    }
    return url.isValid() ? url.toString(QUrl::FullyEncoded) : uri;
}

bool sameDocumentUri(const QString &first, const QString &second)
{
    return normalizedUriForComparison(first) == normalizedUriForComparison(second);
}

QJsonObject request(int id, const QString &method, const QJsonObject &params)
{
    return QJsonObject{
        {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
        {QStringLiteral("id"), id},
        {QStringLiteral("method"), method},
        {QStringLiteral("params"), params},
    };
}

QJsonObject notification(const QString &method, const QJsonObject &params)
{
    return QJsonObject{
        {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
        {QStringLiteral("method"), method},
        {QStringLiteral("params"), params},
    };
}

} // namespace

LuaLanguageClient::LuaLanguageClient() = default;

LuaLanguageClient::~LuaLanguageClient()
{
    close();
}

bool LuaLanguageClient::isOpen() const
{
    return m_open && m_process.state() == QProcess::Running;
}

QByteArray LuaLanguageClient::encode(const QJsonObject &message)
{
    const QByteArray body = QJsonDocument(message).toJson(QJsonDocument::Compact);
    QByteArray frame = QByteArrayLiteral("Content-Length: ");
    frame += QByteArray::number(body.size());
    frame += QByteArrayLiteral("\r\n\r\n");
    frame += body;
    return frame;
}

QVector<QJsonObject> LuaLanguageClient::decode(QByteArray *buffer)
{
    QVector<QJsonObject> messages;
    if (!buffer) {
        return messages;
    }
    while (true) {
        const qsizetype headerEnd = buffer->indexOf("\r\n\r\n");
        if (headerEnd < 0) {
            if (buffer->size() > kMaxHeaderBytes) {
                buffer->clear();
            }
            return messages;
        }
        if (headerEnd > kMaxHeaderBytes) {
            buffer->clear();
            return messages;
        }
        qsizetype contentLength = -1;
        const QList<QByteArray> headerLines = buffer->left(headerEnd).split('\n');
        for (const QByteArray &headerLine : headerLines) {
            const QByteArray line = headerLine.trimmed();
            if (!line.toLower().startsWith(kContentLength)) {
                continue;
            }
            bool ok = false;
            const qlonglong parsed = line.mid(kContentLength.size()).trimmed().toLongLong(&ok);
            if (ok && parsed >= 0 && parsed <= kMaxFrameBytes) {
                contentLength = static_cast<qsizetype>(parsed);
            } else {
                contentLength = -1;
            }
        }
        if (contentLength < 0) {
            // An unusable frame cannot be resynchronized: give up on the stream so
            // that the caller times out and falls back to syntax-only diagnostics.
            buffer->clear();
            return messages;
        }
        const qsizetype frameEnd = headerEnd + 4 + contentLength;
        if (buffer->size() < frameEnd) {
            return messages;
        }
        const QByteArray body = buffer->mid(headerEnd + 4, contentLength);
        buffer->remove(0, frameEnd);

        QJsonParseError error{};
        const QJsonDocument document = QJsonDocument::fromJson(body, &error);
        if (error.error != QJsonParseError::NoError || !document.isObject()) {
            // A malformed body is skipped; the next frame is still readable because
            // the length told us where it starts.
            continue;
        }
        messages.append(document.object());
    }
}

QJsonObject LuaLanguageClient::initializeParams(const QString &workspaceDirectory)
{
    QJsonObject params;
    // The cells are synthetic documents in a workspace of their own, so the server
    // never indexes a project the user did not ask it to touch. The root is not
    // optional: with a null root, lua-language-server 3.19.2 answers the handshake
    // and then publishes no diagnostics at all.
    params.insert(QStringLiteral("processId"), QJsonValue::Null);
    params.insert(QStringLiteral("clientInfo"),
                  QJsonObject{{QStringLiteral("name"), QStringLiteral("SMaxPlus")}});
    if (workspaceDirectory.isEmpty()) {
        params.insert(QStringLiteral("rootUri"), QJsonValue::Null);
        params.insert(QStringLiteral("workspaceFolders"), QJsonValue::Null);
    } else {
        const QUrl root = QUrl::fromLocalFile(workspaceDirectory);
        const QString rootUri = root.toString(QUrl::FullyEncoded);
        params.insert(QStringLiteral("rootUri"), rootUri);
        params.insert(QStringLiteral("workspaceFolders"),
                      QJsonArray{QJsonObject{{QStringLiteral("uri"), rootUri},
                                             {QStringLiteral("name"), QStringLiteral("SMaxPlus")}}});
    }
    params.insert(QStringLiteral("capabilities"),
                  QJsonObject{
                      {QStringLiteral("textDocument"),
                       QJsonObject{
                           {QStringLiteral("synchronization"),
                            QJsonObject{{QStringLiteral("dynamicRegistration"), false},
                                        {QStringLiteral("didSave"), false},
                                        {QStringLiteral("willSave"), false}}},
                           {QStringLiteral("publishDiagnostics"),
                            QJsonObject{{QStringLiteral("relatedInformation"), false}}},
                       }},
                  });
    // No initializationOptions: lua-language-server 3.19.2 ignores them, and a key
    // a future version does understand would be a guess. The settings that matter
    // travel in the workspace .luarc.json instead, which was verified to work.
    return params;
}

QString LuaLanguageClient::defaultWorkspaceDirectory()
{
    const QString data = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (data.isEmpty()) {
        return {};
    }
    return QDir(data).filePath(QStringLiteral("lua-lsp"));
}

QString LuaLanguageClient::prepareWorkspace(const QString &directory, bool hideFormattingWarnings)
{
    if (directory.isEmpty() || !QDir().mkpath(directory)) {
        return {};
    }
    // The sandbox every cell runs in. Without this declaration the server reports
    // an undefined global for the most ordinary cell there is.
    static const char kBaseConfig[] = R"JSON({
  "runtime": {"version": "Lua 5.4"},
  "diagnostics": {"globals": ["smax"]},
  "workspace": {"checkThirdParty": false, "library": []}
}
)JSON";
    // Style, whitespace, naming, and ambiguity diagnostics do not matter for a
    // notebook cell: assigning a lowercase global is how a cell publishes a shared
    // symbol, and formatting is the editor's business. Semantic checks such as
    // undefined-global and type-check stay enabled.
    static const char kHiddenConfig[] = R"JSON({
  "runtime": {"version": "Lua 5.4"},
  "diagnostics": {
    "globals": ["smax"],
    "disable": [
      "lowercase-global",
      "trailing-space",
      "codestyle-check",
      "name-style-check",
      "spell-check",
      "newline-call",
      "newfield-call",
      "global-element"
    ]
  },
  "workspace": {"checkThirdParty": false, "library": []}
}
)JSON";
    const QByteArray wanted(hideFormattingWarnings ? kHiddenConfig : kBaseConfig);
    const QString configPath = QDir(directory).filePath(QStringLiteral(".luarc.json"));
    {
        QFile config(configPath);
        if (config.open(QIODevice::ReadOnly) && config.readAll() == wanted) {
            return directory;
        }
    }
    QSaveFile config(configPath);
    if (!config.open(QIODevice::WriteOnly) || config.write(wanted) != wanted.size()
        || !config.commit()) {
        return {};
    }
    return directory;
}

QString LuaLanguageClient::documentUri(const QString &directory, const QString &cellId)
{
    if (directory.isEmpty() || !LuaCellFileStore::isValidCellId(cellId)) {
        return {};
    }
    const QDir dir(directory);
    return QUrl::fromLocalFile(dir.filePath(cellId + QStringLiteral(".lua"))).toString(QUrl::FullyEncoded);
}

QJsonObject LuaLanguageClient::didOpenParams(const QString &uri, const QString &source,
                                             bool expressionCell, int version)
{
    // The server reads line by line; a trailing newline keeps the last line from
    // looking truncated. Expression cells need the same "return " wrapper the
    // engine compiles them with, or every expression cell is a syntax error.
    const QString wrapped = (expressionCell ? QStringLiteral("return ") : QString()) + source;
    const QString text = wrapped.endsWith(u'\n') ? wrapped : wrapped + u'\n';
    return QJsonObject{
        {QStringLiteral("textDocument"),
         QJsonObject{
             {QStringLiteral("uri"), uri},
             {QStringLiteral("languageId"), QStringLiteral("lua")},
             {QStringLiteral("version"), version},
             {QStringLiteral("text"), text},
         }},
    };
}

QVector<LuaDiagnostic> LuaLanguageClient::parsePublishDiagnostics(const QJsonObject &notification,
                                                                 const QString &uri,
                                                                 bool expressionCell)
{
    QVector<LuaDiagnostic> diagnostics;
    const QJsonObject params = notification.value(QStringLiteral("params")).toObject();
    const QString published = params.value(QStringLiteral("uri")).toString();
    if (!uri.isEmpty() && !sameDocumentUri(published, uri)) {
        return diagnostics;
    }

    const QJsonArray items = params.value(QStringLiteral("diagnostics")).toArray();
    for (const QJsonValue &value : items) {
        const QJsonObject item = value.toObject();
        const QJsonObject start =
            item.value(QStringLiteral("range")).toObject().value(QStringLiteral("start")).toObject();
        LuaDiagnostic diagnostic;
        // The protocol counts lines and columns from zero, the editor from one.
        diagnostic.line = start.value(QStringLiteral("line")).toInt(-1) + 1;
        diagnostic.column = start.value(QStringLiteral("character")).toInt(-1) + 1;
        if (expressionCell && diagnostic.line == 1 && diagnostic.column > 0) {
            diagnostic.column = std::max(1, diagnostic.column - 7);
        }
        QString message = item.value(QStringLiteral("message")).toString().trimmed();
        const QString code = item.value(QStringLiteral("code")).toString();
        if (!code.isEmpty() && !message.contains(code)) {
            message = QStringLiteral("(%1) %2").arg(code, message);
        }
        if (diagnostic.line < 1 || message.isEmpty()) {
            continue;
        }
        diagnostic.message = message;
        diagnostics.append(diagnostic);
    }
    return diagnostics;
}

bool LuaLanguageClient::send(const QJsonObject &message)
{
    if (m_process.state() != QProcess::Running) {
        m_open = false;
        return false;
    }
    const QByteArray frame = encode(message);
    if (m_process.write(frame) != frame.size()) {
        return false;
    }
    while (m_process.bytesToWrite() > 0) {
        if (m_process.state() != QProcess::Running) {
            m_open = false;
            return false;
        }
        if (!m_process.waitForBytesWritten(kExitTimeoutMs)) {
            return false;
        }
    }
    return true;
}

bool LuaLanguageClient::takeMessage(QJsonObject *message, int timeoutMs)
{
    if (!message) {
        return false;
    }
    if (!m_pending.isEmpty()) {
        *message = m_pending.dequeue();
        return true;
    }

    // Moves whatever the server has written so far into the frame buffer.
    const auto drain = [this] {
        m_buffer += m_process.readAllStandardOutput();
        const QVector<QJsonObject> batch = decode(&m_buffer);
        for (const QJsonObject &decoded : batch) {
            m_pending.enqueue(decoded);
        }
    };

    QElapsedTimer timer;
    timer.start();
    while (m_process.state() == QProcess::Running) {
        drain();
        if (!m_pending.isEmpty()) {
            *message = m_pending.dequeue();
            return true;
        }
        const int remaining = timeoutMs - static_cast<int>(timer.elapsed());
        if (remaining <= 0) {
            return false;
        }
        if (!m_process.waitForReadyRead(remaining)) {
            break;
        }
    }
    // The server may have answered and exited in one go.
    drain();
    if (!m_pending.isEmpty()) {
        *message = m_pending.dequeue();
        return true;
    }
    return false;
}

void LuaLanguageClient::answerServerRequest(const QJsonObject &request)
{
    // A server may block on its own requests (client/registerCapability and
    // friends). This client supports none of the registered features, so an empty
    // result is the honest answer.
    QJsonObject response{
        {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
        {QStringLiteral("id"), request.value(QStringLiteral("id"))},
        {QStringLiteral("result"), QJsonValue::Null},
    };
    send(response);
}

bool LuaLanguageClient::readResponse(int id, QJsonObject *response, int timeoutMs)
{
    if (!response) {
        return false;
    }
    QElapsedTimer timer;
    timer.start();
    QJsonObject message;
    while (true) {
        const int remaining = timeoutMs - static_cast<int>(timer.elapsed());
        if (remaining <= 0) {
            return false;
        }
        if (!takeMessage(&message, remaining)) {
            return false;
        }
        const bool hasMethod = message.contains(QStringLiteral("method"));
        const bool hasId = message.contains(QStringLiteral("id"));
        if (hasMethod && hasId) {
            answerServerRequest(message);
            continue;
        }
        if (!hasMethod && message.value(QStringLiteral("id")).toInt(-1) == id) {
            *response = message;
            return true;
        }
        // Notifications and unrelated responses are dropped.
    }
    return false;
}

bool LuaLanguageClient::open(const QString &serverPath, const QString &workspaceDirectory,
                             int initializeTimeoutMs)
{
    const QString program = serverPath.trimmed();
    if (program.isEmpty() || isOpen()) {
        return false;
    }
    // A crashed server leaves m_open set while the process is gone. Reset the
    // stale state so a later check round can start a fresh server.
    if (m_process.state() != QProcess::NotRunning) {
        m_process.kill();
        m_process.waitForFinished(kKillTimeoutMs);
    }
    m_open = false;
    m_buffer.clear();
    m_pending.clear();

    m_process.setStandardErrorFile(QProcess::nullDevice());
    m_process.setProgram(program);
    m_process.start();
    if (!m_process.waitForStarted(kStartTimeoutMs)) {
        qWarning() << "lua-language-server did not start:" << m_process.errorString();
        close();
        return false;
    }

    if (!send(request(kInitializeId, QStringLiteral("initialize"), initializeParams(workspaceDirectory)))) {
        qWarning() << "lua-language-server closed its input during initialize";
        close();
        return false;
    }
    QJsonObject response;
    if (!readResponse(kInitializeId, &response, initializeTimeoutMs)) {
        qWarning() << "lua-language-server did not answer initialize";
        close();
        return false;
    }
    if (response.contains(QStringLiteral("error"))) {
        qWarning() << "lua-language-server rejected initialize:"
                   << response.value(QStringLiteral("error"));
        close();
        return false;
    }
    if (!send(notification(QStringLiteral("initialized"), QJsonObject()))) {
        close();
        return false;
    }
    m_open = true;
    return true;
}

LuaLanguageClient::Result LuaLanguageClient::diagnose(const QString &uri, const QString &source,
                                                      bool expressionCell, int timeoutMs)
{
    Result result;
    if (!isOpen() || uri.isEmpty()) {
        return result;
    }
    if (source.toUtf8().size() > kMaxDocumentBytes) {
        qWarning() << "Skipping lua-language-server for an oversized cell";
        return result;
    }

    // Drain and discard notifications left over from the previous document
    // (notably the empty publishDiagnostics a server sends after didClose), but
    // still answer server-initiated requests that were queued with them.
    const auto handleStale = [this](const QJsonObject &message) {
        const QString method = message.value(QStringLiteral("method")).toString();
        if (!method.isEmpty() && message.contains(QStringLiteral("id"))) {
            answerServerRequest(message);
        }
    };
    m_buffer += m_process.readAllStandardOutput();
    const QVector<QJsonObject> stale = decode(&m_buffer);
    for (const QJsonObject &message : stale) {
        handleStale(message);
    }
    while (!m_pending.isEmpty()) {
        handleStale(m_pending.dequeue());
    }

    const int version = ++m_nextDocumentVersion;
    const QJsonObject open = didOpenParams(uri, source, expressionCell, version);
    // didOpen is a notification: giving it an id would make the server answer it.
    if (!send(notification(QStringLiteral("textDocument/didOpen"), open))) {
        return result;
    }

    QElapsedTimer timer;
    timer.start();
    QJsonObject message;
    while (true) {
        const int remaining = timeoutMs - static_cast<int>(timer.elapsed());
        if (remaining <= 0) {
            break;
        }
        if (!takeMessage(&message, remaining)) {
            break;
        }
        const QString method = message.value(QStringLiteral("method")).toString();
        if (message.contains(QStringLiteral("id"))) {
            if (!method.isEmpty()) {
                answerServerRequest(message);
            }
            continue;
        }
        if (method != QLatin1String("textDocument/publishDiagnostics")) {
            continue;
        }
        const QJsonObject params = message.value(QStringLiteral("params")).toObject();
        if (!sameDocumentUri(params.value(QStringLiteral("uri")).toString(), uri)) {
            continue;
        }
        const QJsonValue publishedVersion = params.value(QStringLiteral("version"));
        if (!publishedVersion.isUndefined() && !publishedVersion.isNull()
            && publishedVersion.toInt(-1) != version) {
            continue;
        }
        // The first publication for the document is the answer; the server may
        // revise it later, but a cell is never worth a second wait.
        result.ran = true;
        result.diagnostics = parsePublishDiagnostics(message, uri, expressionCell);
        break;
    }

    // Drop the synthetic document again so a long-lived server keeps no cell text.
    send(notification(QStringLiteral("textDocument/didClose"),
                      QJsonObject{{QStringLiteral("textDocument"),
                                   QJsonObject{{QStringLiteral("uri"), uri}}}}));
    return result;
}

void LuaLanguageClient::close()
{
    const bool wasOpen = m_open;
    m_open = false;
    if (m_process.state() != QProcess::NotRunning) {
        if (wasOpen && m_process.state() == QProcess::Running) {
            if (send(request(kShutdownId, QStringLiteral("shutdown"), QJsonObject()))) {
                QJsonObject ignored;
                readResponse(kShutdownId, &ignored, kShutdownTimeoutMs);
                send(notification(QStringLiteral("exit"), QJsonObject()));
            }
        }
        if (!wasOpen) {
            // A failed or timed-out handshake has no protocol state to preserve.
            m_process.kill();
            m_process.waitForFinished(kKillTimeoutMs);
        } else if (!m_process.waitForFinished(kExitTimeoutMs)) {
            m_process.kill();
            m_process.waitForFinished(kKillTimeoutMs);
        }
    }
    m_buffer.clear();
    m_pending.clear();
}
