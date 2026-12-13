#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QRectF>
#include <QString>
#include <QVariantMap>
#include <QVector>
#include <functional>

enum class CellType {
    Math = 0,
    Plot = 1,
    Markdown = 2,
    Latex = 3,
    Image = 4,
};

struct ImageSpec {
    bool embedded = true;                          // true = base64 bytes in .smax; false = external file path
    QByteArray data;                               // raw encoded image bytes when embedded
    QString mimeType;                              // e.g. "image/png", "image/jpeg", "image/svg+xml", "image/webp", "image/gif", "image/bmp"
    QString filePath;                              // stored path (relative to .smax when saved, or absolute) when linked; also remembers original source filename/path
    QString caption;                               // optional caption displayed below image & used in exports/outline
    int widthPercent = 0;                          // 0 = auto/fit; 10..100 = explicit % of card/page width
    QString alignment = QStringLiteral("center");  // "left", "center", "right"

    bool operator==(const ImageSpec &) const = default;
};

struct PlotSpec {
    QString mode = QStringLiteral("plot2d"); // plot2d, plot3d, parametric, polar, script
    QString expressions = QStringLiteral("sin(x), cos(x)");
    QString title;
    QString xLabel = QStringLiteral("x");
    QString yLabel = QStringLiteral("y");
    QString zLabel = QStringLiteral("z");
    double xMin = -10.0;
    double xMax = 10.0;
    double yMin = -2.0;
    double yMax = 2.0;
    double tMin = 0.0;
    double tMax = 6.28318530718;
    QString xMinExpr;
    QString xMaxExpr;
    QString yMinExpr;
    QString yMaxExpr;
    QString tMinExpr;
    QString tMaxExpr;
    bool autoX = false;
    bool autoY = true;
    bool showGrid = true;
    bool showLegend = true;
    int samples = 1000;
    double viewRotX = 60.0;
    double viewRotZ = 30.0;
    int width = 0;  // 0 = use AppSettings default plotWidth
    int height = 0; // 0 = use AppSettings default plotHeight
    QString style = QStringLiteral("auto");       // editor style: "auto", "breeze", "breeze_light", "breeze_dark", "gnuplot"
    QString exportStyle = QStringLiteral("auto"); // export style: "auto", "gnuplot", "breeze", "breeze_light", "breeze_dark"
    QString rawScript;

    bool operator==(const PlotSpec &) const = default;
};

struct NotebookExportOptions {
    bool math2dAsLatex = true;        // Export 2D Math cells as proper LaTeX instead of a graphic
    bool pdfCellFrames = false;       // Show notebook-style cell frames and execution badges in PDF export
    bool texNumberedHeadings = true;  // Use numbered section headings (\section) vs unnumbered (\section*) in TeX export

    bool operator==(const NotebookExportOptions &) const = default;
};

// Pages partition the flat cell vector into consecutive ranges. Empty pages
// have their own entry even when several share the same starting row.
struct NotebookPageInfo {
    QString title;
    int cellCount = 0;
    bool collapsed = false; // Outline only, never persisted.
};

struct NotebookPages {
    QVector<NotebookPageInfo> entries;
    int current = 0;
};

struct NotebookCell {
    QString id;
    CellType type = CellType::Math;
    QString title;
    QString input;

    // Math cell state
    int executionCount = 0;
    bool busy = false;
    QString outputLatex;
    QString outputLinear;
    QString output2D;
    QString errorMessage;
    QString outputViewMode = QStringLiteral("math2d"); // math2d, unicode2d, linear, latex, maxima

    // Captured Maxima plot2d/plot3d inside a Math cell
    QString capturedPlotScript;
    QString capturedPlotGeneratedScript;
    QString capturedPlotSvgPath;
    QString capturedPlotError;
    int capturedPlotRevision = 0;

    // Dedicated Plot cell state (also holds overrides for captured Maxima plots)
    PlotSpec plot;
    QString plotSvgPath;
    QString plotGeneratedScript;
    QString plotError;
    bool plotBusy = false;
    int plotRevision = 0;
    bool plotCollapsed = false;
    QHash<QString, QString> plotResolvedPlaceholders;
    QRectF plotRenderedBounds; // Runtime only, for navigation from expression-based axes.

    // Maxima-bound Plot cell state (non-empty boundMathCellId when linked to a Math cell)
    QString boundMathCellId;
    bool boundAutoUpdate = true;
    QString boundPlotScript;
    QStringList plotCustomFields;

