#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVector>

#include <functional>

class AppSettings;
class MaximaReference;
class NotebookDocument;
class WorkspaceManager;
struct NotebookCell;

// Registry and implementation of every MCP tool exposed by SMaxPlus.
//
// All handlers run on the GUI thread and operate on the same WorkspaceManager /
// NotebookDocument objects as the QML UI, so agent edits show up live. Handlers that
// wait for Maxima or Gnuplot reply asynchronously (never blocking the event loop) and
// honour a per-call timeout.
class McpTools : public QObject
{
    Q_OBJECT

public:
    // Receives an MCP CallToolResult object ({content: [...], isError?, structuredContent?}).
    using Done = std::function<void(const QJsonObject &result)>;

    static constexpr int DefaultTimeoutMs = 30000;
    static constexpr int MaxTimeoutMs = 600000;

    McpTools(WorkspaceManager *workspace,
             AppSettings *settings,
             MaximaReference *reference = nullptr,
             QObject *parent = nullptr);
    ~McpTools() override;

    // Tools currently available (respects the "allow settings changes" toggle).
    QJsonArray listTools() const;
    bool hasTool(const QString &name) const;
    QStringList toolNames() const;

    // Invokes a tool. done is called exactly once (possibly synchronously).
    void callTool(const QString &name, const QJsonObject &arguments, const Done &done);

    // Result helpers (public for tests / protocol layer).
    static QJsonObject jsonResult(const QJsonObject &payload);
    static QJsonObject errorResult(const QString &message);

Q_SIGNALS:
    // Emitted when the set of available tools changes.
    void toolsChanged();

private:
    struct Tool {
        QString name;
        QString title;
        QString description;
        QJsonObject inputSchema;
        bool readOnly = false;
        bool destructive = false;
        std::function<bool()> available;
        std::function<void(const QJsonObject &, const Done &)> handler;
    };

    void registerTools();
    void registerWorkspaceTools();
    void registerCellTools();
    void registerPageTools();
    void registerEvaluationTools();
    void registerPlotTools();
    void registerSessionTools();
    void registerExportTools();
    void registerReferenceTools();
    void registerSettingsTools();
    void addTool(Tool tool);
    void addSyncTool(const QString &name, const QString &title, const QString &description,
                     const QJsonObject &schema, const std::function<QJsonObject(const QJsonObject &)> &fn,
                     bool readOnly = false, bool destructive = false);
    void addDocTool(const QString &name, const QString &title, const QString &description,
                    const QJsonObject &schema,
                    const std::function<QJsonObject(NotebookDocument *, const QJsonObject &)> &fn,
                    bool readOnly = false, bool destructive = false);
    void addPlotActionTool(const QString &name, const QString &title, const QString &description,
                           const QJsonObject &extraProps, const QStringList &required,
                           const std::function<std::function<void()>(NotebookDocument *, int, const QJsonObject &, QString *)> &prepare);
    const Tool *findTool(const QString &name) const;

    // Argument resolution
    NotebookDocument *resolveDocument(const QJsonObject &args, QString *error) const;
    int resolveCellRow(NotebookDocument *doc, const QJsonObject &args, QString *error) const;
    bool resolvePageIndex(NotebookDocument *doc, const QJsonObject &args, int *pageIndexOut, QString *error) const;
    QJsonArray pageCellsToJson(NotebookDocument *doc, int pageIndex, bool includeOutputs = true) const;

    // Serialization
    QJsonObject notebookSummary(NotebookDocument *doc) const;
    QJsonObject cellToJson(NotebookDocument *doc, int row, bool includeOutputs = true) const;
    QJsonObject cellToJson(NotebookDocument *doc, int pageIndex, int row, bool includeOutputs = true) const;
    static QJsonObject plotSpecToJson(const NotebookCell &cell);
    QJsonObject settingsToJson() const;

    // Applies plot/image fields from a JSON object to the cell at row. Returns false on validation error.
    void applyPlotFields(NotebookDocument *doc, int row, const QJsonObject &plot) const;
    bool applyImageFields(NotebookDocument *doc, int row, const QJsonObject &image, QString *error) const;

    // Async helpers
    void waitForPlot(NotebookDocument *doc,
                     const QString &cellId,
                     int timeoutMs,
                     const std::function<void()> &trigger,
                     const Done &done);
    QJsonObject plotResult(NotebookDocument *doc, const QString &cellId, bool timedOut) const;
    static QByteArray renderSvgToPng(const QString &svgPath);
    static int timeoutFrom(const QJsonObject &args);

    QPointer<WorkspaceManager> m_workspace;
    QPointer<AppSettings> m_settings;
    QPointer<MaximaReference> m_reference;
    QVector<Tool> m_tools;
};
