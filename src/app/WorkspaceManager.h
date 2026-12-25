#pragma once

#include "AppSettings.h"
#include "LuaCellFileStore.h"
#include "NotebookDocument.h"
#include "NotebookRecovery.h"

#include <QColor>
#include <QObject>
#include <QSet>
#include <QString>
#include <QUrl>
#include <QVector>

#include <functional>

struct NotebookExportAssets;
struct SerializedNotebook;

class WorkspaceManager : public QObject
{
    Q_OBJECT

    Q_PROPERTY(QVariantList recoveryEntries READ recoveryEntries NOTIFY recoveryEntriesChanged)
    Q_PROPERTY(QVariantList documents READ documentsVariant NOTIFY documentsChanged)
    Q_PROPERTY(int currentIndex READ currentIndex WRITE setCurrentIndex NOTIFY currentIndexChanged)
    Q_PROPERTY(NotebookDocument *currentDocument READ currentDocument NOTIFY currentIndexChanged)
    Q_PROPERTY(QString inspectorCellId READ inspectorCellId WRITE setInspectorCellId NOTIFY inspectorCellChanged)
    Q_PROPERTY(int inspectorCellRow READ inspectorCellRow NOTIFY inspectorCellChanged)
    Q_PROPERTY(QString notificationText READ notificationText NOTIFY notificationChanged)
    Q_PROPERTY(int notificationType READ notificationType NOTIFY notificationChanged) // 0=info, 1=positive, 2=warning, 3=error
    Q_PROPERTY(QString referenceQuery READ referenceQuery NOTIFY referenceRequested)
    Q_PROPERTY(bool referenceExact READ referenceExact NOTIFY referenceRequested)
    Q_PROPERTY(int referenceRequestRevision READ referenceRequestRevision NOTIFY referenceRequested)

public:
    explicit WorkspaceManager(AppSettings *settings, QObject *parent = nullptr);
    ~WorkspaceManager() override;

    void startRecovery(const QString &directory);
    void autosave();
    QVariantList recoveryEntries() const;
    Q_INVOKABLE bool recoverNotebook(int index);
    Q_INVOKABLE void discardRecovery(int index);
    Q_INVOKABLE void finishRecovery();

    QVariantList documentsVariant() const;
    int currentIndex() const;
    void setCurrentIndex(int index);
    NotebookDocument *currentDocument() const;

    QString inspectorCellId() const;
    Q_INVOKABLE void setInspectorCellId(const QString &cellId);
    int inspectorCellRow() const;

    QString notificationText() const;
    int notificationType() const;

    QString referenceQuery() const;
    bool referenceExact() const;
    int referenceRequestRevision() const;
    Q_INVOKABLE bool consumeReferenceRequest();

    // Programmatic (non-dialog) API used by the MCP server and tests.
    QVector<NotebookDocument *> documents() const;
    NotebookDocument *documentById(const QString &id) const;
    int indexOfDocument(const NotebookDocument *doc) const;
    NotebookDocument *createNotebook();
    NotebookDocument *openNotebookFile(const QString &path, QString *errorOut = nullptr);
    // Saves doc. When path is non-empty, the document is re-targeted to it first (Save As).
    bool saveNotebook(NotebookDocument *doc, const QString &path = QString(), QString *errorOut = nullptr);
    bool exportNotebook(NotebookDocument *doc, const QString &path, const QString &format,
                        QString *errorOut = nullptr, bool currentPageOnly = false);
    using ExportDone = std::function<void(const QString &error)>;
    bool exportNotebookAsync(NotebookDocument *doc, const QString &path, const QString &format,
                             ExportDone done = {}, bool currentPageOnly = false);
    bool exportPlotAsync(NotebookDocument *doc, int row, const QString &path, const QString &format,
                         ExportDone done = {});
    Q_INVOKABLE void closeDocument(NotebookDocument *doc);
    // Appends the extension for format ("smax", "pdf", "tex", "md", "mac", "svg", "png") when missing.
    static QString pathWithExtension(const QString &path, const QString &format);
    static QStringList notebookExportFormats();

