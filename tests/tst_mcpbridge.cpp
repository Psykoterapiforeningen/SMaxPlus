#include "app/AppSettings.h"
#include "app/WorkspaceManager.h"
#include "mcp/McpBridge.h"
#include "mcp/McpServer.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QStandardPaths>
#include <QTimer>
#include <QUuid>
#include <QtTest>

#include <atomic>
#include <condition_variable>
#include <istream>
#include <mutex>
#include <streambuf>
#include <string>

class TestMcpBridge : public QObject
{
    Q_OBJECT

private:
    static QString uniqueSocketName()
    {
        return QStringLiteral("smaxplus-test-mcp-%1")
            .arg(QUuid::createUuid().toString(QUuid::WithoutBraces).left(12));
    }

    static QJsonObject roundTrip(QLocalSocket &sock, const QJsonObject &reqObj)
    {
        const QByteArray line = QJsonDocument(reqObj).toJson(QJsonDocument::Compact) + '\n';
        sock.write(line);
        sock.flush();

        QByteArray buf;
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 5000) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            if (sock.bytesAvailable() > 0) {
                buf.append(sock.readAll());
                const qsizetype nl = buf.indexOf('\n');
                if (nl >= 0) {
                    return QJsonDocument::fromJson(buf.left(nl)).object();
                }
            }
        }
        return {};
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
    }

    void testDisabledServerReturnsClearError()
    {
        const QString sockName = uniqueSocketName();
        AppSettings settings;
        settings.setMcpEnabled(false);
        WorkspaceManager workspace(&settings);
        McpServer server(&workspace, &settings, nullptr, sockName);

        QVERIFY(!server.isListening());

        QLocalSocket client;
        QString err;
        QVERIFY(!McpBridge::connectToServer(&client, sockName, QString(), 0, &err));
        QVERIFY(err.contains(QStringLiteral("Enable the MCP server")));
    }

    void testSocketRoundTripLargeAndMultilinePayloads()
    {
        const QString sockName = uniqueSocketName();
        AppSettings settings;
        settings.setMcpEnabled(true);
        WorkspaceManager workspace(&settings);
        workspace.newNotebook();
        McpServer server(&workspace, &settings, nullptr, sockName);

        QVERIFY(server.isListening());

        QLocalSocket client;
        QString err;
        QVERIFY2(McpBridge::connectToServer(&client, sockName, QString(), 0, &err), qPrintable(err));

        // Process server accept
        QTRY_VERIFY(server.isClientConnected());

        // Initialize
        const QJsonObject initResp = roundTrip(client, QJsonObject{
            {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
            {QStringLiteral("id"), 1},
            {QStringLiteral("method"), QStringLiteral("initialize")},
            {QStringLiteral("params"), QJsonObject{
                {QStringLiteral("protocolVersion"), QStringLiteral("2025-03-26")},
                {QStringLiteral("clientInfo"), QJsonObject{{QStringLiteral("name"), QStringLiteral("BridgeTest")}}},
            }},
        });
        QCOMPARE(initResp.value(QStringLiteral("id")).toInt(), 1);
        QCOMPARE(server.clientName(), QStringLiteral("BridgeTest"));

        // Large multi-line markdown payload (>100 KB with embedded newlines)
        QString bigText;
        for (int i = 0; i < 2500; ++i) {
            bigText += QStringLiteral("Line %1: x^2 + y^2 = r^2\n").arg(i);
        }
        QVERIFY(bigText.size() > 60000);

        const QJsonObject addResp = roundTrip(client, QJsonObject{
            {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
            {QStringLiteral("id"), 2},
            {QStringLiteral("method"), QStringLiteral("tools/call")},
            {QStringLiteral("params"), QJsonObject{
                {QStringLiteral("name"), QStringLiteral("add_cell")},
                {QStringLiteral("arguments"), QJsonObject{
                    {QStringLiteral("type"), QStringLiteral("markdown")},
                    {QStringLiteral("input"), bigText},
                }},
            }},
        });
        const QJsonObject addResult = addResp.value(QStringLiteral("result")).toObject();
        QVERIFY(!addResult.value(QStringLiteral("isError")).toBool());
        QCOMPARE(addResult.value(QStringLiteral("structuredContent")).toObject().value(QStringLiteral("input")).toString(),
                 bigText);

        // A second window can probe the socket and disconnect without sending a request.
        QLocalSocket probe;
        probe.connectToServer(sockName);
        QVERIFY(probe.waitForConnected(1000));
        QCoreApplication::processEvents();
        probe.disconnectFromServer();
        QTRY_COMPARE(probe.state(), QLocalSocket::UnconnectedState);
        QVERIFY(server.isClientConnected());

        // Second client rejected with JSON-RPC error
        QLocalSocket extra;
        extra.connectToServer(sockName);
        QVERIFY(extra.waitForConnected(1000));
        const QJsonObject rejectResp = roundTrip(extra, QJsonObject{
            {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
            {QStringLiteral("id"), 99},
            {QStringLiteral("method"), QStringLiteral("initialize")},
        });
        QCOMPARE(rejectResp.value(QStringLiteral("id")).toInt(), 99);
        QVERIFY(rejectResp.contains(QStringLiteral("error")));
        QCOMPARE(rejectResp.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toInt(), -32000);

        // Disconnecting primary client frees the slot
        client.disconnectFromServer();
        QTRY_VERIFY(!server.isClientConnected());
    }

    void testServerDisconnectWhileStdinBlockedNoUseAfterFree()
    {
        // Custom blocking streambuf that lets us unblock std::getline AFTER McpBridge::runWithInput returns
        // and destroys its stack QLocalSocket, reproducing the detached-thread teardown race deterministically.
        struct BlockingBuf : public std::streambuf {
            std::mutex mutex;
            std::condition_variable cv;
            std::string pending;
            bool eof = false;
            bool readerWaiting = false;
            bool readerFinished = false;
            char ch = 0;

            void pushDataAndEof(const std::string &data)
            {
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    pending += data;
                    eof = true;
                }
                cv.notify_all();
            }

            bool waitForConsumed(int timeoutMs)
            {
                std::unique_lock<std::mutex> lock(mutex);
                return cv.wait_for(lock, std::chrono::milliseconds(timeoutMs), [this]() {
                    return pending.empty() && readerConsumed;
                });
            }

            bool readerConsumed = false;

        protected:
            int_type underflow() override
            {
                std::unique_lock<std::mutex> lock(mutex);
                readerWaiting = true;
                cv.notify_all();
                cv.wait(lock, [this]() { return !pending.empty() || eof; });
                if (pending.empty()) {
                    readerConsumed = true;
                    readerFinished = true;
                    cv.notify_all();
                    return traits_type::eof();
                }
                ch = pending.front();
                pending.erase(pending.begin());
                if (pending.empty()) {
                    readerConsumed = true;
                    cv.notify_all();
                }
                setg(&ch, &ch, &ch + 1);
                return traits_type::to_int_type(ch);
            }
        };

        // 1. Detached reader receives a line after server disconnect and stack teardown
        {
            const QString sockName = uniqueSocketName();
            AppSettings settings;
            settings.setMcpEnabled(true);
            WorkspaceManager workspace(&settings);
            workspace.newNotebook();
            McpServer server(&workspace, &settings, nullptr, sockName);
            QVERIFY(server.isListening());

            BlockingBuf buf;
            std::istream input(&buf);

            QTimer::singleShot(100, this, [&settings]() {
                settings.setMcpEnabled(false);
            });

            const int rc = McpBridge::runWithInput(input, sockName, QString(), 0);
            QCOMPARE(rc, 0);

            // Stack QLocalSocket inside McpBridge::runWithInput is now destroyed.
            buf.pushDataAndEof("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"ping\"}\n");
            QVERIFY(buf.waitForConsumed(3000));
            QTest::qWait(50);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        }

        // 2. Detached reader receives EOF after server disconnect and stack teardown
        {
            const QString sockName = uniqueSocketName();
            AppSettings settings;
            settings.setMcpEnabled(true);
            WorkspaceManager workspace(&settings);
            workspace.newNotebook();
            McpServer server(&workspace, &settings, nullptr, sockName);
            QVERIFY(server.isListening());

            BlockingBuf buf;
            std::istream input(&buf);

            QTimer::singleShot(100, this, [&settings]() {
                settings.setMcpEnabled(false);
            });

            const int rc = McpBridge::runWithInput(input, sockName, QString(), 0);
            QCOMPARE(rc, 0);

            buf.pushDataAndEof(std::string());
            QVERIFY(buf.waitForConsumed(3000));
            QTest::qWait(50);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        }
    }

    void testServerLifecycleConfigAndConflictDetection()
    {
        QVERIFY(McpServer::defaultSocketName().startsWith(QStringLiteral("dk.insanitysmp.smaxplus.mcp-")));

        const QString sockName = uniqueSocketName();
        AppSettings settings;
        settings.setMcpEnabled(true);
        WorkspaceManager workspace(&settings);
        workspace.newNotebook();
        McpServer server(&workspace, &settings, nullptr, sockName);
        QVERIFY(server.isListening());
        QCOMPARE(server.socketName(), sockName);

        const QJsonObject snippet = QJsonDocument::fromJson(server.clientConfigSnippet().toUtf8()).object();
        const QJsonObject smaxplus = snippet.value(QStringLiteral("mcpServers")).toObject()
                                         .value(QStringLiteral("smaxplus")).toObject();
        QCOMPARE(smaxplus.value(QStringLiteral("args")).toArray().first().toString(), QStringLiteral("--mcp"));

        // Live toggle stops and restarts the listener.
        settings.setMcpEnabled(false);
        QTRY_VERIFY(!server.isListening());
        settings.setMcpEnabled(true);
        QTRY_VERIFY(server.isListening());

        // CRLF and empty lines are tolerated; a real request still gets a reply.
        QLocalSocket client;
        QString connectError;
        QVERIFY2(McpBridge::connectToServer(&client, sockName, QString(), 0, &connectError),
                 qPrintable(connectError));
        QTRY_VERIFY(server.isClientConnected());
        QCOMPARE(server.clientName(), QStringLiteral("MCP client"));

        client.write("\r\n\n");
        QVERIFY(client.waitForBytesWritten(1000));

        const QJsonObject pingResponse = roundTrip(client, QJsonObject{
            {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
            {QStringLiteral("id"), 1},
            {QStringLiteral("method"), QStringLiteral("ping")},
        });
        QCOMPARE(pingResponse.value(QStringLiteral("id")).toInt(), 1);
        QVERIFY(pingResponse.contains(QStringLiteral("result")));

        client.disconnectFromServer();
        QTRY_VERIFY(!server.isClientConnected());

        // A second server on the same socket reports the conflict.
        McpServer second(&workspace, &settings, nullptr, sockName);
        QVERIFY(!second.isListening());
        QVERIFY2(second.statusText().contains(QStringLiteral("already active in another window")),
                 qPrintable(second.statusText()));

        client.disconnectFromServer();
        settings.setMcpEnabled(false);
    }
};

QTEST_MAIN(TestMcpBridge)
#include "tst_mcpbridge.moc"
