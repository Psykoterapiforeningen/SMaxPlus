#include "app/AppSettings.h"
#include "app/LuaCellFileStore.h"
#include "engine/LuaLanguageClient.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QtTest>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef Q_OS_WIN
#include <fcntl.h>
#include <io.h>
#endif

namespace {

void writeFrame(const QJsonObject &message)
{
    const QByteArray frame = LuaLanguageClient::encode(message);
    fwrite(frame.constData(), 1, static_cast<size_t>(frame.size()), stdout);
    fflush(stdout);
}

QJsonValue idOf(const QJsonObject &message)
{
    return message.value(QStringLiteral("id"));
}

QJsonObject diagnosticsFrame(const QString &uri, const QJsonArray &diagnostics, int version = -1)
{
    QJsonObject params{
        {QStringLiteral("uri"), uri},
        {QStringLiteral("diagnostics"), diagnostics},
    };
    if (version >= 0) {
        params.insert(QStringLiteral("version"), version);
    }
    return QJsonObject{
        {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
        {QStringLiteral("method"), QStringLiteral("textDocument/publishDiagnostics")},
        {QStringLiteral("params"), params},
    };
}

QJsonObject publishFrame(const QString &uri)
{
    // One finding with a code on the first line and one without a code on the third,
    // both using the protocol's zero-based positions.
    QJsonArray diagnostics;
    diagnostics.append(QJsonObject{
        {QStringLiteral("range"),
         QJsonObject{{QStringLiteral("start"),
                      QJsonObject{{QStringLiteral("line"), 0}, {QStringLiteral("character"), 2}}}}},
        {QStringLiteral("severity"), 1},
        {QStringLiteral("code"), QStringLiteral("undefined-global")},
        {QStringLiteral("message"), QStringLiteral("Undefined global x.")},
    });
    diagnostics.append(QJsonObject{
        {QStringLiteral("range"),
         QJsonObject{{QStringLiteral("start"),
                      QJsonObject{{QStringLiteral("line"), 2}, {QStringLiteral("character"), 0}}}}},
        {QStringLiteral("message"), QStringLiteral("Unused local y.")},
    });
    return diagnosticsFrame(uri, diagnostics);
}

// A stand-in for lua-language-server, run by re-executing this test binary. It
// answers the handshake and publishes one document's diagnostics, so the frame
// handling, the request matching and the shutdown path are exercised for real.
//
// Modes: "silent" never answers initialize, "no-diagnostics" answers initialize
// but never publishes.
int runFakeServer(const QString &mode)
{
#ifdef Q_OS_WIN
    // The protocol framing is binary; Windows text mode would rewrite \r\n.
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    setvbuf(stdout, nullptr, _IONBF, 0);
    const bool silentInitialize = (mode == QLatin1String("silent"));
    const bool silentDiagnostics = (mode == QLatin1String("no-diagnostics"));
    const bool clearOnClose = (mode == QLatin1String("clear-on-close"));
    const bool nullVersion = (mode == QLatin1String("null-version"));
    const bool pendingRequest = (mode == QLatin1String("pending-request"));
    const bool exitAfterInitialized = (mode == QLatin1String("exit-after-initialized"));
    const bool floodNotifications = (mode == QLatin1String("flood"));
    bool requestSent = false;
    bool requestAcknowledged = false;

    char line[512];
    int contentLength = -1;
    while (true) {
        line[0] = '\0';
        if (!fgets(line, sizeof(line), stdin)) {
            return 0;
        }
        if (std::strncmp(line, "Content-Length:", 15) == 0) {
            contentLength = std::atoi(line + 15);
            continue;
        }
        if (line[0] != '\r' && line[0] != '\n') {
            continue; // another header line
        }
        if (contentLength <= 0) {
            continue;
        }
        QByteArray body(contentLength, '\0');
        if (std::fread(body.data(), 1, static_cast<size_t>(contentLength), stdin)
            != static_cast<size_t>(contentLength)) {
            return 0;
        }
        contentLength = -1;

        QJsonParseError error{};
        const QJsonDocument document = QJsonDocument::fromJson(body, &error);
        if (error.error != QJsonParseError::NoError || !document.isObject()) {
            continue;
        }
        const QJsonObject message = document.object();
        const QString method = message.value(QStringLiteral("method")).toString();
        const bool isRequest = message.contains(QStringLiteral("id")) && !method.isEmpty();

        if (method == QLatin1String("initialize")) {
            if (silentInitialize) {
                continue; // never answer, so the client has to time out
            }
            if (floodNotifications) {
                // Continuously flood notifications without answering initialize.
                const QJsonObject note{
                    {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
                    {QStringLiteral("method"), QStringLiteral("window/logMessage")},
                    {QStringLiteral("params"), QJsonObject{{QStringLiteral("type"), 3},
                                                           {QStringLiteral("message"), QStringLiteral("spam")}}},
                };
                const QByteArray frame = LuaLanguageClient::encode(note);
                for (int i = 0; i < 2000; ++i) {
                    if (fwrite(frame.constData(), 1, static_cast<size_t>(frame.size()), stdout)
                        != static_cast<size_t>(frame.size())) {
                        return 0;
                    }
                    fflush(stdout);
                    QThread::msleep(1);
                }
                continue;
            }
            writeFrame(QJsonObject{
                {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
                {QStringLiteral("id"), idOf(message)},
                {QStringLiteral("result"),
                 QJsonObject{{QStringLiteral("capabilities"), QJsonObject()}}},
            });
        } else if (method == QLatin1String("textDocument/didOpen")) {
            if (silentDiagnostics) {
                continue;
            }
            const QString uri = message.value(QStringLiteral("params"))
                                    .toObject()
                                    .value(QStringLiteral("textDocument"))
                                    .toObject()
                                    .value(QStringLiteral("uri"))
                                    .toString();
            if (pendingRequest && !requestSent) {
                const QJsonObject serverRequest{
                    {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
                    {QStringLiteral("id"), 99},
                    {QStringLiteral("method"), QStringLiteral("client/registerCapability")},
                    {QStringLiteral("params"), QJsonObject()},
                };
                // Send both frames in one write so the client reads the request
                // into its pending queue behind the diagnostics notification.
                const QByteArray batch = LuaLanguageClient::encode(publishFrame(uri))
                    + LuaLanguageClient::encode(serverRequest);
                fwrite(batch.constData(), 1, static_cast<size_t>(batch.size()), stdout);
                fflush(stdout);
                requestSent = true;
            } else if (pendingRequest && !requestAcknowledged) {
                // Stay silent until the client answers the queued request.
            } else if (nullVersion) {
                QJsonObject frame = publishFrame(uri);
                QJsonObject params = frame.value(QStringLiteral("params")).toObject();
                params.insert(QStringLiteral("version"), QJsonValue::Null);
                frame.insert(QStringLiteral("params"), params);
                writeFrame(frame);
            } else {
                writeFrame(publishFrame(uri));
            }
        } else if (method == QLatin1String("initialized") && exitAfterInitialized) {
            return 0;
        } else if (method.isEmpty() && message.contains(QStringLiteral("result"))
                   && idOf(message).toInt(-1) == 99) {
            requestAcknowledged = true;
        } else if (method == QLatin1String("textDocument/didClose") && clearOnClose) {
            // Real servers publish an empty diagnostic list when a document is
            // closed; a reused client must not mistake that for the next answer.
            const QString uri = message.value(QStringLiteral("params"))
                                    .toObject()
                                    .value(QStringLiteral("textDocument"))
                                    .toObject()
                                    .value(QStringLiteral("uri"))
                                    .toString();
            writeFrame(diagnosticsFrame(uri, QJsonArray(), 1));
        } else if (method == QLatin1String("exit")) {
            return 0;
        } else if (isRequest) {
            writeFrame(QJsonObject{
                {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
                {QStringLiteral("id"), idOf(message)},
                {QStringLiteral("result"), QJsonValue::Null},
            });
        }
    }
}

} // namespace

class TestLuaLanguageClient : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    // The fake server is this binary, selected by an environment variable that the
    // client's QProcess inherits. An argument is not an option: the client starts
    // the server with an empty command line.
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        qputenv("SMAX_FAKE_LSP_MODE", "normal");
    }

    void cleanupTestCase()
    {
        qunsetenv("SMAX_FAKE_LSP_MODE");
    }

    // --- framing ----------------------------------------------------------

    void testEncodeFrame()
    {
        const QJsonObject message{{QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
                                  {QStringLiteral("id"), 1},
                                  {QStringLiteral("method"), QStringLiteral("initialize")}};
        const QByteArray body = QJsonDocument(message).toJson(QJsonDocument::Compact);
        const QByteArray frame = LuaLanguageClient::encode(message);

        const QByteArray header = QByteArrayLiteral("Content-Length: ")
            + QByteArray::number(body.size()) + QByteArrayLiteral("\r\n\r\n");
        QCOMPARE(frame, header + body);
    }

    void testDecodeRoundTrip()
    {
        QVector<QJsonObject> sent;
        for (int i = 0; i < 3; ++i) {
            sent.append(QJsonObject{{QStringLiteral("id"), i},
                                    {QStringLiteral("method"), QStringLiteral("m%1").arg(i)}});
        }
        QByteArray buffer;
        for (const QJsonObject &message : sent) {
            buffer += LuaLanguageClient::encode(message);
        }

        const QVector<QJsonObject> decoded = LuaLanguageClient::decode(&buffer);
        QCOMPARE(decoded.size(), 3);
        for (int i = 0; i < decoded.size(); ++i) {
            QCOMPARE(decoded.at(i).value(QStringLiteral("method")).toString(),
                     QStringLiteral("m%1").arg(i));
        }
        QVERIFY(buffer.isEmpty());
    }

    void testDecodeKeepsAPartialFrame()
    {
        QByteArray buffer = LuaLanguageClient::encode(
            QJsonObject{{QStringLiteral("id"), 7}, {QStringLiteral("result"), QJsonValue::Null}});

        // Split in the middle of the body: nothing may be reported yet.
        QByteArray head = buffer.left(buffer.size() / 2);
        QByteArray tail = buffer.mid(head.size());
        QVERIFY(LuaLanguageClient::decode(&head).isEmpty());
        QVERIFY(!head.isEmpty());

        head += tail;
        const QVector<QJsonObject> decoded = LuaLanguageClient::decode(&head);
        QCOMPARE(decoded.size(), 1);
        QCOMPARE(decoded.first().value(QStringLiteral("id")).toInt(), 7);
    }

    void testDecodeAcceptsExtraHeaders()
    {
        // Servers may add Content-Type; the length is what counts.
        const QByteArray body = QByteArrayLiteral("{\"id\":5}");
        QByteArray buffer = QByteArrayLiteral("Content-Type: application/vscode-jsonrpc; charset=utf-8\r\n")
            + QByteArrayLiteral("Content-Length: ") + QByteArray::number(body.size())
            + QByteArrayLiteral("\r\n\r\n") + body;
        const QVector<QJsonObject> decoded = LuaLanguageClient::decode(&buffer);
        QCOMPARE(decoded.size(), 1);
        QCOMPARE(decoded.first().value(QStringLiteral("id")).toInt(), 5);
    }

    void testDecodeSurvivesAMalformedBody()
    {
        // A body that is not JSON is skipped, keeping the following frame readable.
        QByteArray buffer = QByteArrayLiteral("Content-Length: 4\r\n\r\nnope");
        buffer += LuaLanguageClient::encode(QJsonObject{{QStringLiteral("id"), 9}});
        const QVector<QJsonObject> decoded = LuaLanguageClient::decode(&buffer);
        QCOMPARE(decoded.size(), 1);
        QCOMPARE(decoded.first().value(QStringLiteral("id")).toInt(), 9);
    }

    void testDecodeGivesUpOnAnUnusableHeader()
    {
        QByteArray buffer = QByteArrayLiteral("Content-Length: not-a-number\r\n\r\n{}");
        QVERIFY(LuaLanguageClient::decode(&buffer).isEmpty());
        QVERIFY2(buffer.isEmpty(), "The stream must be dropped so the caller times out.");

        // An overlong unterminated header is dropped instead of buffered forever.
        QByteArray unterminated(int(LuaLanguageClient::kMaxHeaderBytes) + 16, 'A');
        QVERIFY(LuaLanguageClient::decode(&unterminated).isEmpty());
        QVERIFY(unterminated.isEmpty());

        // An oversized content-length is rejected before integer overflow.
        QByteArray oversized = QByteArrayLiteral("Content-Length: 999999999999999999999\r\n\r\n{}");
        QVERIFY(LuaLanguageClient::decode(&oversized).isEmpty());
        QVERIFY(oversized.isEmpty());
    }

    // --- protocol payloads ------------------------------------------------

    void testInitializeParamsDescribeTheClient()
    {
        const QJsonObject bare = LuaLanguageClient::initializeParams();
        // Without a directory there is no root: a real server then publishes no
        // diagnostics, but the payload stays valid.
        QVERIFY(bare.value(QStringLiteral("rootUri")).isNull());
        QVERIFY(bare.value(QStringLiteral("workspaceFolders")).isNull());
        QVERIFY(bare.value(QStringLiteral("processId")).isNull());
        QCOMPARE(bare.value(QStringLiteral("clientInfo")).toObject().value(QStringLiteral("name")).toString(),
                 QStringLiteral("SMaxPlus"));
        // lua-language-server ignores initializationOptions, so nothing is guessed
        // into them; the settings live in the workspace .luarc.json.
        QVERIFY(!bare.contains(QStringLiteral("initializationOptions")));

        const QString directory = QDir::tempPath() + QStringLiteral("/smax lsp workspace");
        const QJsonObject params = LuaLanguageClient::initializeParams(directory);
        const QUrl root = QUrl::fromLocalFile(directory);
        const QString encodedRoot = root.toString(QUrl::FullyEncoded);
        QCOMPARE(params.value(QStringLiteral("rootUri")).toString(), encodedRoot);
        const QJsonArray folders = params.value(QStringLiteral("workspaceFolders")).toArray();
        QCOMPARE(folders.size(), 1);
        QCOMPARE(folders.first().toObject().value(QStringLiteral("uri")).toString(), encodedRoot);
        QCOMPARE(folders.first().toObject().value(QStringLiteral("name")).toString(), QStringLiteral("SMaxPlus"));
    }

    void testWorkspaceIsSeparateFromTheCellFiles()
    {
        const QString workspace = LuaLanguageClient::defaultWorkspaceDirectory();
        QVERIFY(workspace.endsWith(QStringLiteral("/lua-lsp")));
        // On Linux the two QStandardPaths locations are the same folder, so this is
        // the check that keeps cell files out of the server's workspace.
        QVERIFY(workspace != LuaCellFileStore::defaultRootDirectory());
        QVERIFY(!workspace.isEmpty());
    }

    void testPrepareWorkspaceWritesTheSandboxDeclaration()
    {
        QTemporaryDir temp;
        const QString directory = temp.filePath(QStringLiteral("lua-cells"));
        QCOMPARE(LuaLanguageClient::prepareWorkspace(directory), directory);
        const QString configPath = QDir(directory).filePath(QStringLiteral(".luarc.json"));
        QFile config(configPath);
        QVERIFY(config.open(QIODevice::ReadOnly));
        const QJsonDocument document = QJsonDocument::fromJson(config.readAll());
        config.close();
        QVERIFY(document.isObject());
        const QJsonObject root = document.object();
        QCOMPARE(root.value(QStringLiteral("runtime")).toObject().value(QStringLiteral("version")).toString(),
                 QStringLiteral("Lua 5.4"));
        // Without this the server reports the sandbox table as an undefined global.
        const QJsonObject diagnostics = root.value(QStringLiteral("diagnostics")).toObject();
        QCOMPARE(diagnostics.value(QStringLiteral("globals")).toArray().first().toString(),
                 QStringLiteral("smax"));
        // Style and formatting findings are off by default, matching the luacheck
        // layer, but real semantic findings stay on.
        QStringList disabled;
        for (const QJsonValue &value : diagnostics.value(QStringLiteral("disable")).toArray()) {
            disabled.append(value.toString());
        }
        QVERIFY2(disabled.contains(QStringLiteral("lowercase-global")), qPrintable(disabled.join(", ")));
        QVERIFY2(disabled.contains(QStringLiteral("trailing-space")), qPrintable(disabled.join(", ")));
        QVERIFY2(!disabled.contains(QStringLiteral("undefined-global")), qPrintable(disabled.join(", ")));

        // A second call keeps the folder usable and does not duplicate anything.
        QCOMPARE(LuaLanguageClient::prepareWorkspace(directory), directory);
        // The config is a hidden file, so it only shows up with QDir::Hidden.
        QCOMPARE(QDir(directory).entryList({QStringLiteral("*.json")}, QDir::Files | QDir::Hidden).size(), 1);
        // A folder that cannot be created is reported instead of a broken workspace.
        QVERIFY(LuaLanguageClient::prepareWorkspace(QString()).isEmpty());
    }

    void testPrepareWorkspaceCanShowFormattingWarnings()
    {
        QTemporaryDir temp;
        const QString directory = temp.filePath(QStringLiteral("lua-cells"));
        QCOMPARE(LuaLanguageClient::prepareWorkspace(directory, false), directory);

        const QString configPath = QDir(directory).filePath(QStringLiteral(".luarc.json"));
        auto readConfig = [&configPath]() {
            QFile config(configPath);
            if (!config.open(QIODevice::ReadOnly)) {
                return QJsonObject();
            }
            return QJsonDocument::fromJson(config.readAll()).object();
        };
        QJsonObject diagnostics = readConfig().value(QStringLiteral("diagnostics")).toObject();
        QVERIFY(diagnostics.value(QStringLiteral("disable")).toArray().isEmpty());
        QCOMPARE(diagnostics.value(QStringLiteral("globals")).toArray().first().toString(),
                 QStringLiteral("smax"));

        // Flipping the setting back rewrites the existing file instead of keeping
        // the stale disable list.
        QCOMPARE(LuaLanguageClient::prepareWorkspace(directory, true), directory);
        diagnostics = readConfig().value(QStringLiteral("diagnostics")).toObject();
        bool disabledLowercaseGlobal = false;
        for (const QJsonValue &value : diagnostics.value(QStringLiteral("disable")).toArray()) {
            if (value.toString() == QLatin1String("lowercase-global")) {
                disabledLowercaseGlobal = true;
            }
        }
        QVERIFY(disabledLowercaseGlobal);
    }

    void testDidOpenParamsCarryTheCellText()
    {
        const QJsonObject params = LuaLanguageClient::didOpenParams(QStringLiteral("file:///tmp/a.lua"),
                                                                   QStringLiteral("local a = 1"));
        const QJsonObject document = params.value(QStringLiteral("textDocument")).toObject();
        QCOMPARE(document.value(QStringLiteral("uri")).toString(), QStringLiteral("file:///tmp/a.lua"));
        QCOMPARE(document.value(QStringLiteral("languageId")).toString(), QStringLiteral("lua"));
        QCOMPARE(document.value(QStringLiteral("version")).toInt(), 1);
        QCOMPARE(document.value(QStringLiteral("text")).toString(), QStringLiteral("local a = 1\n"));

        // A trailing newline is not doubled.
        const QJsonObject withNewline = LuaLanguageClient::didOpenParams(QStringLiteral("file:///tmp/b.lua"),
                                                                        QStringLiteral("local a = 1\n"));
        QCOMPARE(withNewline.value(QStringLiteral("textDocument")).toObject().value(QStringLiteral("text")).toString(),
                 QStringLiteral("local a = 1\n"));

        // Expression cells get the same "return " wrapper as the engine and a
        // caller-chosen document version.
        const QJsonObject expression = LuaLanguageClient::didOpenParams(
            QStringLiteral("file:///tmp/c.lua"), QStringLiteral("2 + 2"), true, 7);
        const QJsonObject expressionDocument = expression.value(QStringLiteral("textDocument")).toObject();
        QCOMPARE(expressionDocument.value(QStringLiteral("text")).toString(), QStringLiteral("return 2 + 2\n"));
        QCOMPARE(expressionDocument.value(QStringLiteral("version")).toInt(), 7);
    }

    void testDocumentUriIsASyntheticFileUri()
    {
        const QString uri = LuaLanguageClient::documentUri(QStringLiteral("/tmp/lua-cells"),
                                                           QStringLiteral("cell-42"));
        QVERIFY2(uri.startsWith(QStringLiteral("file://")), qPrintable(uri));
        QVERIFY2(uri.endsWith(QStringLiteral("cell-42.lua")), qPrintable(uri));
        QVERIFY2(uri.contains(QStringLiteral("/lua-cells/")), qPrintable(uri));

        // A cell id from an untrusted notebook must not escape the workspace.
        QVERIFY(LuaLanguageClient::documentUri(QStringLiteral("/tmp/lua-cells"),
                                               QStringLiteral("../../escape")).isEmpty());
    }

    void testParsePublishDiagnostics()
    {
        const QString uri = LuaLanguageClient::documentUri(QStringLiteral("/tmp/lua-cells"),
                                                           QStringLiteral("cell-1"));
        const QVector<LuaDiagnostic> diagnostics =
            LuaLanguageClient::parsePublishDiagnostics(publishFrame(uri), uri);
        QCOMPARE(diagnostics.size(), 2);
        // Zero-based protocol positions become one-based editor positions.
        QCOMPARE(diagnostics.at(0).line, 1);
        QCOMPARE(diagnostics.at(0).column, 3);
        QCOMPARE(diagnostics.at(0).message, QStringLiteral("(undefined-global) Undefined global x."));
        QCOMPARE(diagnostics.at(1).line, 3);
        QCOMPARE(diagnostics.at(1).column, 1);
        QCOMPARE(diagnostics.at(1).message, QStringLiteral("Unused local y."));

        // Expression cells shift line-1 columns back by the 7-character prefix.
        const QVector<LuaDiagnostic> expression =
            LuaLanguageClient::parsePublishDiagnostics(publishFrame(uri), uri, true);
        QCOMPARE(expression.size(), 2);
        QCOMPARE(expression.at(0).line, 1);
        QCOMPARE(expression.at(0).column, 1);
        QCOMPARE(expression.at(1).line, 3);
        QCOMPARE(expression.at(1).column, 1);
    }

    void testParsePublishDiagnosticsIgnoresOtherDocuments()
    {
        const QString uri = LuaLanguageClient::documentUri(QStringLiteral("/tmp/lua-cells"),
                                                           QStringLiteral("cell-1"));
        QVERIFY(LuaLanguageClient::parsePublishDiagnostics(publishFrame(uri),
                                                           QStringLiteral("file:///tmp/other.lua")).isEmpty());

        // Percent-encoding differences in the published URI still identify the
        // same synthetic document.
        const QString spaced = LuaLanguageClient::documentUri(QStringLiteral("/tmp/smax lsp"),
                                                              QStringLiteral("cell-1"));
        const QJsonObject frame = publishFrame(spaced);
        QCOMPARE(LuaLanguageClient::parsePublishDiagnostics(frame, spaced).size(), 2);
    }

    void testParsePublishDiagnosticsSkipsUnusableItems()
    {
        QJsonArray items;
        items.append(QJsonObject{{QStringLiteral("message"), QStringLiteral("no range")}});
        items.append(QJsonObject{
            {QStringLiteral("range"), QJsonObject{}},
            {QStringLiteral("message"), QString()},
        });
        const QJsonObject notification{
            {QStringLiteral("method"), QStringLiteral("textDocument/publishDiagnostics")},
            {QStringLiteral("params"), QJsonObject{{QStringLiteral("uri"), QStringLiteral("file:///x.lua")},
                                                   {QStringLiteral("diagnostics"), items}}},
        };
        QVERIFY(LuaLanguageClient::parsePublishDiagnostics(notification, QStringLiteral("file:///x.lua")).isEmpty());
    }

    // --- the process ------------------------------------------------------

    void testFullRoundTripAgainstAFakeServer()
    {
        LuaLanguageClient client;
        QVERIFY2(client.open(applicationFilePath(), QString(), 5000),
                 "The fake server did not complete the handshake.");
        QVERIFY(client.isOpen());

        const QString uri = LuaLanguageClient::documentUri(QDir::tempPath(), QStringLiteral("cell-1"));
        const LuaLanguageClient::Result result =
            client.diagnose(uri, QStringLiteral("x = 1\nlocal y = 2\n"), false, 5000);
        QVERIFY(result.ran);
        QCOMPARE(result.diagnostics.size(), 2);
        QCOMPARE(result.diagnostics.first().line, 1);
        QCOMPARE(result.diagnostics.first().column, 3);
        QVERIFY(result.diagnostics.first().message.contains(QStringLiteral("Undefined global x.")));

        client.close();
        QVERIFY(!client.isOpen());
        // Closing twice must stay harmless.
        client.close();
    }

    void testHandshakeTimeoutDegrades()
    {
        qputenv("SMAX_FAKE_LSP_MODE", "silent");
        LuaLanguageClient client;
        QElapsedTimer timer;
        timer.start();
        QVERIFY(!client.open(applicationFilePath(), QString(), 400));
        QVERIFY(!client.isOpen());
        // The caller must get the answer quickly enough to stay in the background.
        QVERIFY2(timer.elapsed() < 5000, qPrintable(QString::number(timer.elapsed())));
        // A closed client never reports a result.
        QVERIFY(!client.diagnose(QStringLiteral("file:///tmp/a.lua"), QStringLiteral("x = 1")).ran);
        qputenv("SMAX_FAKE_LSP_MODE", "normal");
    }

    void testMissingDiagnosticsDegrade()
    {
        qputenv("SMAX_FAKE_LSP_MODE", "no-diagnostics");
        LuaLanguageClient client;
        QVERIFY(client.open(applicationFilePath(), QString(), 5000));
        const LuaLanguageClient::Result result =
            client.diagnose(QStringLiteral("file:///tmp/a.lua"), QStringLiteral("x = 1"), false, 400);
        QVERIFY2(!result.ran, "A silent server must not look like a clean cell.");
        QVERIFY(result.diagnostics.isEmpty());
        qputenv("SMAX_FAKE_LSP_MODE", "normal");
    }

    void testFloodingNotificationsStillRespectsTimeout()
    {
        qputenv("SMAX_FAKE_LSP_MODE", "flood");
        LuaLanguageClient client;
        QElapsedTimer timer;
        timer.start();
        QVERIFY(!client.open(applicationFilePath(), QString(), 300));
        QVERIFY(!client.isOpen());
        QVERIFY2(timer.elapsed() < 2000, qPrintable(QString::number(timer.elapsed())));
        qputenv("SMAX_FAKE_LSP_MODE", "normal");
    }

    void testClearOnCloseDoesNotPoisonTheNextDiagnosis()
    {
        qputenv("SMAX_FAKE_LSP_MODE", "clear-on-close");
        LuaLanguageClient client;
        QVERIFY(client.open(applicationFilePath(), QString(), 5000));
        const QString uri = LuaLanguageClient::documentUri(QDir::tempPath(), QStringLiteral("reused-cell"));
        const LuaLanguageClient::Result first =
            client.diagnose(uri, QStringLiteral("x = 1"), false, 5000);
        QVERIFY(first.ran);
        QCOMPARE(first.diagnostics.size(), 2);
        const LuaLanguageClient::Result second =
            client.diagnose(uri, QStringLiteral("x = 2"), false, 5000);
        QVERIFY2(second.ran, "The clear notification from didClose must not satisfy the next wait");
        QCOMPARE(second.diagnostics.size(), 2);
        client.close();
        qputenv("SMAX_FAKE_LSP_MODE", "normal");
    }

    // The other slots fake the server so they run anywhere. This one uses the
    // installation on this machine, which is the only way to know that the app
    // finds it and that a real server answers the handshake.
    void testServerStateAndVersionEdgeCases()
    {
        // A null "version" must not be treated as an older document revision.
        qputenv("SMAX_FAKE_LSP_MODE", "null-version");
        {
            LuaLanguageClient client;
            QVERIFY(client.open(applicationFilePath(), QString(), 5000));
            const LuaLanguageClient::Result result = client.diagnose(
                LuaLanguageClient::documentUri(QDir::tempPath(), QStringLiteral("null-version-cell")),
                QStringLiteral("x = 1"), false, 5000);
            QVERIFY(result.ran);
            QCOMPARE(result.diagnostics.size(), 2);
            client.close();
        }

        // A server request queued in m_pending with a prior publication must
        // still be answered before the next diagnosis clears stale messages.
        qputenv("SMAX_FAKE_LSP_MODE", "pending-request");
        {
            LuaLanguageClient client;
            QVERIFY(client.open(applicationFilePath(), QString(), 5000));
            const QString uri =
                LuaLanguageClient::documentUri(QDir::tempPath(), QStringLiteral("pending-cell"));
            const LuaLanguageClient::Result first =
                client.diagnose(uri, QStringLiteral("x = 1"), false, 5000);
            QVERIFY(first.ran);
            const LuaLanguageClient::Result second =
                client.diagnose(uri, QStringLiteral("x = 2"), false, 5000);
            QVERIFY2(second.ran, "The queued server request must be answered before the next diagnose");
            QCOMPARE(second.diagnostics.size(), 2);
            client.close();
        }

        // After a server crash, m_open must not prevent starting a fresh one.
        qputenv("SMAX_FAKE_LSP_MODE", "exit-after-initialized");
        {
            LuaLanguageClient client;
            if (client.open(applicationFilePath(), QString(), 5000)) {
                QTRY_VERIFY(!client.isOpen());
                qputenv("SMAX_FAKE_LSP_MODE", "normal");
                QVERIFY2(client.open(applicationFilePath(), QString(), 5000),
                         "Reopening after a crashed server must reset stale state");
                QVERIFY(client.isOpen());
                client.close();
            }
        }
        qputenv("SMAX_FAKE_LSP_MODE", "normal");
    }

    void testInstalledServerIsFoundAndDiagnoses()
    {
        AppSettings settings;
        const QString server = settings.resolvedLuaLanguageServerPath();
        if (server.isEmpty()) {
            QSKIP("lua-language-server is not installed on this machine");
        }
        QVERIFY2(QFileInfo(server).isExecutable(), qPrintable(server));

        QTemporaryDir workspace;
        const QString directory = LuaLanguageClient::prepareWorkspace(workspace.filePath(QStringLiteral("lua-cells")));
        QVERIFY(!directory.isEmpty());

        LuaLanguageClient client;
        QVERIFY2(client.open(server, directory, 20000), qPrintable(server));
        const QString uri = LuaLanguageClient::documentUri(directory, QStringLiteral("live-cell"));
        const LuaLanguageClient::Result result =
            client.diagnose(uri, QStringLiteral("local value = undefinedHelper(1)\nprint(value)\n"), false, 20000);
        if (!result.ran) {
            // A first run may still be indexing its standard library.
            QSKIP("The installed server did not answer in time");
        }
        bool undefinedReported = false;
        for (const LuaDiagnostic &diagnostic : result.diagnostics) {
            QVERIFY(diagnostic.line >= 1);
            QVERIFY(diagnostic.column >= 1);
            if (diagnostic.message.contains(QStringLiteral("undefinedHelper"))) {
                undefinedReported = true;
            }
        }
        QVERIFY2(undefinedReported, "The installed server did not report an unknown function");

        // The sandbox the app injects must not be reported as an undefined global,
        // which is what the workspace .luarc.json is for.
        const LuaLanguageClient::Result sandbox = client.diagnose(
            LuaLanguageClient::documentUri(directory, QStringLiteral("live-cell-2")),
            QStringLiteral("local value = smax.get(\"x\")\nprint(value)\n"), false, 20000);
        if (sandbox.ran) {
            for (const LuaDiagnostic &diagnostic : sandbox.diagnostics) {
                QVERIFY2(!diagnostic.message.contains(QStringLiteral("smax")),
                         qPrintable(diagnostic.message));
            }
        }

        // The default workspace hides the style diagnostics that do not fit cells,
        // such as a lowercase global and trailing whitespace.
        const LuaLanguageClient::Result formatting = client.diagnose(
            LuaLanguageClient::documentUri(directory, QStringLiteral("live-cell-3")),
            QStringLiteral("x = 1\nprint(x)   \n"), false, 20000);
        if (formatting.ran) {
            for (const LuaDiagnostic &diagnostic : formatting.diagnostics) {
                QVERIFY2(!diagnostic.message.contains(QStringLiteral("lowercase-global")),
                         qPrintable(diagnostic.message));
                QVERIFY2(!diagnostic.message.contains(QStringLiteral("trailing-space")),
                         qPrintable(diagnostic.message));
            }
        }
        client.close();
    }

    void testMissingBinaryDoesNothing()
    {
        LuaLanguageClient client;
        QVERIFY(!client.open(QString(), QString()));
        QVERIFY(!client.open(QStringLiteral("   "), QString()));
        QVERIFY(!client.open(QStringLiteral("/nonexistent/lua-language-server"), QString(), 500));
        QVERIFY(!client.isOpen());
    }

private:
    // The fake server is this same binary.
    static QString applicationFilePath()
    {
        return QCoreApplication::applicationFilePath();
    }
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QByteArray fakeMode = qgetenv("SMAX_FAKE_LSP_MODE");
    if (!fakeMode.isEmpty()) {
        return runFakeServer(QString::fromLocal8Bit(fakeMode));
    }
    TestLuaLanguageClient test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_lualanguageclient.moc"
