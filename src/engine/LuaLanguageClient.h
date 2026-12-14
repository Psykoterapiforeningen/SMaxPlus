#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QProcess>
#include <QQueue>
#include <QString>
#include <QVector>

#include "LuaSyntaxChecker.h"

// Minimal client for lua-language-server, used for Lua cell diagnostics.
//
// Option E of docs/developer/LUA_EDITOR_ASSISTANCE.md. The server is started on
// demand, cells are opened as synthetic documents whose text arrives in
// textDocument/didOpen (no cell file is ever written for this), and the client
// shuts the server down when the check round ends.
//
// Everything here is best effort: a missing binary, a failed handshake, a
// timeout, or a malformed frame simply reports "no result" so the caller can
// keep the syntax-only diagnostics. A language server must never be able to
// block typing or evaluation.
class LuaLanguageClient
{
public:
    static constexpr int kStartTimeoutMs = 5000;
    static constexpr int kInitTimeoutMs = 8000;
    static constexpr int kDiagnosticTimeoutMs = 5000;
    static constexpr int kShutdownTimeoutMs = 2000;
    static constexpr int kExitTimeoutMs = 2000;
    static constexpr int kKillTimeoutMs = 1000;
    // A frame larger than this is treated as a broken stream.
    static constexpr int kMaxFrameBytes = 4 * 1024 * 1024;
    // An unterminated header larger than this is treated as a broken stream.
    static constexpr int kMaxHeaderBytes = 64 * 1024;
    // Cells above this size are not sent, matching LuaSyntaxChecker.
    static constexpr int kMaxDocumentBytes = 512 * 1024;

    static constexpr int kInitializeId = 1;
    static constexpr int kShutdownId = 2;

    struct Result {
        // False when the server produced no answer for the document. Callers must
        // not replace existing diagnostics with an empty list in that case.
        bool ran = false;
        QVector<LuaDiagnostic> diagnostics;
    };

    LuaLanguageClient();
    ~LuaLanguageClient();

    LuaLanguageClient(const LuaLanguageClient &) = delete;
    LuaLanguageClient &operator=(const LuaLanguageClient &) = delete;

    // A folder of its own below the data directory. It must not be the cell-file
    // folder: on Linux AppDataLocation and AppLocalDataLocation are the same path,
    // so sharing it would hand the server the user's cell files and let a stale
    // file on disk shadow the text sent in didOpen.
    static QString defaultWorkspaceDirectory();

    // Creates the workspace the synthetic documents live in and writes the
    // .luarc.json that declares the sandbox global. Returns the directory, or an
    // empty string when it cannot be created. Verified against lua-language-server
    // 3.19.2: the server reads this file, and ignores both initializationOptions
    // and a workspace/didChangeConfiguration push. "hideFormattingWarnings"
    // disables the style/formatting diagnostics that do not fit notebook cells.
    static QString prepareWorkspace(const QString &directory, bool hideFormattingWarnings = true);

    // Starts the server and completes initialize/initialized. "workspaceDirectory"
    // becomes the rootUri, because a server that gets no workspace publishes no
    // diagnostics at all. Returns false and leaves the client closed when any step
    // fails.
    bool open(const QString &serverPath, const QString &workspaceDirectory,
              int initializeTimeoutMs = kInitTimeoutMs);

    // Opens the cell as a synthetic document, waits for its diagnostics, then
    // closes it again. An expression cell is wrapped as "return <source>" so the
    // server parses it as the engine would. Requires a successful open().
    Result diagnose(const QString &uri, const QString &source, bool expressionCell = false,
                    int timeoutMs = kDiagnosticTimeoutMs);

    // shutdown/exit, then a kill if the server lingers. Safe to call twice and
    // from the destructor.
    void close();

    bool isOpen() const;

    // --- helpers, unit tested without a server ---------------------------

    // "Content-Length: <n>\r\n\r\n<json>"
    static QByteArray encode(const QJsonObject &message);

    // Removes every complete frame from *buffer and returns its messages. A
    // partial frame stays in the buffer; an unusable header clears it so that a
    // broken stream ends in a timeout instead of an endless parse.
    static QVector<QJsonObject> decode(QByteArray *buffer);

    static QJsonObject initializeParams(const QString &workspaceDirectory = {});

    // file:// URI for a cell. The file does not exist and never will: its content
    // only travels in didOpen.
    static QString documentUri(const QString &directory, const QString &cellId);

    static QJsonObject didOpenParams(const QString &uri, const QString &source,
                                     bool expressionCell = false, int version = 1);

    // Converts the LSP's 0-based positions to the editor's 1-based ones and
    // prefixes the diagnostic code the way luacheck reports it. Notifications for
    // another document yield nothing. Expression cells shift line-1 columns back
    // by the width of the "return " prefix.
    static QVector<LuaDiagnostic> parsePublishDiagnostics(const QJsonObject &notification,
                                                          const QString &uri,
                                                          bool expressionCell = false);

private:
    bool send(const QJsonObject &message);
    bool takeMessage(QJsonObject *message, int timeoutMs);
    bool readResponse(int id, QJsonObject *response, int timeoutMs);
    void answerServerRequest(const QJsonObject &request);

    QProcess m_process;
    QByteArray m_buffer;
    QQueue<QJsonObject> m_pending;
    int m_nextDocumentVersion = 0;
    bool m_open = false;
};