    // Markdown & LaTeX cell state
    bool editing = false;

    // LaTeX cell runtime render state
    QString latexSvgPath;
    QString latexError;
    bool latexBusy = false;
    int latexRevision = 0;
    bool latexFallback = false;

    // Image cell state
    ImageSpec image;
    QString imagePreviewPath; // runtime file path for QML Image (temp file for embedded, or resolved absolute path for linked)
    QString imageError;
    int imageRevision = 0;
    int imageNaturalWidth = 0;
    int imageNaturalHeight = 0;

    // Whole-cell collapse state (applies to Math, Plot, Markdown, LaTeX, and Image cells)
    bool collapsed = false;
};

class CellModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(QStringList pageTitles READ pageTitles NOTIFY pagesChanged)
    Q_PROPERTY(QList<int> pageSizes READ pageSizes NOTIFY pageRangeChanged)
    Q_PROPERTY(int currentPage READ currentPage WRITE setCurrentPage NOTIFY currentPageChanged)
    Q_PROPERTY(int pageStart READ pageStart NOTIFY pageRangeChanged)
    Q_PROPERTY(int pageEnd READ pageEnd NOTIFY pageRangeChanged)
    Q_PROPERTY(QAbstractItemModel *pageCells READ pageCells CONSTANT)
    Q_PROPERTY(QAbstractItemModel *outlineModel READ outlineModel CONSTANT)

