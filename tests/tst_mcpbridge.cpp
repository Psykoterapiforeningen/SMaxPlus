#include "app/AppSettings.h"
#include "app/WorkspaceManager.h"
#include "mcp/McpBridge.h"
#include "mcp/McpServer.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QStandardPaths>
#include <QUuid>
#include <QtTest>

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
};

QTEST_MAIN(TestMcpBridge)
#include "tst_mcpbridge.moc"
