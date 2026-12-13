#pragma once

#include "AppSettings.h"
#include "CellModel.h"
#include "SliderSettings.h"
#include "engine/PlotTrace.h"
#include "engine/GnuplotEngine.h"
#include "engine/LatexEngine.h"
#include "engine/MaximaSession.h"

#include <QColor>
#include <QObject>
#include <QSet>
#include <QSize>
#include <QString>
#include <QTemporaryDir>
#include <QTimer>
#include <QUndoStack>
#include <QUrl>
#include <QVariantList>

#include <memory>
#include <optional>

struct PlotExport {
    PlotSpec spec;
    QString maximaScript;
    GnuplotTheme theme;
    QSize baseSize;
    QHash<QString, QString> resolvedPlaceholders;

    bool render(GnuplotEngine &engine, const QString &path, const QString &format, QString *errorOut) const;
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
    Q_PROPERTY(CellModel *cells READ cellModel CONSTANT)
    Q_PROPERTY(bool maximaRunning READ maximaRunning NOTIFY sessionStateChanged)
    Q_PROPERTY(bool maximaBusy READ maximaBusy NOTIFY sessionStateChanged)
    Q_PROPERTY(QString sessionStatus READ sessionStatus NOTIFY sessionStateChanged)
    Q_PROPERTY(QVariantList variables READ variables NOTIFY symbolsChanged)
    Q_PROPERTY(QVariantList functions READ functions NOTIFY symbolsChanged)
    Q_PROPERTY(QStringList sessionSymbols READ sessionSymbols NOTIFY symbolsChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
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

    bool maximaRunning() const;
    bool maximaBusy() const;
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
    Q_INVOKABLE void restartMaxima();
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
    void plotUpdated(const QString &cellId);
    void latexUpdated(const QString &cellId, bool success);
    void helpLookupRequested(const QString &query, bool exact);
    void undoStateChanged();
    void undoRedoPerformed();
    // Emitted when a Math cell evaluation has completed (successfully or not), or was
    // redirected to the Reference panel (help query).
    void cellEvaluationFinished(const QString &cellId, const QString &requestId, bool success);
    void cellRemoved(const QString &cellId);
    // Result of evaluateExpression().
    void expressionEvaluated(const MaximaEvalResult &result);

private:
    void sliderChanged(const QString &name, bool valueChanged);
    void recalculateOutdated();
    void handleMaximaFinished(const MaximaEvalResult &result);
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
    void handleCellInputEdit(int row, const QString &oldText, const QString &newText);
    void handlePlotFieldEdit(int row, const QString &field, const QVariant &value);
    void handleCellTitleEdit(int row, const QString &oldTitle, const QString &newTitle);
    void abortPendingCells(const QString &reason);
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
    CellModel m_cells;
    QUndoStack m_undoStack;
    MaximaSession m_maxima;
    GnuplotEngine m_gnuplot;
    LatexEngine m_latex;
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
    };
    QHash<QString, PendingPlotPlaceholderEval> m_pendingPlotPlaceholders;
    quint64 m_nextPlotPlaceholderToken = 0;
    GnuplotTheme m_theme;
    std::shared_ptr<QTemporaryDir> m_plotTempDir = std::make_shared<QTemporaryDir>();
    QVariantList m_variables;
    QVariantList m_functions;
    QStringList m_sessionSymbols;
    QString m_lastError;
};
