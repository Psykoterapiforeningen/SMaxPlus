#include "app/AppSettings.h"
#include "app/NotebookDocument.h"
#include "app/WorkspaceManager.h"
#include "engine/MaximaReference.h"
#include "mcp/McpProtocol.h"
#include "mcp/McpTools.h"

#include <QElapsedTimer>
#include <QFile>
#include <QFutureWatcherBase>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

class TestMcpProtocol : public QObject
{
    Q_OBJECT

private:
    static QByteArray req(const QJsonValue &id, const QString &method, const QJsonObject &params = {})
    {
        QJsonObject obj{
            {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
            {QStringLiteral("id"), id},
            {QStringLiteral("method"), method},
        };
        if (!params.isEmpty()) {
            obj.insert(QStringLiteral("params"), params);
        }
        return QJsonDocument(obj).toJson(QJsonDocument::Compact);
    }

    static QJsonObject parseOne(const QVector<QByteArray> &out, int idx = 0)
    {
        return QJsonDocument::fromJson(out.at(idx)).object();
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
    }

    void testInitializePingAndToolsListToggle()
    {
        AppSettings settings;
        settings.setMcpAllowSettingsChanges(false);
        WorkspaceManager workspace(&settings);
        workspace.newNotebook();
        MaximaReference ref;
        McpTools tools(&workspace, &settings, &ref);
        McpProtocol proto(&tools);

        QVector<QByteArray> sent;
        connect(&proto, &McpProtocol::sendMessage, &proto, [&sent](const QByteArray &msg) {
            sent.append(msg);
        });

        QString identified;
        connect(&proto, &McpProtocol::clientIdentified, &proto, [&identified](const QString &name) {
            identified = name;
        });

        // initialize
        proto.handleMessage(req(1, QStringLiteral("initialize"), QJsonObject{
            {QStringLiteral("protocolVersion"), QStringLiteral("2025-03-26")},
            {QStringLiteral("clientInfo"), QJsonObject{
                {QStringLiteral("name"), QStringLiteral("TestAgent")},
                {QStringLiteral("version"), QStringLiteral("2.0")},
            }},
        }));
        QCOMPARE(sent.size(), 1);
        QCOMPARE(identified, QStringLiteral("TestAgent 2.0"));

        const QJsonObject initResp = parseOne(sent);
        QCOMPARE(initResp.value(QStringLiteral("id")).toInt(), 1);
        const QJsonObject initRes = initResp.value(QStringLiteral("result")).toObject();
        QCOMPARE(initRes.value(QStringLiteral("protocolVersion")).toString(), QStringLiteral("2025-03-26"));
        QCOMPARE(initRes.value(QStringLiteral("serverInfo")).toObject().value(QStringLiteral("name")).toString(),
                 QStringLiteral("smaxplus"));
        QCOMPARE(initRes.value(QStringLiteral("serverInfo")).toObject().value(QStringLiteral("version")).toString(),
                 QStringLiteral(SMAXPLUS_VERSION));

        // notifications/initialized (no reply)
        sent.clear();
        proto.handleMessage(QByteArrayLiteral(R"({"jsonrpc":"2.0","method":"notifications/initialized"})"));
        QVERIFY(sent.isEmpty());
        QVERIFY(proto.isInitialized());

        // ping
        proto.handleMessage(req(2, QStringLiteral("ping")));
        QCOMPARE(sent.size(), 1);
        QVERIFY(parseOne(sent).contains(QStringLiteral("result")));

        // tools/list with allowSettingsChanges = false -> no update_settings
        sent.clear();
        proto.handleMessage(req(3, QStringLiteral("tools/list")));
        QCOMPARE(sent.size(), 1);
        auto hasTool = [](const QJsonArray &arr, const QString &name) {
            for (const QJsonValue &v : arr) {
                if (v.toObject().value(QStringLiteral("name")).toString() == name) return true;
            }
            return false;
        };
        QJsonArray toolArr = parseOne(sent).value(QStringLiteral("result")).toObject().value(QStringLiteral("tools")).toArray();
        QVERIFY(hasTool(toolArr, QStringLiteral("get_settings")));
        QVERIFY(!hasTool(toolArr, QStringLiteral("update_settings")));
        for (const QString &pageTool : {QStringLiteral("list_pages"), QStringLiteral("add_page"),
                                        QStringLiteral("rename_page"), QStringLiteral("delete_page"),
                                        QStringLiteral("move_page"), QStringLiteral("select_page"),
                                        QStringLiteral("move_cell_to_page")}) {
            QVERIFY2(hasTool(toolArr, pageTool), qPrintable(pageTool));
        }

        // Enabling mcpAllowSettingsChanges emits notifications/tools/list_changed and exposes update_settings
        sent.clear();
        settings.setMcpAllowSettingsChanges(true);
        QCOMPARE(sent.size(), 1);
        QCOMPARE(parseOne(sent).value(QStringLiteral("method")).toString(),
                 QStringLiteral("notifications/tools/list_changed"));

        sent.clear();
        proto.handleMessage(req(4, QStringLiteral("tools/list")));
        toolArr = parseOne(sent).value(QStringLiteral("result")).toObject().value(QStringLiteral("tools")).toArray();
        QVERIFY(hasTool(toolArr, QStringLiteral("update_settings")));
    }

    void testProtocolErrors()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        workspace.newNotebook();
        McpTools tools(&workspace, &settings);
        McpProtocol proto(&tools);

        QVector<QByteArray> sent;
        connect(&proto, &McpProtocol::sendMessage, &proto, [&sent](const QByteArray &msg) {
            sent.append(msg);
        });

        // Parse error
        proto.handleMessage(QByteArrayLiteral("{not json"));
        QCOMPARE(parseOne(sent).value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toInt(),
                 McpProtocol::ErrorParse);

        // Invalid request (bad jsonrpc version)
        sent.clear();
        proto.handleMessage(QByteArrayLiteral(R"({"jsonrpc":"1.0","id":1,"method":"ping"})"));
        QCOMPARE(parseOne(sent).value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toInt(),
                 McpProtocol::ErrorInvalidRequest);

        for (const QByteArray &request : {QByteArrayLiteral("[]"), QByteArrayLiteral("true"),
                                          QByteArrayLiteral(R"({"jsonrpc":"1.0","id":{},"method":"ping"})"),
                                          QByteArrayLiteral(R"({"jsonrpc":"2.0","id":false})")}) {
            sent.clear();
            proto.handleMessage(request);
            QCOMPARE(sent.size(), 1);
            const auto response = parseOne(sent);
            QVERIFY(response.value(QStringLiteral("id")).isNull());
            QCOMPARE(response.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toInt(),
                     McpProtocol::ErrorInvalidRequest);
        }

        // Unknown method
        sent.clear();
        proto.handleMessage(req(10, QStringLiteral("resources/list")));
        QCOMPARE(parseOne(sent).value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toInt(),
                 McpProtocol::ErrorMethodNotFound);

        // Unknown tool
        sent.clear();
        proto.handleMessage(req(11, QStringLiteral("tools/call"), QJsonObject{
            {QStringLiteral("name"), QStringLiteral("nonexistent_tool")},
        }));
        QCOMPARE(parseOne(sent).value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toInt(),
                 McpProtocol::ErrorInvalidParams);

        // Invalid tools/call params (arguments not an object)
        sent.clear();
        proto.handleMessage(req(12, QStringLiteral("tools/call"), QJsonObject{
            {QStringLiteral("name"), QStringLiteral("list_notebooks")},
            {QStringLiteral("arguments"), QStringLiteral("bad")},
        }));
        QCOMPARE(parseOne(sent).value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toInt(),
                 McpProtocol::ErrorInvalidParams);
    }

