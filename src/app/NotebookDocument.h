#pragma once

#include "AppSettings.h"
#include "CellModel.h"
#include "LuaCellFileStore.h"
#include "NotebookSerializer.h"
#include "OutlineModel.h"
#include "PageModel.h"
#include "SliderSettings.h"
#include "SymbolRegistry.h"
#include "engine/LuaSession.h"
#include "engine/PlotTrace.h"
#include "engine/GnuplotEngine.h"
#include "engine/LatexEngine.h"
#include "engine/MaximaSession.h"

#include <QColor>
#include <QFutureWatcher>
#include <QObject>
#include <QQueue>
#include <QSet>
#include <QSize>
#include <QString>
#include <QTemporaryDir>
#include <QTimer>
#include <QUndoStack>
#include <QUrl>
#include <QVariantList>

#include <atomic>
#include <memory>
#include <optional>
#include <vector>

struct PlotExport {
    PlotSpec spec;
    QString maximaScript;
    GnuplotTheme theme;
    QSize baseSize;
    QHash<QString, QString> resolvedPlaceholders;

    bool render(GnuplotEngine &engine, const QString &path, const QString &format, QString *errorOut) const;
};

struct NotebookPage {
    QString id;
    QString title;
    bool outlineCollapsed = false;
    std::unique_ptr<CellModel> cells;
};

struct CellLocation {
    int pageIndex = -1;
    int row = -1;
    QString pageId;
    CellModel *model = nullptr;
    NotebookCell *cell = nullptr;
    explicit operator bool() const { return model != nullptr && cell != nullptr && row >= 0; }
};

class NotebookDocument : public QObject
{
    Q_OBJECT

