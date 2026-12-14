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
    return QJsonObject{
        {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
        {QStringLiteral("method"), QStringLiteral("textDocument/publishDiagnostics")},
        {QStringLiteral("params"),
         QJsonObject{{QStringLiteral("uri"), uri}, {QStringLiteral("diagnostics"), diagnostics}}},
    };
}

// A stand-in for lua-language-server, run by re-executing this test binary. It
// answers the handshake and publishes one document's diagnostics, so the frame
// handling, the request matching and the shutdown path are exercised for real.
//
// Modes: "silent" never answers initialize, "no-diagnostics" answers initialize
// but never publishes.
int runFakeServer(const QString &mode)
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    const bool silentInitialize = (mode == QLatin1String("silent"));
    const bool silentDiagnostics = (mode == QLatin1String("no-diagnostics"));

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
            writeFrame(publishFrame(uri));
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
    }

    // --- protocol payloads ------------------------------------------------

    void testInitializeParamsDescribeTheClient()
    {
        const QJsonObject params = LuaLanguageClient::initializeParams();
        // No workspace: the server must not index a directory for synthetic cells.
        QVERIFY(params.value(QStringLiteral("rootUri")).isNull());
        QVERIFY(params.value(QStringLiteral("workspaceFolders")).isNull());
        QVERIFY(params.value(QStringLiteral("processId")).isNull());
        QCOMPARE(params.value(QStringLiteral("clientInfo")).toObject().value(QStringLiteral("name")).toString(),
                 QStringLiteral("SMaxPlus"));

        const QJsonObject options = params.value(QStringLiteral("initializationOptions")).toObject();
        QCOMPARE(options.value(QStringLiteral("runtime")).toObject().value(QStringLiteral("version")).toString(),
                 QStringLiteral("Lua 5.4"));
        // The sandbox global has to be declared, or every smax call becomes an
        // undefined-global hint.
        const QJsonArray globals =
            options.value(QStringLiteral("diagnostics")).toObject().value(QStringLiteral("globals")).toArray();
        QCOMPARE(globals.size(), 1);
        QCOMPARE(globals.first().toString(), QStringLiteral("smax"));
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
    }

    void testDocumentUriIsASyntheticFileUri()
    {
        const QString uri = LuaLanguageClient::documentUri(QStringLiteral("/tmp/lua-cells"),
                                                           QStringLiteral("cell-42"));
        QVERIFY2(uri.startsWith(QStringLiteral("file://")), qPrintable(uri));
        QVERIFY2(uri.endsWith(QStringLiteral("cell-42.lua")), qPrintable(uri));
        QVERIFY2(uri.contains(QStringLiteral("/lua-cells/")), qPrintable(uri));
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
    }

    void testParsePublishDiagnosticsIgnoresOtherDocuments()
    {
        const QString uri = LuaLanguageClient::documentUri(QStringLiteral("/tmp/lua-cells"),
                                                           QStringLiteral("cell-1"));
        QVERIFY(LuaLanguageClient::parsePublishDiagnostics(publishFrame(uri),
                                                           QStringLiteral("file:///tmp/other.lua")).isEmpty());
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
        QVERIFY2(client.open(applicationFilePath(), 5000), "The fake server did not complete the handshake.");
        QVERIFY(client.isOpen());

        const QString uri = LuaLanguageClient::documentUri(QDir::tempPath(), QStringLiteral("cell-1"));
        const LuaLanguageClient::Result result = client.diagnose(uri, QStringLiteral("x = 1\nlocal y = 2\n"), 5000);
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
        QVERIFY(!client.open(applicationFilePath(), 400));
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
        QVERIFY(client.open(applicationFilePath(), 5000));
        const LuaLanguageClient::Result result =
            client.diagnose(QStringLiteral("file:///tmp/a.lua"), QStringLiteral("x = 1"), 400);
        QVERIFY2(!result.ran, "A silent server must not look like a clean cell.");
        QVERIFY(result.diagnostics.isEmpty());
        qputenv("SMAX_FAKE_LSP_MODE", "normal");
    }

    void testMissingBinaryDoesNothing()
    {
        LuaLanguageClient client;
        QVERIFY(!client.open(QString()));
        QVERIFY(!client.open(QStringLiteral("   ")));
        QVERIFY(!client.open(QStringLiteral("/nonexistent/lua-language-server"), 500));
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