public:
    enum Roles {
        IdRole = Qt::UserRole + 1,
        TypeRole,
        TypeNameRole,
        InputRole,
        ExecutionCountRole,
        BusyRole,
        OutputLatexRole,
        OutputLinearRole,
        Output2DRole,
        ErrorMessageRole,
        OutputViewModeRole,
        CapturedPlotScriptRole,
        CapturedPlotGeneratedScriptRole,
        CapturedPlotSvgPathRole,
        CapturedPlotErrorRole,
        CapturedPlotRevisionRole,
        PlotModeRole,
        PlotExpressionsRole,
        PlotTitleRole,
        PlotXLabelRole,
        PlotYLabelRole,
        PlotZLabelRole,
        PlotXMinRole,
        PlotXMaxRole,
        PlotYMinRole,
        PlotYMaxRole,
        PlotTMinRole,
        PlotTMaxRole,
        PlotXMinExprRole,
        PlotXMaxExprRole,
        PlotYMinExprRole,
        PlotYMaxExprRole,
        PlotTMinExprRole,
        PlotTMaxExprRole,
        PlotAutoXRole,
        PlotAutoYRole,
        PlotShowGridRole,
        PlotShowLegendRole,
        PlotSamplesRole,
        PlotViewRotXRole,
        PlotViewRotZRole,
        PlotWidthRole,
        PlotHeightRole,
        PlotStyleRole,
        PlotExportStyleRole,
        PlotRawScriptRole,
        PlotSvgPathRole,
        PlotGeneratedScriptRole,
        PlotErrorRole,
        PlotBusyRole,
        PlotRevisionRole,
        PlotCollapsedRole,
        BoundMathCellIdRole,
        BoundAutoUpdateRole,
        BoundPlotScriptRole,
        LinkedPlotCellIdRole,
        EditingRole,
        LatexSvgPathRole,
        LatexErrorRole,
        LatexBusyRole,
        LatexRevisionRole,
        LatexFallbackRole,
        ImageEmbeddedRole,
        ImageMimeTypeRole,
        ImageFilePathRole,
        ImageCaptionRole,
        ImageWidthPercentRole,
        ImageAlignmentRole,
        ImagePreviewPathRole,
        ImageErrorRole,
        ImageRevisionRole,
        ImageNaturalWidthRole,
        ImageNaturalHeightRole,
        ImageByteSizeRole,
        ImageHasContentRole,
        CollapsedRole,
        TitleRole,
        SummaryRole,
    };
    Q_ENUM(Roles)

    explicit CellModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    bool setData(const QModelIndex &index, const QVariant &value, int role) override;
    QHash<int, QByteArray> roleNames() const override;

    const QVector<NotebookCell> &cells() const;
    void setCells(QVector<NotebookCell> cells, NotebookPages pages = {});

    const NotebookPages &pageLayout() const { return m_pages; }
    QStringList pageTitles() const;
    QList<int> pageSizes() const;
    int currentPage() const { return m_pages.current; }
    void setCurrentPage(int page);
    int pageStart() const { return m_pageStart; }
    int pageEnd() const { return m_pageStart + m_pages.entries.at(currentPage()).cellCount; }
    int pageOffset(int page) const;
    int insertionPage(int row) const;
    Q_INVOKABLE int pageForRow(int row) const;
    Q_INVOKABLE int pageSize(int page) const;
    Q_INVOKABLE void togglePage(int page);
    Q_INVOKABLE int outlineIndex(int page) const;
    QAbstractItemModel *pageCells() const { return m_pageCells; }
    QAbstractItemModel *outlineModel() const;

    int indexOfId(const QString &id) const;
    int findBoundPlotRow(const QString &mathCellId) const;
    const NotebookCell *cellAt(int row) const;
    NotebookCell *mutableCellAt(int row);

    QString addCell(CellType type, int insertRow = -1, const QString &defaultOutputView = QStringLiteral("math2d"));
    static NotebookCell createDefaultCell(CellType type, const QString &defaultOutputView = QStringLiteral("math2d"));
    QString insertCell(NotebookCell cell, int insertRow = -1, int page = -1);
    bool removeCell(int row);
    bool moveCell(int fromRow, int toRow, int targetPage = -1);
    void notifyCellChanged(int row, const QVector<int> &roles = {});
    void notifyOutputsChanged(int firstRow, int lastRow);
    void notifyPlotMetadataChanged(int row, QVector<int> extraRoles = {});

    using InputEditHandler = std::function<void(int row, const QString &oldText, const QString &newText)>;
    using PlotFieldEditHandler = std::function<void(int row, const QString &field, const QVariant &value)>;
    using TitleEditHandler = std::function<void(int row, const QString &oldTitle, const QString &newTitle)>;
    void setUndoHandlers(InputEditHandler onInputEdit,
                         PlotFieldEditHandler onPlotFieldEdit,
                         TitleEditHandler onTitleEdit = {});

    void applyInputDirect(int row, const QString &text);
    void applyTitleDirect(int row, const QString &title);
    bool applyPlotFieldDirect(int row, const QString &field, const QVariant &value);
    static bool applyPlotFieldToCell(NotebookCell &cell,
                                     const QString &field,
                                     const QVariant &value,
                                     QVector<int> *rolesOut = nullptr);
    void restorePlotState(int row, const PlotSpec &spec, const QStringList &customFields, bool boundAutoUpdate);
    void restoreImageState(int row, const ImageSpec &spec);
    void restoreImageMetadata(int row, const QString &caption, int widthPercent, const QString &alignment);

    Q_INVOKABLE QVariantMap getCellMap(int row) const;
    Q_INVOKABLE int rowOfId(const QString &id) const;
    Q_INVOKABLE int findInspectableRow(int preferredRow) const;
    Q_INVOKABLE void updateInput(int row, const QString &text);
    Q_INVOKABLE void updateTitle(int row, const QString &title);
    Q_INVOKABLE void updateOutputViewMode(int row, const QString &mode);
    Q_INVOKABLE void setEditing(int row, bool editing);
    Q_INVOKABLE void setCollapsed(int row, bool collapsed);
    Q_INVOKABLE void updatePlotField(int row, const QString &field, const QVariant &value);

Q_SIGNALS:
    void countChanged();
    void pagesChanged();
    void currentPageChanged();
    void pageRangeChanged();
    void cellsModified();
    void nonUndoableStateChanged();

private:
    friend class NotebookDocument;
    void initPages();
    void resetPages(NotebookPages pages);
    void renamePage(int page, const QString &title);
    void insertPage(int page, const NotebookPageInfo &info, int current);
    void removeEmptyPage(int page, int current);
    void movePage(int from, int to);
    void finishPageChange(int current);

    NotebookPages m_pages;
    int m_pageStart = 0;
    QAbstractItemModel *m_pageCells = nullptr;
    class OutlineModel;
    OutlineModel *m_outline = nullptr;
    void beginOutlineChange(int page, int row, bool inserting);
    void endOutlineChange(int page, bool inserting);
    static QString cellTypeToString(CellType type);
    void indexCell(int row);
    void rebuildIndices();
    QVector<NotebookCell> m_cells;
    QHash<QString, int> m_idToRow;
    QHash<QString, int> m_boundMathIdToPlotRow;
    InputEditHandler m_inputEditHandler;
    PlotFieldEditHandler m_plotFieldEditHandler;
    TitleEditHandler m_titleEditHandler;
};