    Q_INVOKABLE void createWelcomeNotebook();
    Q_INVOKABLE void newNotebook();
    Q_INVOKABLE void closeNotebook(int index);
    Q_INVOKABLE NotebookDocument *documentAt(int index) const;
    Q_INVOKABLE bool containsDocument(NotebookDocument *doc) const;
    Q_INVOKABLE void activateDocument(NotebookDocument *doc);
    Q_INVOKABLE bool hasDirtyDocuments() const;
    Q_INVOKABLE QVariantList dirtyDocuments() const;

    Q_INVOKABLE bool openNotebookUrl(const QUrl &fileUrl);
    Q_INVOKABLE bool saveCurrentNotebook();
    Q_INVOKABLE bool saveCurrentNotebookAs(const QUrl &fileUrl);
    Q_INVOKABLE bool saveDocument(NotebookDocument *doc);
    Q_INVOKABLE bool saveDocumentAs(NotebookDocument *doc, const QUrl &fileUrl);

    Q_INVOKABLE bool exportCurrentNotebook(const QUrl &fileUrl, const QString &format,
                                           bool currentPageOnly = false);
    Q_INVOKABLE bool exportCellPlotUrl(int row, const QUrl &fileUrl, const QString &format);
    Q_INVOKABLE bool copyCellPlot(int row, const QString &format);
    Q_INVOKABLE bool exportCellImageUrl(int row, const QUrl &fileUrl);
    Q_INVOKABLE bool copyCellImage(int row);

    Q_INVOKABLE void updateBreezeTheme(const QColor &background,
                                       const QColor &foreground,
                                       const QColor &gridColor,
                                       const QColor &accentColor);
    Q_INVOKABLE void copyToClipboard(const QString &text);
    Q_INVOKABLE bool copyCellOutput(int row);
    Q_INVOKABLE void clearNotification();
    Q_INVOKABLE void openCellInInspector(const QString &cellId);
    // Removes leftover Lua cell directories that no running instance owns.
    // Directories held by an open notebook are left alone.
    Q_INVOKABLE int clearLuaCellFiles();
    Q_INVOKABLE void openPlotInInspector(const QString &cellId);
    Q_INVOKABLE void openReference(const QString &query = QString(), bool exact = true);

Q_SIGNALS:
    void recoveryEntriesChanged();
    void documentsChanged();
    void currentIndexChanged();
    void inspectorCellChanged();
    void notificationChanged();
    void inspectorRequested();
    void referenceRequested(const QString &query, bool exact);

private:
    struct ExportSnapshot;
    struct ExportResult;
    ExportSnapshot snapshotForExport(const NotebookDocument &doc, const QString &format,
                                     bool currentPageOnly = false) const;
    static ExportResult writeNotebookExport(const ExportSnapshot &snapshot, const QString &path, const QString &format);
    static NotebookExportAssets preparePdfAssets(const ExportSnapshot &snapshot, const QString &assetDirPath);
    static ExportResult finalizeExportResult(const ExportSnapshot &snapshot, const QString &format,
                                             bool ok, const QString &error);
    void showExportResult(const QString &path, const ExportResult &result);
    QStringList reserveNotebookExportPaths(const QString &path, const QString &format);
    QString reserveExportPath(const QString &path);
    NotebookDocument *addLoadedNotebook(SerializedNotebook &&loaded, const QString &path,
                                        const QByteArray &fileHash, int recoveryIndex = -1);
    void attachDocument(NotebookDocument *doc);
    void showNotification(const QString &text, int type = 0);
    QString localPathFromUrl(const QUrl &url) const;

    AppSettings *m_settings = nullptr;
    NotebookRecovery m_recovery;
    QHash<NotebookDocument *, QByteArray> m_fileHashes;
    QSet<QString> m_pendingExportPaths;
    quint64 m_plotCopyRevision = 0;
    QVector<NotebookDocument *> m_documents;
    int m_currentIndex = -1;
    QString m_inspectorCellId;
    int m_lastInspectorRow = -2;
    GnuplotTheme m_currentTheme;
    QString m_notificationText;
    int m_notificationType = 0;
    QString m_referenceQuery;
    bool m_referenceExact = true;
    int m_referenceRequestRevision = 0;
    int m_lastHandledReferenceRevision = 0;
    int m_untitledCounter = 1;
};