    void testGuardRails()
    {
        AppSettings settings;
        settings.setMcpAllowSettingsChanges(true);
        WorkspaceManager workspace(&settings);
        workspace.newNotebook();
        NotebookDocument *doc = workspace.currentDocument();
        QVERIFY(doc != nullptr);

        McpTools tools(&workspace, &settings);
        McpProtocol proto(&tools);

        QVector<QByteArray> sent;
        connect(&proto, &McpProtocol::sendMessage, &proto, [&sent](const QByteArray &msg) {
            sent.append(msg);
        });

        auto call = [&](int id, const QString &toolName, const QJsonObject &args) -> QJsonObject {
            sent.clear();
            proto.handleMessage(req(id, QStringLiteral("tools/call"), QJsonObject{
                {QStringLiteral("name"), toolName},
                {QStringLiteral("arguments"), args},
            }));
            QElapsedTimer timer;
            timer.start();
            while (sent.isEmpty() && timer.elapsed() < 5000) {
                QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            }
            if (sent.isEmpty()) {
                return {};
            }
            return parseOne(sent).value(QStringLiteral("result")).toObject();
        };

        // Mark notebook dirty -> close_notebook without discard_changes must return isError=true
        doc->setDirty(true);
        QJsonObject res = call(1, QStringLiteral("close_notebook"), {});
        QVERIFY(res.value(QStringLiteral("isError")).toBool());
        QCOMPARE(workspace.documents().size(), 1);

        // Relative path refused for save_notebook_as
        res = call(2, QStringLiteral("save_notebook_as"), QJsonObject{
            {QStringLiteral("path"), QStringLiteral("relative/file.smax")},
        });
        QVERIFY(res.value(QStringLiteral("isError")).toBool());

        // Overwrite guard for save_notebook_as and export_notebook
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString existingSmax = dir.filePath(QStringLiteral("existing.smax"));
        {
            QFile f(existingSmax);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("{}");
        }
        res = call(3, QStringLiteral("save_notebook_as"), QJsonObject{
            {QStringLiteral("path"), existingSmax},
        });
        QVERIFY(res.value(QStringLiteral("isError")).toBool());

        res = call(4, QStringLiteral("save_notebook_as"), QJsonObject{
            {QStringLiteral("path"), existingSmax},
            {QStringLiteral("overwrite"), true},
        });
        QVERIFY(!res.value(QStringLiteral("isError")).toBool());
        QTRY_VERIFY_WITH_TIMEOUT(workspace.findChildren<QFutureWatcherBase *>().isEmpty(), 5000);
        QVERIFY(!doc->isDirty());

        const QString existingMd = dir.filePath(QStringLiteral("out.md"));
        {
            QFile f(existingMd);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("old");
        }
        res = call(5, QStringLiteral("export_notebook"), QJsonObject{
            {QStringLiteral("path"), existingMd},
            {QStringLiteral("format"), QStringLiteral("md")},
        });
        QVERIFY(res.value(QStringLiteral("isError")).toBool());

        res = call(6, QStringLiteral("export_notebook"), QJsonObject{
            {QStringLiteral("path"), existingMd},
            {QStringLiteral("format"), QStringLiteral("md")},
            {QStringLiteral("overwrite"), true},
        });
        QVERIFY(!res.value(QStringLiteral("isError")).toBool());
        QTRY_VERIFY_WITH_TIMEOUT(workspace.findChildren<QFutureWatcherBase *>().isEmpty(), 5000);

        // Executable paths are never writable via update_settings
        res = call(7, QStringLiteral("update_settings"), QJsonObject{
            {QStringLiteral("maxima_path"), QStringLiteral("/tmp/evil")},
        });
        QVERIFY(res.value(QStringLiteral("isError")).toBool());
    }