    Q_PROPERTY(QVariantList sliders READ sliders NOTIFY slidersChanged)
    Q_PROPERTY(bool autoRecalculate READ autoRecalculate WRITE setAutoRecalculate NOTIFY slidersChanged)
    Q_PROPERTY(QString id READ id CONSTANT)
    Q_PROPERTY(QString title READ title WRITE setTitle NOTIFY titleChanged)
    Q_PROPERTY(bool externalLatexAllowed READ externalLatexAllowed NOTIFY externalLatexAllowedChanged)
    Q_PROPERTY(QString latexPreamble READ latexPreamble WRITE setLatexPreamble NOTIFY latexPreambleChanged)
    Q_PROPERTY(bool exportMath2dAsLatex READ exportMath2dAsLatex WRITE setExportMath2dAsLatex NOTIFY exportOptionsChanged)
    Q_PROPERTY(bool exportPdfCellFrames READ exportPdfCellFrames WRITE setExportPdfCellFrames NOTIFY exportOptionsChanged)
    Q_PROPERTY(bool exportTexNumberedHeadings READ exportTexNumberedHeadings WRITE setExportTexNumberedHeadings NOTIFY exportOptionsChanged)
    Q_PROPERTY(QString filePath READ filePath NOTIFY filePathChanged)
    Q_PROPERTY(bool dirty READ isDirty NOTIFY dirtyChanged)
    Q_PROPERTY(CellModel *cells READ cellModel NOTIFY activePageChanged)
    Q_PROPERTY(PageModel *pages READ pageModel CONSTANT)
    Q_PROPERTY(OutlineModel *outline READ outlineModel CONSTANT)
    Q_PROPERTY(int pageCount READ pageCount NOTIFY pagesChanged)
    Q_PROPERTY(int activePageIndex READ activePageIndex WRITE setActivePageIndex NOTIFY activePageChanged)
    Q_PROPERTY(QString activePageId READ activePageId NOTIFY activePageChanged)
    Q_PROPERTY(QString activePageTitle READ activePageTitle NOTIFY activePageTitleChanged)
    Q_PROPERTY(bool maximaRunning READ maximaRunning NOTIFY sessionStateChanged)
    Q_PROPERTY(bool maximaBusy READ maximaBusy NOTIFY sessionStateChanged)
    Q_PROPERTY(bool luaRunning READ luaRunning NOTIFY sessionStateChanged)
    Q_PROPERTY(bool luaBusy READ luaBusy NOTIFY sessionStateChanged)
    Q_PROPERTY(bool anyBusy READ anyBusy NOTIFY sessionStateChanged)
    Q_PROPERTY(QVariantList sharedSymbols READ sharedSymbols NOTIFY symbolsChanged)
    Q_PROPERTY(QString sessionStatus READ sessionStatus NOTIFY sessionStateChanged)
    Q_PROPERTY(QVariantList variables READ variables NOTIFY symbolsChanged)
    Q_PROPERTY(QVariantList functions READ functions NOTIFY symbolsChanged)
    Q_PROPERTY(QStringList sessionSymbols READ sessionSymbols NOTIFY symbolsChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    Q_PROPERTY(int luaCellFilesRevision READ luaCellFilesRevision NOTIFY cellFilesChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY undoStateChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY undoStateChanged)
    Q_PROPERTY(QString undoText READ undoText NOTIFY undoStateChanged)
    Q_PROPERTY(QString redoText READ redoText NOTIFY undoStateChanged)

public:
    explicit NotebookDocument(AppSettings *settings, QObject *parent = nullptr);
    ~NotebookDocument() override;

    const SliderSettings &sliderSettings() const { return m_sliders; }
    void loadSliderSettings(const SliderSettings &settings);
    QVariantList sliders() const;
    bool autoRecalculate() const { return m_sliders.autoRecalculate; }
    void setAutoRecalculate(bool enabled);
    Q_INVOKABLE bool configureSlider(const QString &name, double minimum, double maximum, double step, double value, int speed);
    Q_INVOKABLE void setSliderValue(const QString &name, double value);
    Q_INVOKABLE void removeSlider(const QString &name);
    Q_INVOKABLE QVariantList plotMarkers(const QString &id) const;
    Q_INVOKABLE QVariantMap tracePlot(const QString &id, double u, double v) const;

    QString id() const;
    QString title() const;
    void setTitle(const QString &title);
    void loadTitle(const QString &title);
    static bool isPlaceholderTitle(const QString &title);

    QString latexPreamble() const;
    void setLatexPreamble(const QString &preamble);
    void loadLatexPreamble(const QString &preamble);
    bool externalLatexAllowed() const;
    void requireLatexTrust();
    Q_INVOKABLE void trustExternalLatex();

    NotebookExportOptions exportOptions() const;
    void loadExportOptions(const NotebookExportOptions &options);

    bool exportMath2dAsLatex() const;
    void setExportMath2dAsLatex(bool enabled);

    bool exportPdfCellFrames() const;
    void setExportPdfCellFrames(bool enabled);

    bool exportTexNumberedHeadings() const;
    void setExportTexNumberedHeadings(bool enabled);

    QString filePath() const;
    void setFilePath(const QString &path);
    Q_INVOKABLE QUrl suggestedSaveUrl(const QUrl &currentFolder) const;

    bool isDirty() const;
    void setDirty(bool dirty);
    void markRecovered();

    CellModel *cellModel();
    const CellModel *cellModel() const;

    // Page model & queries
    PageModel *pageModel();
    const PageModel *pageModel() const;
    OutlineModel *outlineModel();
    const OutlineModel *outlineModel() const;

    int pageCount() const;
    int activePageIndex() const;
    QString activePageId() const;
    QString activePageTitle() const;
    const NotebookPage *pageAt(int index) const;
    NotebookPage *mutablePageAt(int index);
    int pageIndexOfId(const QString &pageId) const;
    CellModel *cellModelForPage(int pageIndex);
    const CellModel *cellModelForPage(int pageIndex) const;
    CellModel *cellModelForPageId(const QString &pageId);

    CellLocation findCellById(const QString &cellId);
    const NotebookCell *findCellConstById(const QString &cellId, int *pageIndexOut = nullptr, int *rowOut = nullptr) const;
    QString findLinkedPlotCellId(const QString &mathCellId) const;
    int totalCellCount() const;

    Q_INVOKABLE void setActivePageIndex(int index);
    Q_INVOKABLE bool setActivePageById(const QString &pageId);
    Q_INVOKABLE void selectNextPage();
    Q_INVOKABLE void selectPreviousPage();
    Q_INVOKABLE QString addPage(const QString &title = QString(), int insertIndex = -1,
                                bool addInitialMathCell = true, bool switchToNew = true);
    Q_INVOKABLE bool renamePage(int index, const QString &newTitle);
    Q_INVOKABLE bool renamePageById(const QString &pageId, const QString &newTitle);
    Q_INVOKABLE bool removePage(int index);
    Q_INVOKABLE bool removePageById(const QString &pageId);
    Q_INVOKABLE bool movePage(int fromIndex, int toIndex);
    Q_INVOKABLE bool movePageUp(int index);
    Q_INVOKABLE bool movePageDown(int index);
    Q_INVOKABLE QString duplicatePage(int index);
    Q_INVOKABLE bool moveCellToPage(const QString &cellId, const QString &targetPageId, int targetRow = -1);
    Q_INVOKABLE void setPageOutlineCollapsed(const QString &pageId, bool collapsed);
    Q_INVOKABLE void togglePageOutlineCollapsed(const QString &pageId);
    Q_INVOKABLE QString pageIdOfCell(const QString &cellId) const;
    Q_INVOKABLE int rowOfCellInPage(const QString &pageId, const QString &cellId) const;

    Q_INVOKABLE void evaluatePage(int pageIndex = -1);
    void evaluatePageForRequest(int pageIndex, const QString &requestId);

    // Direct (undo-command-invoked) helpers.
    void insertPageDirect(int index, QString id, QString title, QVector<NotebookCell> cells,
                          bool outlineCollapsed, bool activate);
    void removePageDirect(int index);
    void renamePageDirect(const QString &pageId, const QString &newTitle);
    void movePageDirect(int fromIndex, int toIndex);
    bool moveCellToPageDirect(const QString &cellId, const QString &targetPageId, int targetRow);
    void removeCellDirect(const QString &pageId, int row);
    void invalidateSliderDependencies() { m_sliderDependencies.clear(); }
    void loadPages(QVector<SerializedPage> pages, const QString &activePageId);
    QVector<SerializedPage> snapshotPages() const;

    bool maximaRunning() const;
    bool maximaBusy() const;
    bool luaRunning() const;
    bool luaBusy() const;
    bool anyBusy() const;
    QVariantList sharedSymbols() const;
    Q_INVOKABLE QVariantList symbolsForCell(const QString &cellId) const;
    Q_INVOKABLE QVariantList plotPlaceholderInfo(int row) const;
    Q_INVOKABLE QVariantList plotPlaceholderInfoForCell(const QString &cellId) const;
    QVector<SymbolEntry> snapshotSymbolsForCell(const QString &cellId) const;
    void restoreSymbolsForCell(const QString &cellId, const QVector<SymbolEntry> &entries);
    const SymbolRegistry &symbolRegistry() const;
    QString sessionStatus() const;
    QVariantList variables() const;
    QVariantList functions() const;
    QStringList sessionSymbols() const;
    QString lastError() const;

    bool canUndo() const;
    bool canRedo() const;
    QString undoText() const;
    QString redoText() const;

    void removeCellDirect(int row);
    void moveCell(int fromRow, int toRow);
    QString addImageCell(int insertRow, ImageSpec image);
    bool loadImageSpecFromFile(const QString &filePath, bool embed, ImageSpec &image, QString &error) const;

    void evaluateCellForRequest(int row, const QString &requestId);
    void evaluateAllForRequest(const QString &requestId);

    void applyTheme(const GnuplotTheme &theme);
    void syncToolPaths();

    Q_INVOKABLE QString addMathCell(int insertRow = -1);
    Q_INVOKABLE QString addPlotCell(int insertRow = -1);
    Q_INVOKABLE QString addMarkdownCell(int insertRow = -1);
    Q_INVOKABLE QString addLatexCell(int insertRow = -1);
    Q_INVOKABLE QString addLuaCell(int insertRow = -1);

    // Lua cell files (see docs/developer/LUA_EDITOR_ASSISTANCE.md §6.2). QML
    // must read luaCellFilesRevision inside a binding, not call the file
    // invokables directly, or the binding never re-evaluates.
    int luaCellFilesRevision() const;
    void setLuaCellFileUrlOpener(LuaCellFileStore::UrlOpener opener);
    Q_INVOKABLE bool openLuaCellExternally(const QString &cellId);
    Q_INVOKABLE bool reloadLuaCellFromFile(const QString &cellId, bool force = false);
    Q_INVOKABLE bool luaCellReloadConflict(const QString &cellId) const;
    Q_INVOKABLE QString luaCellFilePath(const QString &cellId) const;
    Q_INVOKABLE bool luaCellFileExists(const QString &cellId) const;
    Q_INVOKABLE int clearLuaCellFiles();
    Q_INVOKABLE QString addImageCell(int insertRow = -1);
    Q_INVOKABLE void removeCell(int row);
    Q_INVOKABLE void moveCellUp(int row);
    Q_INVOKABLE void moveCellDown(int row);
    Q_INVOKABLE void moveCellTo(int fromRow, int toRow);

    Q_INVOKABLE void evaluateCell(int row);
    Q_INVOKABLE void evaluateAll();

    // Evaluates ad-hoc Maxima code in this notebook's session without creating a cell.
    // The result is delivered through expressionEvaluated(); requestId should be unique
    // and must not collide with cell ids (use the "mcp-" prefix).
    void evaluateExpression(const QString &requestId, const QString &code);
    static bool isExpressionRequestId(const QString &id);
    Q_INVOKABLE void renderPlotCell(int row);
    Q_INVOKABLE void redrawPlotCell(int row);
    Q_INVOKABLE void renderPlotCellById(const QString &cellId);
    Q_INVOKABLE void redrawPlotCellById(const QString &cellId);
    Q_INVOKABLE void refreshImageCellById(const QString &cellId);
    Q_INVOKABLE void renderLatexCell(int row, bool closeEditorOnSuccess = true);
    Q_INVOKABLE void renderAllLatexCells();
    Q_INVOKABLE QString latexFallbackText(const QString &source) const;
    Q_INVOKABLE void zoomPlotCell(int row, double factor);
    Q_INVOKABLE void panPlotCell(int row, double dxFraction, double dyFraction);
    Q_INVOKABLE void resetPlotView(int row);
    Q_INVOKABLE void rotatePlot3D(int row, double dRotX, double dRotZ);
    Q_INVOKABLE QString extractMaximaPlotToCell(int mathRow);
    Q_INVOKABLE void unbindPlotCell(int row);
    std::optional<PlotExport> plotExport(int row) const;
    std::optional<PlotExport> plotExportForCell(const NotebookCell &cell) const;
    std::shared_ptr<const QTemporaryDir> temporaryAssets() const;
    Q_INVOKABLE bool exportPlotImage(int row, const QString &filePath, const QString &format);

    // Image cell operations
    static QString detectImageMimeType(const QString &filePath, const QByteArray &data = QByteArray());
    static bool isSupportedImageMimeType(const QString &mimeType);
    static QString extensionForMimeType(const QString &mimeType);
    static QString resolveImagePath(const QString &storedPath, const QString &notebookFilePath);
    static QString makeStoredImagePath(const QString &absolutePath, const QString &notebookFilePath);

    Q_INVOKABLE bool setImageFromFile(int row, const QString &filePath, bool embed = true);
    Q_INVOKABLE bool setImageFromUrl(int row, const QUrl &fileUrl, bool embed = true);
    Q_INVOKABLE bool pasteImageFromClipboard(int row);
    Q_INVOKABLE void setImageCaption(int row, const QString &caption);
    Q_INVOKABLE void setImageWidthPercent(int row, int widthPercent);
    Q_INVOKABLE void setImageAlignment(int row, const QString &alignment);
    Q_INVOKABLE bool convertImageToEmbedded(int row);
    Q_INVOKABLE bool convertImageToLinked(int row, const QString &filePath = QString());
    Q_INVOKABLE bool convertImageToLinkedUrl(int row, const QUrl &fileUrl);
    Q_INVOKABLE bool exportImageCell(int row, const QString &filePath);
    Q_INVOKABLE bool copyImageCellToClipboard(int row);
    Q_INVOKABLE void refreshImageCell(int row);
    Q_INVOKABLE void refreshAllImageCells();

    Q_INVOKABLE void interruptMaxima();
    Q_INVOKABLE void interruptEvaluation();
    Q_INVOKABLE void restartMaxima();
    Q_INVOKABLE void restartLua();
    Q_INVOKABLE void clearOutputs();
    Q_INVOKABLE void clearLastError();

    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    Q_INVOKABLE void clearUndoStack();
    Q_INVOKABLE void beginUndoMacro(const QString &text);
    Q_INVOKABLE void endUndoMacro();

Q_SIGNALS:
    void slidersChanged();
    void titleChanged();
    void latexPreambleChanged();
    void externalLatexAllowedChanged();
    void exportOptionsChanged();
    void filePathChanged();
    void dirtyChanged();
    void sessionStateChanged();
    void symbolsChanged();
    void lastErrorChanged();
    void cellFilesChanged();
    void plotUpdated(const QString &cellId);
    void latexUpdated(const QString &cellId, bool success);
    void helpLookupRequested(const QString &query, bool exact);
    void undoStateChanged();
    void undoRedoPerformed();
    void pagesChanged();
    void activePageChanged();
    void activePageTitleChanged();
    void contentModified();
    void notificationRequested(const QString &text, int type);
    // Emitted when a Math cell evaluation has completed (successfully or not), or was
    // redirected to the Reference panel (help query).
    void cellEvaluationFinished(const QString &cellId, const QString &requestId, bool success);
    void cellRemoved(const QString &cellId);
    // Result of evaluateExpression().
    void expressionEvaluated(const MaximaEvalResult &result);

private:
    void sliderChanged(const QString &name, bool valueChanged);
    void recalculateOutdated();
    void configurePage(NotebookPage &page);
    void notifyActivePageChanged(int oldIndex, int newIndex);
    void refreshOutline();
    CellLocation findBoundPlotLocation(const QString &mathCellId);
    void detachCrossPagePlotsForMathCell(const QString &mathCellId,
                                         const QString &excludePageId = QString());
    QString nextDefaultPageTitle() const;
    void cancelPendingJobsForCell(const QString &cellId);

    struct PendingLuaPlaceholderCall {
        QString groupId;
        QString placeholderKey;
    };
    struct PendingLuaPlaceholderGroup {
        enum class Target {
            MathCell,
            PlotCell,
        };
        Target target = Target::MathCell;
        QString cellId;
        QString requestId;
        int pageIndex = -1;
        int row = -1;
        QString mathInput;
        QStringList placeholderKeys;
        QHash<QString, QString> resolvedCalls;
        int remaining = 0;
        bool failed = false;
        QString error;
    };

    void evaluateCellInPageForRequest(int pageIndex, int row, const QString &requestId);
    void startMathEvaluationInPage(int pageIndex, int row, const QString &requestId,
                                   const QString &input, const QString &expression);
    void renderPlotInPage(int pageIndex, int row, bool evaluatePlaceholders);
    void resolvePlotPlaceholdersInPage(int pageIndex, int row,
                                       const QHash<QString, QString> &resolvedLuaCalls);
    void startLuaPlaceholderCalls(const QString &groupId);
    void cancelLuaPlaceholderGroupsForCell(const QString &cellId);
    void finishLuaPlaceholderGroup(const PendingLuaPlaceholderGroup &group);
    void handleLuaPlaceholderCallFinished(const PendingLuaPlaceholderCall &call,
                                          const LuaEvalResult &result);
    QHash<QString, SymbolEntry> luaRegistrySnapshot() const;
    void startGnuplotPlotRenderInPage(int pageIndex, int row);
    void renderLatexInPage(int pageIndex, int row, bool closeEditorOnSuccess);
    void refreshImageInPage(int pageIndex, int row);
    void removeCellInPageDirect(int pageIndex, int row);

    void handleMaximaFinished(const MaximaEvalResult &result);
    void handleLuaFinished(const LuaEvalResult &result);
    void cancelEvalQueue();
    void advanceEvalQueue();
    void onQueuedCellFinished(const QString &cellId, const QString &requestId);
    void handleGnuplotFinished(const QString &requestId,
                               const QString &outputPath,
                               const QString &script,
                               const QString &errorMessage,
                               const QRectF &bounds = {},
                               const PlotTrace &trace = {});
    void handleLatexFinished(const QString &requestId,
                             const QString &outputSvgPath,
                             const QString &errorMessage);
    void renderPlot(int row, bool evaluatePlaceholders);
    void startGnuplotPlotRender(int row);
    void cancelLatexRender(const QString &cellId);
    GnuplotTheme resolvedThemeForPlot(const PlotSpec &spec) const;
    GnuplotTheme resolvedThemeForPlotExport(const PlotSpec &spec) const;
    QSize resolvedSizeForPlot(const PlotSpec &spec) const;
    static void applyMaximaMetadataToCell(NotebookCell *cell,
                                          const QString &maximaInput,
                                          const QString &rawMaximaGp,
                                          bool preserveCustom);
    void setLastError(const QString &err);
    QString insertNewCell(NotebookCell cell, int insertRow, const QString &label);
    void enqueuePagesForEvaluation(int firstPage, int lastPage, const QString &requestId);
    void editImageMetadata(int row, const QString &mergeKey, const QString &label,
                           const std::function<void(QString &, int &, QString &)> &mutate);
    void handleCellInputEdit(CellModel *model, int row, const QString &oldText, const QString &newText);
    void handlePlotFieldEdit(CellModel *model, int row, const QString &field, const QVariant &value);
    void handleCellTitleEdit(CellModel *model, int row, const QString &oldTitle, const QString &newTitle);

    // Lua syntax diagnostics. Edits only mark a cell as pending; a debounced
    // check compiles the sources off the GUI thread and a per-cell generation
    // drops results that a newer edit has already superseded.
    struct LuaCheckRequest {
        QString cellId;
        QString source;
        quint64 generation = 0;
        QVector<LuaDiagnostic> diagnostics;
    };
    // The Lua tools to use for one check round, read on the GUI thread: the pool
    // thread must never touch AppSettings.
    struct LuaToolSettings {
        bool lint = false;
        QString luacheckPath;
        bool languageServer = false;
        QString languageServerPath;
        QString languageServerDirectory;
        bool hideFormattingWarnings = true;
    };
    LuaToolSettings luaToolSettings() const;
    QString luaCellFileDirectoryForNotebook() const;
    QSet<QString> liveLuaCellIds() const;
    bool writeLuaCellFileFor(const QString &cellId, QString *error);
    bool luaCellFileChangedOnDisk(const QString &cellId) const;
    void scheduleLuaCellFileWrite(const QString &cellId);
    void flushLuaCellFileWrites();
    void resetLuaCellFileState(bool removeDirectory);
    bool forgetLuaCellFile(const QString &cellId);

    void scheduleLuaSyntaxCheck(const QString &cellId);
    void scheduleLuaSyntaxChecksForAllLuaCells();
    void startLuaSyntaxChecks();
    void applyLuaSyntaxChecks(const QVector<LuaCheckRequest> &results);
    void removeTempFileIfOwned(const QString &path) const;

    SliderSettings m_sliders;
    QTimer m_sliderTimer;
    QHash<QString, QSet<QString>> m_sliderDependencies;
    QSet<QString> m_pendingUpdates;
    QHash<QString, QStringList> m_evaluatedSources;
    QHash<QString, PlotTrace> m_plotTraces;
    QHash<QString, QSet<QString>> m_pendingCellEvaluations;
    AppSettings *m_settings = nullptr;
    QString m_id;
    QString m_title = QStringLiteral("Untitled Notebook");
    QString m_latexPreamble;
    bool m_externalLatexAllowed = true;
    NotebookExportOptions m_exportOptions;
    QString m_filePath;
    bool m_dirty = false;
    std::vector<NotebookPage> m_pages;
    int m_activePageIndex = 0;
    PageModel m_pageModel;
    OutlineModel m_outlineModel;
    QUndoStack m_undoStack;
    MaximaSession m_maxima;
    GnuplotEngine m_gnuplot;
    LatexEngine m_latex;
    LuaSession m_lua;
    SymbolRegistry m_symbolRegistry;
    struct PendingLatexRender {
        QString requestId;
        bool closeEditorOnSuccess = false;
    };
    QHash<QString, PendingLatexRender> m_pendingLatexRenders;
    quint64 m_nextLatexRenderToken = 0;
    struct PendingPlotPlaceholderEval {
        QString requestId;
        QStringList placeholders;
        QString separator;
        QHash<QString, QString> preResolved;
    };
    QHash<QString, PendingPlotPlaceholderEval> m_pendingPlotPlaceholders;
    quint64 m_nextPlotPlaceholderToken = 0;
    QHash<QString, QSet<QString>> m_pendingLuaEvaluations;
    QHash<QString, PendingLuaPlaceholderCall> m_pendingLuaPlaceholderCalls;
    QHash<QString, PendingLuaPlaceholderGroup> m_pendingLuaPlaceholderGroups;
    quint64 m_nextLuaPlaceholderToken = 0;
    LuaCellFileStore m_luaFiles;
    QString m_luaFileDir;
    QSet<QString> m_luaFileTracked;
    QSet<QString> m_luaFileWritePending;
    QHash<QString, QString> m_luaFileWrittenText;
    QHash<QString, QByteArray> m_luaFileFingerprints;
    QTimer m_luaFileWriteTimer;
    QSet<QString> m_luaReloadingCells;
    QString m_luaReloadConflictCellId;
    int m_luaFilesRevision = 0;

    QTimer m_luaCheckTimer;
    QSet<QString> m_luaCheckPending;
    QHash<QString, quint64> m_luaCheckGenerations;
    QFutureWatcher<QVector<LuaCheckRequest>> m_luaCheckWatcher;
    std::shared_ptr<std::atomic_bool> m_luaCheckCancel;
    struct QueuedEvalItem {
        QString cellId;
        QString requestId;
    };
    QQueue<QueuedEvalItem> m_evalQueue;
    bool m_evalQueueRunning = false;
    QString m_activeQueuedCellId;
    QString m_activeQueuedRequestId;
    bool m_advancingEvalQueue = false;
    bool m_evalQueueNeedsAdvance = false;
    GnuplotTheme m_theme;
    std::shared_ptr<QTemporaryDir> m_plotTempDir = std::make_shared<QTemporaryDir>();
    QVariantList m_variables;
    QVariantList m_functions;
    QStringList m_sessionSymbols;
    QString m_lastError;
};