    void testSessionResetAndNotificationEdgeCases()
    {
        AppSettings settings;
        settings.setMcpAllowSettingsChanges(false);
        WorkspaceManager workspace(&settings);
        workspace.newNotebook();
        McpTools tools(&workspace, &settings);
        McpProtocol proto(&tools);

        QVector<QByteArray> sent;
        connect(&proto, &McpProtocol::sendMessage, &proto, [&sent](const QByteArray &msg) {
            sent.append(msg);
        });

        QVERIFY(!proto.isInitialized());
        QVERIFY(proto.clientName().isEmpty());

        proto.handleMessage(req(1, QStringLiteral("initialize"), QJsonObject{
            {QStringLiteral("protocolVersion"), QStringLiteral("2025-03-26")},
            {QStringLiteral("clientInfo"), QJsonObject{{QStringLiteral("name"), QStringLiteral("Resetter")}}},
        }));
        QCOMPARE(sent.size(), 1);
        QVERIFY(!proto.isInitialized());
        proto.handleMessage(QByteArrayLiteral(R"({"jsonrpc":"2.0","method":"notifications/initialized"})"));
        QVERIFY(proto.isInitialized());
        QCOMPARE(proto.clientName(), QStringLiteral("Resetter"));

        proto.resetSession();
        QVERIFY(!proto.isInitialized());
        QVERIFY(proto.clientName().isEmpty());

        // Unknown notification without id produces no reply.
        sent.clear();
        proto.handleMessage(QByteArrayLiteral(R"({"jsonrpc":"2.0","method":"notifications/unknown"})"));
        QVERIFY(sent.isEmpty());

        // A JSON array and a bare primitive are invalid requests.
        sent.clear();
        proto.handleMessage(QByteArrayLiteral(R"([1,2,3])"));
        QCOMPARE(sent.size(), 1);
        QCOMPARE(parseOne(sent).value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toInt(),
                 McpProtocol::ErrorInvalidRequest);

        sent.clear();
        proto.handleMessage(QByteArrayLiteral(R"("just a string")"));
        QCOMPARE(sent.size(), 1);
        QCOMPARE(parseOne(sent).value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toInt(),
                 McpProtocol::ErrorInvalidRequest);

        // makeErrorFrame builds a well-formed JSON-RPC error object.
        const QJsonObject frame = QJsonDocument::fromJson(
            McpProtocol::makeErrorFrame(QJsonValue(42), McpProtocol::ErrorInternal, QStringLiteral("boom"))).object();
        QCOMPARE(frame.value(QStringLiteral("jsonrpc")).toString(), QStringLiteral("2.0"));
        QCOMPARE(frame.value(QStringLiteral("id")).toInt(), 42);
        const QJsonObject error = frame.value(QStringLiteral("error")).toObject();
        QCOMPARE(error.value(QStringLiteral("code")).toInt(), McpProtocol::ErrorInternal);
        QCOMPARE(error.value(QStringLiteral("message")).toString(), QStringLiteral("boom"));

        // Re-initialize after reset works again.
        sent.clear();
        proto.handleMessage(req(2, QStringLiteral("initialize"), QJsonObject{
            {QStringLiteral("protocolVersion"), QStringLiteral("2025-03-26")},
            {QStringLiteral("clientInfo"), QJsonObject{{QStringLiteral("name"), QStringLiteral("Again")}}},
        }));
        QCOMPARE(sent.size(), 1);
        QVERIFY(!proto.isInitialized());
        proto.handleMessage(QByteArrayLiteral(R"({"jsonrpc":"2.0","method":"notifications/initialized"})"));
        QVERIFY(proto.isInitialized());
        QCOMPARE(proto.clientName(), QStringLiteral("Again"));
    }
};

QTEST_MAIN(TestMcpProtocol)
#include "tst_mcpprotocol.moc"
