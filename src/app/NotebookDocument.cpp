#include "NotebookDocument.h"
#include "UndoCommands.h"
#include "engine/MaximaReference.h"

#include <KLocalizedString>
#include <QBuffer>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QImageReader>
#include <QMimeData>
#include <QPainter>
#include <QSvgRenderer>
#include <QUuid>
#include <algorithm>
#include <cmath>

NotebookDocument::NotebookDocument(AppSettings *settings, QObject *parent)
    : QObject(parent)
    , m_settings(settings)
    , m_id(QUuid::createUuid().toString(QUuid::WithoutBraces))
    , m_cells(this)
    , m_undoStack(this)
    , m_maxima(this)
    , m_gnuplot(this)
    , m_latex(this)
{
    syncToolPaths();

    m_undoStack.setUndoLimit(200);
    connect(&m_undoStack, &QUndoStack::canUndoChanged, this, &NotebookDocument::undoStateChanged);
    connect(&m_undoStack, &QUndoStack::canRedoChanged, this, &NotebookDocument::undoStateChanged);
    connect(&m_undoStack, &QUndoStack::undoTextChanged, this, &NotebookDocument::undoStateChanged);
    connect(&m_undoStack, &QUndoStack::redoTextChanged, this, &NotebookDocument::undoStateChanged);
    connect(&m_undoStack, &QUndoStack::cleanChanged, this, [this](bool clean) {
        setDirty(!clean);
    });

    m_cells.setUndoHandlers(
        [this](int row, const QString &oldText, const QString &newText) {
            handleCellInputEdit(row, oldText, newText);
        },
        [this](int row, const QString &field, const QVariant &value) {
            handlePlotFieldEdit(row, field, value);
        },
        [this](int row, const QString &oldTitle, const QString &newTitle) {
            handleCellTitleEdit(row, oldTitle, newTitle);
        });

    m_sliderTimer.setSingleShot(true);
    m_sliderTimer.setInterval(80);
    connect(&m_sliderTimer, &QTimer::timeout, this, &NotebookDocument::recalculateOutdated);
    connect(&m_cells, &CellModel::modelReset, this, [this]() {
        m_sliderTimer.stop();
        m_sliderDependencies.clear();
        m_pendingUpdates.clear();
        m_evaluatedSources.clear();
        m_plotTraces.clear();
    });
    connect(&m_cells, &CellModel::cellsModified, this, [this]() {
        m_sliderDependencies.clear();
        setDirty(true);
    });
    connect(&m_cells, &CellModel::nonUndoableStateChanged, this, [this]() {
        m_undoStack.resetClean();
        setDirty(true);
    });

    connect(&m_maxima, &MaximaSession::runningChanged, this, &NotebookDocument::sessionStateChanged);
    connect(&m_maxima, &MaximaSession::busyChanged, this, &NotebookDocument::sessionStateChanged);
    connect(&m_maxima, &MaximaSession::statusTextChanged, this, &NotebookDocument::sessionStateChanged);
    connect(&m_maxima, &MaximaSession::evaluationFinished, this, &NotebookDocument::handleMaximaFinished);
    connect(&m_maxima, &MaximaSession::sessionError, this, &NotebookDocument::setLastError);

    connect(&m_gnuplot, &GnuplotEngine::renderFinished, this, &NotebookDocument::handleGnuplotFinished);
    connect(&m_latex, &LatexEngine::renderFinished, this, &NotebookDocument::handleLatexFinished);
    connect(&m_cells, &CellModel::rowsAboutToBeRemoved, this, [this](const QModelIndex &, int first, int last) {
        for (int row = first; row <= last; ++row) {
            const NotebookCell *cell = m_cells.cellAt(row);
            if (cell && cell->type == CellType::Latex) {
                cancelLatexRender(cell->id);
            }
        }
    });

    if (m_settings) {
        connect(m_settings, &AppSettings::latexRendererChanged, this, [this]() {
            syncToolPaths();
            renderAllLatexCells();
        });
    }
}

NotebookDocument::~NotebookDocument()
{
    m_pendingLatexRenders.clear();
    m_latex.cancelAll();
    m_maxima.stop();
}

QString NotebookDocument::id() const { return m_id; }

QString NotebookDocument::title() const { return m_title; }
void NotebookDocument::setTitle(const QString &title)
{
    if (m_title == title) return;
    m_title = title;
    m_undoStack.resetClean();
    setDirty(true);
    Q_EMIT titleChanged();
}

void NotebookDocument::loadTitle(const QString &title)
{
    if (m_title == title) return;
    m_title = title;
    Q_EMIT titleChanged();
}

bool NotebookDocument::isPlaceholderTitle(const QString &title)
{
    const QString trimmed = title.trimmed();
    if (trimmed.isEmpty() || trimmed == QStringLiteral("Untitled Notebook")) {
        return true;
    }
    const QString prefix = QStringLiteral("Notebook ");
    if (trimmed.startsWith(prefix) && trimmed.size() > prefix.size()) {
        for (int i = prefix.size(); i < trimmed.size(); ++i) {
            if (!trimmed.at(i).isDigit()) {
                return false;
            }
        }
        return true;
    }
    return false;
}

QString NotebookDocument::latexPreamble() const { return m_latexPreamble; }
void NotebookDocument::setLatexPreamble(const QString &preamble)
{
    if (m_latexPreamble == preamble) return;
    m_latexPreamble = preamble;
    m_undoStack.resetClean();
    setDirty(true);
    Q_EMIT latexPreambleChanged();
    renderAllLatexCells();
}

void NotebookDocument::loadLatexPreamble(const QString &preamble)
{
    if (m_latexPreamble == preamble) return;
    m_latexPreamble = preamble;
    Q_EMIT latexPreambleChanged();
}

bool NotebookDocument::externalLatexAllowed() const
{
    return m_externalLatexAllowed;
}

void NotebookDocument::requireLatexTrust()
{
    if (m_externalLatexAllowed) {
        m_externalLatexAllowed = false;
        m_latex.cancelAll();
        Q_EMIT externalLatexAllowedChanged();
    }
}

void NotebookDocument::trustExternalLatex()
{
    if (!m_externalLatexAllowed) {
        m_externalLatexAllowed = true;
        Q_EMIT externalLatexAllowedChanged();
        renderAllLatexCells();
    }
}

NotebookExportOptions NotebookDocument::exportOptions() const { return m_exportOptions; }

void NotebookDocument::loadExportOptions(const NotebookExportOptions &options)
{
    if (m_exportOptions == options) return;
    m_exportOptions = options;
    Q_EMIT exportOptionsChanged();
}

bool NotebookDocument::exportMath2dAsLatex() const { return m_exportOptions.math2dAsLatex; }
void NotebookDocument::setExportMath2dAsLatex(bool enabled)
{
    if (m_exportOptions.math2dAsLatex == enabled) return;
    m_exportOptions.math2dAsLatex = enabled;
    m_undoStack.resetClean();
    setDirty(true);
    Q_EMIT exportOptionsChanged();
}

bool NotebookDocument::exportPdfCellFrames() const { return m_exportOptions.pdfCellFrames; }
void NotebookDocument::setExportPdfCellFrames(bool enabled)
{
    if (m_exportOptions.pdfCellFrames == enabled) return;
    m_exportOptions.pdfCellFrames = enabled;
    m_undoStack.resetClean();
    setDirty(true);
    Q_EMIT exportOptionsChanged();
}

bool NotebookDocument::exportTexNumberedHeadings() const { return m_exportOptions.texNumberedHeadings; }
void NotebookDocument::setExportTexNumberedHeadings(bool enabled)
{
    if (m_exportOptions.texNumberedHeadings == enabled) return;
    m_exportOptions.texNumberedHeadings = enabled;
    m_undoStack.resetClean();
    setDirty(true);
    Q_EMIT exportOptionsChanged();
}

QString NotebookDocument::filePath() const { return m_filePath; }
void NotebookDocument::setFilePath(const QString &path)
{
    if (m_filePath == path) return;
    const QString oldPath = m_filePath;
    m_filePath = path;
    if (!path.isEmpty() && isPlaceholderTitle(m_title)) {
        loadTitle(QFileInfo(path).completeBaseName());
    }
    // Rebase relative image paths (linked and remembered source paths on embedded images)
    // when saving to a new location
    for (int i = 0; i < m_cells.rowCount(); ++i) {
        const NotebookCell *c = m_cells.cellAt(i);
        if (!c || c->type != CellType::Image || c->image.filePath.isEmpty()) {
            continue;
        }
        const QString absPath = resolveImagePath(c->image.filePath, oldPath);
        const QString newStored = makeStoredImagePath(absPath, m_filePath);
        if (newStored != c->image.filePath) {
            m_cells.mutableCellAt(i)->image.filePath = newStored;
            m_cells.notifyCellChanged(i, {CellModel::ImageFilePathRole, CellModel::SummaryRole});
        }
    }
    Q_EMIT filePathChanged();
}

QUrl NotebookDocument::suggestedSaveUrl(const QUrl &currentFolder) const
{
    if (!m_filePath.isEmpty()) {
        return QUrl::fromLocalFile(QFileInfo(m_filePath).absoluteFilePath());
    }

    QString fileName = m_title.trimmed();
    for (QChar &character : fileName) {
        if (character.category() == QChar::Other_Control
            || QStringLiteral("<>:\"/\\|?*").contains(character)) {
            character = QLatin1Char('_');
        }
    }
    while (fileName.endsWith(QLatin1Char('.')) || fileName.endsWith(QLatin1Char(' '))) {
        fileName.chop(1);
    }
    if (fileName.isEmpty() || fileName == QStringLiteral(".") || fileName == QStringLiteral("..")) {
        fileName = QStringLiteral("Untitled Notebook");
    }
    if (!fileName.endsWith(QStringLiteral(".smax"), Qt::CaseInsensitive)) {
        fileName += QStringLiteral(".smax");
    }

    const QString folderPath = currentFolder.isLocalFile() && !currentFolder.toLocalFile().isEmpty()
        ? currentFolder.toLocalFile()
        : QDir::currentPath();
    return QUrl::fromLocalFile(QDir(folderPath).absoluteFilePath(fileName));
}

bool NotebookDocument::isDirty() const { return m_dirty; }
void NotebookDocument::setDirty(bool dirty)
{
    if (!dirty && !m_undoStack.isClean()) {
        m_undoStack.setClean();
    }
    if (m_dirty == dirty) return;
    m_dirty = dirty;
    Q_EMIT dirtyChanged();
}

void NotebookDocument::markRecovered()
{
    // Undoing back to the recovered contents still requires an explicit save.
    m_undoStack.resetClean();
    setDirty(true);
}

bool NotebookDocument::canUndo() const { return m_undoStack.canUndo(); }
bool NotebookDocument::canRedo() const { return m_undoStack.canRedo(); }
QString NotebookDocument::undoText() const { return m_undoStack.undoText(); }
QString NotebookDocument::redoText() const { return m_undoStack.redoText(); }

void NotebookDocument::undo()
{
    if (!m_undoStack.canUndo()) return;
    m_undoStack.undo();
    Q_EMIT undoRedoPerformed();
}

void NotebookDocument::redo()
{
    if (!m_undoStack.canRedo()) return;
    m_undoStack.redo();
    Q_EMIT undoRedoPerformed();
}

void NotebookDocument::clearUndoStack()
{
    m_undoStack.clear();
    m_undoStack.setClean();
}

void NotebookDocument::beginUndoMacro(const QString &text)
{
    m_undoStack.beginMacro(text);
}

void NotebookDocument::endUndoMacro()
{
    m_undoStack.endMacro();
}

void NotebookDocument::handleCellInputEdit(int row, const QString &oldText, const QString &newText)
{
    const NotebookCell *cell = m_cells.cellAt(row);
    if (!cell || oldText == newText) return;
    const QString label = (cell->type == CellType::Markdown)
        ? i18n("Edit Note")
        : (cell->type == CellType::Latex ? i18n("Edit LaTeX Cell") : i18n("Edit Math Cell"));
    m_undoStack.push(new EditCellInputCommand(this, cell->id, oldText, newText, label));
}

void NotebookDocument::handleCellTitleEdit(int row, const QString &oldTitle, const QString &newTitle)
{
    const NotebookCell *cell = m_cells.cellAt(row);
    if (!cell || oldTitle == newTitle) return;
    m_undoStack.push(new EditCellTitleCommand(this, cell->id, oldTitle, newTitle, i18n("Edit Cell Title")));
}

void NotebookDocument::handlePlotFieldEdit(int row, const QString &field, const QVariant &value)
{
    const NotebookCell *cell = m_cells.cellAt(row);
    if (!cell) return;

    NotebookCell preview = *cell;
    if (!CellModel::applyPlotFieldToCell(preview, field, value)) {
        return;
    }

    const QString label = (field == QStringLiteral("rawScript"))
        ? i18n("Edit Plot Script")
        : i18n("Edit Plot");
    m_undoStack.push(new EditPlotStateCommand(
        this,
        cell->id,
        QStringLiteral("plotField:") + field,
        cell->plot,
        cell->plotCustomFields,
        cell->boundAutoUpdate,
        preview.plot,
        preview.plotCustomFields,
        preview.boundAutoUpdate,
        false,
        label));
}

CellModel *NotebookDocument::cellModel() { return &m_cells; }
const CellModel *NotebookDocument::cellModel() const { return &m_cells; }

bool NotebookDocument::maximaRunning() const { return m_maxima.isRunning(); }
bool NotebookDocument::maximaBusy() const { return m_maxima.isBusy(); }
QString NotebookDocument::sessionStatus() const { return m_maxima.statusText(); }
QVariantList NotebookDocument::variables() const { return m_variables; }
QVariantList NotebookDocument::functions() const { return m_functions; }
QStringList NotebookDocument::sessionSymbols() const { return m_sessionSymbols; }
QString NotebookDocument::lastError() const { return m_lastError; }

void NotebookDocument::setLastError(const QString &err)
{
    if (m_lastError == err) return;
    m_lastError = err;
    Q_EMIT lastErrorChanged();
}

void NotebookDocument::clearLastError()
{
    setLastError(QString());
}

void NotebookDocument::applyTheme(const GnuplotTheme &theme)
{
    const bool fgChanged = (m_theme.foreground != theme.foreground);
    m_theme = theme;
    if (fgChanged) {
        renderAllLatexCells();
    }
}

void NotebookDocument::syncToolPaths()
{
    if (!m_settings) return;
    m_maxima.setMaximaExecutable(m_settings->resolvedMaximaPath());
    m_gnuplot.setGnuplotExecutable(m_settings->resolvedGnuplotPath());
    m_latex.setPdflatexExecutable(m_settings->resolvedPdflatexPath());
    m_latex.setDvisvgmExecutable(m_settings->resolvedDvisvgmPath());
}

QString NotebookDocument::addMathCell(int insertRow)
{
    const QString view = m_settings ? m_settings->defaultOutputView() : QStringLiteral("math2d");
    NotebookCell cell = CellModel::createDefaultCell(CellType::Math, view);
    const QString newId = cell.id;
    const int row = (insertRow < 0 || insertRow > m_cells.rowCount()) ? m_cells.rowCount() : insertRow;
    m_undoStack.push(new InsertCellCommand(this, std::move(cell), row, false, i18n("Add Math Cell")));
    return newId;
}

QString NotebookDocument::addPlotCell(int insertRow)
{
    NotebookCell cell = CellModel::createDefaultCell(CellType::Plot);
    const QString newId = cell.id;
    const int row = (insertRow < 0 || insertRow > m_cells.rowCount()) ? m_cells.rowCount() : insertRow;
    m_undoStack.push(new InsertCellCommand(this, std::move(cell), row, false, i18n("Add Plot Cell")));
    return newId;
}

QString NotebookDocument::addMarkdownCell(int insertRow)
{
    NotebookCell cell = CellModel::createDefaultCell(CellType::Markdown);
    const QString newId = cell.id;
    const int row = (insertRow < 0 || insertRow > m_cells.rowCount()) ? m_cells.rowCount() : insertRow;
    m_undoStack.push(new InsertCellCommand(this, std::move(cell), row, false, i18n("Add Note")));
    return newId;
}

QString NotebookDocument::addLatexCell(int insertRow)
{
    NotebookCell cell = CellModel::createDefaultCell(CellType::Latex);
    const QString newId = cell.id;
    const int row = (insertRow < 0 || insertRow > m_cells.rowCount()) ? m_cells.rowCount() : insertRow;
    m_undoStack.push(new InsertCellCommand(this, std::move(cell), row, false, i18n("Add LaTeX Cell")));
    return newId;
}

QString NotebookDocument::addImageCell(int insertRow)
{
    return addImageCell(insertRow, {});
}

QString NotebookDocument::addImageCell(int insertRow, ImageSpec image)
{
    NotebookCell cell = CellModel::createDefaultCell(CellType::Image);
    cell.image = std::move(image);
    const QString newId = cell.id;
    const int row = (insertRow < 0 || insertRow > m_cells.rowCount()) ? m_cells.rowCount() : insertRow;
    m_undoStack.push(new InsertCellCommand(this, std::move(cell), row, false, i18n("Add Image Cell")));
    return newId;
}

void NotebookDocument::removeCellDirect(int row)
{
    const NotebookCell *cell = m_cells.cellAt(row);
    if (!cell) {
        return;
    }
    const QString cellId = cell->id;
    const QString linkedMathId = cell->boundMathCellId;
    if (cell->type == CellType::Latex) {
        cancelLatexRender(cellId);
    }
    m_pendingUpdates.remove(cellId);
    m_evaluatedSources.remove(cellId);
    m_plotTraces.remove(cellId);
    m_pendingCellEvaluations.remove(cellId);
    m_pendingPlotPlaceholders.remove(cellId);
    m_maxima.cancelQueuedCellEvaluations(cellId);
    m_maxima.cancelQueuedCellEvaluations(QStringLiteral("plotph:%1").arg(cellId));
    m_gnuplot.cancelRender(QStringLiteral("plot:%1").arg(cellId));
    m_gnuplot.cancelRender(QStringLiteral("cap:%1").arg(cellId));
    m_latex.cancelJob(cellId);
    m_cells.removeCell(row);
    Q_EMIT cellRemoved(cellId);
    if (!linkedMathId.isEmpty()) {
        const int mathRow = m_cells.indexOfId(linkedMathId);
        if (const NotebookCell *mathCell = m_cells.cellAt(mathRow)) {
            if (!mathCell->capturedPlotScript.isEmpty() && mathCell->capturedPlotSvgPath.isEmpty()) {
                renderPlotCell(mathRow);
            }
        }
    }
}

void NotebookDocument::removeCell(int row)
{
    const NotebookCell *c = m_cells.cellAt(row);
    if (!c) return;
    QString label = i18n("Delete Cell");
    if (c->type == CellType::Math) {
        label = i18n("Delete Math Cell");
    } else if (c->type == CellType::Plot) {
        label = i18n("Delete Plot Cell");
    } else if (c->type == CellType::Markdown) {
        label = i18n("Delete Note");
    } else if (c->type == CellType::Latex) {
        label = i18n("Delete LaTeX Cell");
    } else if (c->type == CellType::Image) {
        label = i18n("Delete Image Cell");
    }
    m_undoStack.push(new RemoveCellCommand(this, row, label));
}

void NotebookDocument::moveCell(int fromRow, int toRow)
{
    if (!m_cells.cellAt(fromRow) || !m_cells.cellAt(toRow) || fromRow == toRow) {
        return;
    }
    QString label = i18n("Move Cell");
    if (toRow == fromRow - 1) {
        label = i18n("Move Cell Up");
    } else if (toRow == fromRow + 1) {
        label = i18n("Move Cell Down");
    }
    m_undoStack.push(new MoveCellCommand(this, fromRow, toRow, label));
}

void NotebookDocument::moveCellUp(int row)
{
    if (row > 0) {
        moveCell(row, row - 1);
    }
}

void NotebookDocument::moveCellTo(int fromRow, int toRow)
{
    moveCell(fromRow, toRow);
}

void NotebookDocument::moveCellDown(int row)
{
    if (row >= 0 && row < m_cells.rowCount() - 1) {
        moveCell(row, row + 1);
    }
}

void NotebookDocument::evaluateCell(int row)
{
    evaluateCellForRequest(row, QUuid::createUuid().toString(QUuid::WithoutBraces));
}

void NotebookDocument::evaluateCellForRequest(int row, const QString &requestId)
{
    NotebookCell *cell = m_cells.mutableCellAt(row);
    if (!cell) return;

    if (cell->type == CellType::Plot) {
        renderPlotCell(row);
        return;
    }
    if (cell->type == CellType::Markdown) {
        m_cells.setEditing(row, false);
        return;
    }
    if (cell->type == CellType::Latex) {
        renderLatexCell(row, true);
        return;
    }
    if (cell->type == CellType::Image) {
        refreshImageCell(row);
        return;
    }
    if (cell->type != CellType::Math) {
        return;
    }

    const QString cellId = cell->id;
    const QString input = cell->input;

    // Intercept Maxima ? topic (exact) and ?? topic (search) queries into the Reference panel
    const MaximaHelpQuery helpQuery = MaximaReference::parseHelpQuery(input);
    if (helpQuery.isHelpQuery) {
        cell->errorMessage.clear();
        m_cells.notifyCellChanged(row, {CellModel::ErrorMessageRole});
        Q_EMIT helpLookupRequested(helpQuery.topic, helpQuery.exact);
        Q_EMIT cellEvaluationFinished(cellId, requestId, true);
        return;
    }

    syncToolPaths();
    clearLastError();
    m_evaluatedSources.insert(cellId, {input});
    m_pendingUpdates.remove(cellId);
    m_pendingCellEvaluations[cellId].insert(requestId);
    cell->busy = true;
    cell->errorMessage.clear();
    m_cells.notifyCellChanged(row, {CellModel::BusyRole, CellModel::ErrorMessageRole});

    const bool preferFloat = m_settings ? m_settings->preferFloatOutput() : false;
    const int precision = m_settings ? m_settings->numericPrecision() : 16;
    m_maxima.setFormatSymbols(m_settings ? m_settings->formatMaximaSymbols() : true);
    if (m_pendingCellEvaluations.value(cellId).contains(requestId)) {
        m_maxima.evaluate(cellId, m_sliders.bind(input), preferFloat, precision, requestId);
    }
}

void NotebookDocument::evaluateAll()
{
    evaluateAllForRequest(QUuid::createUuid().toString(QUuid::WithoutBraces));
}

void NotebookDocument::evaluateAllForRequest(const QString &requestId)
{
    syncToolPaths();
    clearLastError();
    for (int i = 0; i < m_cells.rowCount(); ++i) {
        const NotebookCell *cell = m_cells.cellAt(i);
        if (!cell) continue;
        if (cell->type == CellType::Math && !cell->input.trimmed().isEmpty()) {
            evaluateCellForRequest(i, requestId);
        } else if (cell->type == CellType::Plot) {
            renderPlotCell(i);
        } else if (cell->type == CellType::Markdown) {
            m_cells.setEditing(i, false);
        } else if (cell->type == CellType::Latex) {
            renderLatexCell(i, true);
        }
    }
}

GnuplotTheme NotebookDocument::resolvedThemeForPlot(const PlotSpec &spec) const
{
    const QString appDefault = m_settings ? m_settings->defaultPlotStyle() : QStringLiteral("breeze");
    const QString effectiveStyle = GnuplotEngine::resolvePlotStyle(spec.style, appDefault);
    GnuplotTheme theme = GnuplotEngine::resolveThemeForStyle(effectiveStyle, m_theme);
    theme.formatSymbols = m_settings ? m_settings->formatMaximaSymbols() : true;
    return theme;
}

GnuplotTheme NotebookDocument::resolvedThemeForPlotExport(const PlotSpec &spec) const
{
    const QString appDefault = m_settings ? m_settings->defaultExportPlotStyle() : QStringLiteral("gnuplot");
    const QString effectiveStyle = GnuplotEngine::resolvePlotStyle(spec.exportStyle, appDefault);
    GnuplotTheme theme = GnuplotEngine::resolveThemeForStyle(effectiveStyle, m_theme);
    theme.formatSymbols = m_settings ? m_settings->formatMaximaSymbols() : true;
    return theme;
}

QSize NotebookDocument::resolvedSizeForPlot(const PlotSpec &spec) const
{
    const int defaultW = m_settings ? m_settings->plotWidth() : 760;
    const int defaultH = m_settings ? m_settings->plotHeight() : 440;
    const int w = (spec.width > 0) ? spec.width : defaultW;
    const int h = (spec.height > 0) ? spec.height : defaultH;
    return {w, h};
}

void NotebookDocument::applyMaximaMetadataToCell(NotebookCell *cell,
                                                 const QString &maximaInput,
                                                 const QString &rawMaximaGp,
                                                 bool preserveCustom)
{
    if (!cell || rawMaximaGp.trimmed().isEmpty()) {
        return;
    }
    const MaximaPlotMetadata meta = GnuplotEngine::parseMaximaPlot(maximaInput, rawMaximaGp);
    const QStringList &custom = cell->plotCustomFields;

    cell->plot.mode = meta.mode;
    cell->plot.expressions = meta.expressions;
    cell->plot.rawScript = GnuplotEngine::cleanMaximaRawScript(rawMaximaGp);

    if (!preserveCustom || !custom.contains(QStringLiteral("title"))) {
        cell->plot.title = meta.title;
    }
    if (!preserveCustom || !custom.contains(QStringLiteral("xLabel"))) {
        cell->plot.xLabel = meta.xLabel;
    }
    if (!preserveCustom || !custom.contains(QStringLiteral("yLabel"))) {
        cell->plot.yLabel = meta.yLabel;
    }
    if (!preserveCustom || !custom.contains(QStringLiteral("zLabel"))) {
        cell->plot.zLabel = meta.zLabel;
    }
    if (!preserveCustom || !custom.contains(QStringLiteral("xRange"))) {
        if (meta.hasXRange) {
            cell->plot.xMin = meta.xMin;
            cell->plot.xMax = meta.xMax;
            cell->plot.autoX = false;
        } else {
            cell->plot.autoX = true;
        }
    }
    if (!preserveCustom || !custom.contains(QStringLiteral("yRange"))) {
        if (meta.hasYRange) {
            cell->plot.yMin = meta.yMin;
            cell->plot.yMax = meta.yMax;
        }
        cell->plot.autoY = true;
    }
    if (meta.hasTRange && (!preserveCustom || !custom.contains(QStringLiteral("tRange")))) {
        cell->plot.tMin = meta.tMin;
        cell->plot.tMax = meta.tMax;
    }
    if (!preserveCustom || !custom.contains(QStringLiteral("showGrid"))) {
        cell->plot.showGrid = meta.showGrid;
    }
    if (!preserveCustom || !custom.contains(QStringLiteral("showLegend"))) {
        cell->plot.showLegend = meta.showLegend;
    }
    if (!preserveCustom || !custom.contains(QStringLiteral("viewRot"))) {
        cell->plot.viewRotX = meta.viewRotX;
        cell->plot.viewRotZ = meta.viewRotZ;
    }
}

void NotebookDocument::evaluateExpression(const QString &requestId, const QString &code)
{
    syncToolPaths();
    const bool preferFloat = m_settings ? m_settings->preferFloatOutput() : false;
    const int precision = m_settings ? m_settings->numericPrecision() : 16;
    m_maxima.setFormatSymbols(m_settings ? m_settings->formatMaximaSymbols() : true);
    m_maxima.evaluate(requestId, m_sliders.bind(code), preferFloat, precision);
}

bool NotebookDocument::isExpressionRequestId(const QString &id)
{
    return id.startsWith(QStringLiteral("mcp-"));
}

void NotebookDocument::renderPlotCell(int row)
{
    renderPlot(row, true);
}

void NotebookDocument::redrawPlotCell(int row)
{
    renderPlot(row, false);
}

// Alternate two files so QML can still read the displayed frame while
// Gnuplot writes its replacement, even during continuous slider playback.
static QString previewFileName(const NotebookCell &cell)
{
    const bool captured = cell.type == CellType::Math;
    return QStringLiteral("%1_%2_%3.svg")
        .arg(captured ? QStringLiteral("cap") : QStringLiteral("plot"), cell.id)
        .arg((captured ? cell.capturedPlotRevision : cell.plotRevision) % 2);
}

void NotebookDocument::renderPlot(int row, bool evaluatePlaceholders)
{
    NotebookCell *cell = m_cells.mutableCellAt(row);
    if (!cell) return;

    syncToolPaths();
    if (cell->type == CellType::Math && !cell->capturedPlotScript.isEmpty()) {
        const QSize sz = resolvedSizeForPlot(cell->plot);
        const GnuplotTheme effectiveTheme = resolvedThemeForPlot(cell->plot);
        const QString outPath = m_plotTempDir->filePath(previewFileName(*cell));
        const QString script = GnuplotEngine::restyleMaximaPlotScript(
            cell->capturedPlotScript, effectiveTheme, outPath, QStringLiteral("svg"),
            sz.width(), sz.height(), &cell->plot);
        cell->capturedPlotGeneratedScript = script;
        cell->capturedPlotError.clear();
        m_cells.notifyCellChanged(row, {
            CellModel::CapturedPlotGeneratedScriptRole,
            CellModel::CapturedPlotErrorRole,
        });
        m_gnuplot.renderScriptAsync(QStringLiteral("cap:%1").arg(cell->id), script, outPath,
                                    cell->plot.mode == QStringLiteral("plot2d"));
        return;
    }

    if (cell->type != CellType::Plot) {
        return;
    }

    const QString plotPhCellId = QStringLiteral("plotph:%1").arg(cell->id);
    const QString requestId = QStringLiteral("plot:%1").arg(cell->id);
    if (m_pendingPlotPlaceholders.contains(cell->id)) {
        // A pending explicit evaluation will already use the latest appearance.
        if (!evaluatePlaceholders && cell->boundMathCellId.isEmpty()
            && m_pendingPlotPlaceholders.value(cell->id).placeholders == GnuplotEngine::extractPlotSpecPlaceholders(cell->plot)) {
            return;
        }
        m_pendingPlotPlaceholders.remove(cell->id);
        m_maxima.cancelQueuedCellEvaluations(plotPhCellId);
    }
    m_gnuplot.cancelRender(requestId);

    // If bound to a Maxima Math cell, pull the latest captured script on manual Plot/render
    if (!cell->boundMathCellId.isEmpty()) {
        const int srcRow = m_cells.indexOfId(cell->boundMathCellId);
        if (const NotebookCell *srcCell = m_cells.cellAt(srcRow)) {
            if (!srcCell->capturedPlotScript.isEmpty() && srcCell->capturedPlotScript != cell->boundPlotScript) {
                if (!srcCell->outdated) m_pendingUpdates.remove(cell->id);
                cell->boundPlotScript = srcCell->capturedPlotScript;
                applyMaximaMetadataToCell(cell, srcCell->input, srcCell->capturedPlotScript, true);
                m_cells.notifyPlotMetadataChanged(row);
            }
        }
    }

    if (!cell->boundMathCellId.isEmpty()) {
        if (cell->boundPlotScript.isEmpty()) {
            handleGnuplotFinished(requestId, {}, {}, i18n("Run the linked Math cell before plotting."));
            return;
        }
        const QString outPath = m_plotTempDir->filePath(previewFileName(*cell));
        const QSize updatedSz = resolvedSizeForPlot(cell->plot);
        const GnuplotTheme updatedTheme = resolvedThemeForPlot(cell->plot);
        const QString script = GnuplotEngine::restyleMaximaPlotScript(
            cell->boundPlotScript, updatedTheme, outPath, QStringLiteral("svg"),
            updatedSz.width(), updatedSz.height(), &cell->plot);
        cell->plotGeneratedScript = script;
        cell->plotBusy = true;
        cell->plotError.clear();
        m_cells.notifyCellChanged(row, {
            CellModel::PlotGeneratedScriptRole,
            CellModel::PlotBusyRole,
            CellModel::PlotErrorRole,
        });
        m_gnuplot.renderScriptAsync(requestId, script, outPath, cell->plot.mode == QStringLiteral("plot2d"));
        return;
    }

    if (!evaluatePlaceholders) {
        startGnuplotPlotRender(row);
        return;
    }
    cell->plotResolvedPlaceholders.clear();
    const QStringList placeholders = GnuplotEngine::extractPlotSpecPlaceholders(cell->plot);
    m_evaluatedSources.insert(cell->id, placeholders);
    m_pendingUpdates.remove(cell->id);
    if (!placeholders.isEmpty()) {
        const quint64 tokenNum = ++m_nextPlotPlaceholderToken;
        const QString reqId = QStringLiteral("plotph-req-%1").arg(tokenNum);
        const QString separator = QStringLiteral("@@SMAX_PH_%1@@").arg(MaximaSession::generateRequestToken());

        PendingPlotPlaceholderEval pending;
        pending.requestId = reqId;
        pending.placeholders = placeholders;
        pending.separator = separator;
        m_pendingPlotPlaceholders.insert(cell->id, pending);

        cell->plotBusy = true;
        cell->plotError.clear();
        m_cells.notifyCellChanged(row, {
            CellModel::PlotBusyRole,
            CellModel::PlotErrorRole,
        });

        const QString batchExpr = MaximaSession::buildBatchEvalExpression(placeholders, separator);
        const bool preferFloat = m_settings ? m_settings->preferFloatOutput() : false;
        const int precision = m_settings ? m_settings->numericPrecision() : 16;
        m_maxima.setFormatSymbols(m_settings ? m_settings->formatMaximaSymbols() : true);
        m_maxima.evaluate(plotPhCellId, m_sliders.bind(batchExpr), preferFloat, precision, reqId, true);
        return;
    }

    startGnuplotPlotRender(row);
}

void NotebookDocument::startGnuplotPlotRender(int row)
{
    NotebookCell *cell = m_cells.mutableCellAt(row);
    if (!cell || cell->type != CellType::Plot) {
        return;
    }

    const QSize sz = resolvedSizeForPlot(cell->plot);
    const GnuplotTheme effectiveTheme = resolvedThemeForPlot(cell->plot);
    const QString outPath = m_plotTempDir->filePath(previewFileName(*cell));
    const QString requestId = QStringLiteral("plot:%1").arg(cell->id);
    QString error;
    const QString script = GnuplotEngine::buildScript(
        cell->plot, effectiveTheme, outPath, QStringLiteral("svg"), sz.width(), sz.height(),
        cell->plotResolvedPlaceholders, &error);
    if (script.isEmpty()) {
        handleGnuplotFinished(requestId, {}, {}, error);
        return;
    }

    const PlotSpec &spec = cell->plot;
    const bool captureBounds = spec.mode != QStringLiteral("script") && spec.mode != QStringLiteral("polar")
        && (spec.mode != QStringLiteral("parametric") || !spec.autoY)
        && (!spec.xMinExpr.isEmpty() || !spec.xMaxExpr.isEmpty()
            || (!spec.autoY && (!spec.yMinExpr.isEmpty() || !spec.yMaxExpr.isEmpty())));
    cell->plotGeneratedScript = script;
    cell->plotBusy = true;
    cell->plotError.clear();
    m_cells.notifyCellChanged(row, {
        CellModel::PlotGeneratedScriptRole,
        CellModel::PlotBusyRole,
        CellModel::PlotErrorRole,
    });
    m_gnuplot.renderScriptAsync(requestId, script, outPath, captureBounds || spec.mode == QStringLiteral("plot2d"));
}

void NotebookDocument::renderPlotCellById(const QString &cellId)
{
    const int row = m_cells.indexOfId(cellId);
    if (row >= 0) {
        renderPlotCell(row);
    }
}

// Use Gnuplot's actual coordinates for bounds such as -${p}, pi/2 or sqrt(2).
// An unrendered expression must never jump to the numeric fallback on navigation.
static bool useRenderedBounds(PlotSpec &spec, const QRectF &bounds)
{
    if (!spec.xMinExpr.isEmpty() || !spec.xMaxExpr.isEmpty()) {
        if (bounds.isNull()) return false;
        spec.xMin = bounds.left();
        spec.xMax = bounds.right();
        spec.xMinExpr.clear();
        spec.xMaxExpr.clear();
    }
    if (!spec.autoY && (!spec.yMinExpr.isEmpty() || !spec.yMaxExpr.isEmpty())) {
        if (bounds.isNull()) return false;
        spec.yMin = bounds.top();
        spec.yMax = bounds.bottom();
        spec.yMinExpr.clear();
        spec.yMaxExpr.clear();
    }
    return true;
}

void NotebookDocument::zoomPlotCell(int row, double factor)
{
    const NotebookCell *cell = m_cells.cellAt(row);
    const bool isPlotTarget = cell && (cell->type == CellType::Plot
                                       || (cell->type == CellType::Math && !cell->capturedPlotScript.isEmpty()));
    if (!isPlotTarget || factor <= 0.0) return;

    PlotSpec afterPlot = cell->plot;
    QStringList afterCustom = cell->plotCustomFields;

    if (!useRenderedBounds(afterPlot, cell->plotRenderedBounds)) {
        handleGnuplotFinished(QStringLiteral("plot:%1").arg(cell->id), {}, {},
                              i18n("Click Plot to evaluate the range before zooming or panning."));
        return;
    }
    const double cx = 0.5 * (afterPlot.xMin + afterPlot.xMax);
    const double halfX = 0.5 * (afterPlot.xMax - afterPlot.xMin) * factor;
    afterPlot.xMin = cx - halfX;
    afterPlot.xMax = cx + halfX;
    afterPlot.autoX = false;
    if (!afterCustom.contains(QStringLiteral("xRange"))) {
        afterCustom.append(QStringLiteral("xRange"));
    }

    if (!afterPlot.autoY) {
        const double cy = 0.5 * (afterPlot.yMin + afterPlot.yMax);
        const double halfY = 0.5 * (afterPlot.yMax - afterPlot.yMin) * factor;
        afterPlot.yMin = cy - halfY;
        afterPlot.yMax = cy + halfY;
        if (!afterCustom.contains(QStringLiteral("yRange"))) {
            afterCustom.append(QStringLiteral("yRange"));
        }
    }

    m_undoStack.push(new EditPlotStateCommand(
        this,
        cell->id,
        QStringLiteral("zoom"),
        cell->plot,
        cell->plotCustomFields,
        cell->boundAutoUpdate,
        afterPlot,
        afterCustom,
        cell->boundAutoUpdate,
        true,
        i18n("Zoom Plot")));
}

void NotebookDocument::panPlotCell(int row, double dxFraction, double dyFraction)
{
    const NotebookCell *cell = m_cells.cellAt(row);
    const bool isPlotTarget = cell && (cell->type == CellType::Plot
                                       || (cell->type == CellType::Math && !cell->capturedPlotScript.isEmpty()));
    if (!isPlotTarget) return;

    PlotSpec afterPlot = cell->plot;
    QStringList afterCustom = cell->plotCustomFields;

    if (!useRenderedBounds(afterPlot, cell->plotRenderedBounds)) {
        handleGnuplotFinished(QStringLiteral("plot:%1").arg(cell->id), {}, {},
                              i18n("Click Plot to evaluate the range before zooming or panning."));
        return;
    }
    const double spanX = afterPlot.xMax - afterPlot.xMin;
    afterPlot.xMin = afterPlot.xMin + spanX * dxFraction;
    afterPlot.xMax = afterPlot.xMax + spanX * dxFraction;
    afterPlot.autoX = false;
    if (!afterCustom.contains(QStringLiteral("xRange"))) {
        afterCustom.append(QStringLiteral("xRange"));
    }

    if (!afterPlot.autoY) {
        const double spanY = afterPlot.yMax - afterPlot.yMin;
        afterPlot.yMin = afterPlot.yMin + spanY * dyFraction;
        afterPlot.yMax = afterPlot.yMax + spanY * dyFraction;
        if (!afterCustom.contains(QStringLiteral("yRange"))) {
            afterCustom.append(QStringLiteral("yRange"));
        }
    }

    m_undoStack.push(new EditPlotStateCommand(
        this,
        cell->id,
        QStringLiteral("pan"),
        cell->plot,
        cell->plotCustomFields,
        cell->boundAutoUpdate,
        afterPlot,
        afterCustom,
        cell->boundAutoUpdate,
        true,
        i18n("Pan Plot")));
}

void NotebookDocument::resetPlotView(int row)
{
    const NotebookCell *cell = m_cells.cellAt(row);
    const bool isCaptured = cell && cell->type == CellType::Math && !cell->capturedPlotScript.isEmpty();
    const bool isBound = cell && cell->type == CellType::Plot && !cell->boundMathCellId.isEmpty() && !cell->boundPlotScript.isEmpty();
    if (!cell || (cell->type != CellType::Plot && !isCaptured)) return;

    NotebookCell preview = *cell;
    if (isCaptured || isBound) {
        preview.plotCustomFields.removeAll(QStringLiteral("xRange"));
        preview.plotCustomFields.removeAll(QStringLiteral("yRange"));
        preview.plotCustomFields.removeAll(QStringLiteral("viewRot"));
        const QString &gp = isCaptured ? cell->capturedPlotScript : cell->boundPlotScript;
        QString inputStr = isCaptured ? cell->input : QString();
        if (isBound) {
            if (const NotebookCell *src = m_cells.cellAt(m_cells.indexOfId(cell->boundMathCellId))) {
                inputStr = src->input;
            }
        }
        applyMaximaMetadataToCell(&preview, inputStr, gp, true);
    } else {
        preview.plot.xMin = -10.0;
        preview.plot.xMax = 10.0;
        preview.plot.yMin = -2.0;
        preview.plot.yMax = 2.0;
        preview.plot.xMinExpr.clear();
        preview.plot.xMaxExpr.clear();
        preview.plot.yMinExpr.clear();
        preview.plot.yMaxExpr.clear();
        preview.plot.autoX = false;
        preview.plot.autoY = true;
        preview.plot.viewRotX = 60.0;
        preview.plot.viewRotZ = 30.0;
    }

    m_undoStack.push(new EditPlotStateCommand(
        this,
        cell->id,
        QString(),
        cell->plot,
        cell->plotCustomFields,
        cell->boundAutoUpdate,
        preview.plot,
        preview.plotCustomFields,
        cell->boundAutoUpdate,
        true,
        i18n("Reset Plot View")));
}

void NotebookDocument::rotatePlot3D(int row, double dRotX, double dRotZ)
{
    const NotebookCell *cell = m_cells.cellAt(row);
    const bool isPlotTarget = cell && (cell->type == CellType::Plot
                                       || (cell->type == CellType::Math && !cell->capturedPlotScript.isEmpty()));
    if (!isPlotTarget) return;

    PlotSpec afterPlot = cell->plot;
    QStringList afterCustom = cell->plotCustomFields;

    afterPlot.viewRotX = std::clamp(afterPlot.viewRotX + dRotX, 5.0, 175.0);
    afterPlot.viewRotZ = std::fmod(afterPlot.viewRotZ + dRotZ + 360.0, 360.0);
    if (!afterCustom.contains(QStringLiteral("viewRot"))) {
        afterCustom.append(QStringLiteral("viewRot"));
    }

    m_undoStack.push(new EditPlotStateCommand(
        this,
        cell->id,
        QStringLiteral("rotate3d"),
        cell->plot,
        cell->plotCustomFields,
        cell->boundAutoUpdate,
        afterPlot,
        afterCustom,
        cell->boundAutoUpdate,
        true,
        i18n("Rotate 3D Plot")));
}

QString NotebookDocument::extractMaximaPlotToCell(int mathRow)
{
    const NotebookCell *mathCell = m_cells.cellAt(mathRow);
    if (!mathCell || mathCell->type != CellType::Math || mathCell->capturedPlotScript.isEmpty()) {
        return {};
    }

    // If a bound Plot cell already exists for this Math cell, sync and return it
    const int existingRow = m_cells.findBoundPlotRow(mathCell->id);
    if (existingRow >= 0) {
        if (NotebookCell *existing = m_cells.mutableCellAt(existingRow)) {
            existing->boundPlotScript = mathCell->capturedPlotScript;
            applyMaximaMetadataToCell(existing, mathCell->input, mathCell->capturedPlotScript, true);
            m_cells.notifyPlotMetadataChanged(existingRow);
            renderPlotCell(existingRow);
            return existing->id;
        }
    }

    NotebookCell plotCell;
    plotCell.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    plotCell.type = CellType::Plot;
    plotCell.plot = mathCell->plot;
    plotCell.plotCustomFields = mathCell->plotCustomFields;
    plotCell.boundMathCellId = mathCell->id;
    plotCell.boundAutoUpdate = true;
    plotCell.boundPlotScript = mathCell->capturedPlotScript;
    applyMaximaMetadataToCell(&plotCell, mathCell->input, mathCell->capturedPlotScript, !plotCell.plotCustomFields.isEmpty());

    const QString newId = plotCell.id;
    const int insertAt = mathRow + 1;
    m_undoStack.push(new InsertCellCommand(this, std::move(plotCell), insertAt, true, i18n("Extract Plot Cell")));
    return newId;
}

void NotebookDocument::unbindPlotCell(int row)
{
    const NotebookCell *cell = m_cells.cellAt(row);
    if (!cell || cell->type != CellType::Plot || cell->boundMathCellId.isEmpty()) {
        return;
    }

    m_undoStack.push(new UnbindPlotCellCommand(this, row, i18n("Make Plot Independent")));
}

bool PlotExport::render(GnuplotEngine &engine, const QString &path, const QString &format, QString *errorOut) const
{
    const int scale = format == QStringLiteral("png") ? 2 : 1;
    const int width = baseSize.width() * scale;
    const int height = baseSize.height() * scale;
    const QString script = maximaScript.isEmpty()
        ? GnuplotEngine::buildScript(spec, theme, path, format, width, height, resolvedPlaceholders, errorOut)
        : GnuplotEngine::restyleMaximaPlotScript(maximaScript, theme, path, format, width, height, &spec);
    if (script.isEmpty() && maximaScript.isEmpty()) return false;
    return engine.renderScriptSync(script, path, errorOut);
}

std::optional<PlotExport> NotebookDocument::plotExport(int row) const
{
    const NotebookCell *cell = m_cells.cellAt(row);
    if (!cell || (cell->type != CellType::Plot && cell->capturedPlotScript.isEmpty())) {
        return std::nullopt;
    }

    QString maximaScript = cell->capturedPlotScript;
    QHash<QString, QString> resolvedPlaceholders;
    if (cell->type == CellType::Plot) {
        maximaScript = cell->boundMathCellId.isEmpty() ? QString() : cell->boundPlotScript;
        if (cell->boundMathCellId.isEmpty()) {
            resolvedPlaceholders = cell->plotResolvedPlaceholders;
        }
    }
    return PlotExport{
        cell->plot,
        maximaScript,
        resolvedThemeForPlotExport(cell->plot),
        resolvedSizeForPlot(cell->plot),
        std::move(resolvedPlaceholders),
    };
}

std::shared_ptr<const QTemporaryDir> NotebookDocument::temporaryAssets() const
{
    return m_plotTempDir;
}

bool NotebookDocument::exportPlotImage(int row, const QString &filePath, const QString &format)
{
    const auto plot = plotExport(row);
    if (!plot) {
        setLastError(i18n("This cell does not contain a plot to export."));
        return false;
    }

    syncToolPaths();
    QString error;
    if (!plot->render(m_gnuplot, filePath, format, &error)) {
        setLastError(error);
        return false;
    }
    return true;
}

void NotebookDocument::interruptMaxima()
{
    m_sliderTimer.stop();
    m_maxima.interrupt();
}

void NotebookDocument::restartMaxima()
{
    syncToolPaths();
    // MaximaSession reports cancellation for each pending evaluation. Leave
    // unrelated Gnuplot jobs and the last successful export snapshots intact.
    m_sliderTimer.stop();
    m_evaluatedSources.clear();
    m_maxima.restart();
    m_variables.clear();
    m_functions.clear();
    m_sessionSymbols.clear();
    Q_EMIT symbolsChanged();
}

void NotebookDocument::clearOutputs()
{
    QVector<ClearOutputsCommand::CellOutputSnapshot> snapshots;
    for (int i = 0; i < m_cells.rowCount(); ++i) {
        const NotebookCell *c = m_cells.cellAt(i);
        if (!c) continue;
        const bool hasOutput = c->executionCount != 0
            || !c->outputLatex.isEmpty()
            || !c->outputLinear.isEmpty()
            || !c->output2D.isEmpty()
            || !c->errorMessage.isEmpty()
            || !c->capturedPlotScript.isEmpty()
            || !c->capturedPlotGeneratedScript.isEmpty()
            || !c->capturedPlotSvgPath.isEmpty()
            || !c->capturedPlotError.isEmpty()
            || !c->plotGeneratedScript.isEmpty()
            || !c->plotSvgPath.isEmpty()
            || !c->plotError.isEmpty();
        if (!hasOutput) continue;

        ClearOutputsCommand::CellOutputSnapshot snap;
        snap.cellId = c->id;
        snap.executionCount = c->executionCount;
        snap.outputLatex = c->outputLatex;
        snap.outputLinear = c->outputLinear;
        snap.output2D = c->output2D;
        snap.errorMessage = c->errorMessage;
        snap.capturedPlotScript = c->capturedPlotScript;
        snap.capturedPlotGeneratedScript = c->capturedPlotGeneratedScript;
        snap.capturedPlotSvgPath = c->capturedPlotSvgPath;
        snap.capturedPlotError = c->capturedPlotError;
        snap.plotGeneratedScript = c->plotGeneratedScript;
        snap.plotResolvedPlaceholders = c->plotResolvedPlaceholders;
        snap.plotRenderedBounds = c->plotRenderedBounds;
        snap.outdated = c->outdated;
        snap.plotSvgPath = c->plotSvgPath;
        snap.plotError = c->plotError;
        snapshots.append(std::move(snap));
    }
    if (snapshots.isEmpty()) return;
    m_pendingUpdates.clear();
    m_undoStack.push(new ClearOutputsCommand(this, std::move(snapshots), i18n("Clear Outputs")));
}

void NotebookDocument::handleMaximaFinished(const MaximaEvalResult &result)
{
    static const QString plotPhPrefix = QStringLiteral("plotph:");
    if (result.cellId.startsWith(plotPhPrefix) && result.requestId.startsWith(QStringLiteral("plotph-req-"))) {
        const QString plotCellId = result.cellId.mid(plotPhPrefix.size());
        const auto pendingIt = m_pendingPlotPlaceholders.find(plotCellId);
        if (pendingIt == m_pendingPlotPlaceholders.end() || pendingIt->requestId != result.requestId) {
            return;
        }
        const PendingPlotPlaceholderEval pending = *pendingIt;
        m_pendingPlotPlaceholders.erase(pendingIt);

        const int row = m_cells.indexOfId(plotCellId);
        NotebookCell *cell = m_cells.mutableCellAt(row);
        if (!cell || cell->type != CellType::Plot) {
            return;
        }

        QHash<QString, QString> resolved;
        QString error = result.errorMessage;
        if (!result.success || !MaximaSession::parseBatchEvalResult(
                result.linear, pending.placeholders, pending.separator, &resolved, &error)) {
            handleGnuplotFinished(QStringLiteral("plot:%1").arg(plotCellId), {}, {},
                                  error.isEmpty() ? i18n("Could not evaluate Maxima expressions for this plot.") : error);
            return;
        }

        cell->plotResolvedPlaceholders = std::move(resolved);
        startGnuplotPlotRender(row);
        return;
    }

    if (isExpressionRequestId(result.cellId)) {
        Q_EMIT expressionEvaluated(result);
    }

    auto pending = m_pendingCellEvaluations.find(result.cellId);
    if (pending != m_pendingCellEvaluations.end() && pending->remove(result.requestId)) {
        const bool stillBusy = !pending->isEmpty();
        if (!stillBusy) {
            m_pendingCellEvaluations.erase(pending);
        }
        const int row = m_cells.indexOfId(result.cellId);
        if (NotebookCell *cell = m_cells.mutableCellAt(row)) {
            QVector<int> roles = {CellModel::BusyRole, CellModel::ExecutionCountRole, CellModel::ErrorMessageRole};
            cell->busy = stillBusy;
            cell->executionCount = result.executionCount;
            if (result.success) {
                if (!stillBusy && cell->outdated && !m_pendingUpdates.contains(cell->id)) {
                    cell->outdated = false;
                    roles << CellModel::OutdatedRole;
                }
                roles.append({CellModel::OutputLatexRole, CellModel::OutputLinearRole, CellModel::Output2DRole});
                if (!cell->capturedPlotScript.isEmpty() || !result.capturedPlotScript.isEmpty()
                    || !cell->capturedPlotGeneratedScript.isEmpty() || !cell->capturedPlotSvgPath.isEmpty()
                    || !cell->capturedPlotError.isEmpty()) {
                    roles.append({CellModel::CapturedPlotScriptRole, CellModel::CapturedPlotGeneratedScriptRole,
                                  CellModel::CapturedPlotSvgPathRole, CellModel::CapturedPlotErrorRole});
                }
                cell->outputLatex = result.latex;
                cell->outputLinear = result.linear;
                cell->output2D = result.pretty2D;
                cell->errorMessage.clear();
                cell->capturedPlotScript = result.capturedPlotScript;
                if (result.capturedPlotScript.isEmpty()) {
                    m_plotTraces.remove(cell->id);
                    cell->capturedPlotGeneratedScript.clear();
                    cell->capturedPlotSvgPath.clear();
                    cell->capturedPlotError.clear();
                } else {
                    applyMaximaMetadataToCell(cell, cell->input, result.capturedPlotScript, !cell->plotCustomFields.isEmpty());
                }
            } else {
                cell->errorMessage = result.errorMessage;
            }
            if (result.success && !result.capturedPlotScript.isEmpty()) {
                m_cells.notifyPlotMetadataChanged(row, std::move(roles));
            } else {
                m_cells.notifyCellChanged(row, roles);
            }
            m_undoStack.resetClean();
            setDirty(true);

            // If Maxima produced a plot2d/plot3d script, render inline or update linked bound Plot cell
            if (result.success && !result.capturedPlotScript.isEmpty()) {
                const int boundRow = m_cells.findBoundPlotRow(cell->id);
                if (boundRow >= 0) {
                    if (NotebookCell *boundCell = m_cells.mutableCellAt(boundRow)) {
                        if (boundCell->boundAutoUpdate) {
                            if (!cell->outdated) m_pendingUpdates.remove(boundCell->id);
                            boundCell->boundPlotScript = result.capturedPlotScript;
                            applyMaximaMetadataToCell(boundCell, cell->input, result.capturedPlotScript, true);
                            m_cells.notifyPlotMetadataChanged(boundRow);
                            renderPlotCell(boundRow);
                        }
                    }
                } else {
                    renderPlotCell(row);
                }
            }
            Q_EMIT cellEvaluationFinished(result.cellId, result.requestId, result.success);
        }
    }

    if (result.success && (m_variables != result.variables || m_functions != result.functions
                           || (result.symbolsRefreshed && m_sessionSymbols != result.discoveredSymbols))) {
        m_variables = result.variables;
        m_functions = result.functions;
        if (result.symbolsRefreshed) {
            m_sessionSymbols = result.discoveredSymbols;
        }
        Q_EMIT symbolsChanged();
    }
}

QVariantList NotebookDocument::plotMarkers(const QString &id) const
{
    return m_plotTraces.value(id).markers();
}

QVariantMap NotebookDocument::tracePlot(const QString &id, double u, double v) const
{
    return m_plotTraces.value(id).at(u, v);
}

void NotebookDocument::handleGnuplotFinished(const QString &requestId,
                                             const QString &outputPath,
                                             const QString &script,
                                             const QString &errorMessage,
                                             const QRectF &bounds,
                                             const PlotTrace &trace)
{
    const bool isCaptured = requestId.startsWith(QStringLiteral("cap:"));
    const QString cellId = requestId.mid(isCaptured ? 4 : 5);
    const int row = m_cells.indexOfId(cellId);
    if (row < 0) return;

    NotebookCell *cell = m_cells.mutableCellAt(row);
    if (!cell) return;

    if (cell->plot.mode == QStringLiteral("plot2d") && errorMessage.isEmpty()) {
        m_plotTraces.insert(cellId, trace);
    } else {
        m_plotTraces.remove(cellId);
    }
    if (isCaptured) {
        cell->capturedPlotGeneratedScript = script;
        cell->capturedPlotSvgPath = outputPath;
        cell->capturedPlotError = errorMessage;
        cell->capturedPlotRevision++;
        m_cells.notifyCellChanged(row, {
            CellModel::CapturedPlotGeneratedScriptRole,
            CellModel::CapturedPlotSvgPathRole,
            CellModel::CapturedPlotErrorRole,
            CellModel::CapturedPlotRevisionRole,
        });
    } else {
        cell->plotBusy = false;
        if (errorMessage.isEmpty() && !m_pendingUpdates.contains(cellId)) cell->outdated = false;
        cell->plotRenderedBounds = bounds;
        if (!errorMessage.isEmpty()) cell->plotResolvedPlaceholders.clear();
        cell->plotGeneratedScript = script;
        cell->plotSvgPath = outputPath;
        cell->plotError = errorMessage;
        cell->plotRevision++;
        m_cells.notifyCellChanged(row, {
            CellModel::OutdatedRole,
            CellModel::PlotBusyRole,
            CellModel::PlotGeneratedScriptRole,
            CellModel::PlotSvgPathRole,
            CellModel::PlotErrorRole,
            CellModel::PlotRevisionRole,
        });
    }
    Q_EMIT plotUpdated(cellId);
}

QString NotebookDocument::latexFallbackText(const QString &source) const
{
    return LatexEngine::stripMathDelimitersForFallback(source);
}

void NotebookDocument::cancelLatexRender(const QString &cellId)
{
    const auto it = m_pendingLatexRenders.find(cellId);
    if (it == m_pendingLatexRenders.end()) {
        return;
    }
    const QString reqId = it.value().requestId;
    m_pendingLatexRenders.erase(it);
    m_latex.cancelJob(reqId);
}

void NotebookDocument::renderLatexCell(int row, bool closeEditorOnSuccess)
{
    NotebookCell *cell = m_cells.mutableCellAt(row);
    if (!cell || cell->type != CellType::Latex) {
        return;
    }

    cancelLatexRender(cell->id);

    syncToolPaths();
    const bool useExternal = externalLatexAllowed()
        && (m_settings ? m_settings->latexPdflatexActive() : m_latex.isAvailable());

    if (!useExternal) {
        const QString prevSvgPath = cell->latexSvgPath;
        cell->latexFallback = true;
        cell->latexBusy = false;
        cell->latexError.clear();
        cell->latexSvgPath.clear();
        cell->latexRevision++;
        if (closeEditorOnSuccess) {
            cell->editing = false;
        }
        m_cells.notifyCellChanged(row, {
            CellModel::LatexFallbackRole,
            CellModel::LatexBusyRole,
            CellModel::LatexErrorRole,
            CellModel::LatexSvgPathRole,
            CellModel::LatexRevisionRole,
            CellModel::EditingRole,
        });
        removeTempFileIfOwned(prevSvgPath);
        Q_EMIT latexUpdated(cell->id, true);
        return;
    }

    if (cell->input.trimmed().isEmpty()) {
        const QString prevSvgPath = cell->latexSvgPath;
        cell->latexFallback = false;
        cell->latexBusy = false;
        cell->latexError.clear();
        cell->latexSvgPath.clear();
        cell->latexRevision++;
        if (closeEditorOnSuccess) {
            cell->editing = false;
        }
        m_cells.notifyCellChanged(row, {
            CellModel::LatexFallbackRole,
            CellModel::LatexBusyRole,
            CellModel::LatexErrorRole,
            CellModel::LatexSvgPathRole,
            CellModel::LatexRevisionRole,
            CellModel::EditingRole,
        });
        removeTempFileIfOwned(prevSvgPath);
        Q_EMIT latexUpdated(cell->id, true);
        return;
    }

    const quint64 token = ++m_nextLatexRenderToken;
    const QString requestId = QStringLiteral("%1#%2").arg(cell->id).arg(token);

    cell->latexFallback = false;
    cell->latexBusy = true;
    cell->latexError.clear();
    m_pendingLatexRenders.insert(cell->id, {requestId, closeEditorOnSuccess});
    m_cells.notifyCellChanged(row, {
        CellModel::LatexFallbackRole,
        CellModel::LatexBusyRole,
        CellModel::LatexErrorRole,
    });

    const QString texDoc = LatexEngine::buildDocument(cell->input, m_latexPreamble, m_theme.foreground);
    const QString svgPath = m_plotTempDir->filePath(
        QStringLiteral("latex_%1_%2.svg").arg(cell->id).arg(token));
    m_latex.renderAsync(requestId, texDoc, m_plotTempDir->path(), svgPath);
}

void NotebookDocument::renderAllLatexCells()
{
    for (int i = 0; i < m_cells.rowCount(); ++i) {
        const NotebookCell *cell = m_cells.cellAt(i);
        if (cell && cell->type == CellType::Latex) {
            renderLatexCell(i, false);
        }
    }
}

void NotebookDocument::handleLatexFinished(const QString &requestId,
                                           const QString &outputSvgPath,
                                           const QString &errorMessage)
{
    const qsizetype sep = requestId.lastIndexOf(QLatin1Char('#'));
    const QString cellId = (sep >= 0) ? requestId.left(sep) : requestId;
    const auto pendingIt = m_pendingLatexRenders.find(cellId);
    if (pendingIt == m_pendingLatexRenders.end() || pendingIt.value().requestId != requestId) {
        return;
    }
    const bool closeOnSuccess = pendingIt.value().closeEditorOnSuccess;
    m_pendingLatexRenders.erase(pendingIt);

    const int row = m_cells.indexOfId(cellId);
    if (row < 0) {
        return;
    }
    NotebookCell *cell = m_cells.mutableCellAt(row);
    if (!cell || cell->type != CellType::Latex) {
        return;
    }

    cell->latexBusy = false;
    cell->latexError = errorMessage;
    const bool ok = errorMessage.isEmpty();
    QString prevSvgPath;
    if (ok) {
        prevSvgPath = cell->latexSvgPath;
        cell->latexSvgPath = outputSvgPath;
        cell->latexRevision++;
        if (closeOnSuccess) {
            cell->editing = false;
        }
    } else {
        cell->editing = true;
    }

    m_cells.notifyCellChanged(row, {
        CellModel::LatexBusyRole,
        CellModel::LatexErrorRole,
        CellModel::LatexSvgPathRole,
        CellModel::LatexRevisionRole,
        CellModel::EditingRole,
    });
    if (ok && prevSvgPath != cell->latexSvgPath) {
        removeTempFileIfOwned(prevSvgPath);
    }
    Q_EMIT latexUpdated(cellId, ok);
}

// ---------------------------------------------------------------------------
// Image cell helpers & operations
// ---------------------------------------------------------------------------

QString NotebookDocument::detectImageMimeType(const QString &filePath, const QByteArray &data)
{
    if (data.size() >= 8 && data.startsWith(QByteArrayView("\x89PNG\r\n\x1a\n", 8))) {
        return QStringLiteral("image/png");
    }
    if (data.size() >= 3
        && static_cast<unsigned char>(data[0]) == 0xFF
        && static_cast<unsigned char>(data[1]) == 0xD8
        && static_cast<unsigned char>(data[2]) == 0xFF) {
        return QStringLiteral("image/jpeg");
    }
    if (data.size() >= 6 && (data.startsWith("GIF87a") || data.startsWith("GIF89a"))) {
        return QStringLiteral("image/gif");
    }
    if (data.size() >= 12 && data.startsWith("RIFF") && data.mid(8, 4) == "WEBP") {
        return QStringLiteral("image/webp");
    }
    if (data.size() >= 2 && data.startsWith("BM")) {
        return QStringLiteral("image/bmp");
    }
    if (!data.isEmpty()) {
        const QByteArray head = data.left(1024).trimmed();
        if (head.startsWith("<svg")
            || (head.startsWith("<?xml") && head.contains("<svg"))
            || head.contains("<svg ")
            || head.contains("<svg\n")
            || head.contains("<svg>")) {
            return QStringLiteral("image/svg+xml");
        }
    }

    const QString ext = QFileInfo(filePath).suffix().toLower();
    if (ext == QStringLiteral("png")) return QStringLiteral("image/png");
    if (ext == QStringLiteral("jpg") || ext == QStringLiteral("jpeg")) return QStringLiteral("image/jpeg");
    if (ext == QStringLiteral("svg")) return QStringLiteral("image/svg+xml");
    if (ext == QStringLiteral("webp")) return QStringLiteral("image/webp");
    if (ext == QStringLiteral("gif")) return QStringLiteral("image/gif");
    if (ext == QStringLiteral("bmp")) return QStringLiteral("image/bmp");
    return {};
}

bool NotebookDocument::isSupportedImageMimeType(const QString &mimeType)
{
    return mimeType == QStringLiteral("image/png")
        || mimeType == QStringLiteral("image/jpeg")
        || mimeType == QStringLiteral("image/svg+xml")
        || mimeType == QStringLiteral("image/webp")
        || mimeType == QStringLiteral("image/gif")
        || mimeType == QStringLiteral("image/bmp");
}

QString NotebookDocument::extensionForMimeType(const QString &mimeType)
{
    if (mimeType == QStringLiteral("image/jpeg")) return QStringLiteral("jpg");
    if (mimeType == QStringLiteral("image/svg+xml")) return QStringLiteral("svg");
    if (mimeType == QStringLiteral("image/webp")) return QStringLiteral("webp");
    if (mimeType == QStringLiteral("image/gif")) return QStringLiteral("gif");
    if (mimeType == QStringLiteral("image/bmp")) return QStringLiteral("bmp");
    return QStringLiteral("png");
}

QString NotebookDocument::resolveImagePath(const QString &storedPath, const QString &notebookFilePath)
{
    const QString trimmed = storedPath.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }
    const QFileInfo fi(trimmed);
    if (fi.isAbsolute()) {
        return QDir::cleanPath(fi.filePath());
    }
    if (!notebookFilePath.isEmpty()) {
        const QDir baseDir = QFileInfo(notebookFilePath).absoluteDir();
        return QDir::cleanPath(baseDir.filePath(trimmed));
    }
    return QDir::cleanPath(fi.absoluteFilePath());
}

QString NotebookDocument::makeStoredImagePath(const QString &absolutePath, const QString &notebookFilePath)
{
    const QString trimmed = absolutePath.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }
    const QString cleanAbs = QDir::cleanPath(QFileInfo(trimmed).absoluteFilePath());
    if (notebookFilePath.isEmpty()) {
        return cleanAbs;
    }
    const QDir baseDir = QFileInfo(notebookFilePath).absoluteDir();
    const QString rel = baseDir.relativeFilePath(cleanAbs);
    return QDir::cleanPath(rel);
}

bool NotebookDocument::setImageFromFile(int row, const QString &filePath, bool embed)
{
    const NotebookCell *cell = m_cells.cellAt(row);
    if (!cell || cell->type != CellType::Image) {
        return false;
    }
    ImageSpec after = cell->image;
    QString error;
    if (!loadImageSpecFromFile(filePath, embed, after, error)) {
        setLastError(error);
        return false;
    }

    if (after == cell->image) {
        refreshImageCell(row);
        return true;
    }

    m_undoStack.push(new EditImageStateCommand(
        this,
        cell->id,
        QString(),
        cell->image,
        std::move(after),
        i18n("Set Image")));
    return true;
}

bool NotebookDocument::loadImageSpecFromFile(const QString &filePath, bool embed, ImageSpec &image, QString &error) const
{
    const QString cleanPath = QDir::cleanPath(QFileInfo(filePath).absoluteFilePath());
    QFile f(cleanPath);
    if (!f.exists() || !f.open(QIODevice::ReadOnly)) {
        error = i18n("Could not open image file: %1", filePath);
        return false;
    }
    // Linked raster images only need the header to identify and validate the format.
    const QByteArray bytes = embed ? f.readAll() : f.peek(1024);
    if (bytes.isEmpty()) {
        error = i18n("Image file is empty: %1", filePath);
        return false;
    }

    const QString mime = detectImageMimeType(cleanPath, bytes);
    if (!isSupportedImageMimeType(mime)) {
        error = i18n("Unsupported image format. Supported formats: PNG, JPEG, SVG, WebP, GIF, BMP.");
        return false;
    }

    // Validate image decodability
    if (mime == QStringLiteral("image/svg+xml")) {
        QSvgRenderer svg(embed ? bytes : f.readAll());
        if (!svg.isValid()) {
            error = i18n("Invalid SVG image file: %1", filePath);
            return false;
        }
    } else {
        QBuffer buf;
        QImageReader reader;
        if (embed) {
            buf.setData(bytes);
            buf.open(QIODevice::ReadOnly);
            reader.setDevice(&buf);
        } else {
            reader.setDevice(&f);
        }
        if (!reader.canRead()) {
            error = i18n("Could not decode image file: %1", filePath);
            return false;
        }
    }

    image.embedded = embed;
    image.mimeType = mime;
    image.filePath = makeStoredImagePath(cleanPath, m_filePath);
    image.data = embed ? bytes : QByteArray();

    return true;
}

bool NotebookDocument::setImageFromUrl(int row, const QUrl &fileUrl, bool embed)
{
    const QString localPath = fileUrl.isLocalFile() ? fileUrl.toLocalFile() : fileUrl.toString();
    if (localPath.trimmed().isEmpty()) {
        return false;
    }
    return setImageFromFile(row, localPath, embed);
}

bool NotebookDocument::pasteImageFromClipboard(int row)
{
    const NotebookCell *cell = m_cells.cellAt(row);
    if (!cell || cell->type != CellType::Image) {
        return false;
    }
    QClipboard *cb = QGuiApplication::clipboard();
    if (!cb || !cb->mimeData()) {
        setLastError(i18n("Clipboard does not contain an image."));
        return false;
    }
    const QMimeData *mimeData = cb->mimeData();

    // If clipboard has a local image file URL, load it preserving original bytes/format
    if (mimeData->hasUrls()) {
        for (const QUrl &url : mimeData->urls()) {
            if (url.isLocalFile()) {
                const QString path = url.toLocalFile();
                if (isSupportedImageMimeType(detectImageMimeType(path))) {
                    return setImageFromFile(row, path, true);
                }
            }
        }
    }

    const QString svgMimeType = QStringLiteral("image/svg+xml");
    ImageSpec after = cell->image;
    after.data = mimeData->data(svgMimeType);
    if (!after.data.isEmpty() && QSvgRenderer(after.data).isValid()) {
        after.mimeType = svgMimeType;
    } else {
        const QImage image = mimeData->hasImage() ? cb->image() : QImage();
        if (image.isNull()) {
            setLastError(i18n("Clipboard does not contain an image."));
            return false;
        }
        after.data.clear();
        QBuffer buffer(&after.data);
        buffer.open(QIODevice::WriteOnly);
        if (!image.save(&buffer, "PNG")) {
            setLastError(i18n("Failed to encode pasted image."));
            return false;
        }
        after.mimeType = QStringLiteral("image/png");
    }
    after.embedded = true;
    after.filePath.clear();
    m_undoStack.push(new EditImageStateCommand(
        this,
        cell->id,
        QString(),
        cell->image,
        std::move(after),
        i18n("Paste Image")));
    return true;
}

void NotebookDocument::setImageCaption(int row, const QString &caption)
{
    const NotebookCell *cell = m_cells.cellAt(row);
    if (!cell || cell->type != CellType::Image || cell->image.caption == caption) {
        return;
    }
    const EditImageMetadataCommand::ImageMetadata before{
        cell->image.caption, cell->image.widthPercent, cell->image.alignment};
    EditImageMetadataCommand::ImageMetadata after = before;
    after.caption = caption;
    m_undoStack.push(new EditImageMetadataCommand(
        this,
        cell->id,
        QStringLiteral("imageCaption"),
        before,
        std::move(after),
        i18n("Edit Image Caption")));
}

void NotebookDocument::setImageWidthPercent(int row, int widthPercent)
{
    const NotebookCell *cell = m_cells.cellAt(row);
    if (!cell || cell->type != CellType::Image) {
        return;
    }
    const int clamped = (widthPercent <= 0) ? 0 : std::clamp(widthPercent, 10, 100);
    if (cell->image.widthPercent == clamped) {
        return;
    }
    const EditImageMetadataCommand::ImageMetadata before{
        cell->image.caption, cell->image.widthPercent, cell->image.alignment};
    EditImageMetadataCommand::ImageMetadata after = before;
    after.widthPercent = clamped;
    m_undoStack.push(new EditImageMetadataCommand(
        this,
        cell->id,
        QStringLiteral("imageWidthPercent"),
        before,
        std::move(after),
        i18n("Resize Image")));
}

void NotebookDocument::setImageAlignment(int row, const QString &alignment)
{
    const NotebookCell *cell = m_cells.cellAt(row);
    if (!cell || cell->type != CellType::Image) {
        return;
    }
    const QString norm = (alignment == QStringLiteral("left") || alignment == QStringLiteral("right"))
                             ? alignment
                             : QStringLiteral("center");
    if (cell->image.alignment == norm) {
        return;
    }
    const EditImageMetadataCommand::ImageMetadata before{
        cell->image.caption, cell->image.widthPercent, cell->image.alignment};
    EditImageMetadataCommand::ImageMetadata after = before;
    after.alignment = norm;
    m_undoStack.push(new EditImageMetadataCommand(
        this,
        cell->id,
        QStringLiteral("imageAlignment"),
        before,
        std::move(after),
        i18n("Align Image")));
}

bool NotebookDocument::convertImageToEmbedded(int row)
{
    const NotebookCell *cell = m_cells.cellAt(row);
    if (!cell || cell->type != CellType::Image) {
        return false;
    }
    if (cell->image.embedded) {
        return true;
    }
    const QString absPath = resolveImagePath(cell->image.filePath, m_filePath);
    QFile f(absPath);
    if (absPath.isEmpty() || !f.exists() || !f.open(QIODevice::ReadOnly)) {
        setLastError(i18n("Could not read linked image file to embed: %1", cell->image.filePath));
        return false;
    }
    const QByteArray bytes = f.readAll();
    f.close();
    if (bytes.isEmpty()) {
        setLastError(i18n("Linked image file is empty: %1", cell->image.filePath));
        return false;
    }
    const QString mime = !cell->image.mimeType.isEmpty()
                             ? cell->image.mimeType
                             : detectImageMimeType(absPath, bytes);
    ImageSpec after = cell->image;
    after.embedded = true;
    after.data = bytes;
    after.mimeType = mime;

    m_undoStack.push(new EditImageStateCommand(
        this,
        cell->id,
        QString(),
        cell->image,
        std::move(after),
        i18n("Embed Image")));
    return true;
}

bool NotebookDocument::convertImageToLinked(int row, const QString &filePath)
{
    const NotebookCell *cell = m_cells.cellAt(row);
    if (!cell || cell->type != CellType::Image) {
        return false;
    }
    if (!cell->image.embedded) {
        return true;
    }
    if (cell->image.data.isEmpty()) {
        return false;
    }

    QString targetAbs;
    if (!filePath.trimmed().isEmpty()) {
        targetAbs = QDir::cleanPath(QFileInfo(filePath).absoluteFilePath());
        QFile out(targetAbs);
        if (!out.open(QIODevice::WriteOnly)) {
            setLastError(i18n("Could not write image file: %1", targetAbs));
            return false;
        }
        if (out.write(cell->image.data) != cell->image.data.size()) {
            setLastError(i18n("Failed to write image file: %1", targetAbs));
            return false;
        }
        out.close();
    } else if (!cell->image.filePath.trimmed().isEmpty()) {
        const QString existingAbs = resolveImagePath(cell->image.filePath, m_filePath);
        if (QFileInfo::exists(existingAbs)) {
            targetAbs = existingAbs;
        } else {
            setLastError(i18n("Original image file no longer exists. Choose a save location to link."));
            return false;
        }
    } else {
        setLastError(i18n("Choose a file location to save and link this image."));
        return false;
    }

    ImageSpec after = cell->image;
    after.embedded = false;
    after.filePath = makeStoredImagePath(targetAbs, m_filePath);
    after.data.clear();

    m_undoStack.push(new EditImageStateCommand(
        this,
        cell->id,
        QString(),
        cell->image,
        std::move(after),
        i18n("Link Image to File")));
    return true;
}

bool NotebookDocument::convertImageToLinkedUrl(int row, const QUrl &fileUrl)
{
    const QString localPath = fileUrl.isLocalFile() ? fileUrl.toLocalFile() : fileUrl.toString();
    return convertImageToLinked(row, localPath);
}

bool NotebookDocument::exportImageCell(int row, const QString &filePath)
{
    const NotebookCell *cell = m_cells.cellAt(row);
    if (!cell || cell->type != CellType::Image || filePath.trimmed().isEmpty()) {
        return false;
    }
    QByteArray bytes;
    if (cell->image.embedded) {
        bytes = cell->image.data;
    } else {
        const QString absPath = resolveImagePath(cell->image.filePath, m_filePath);
        QFile src(absPath);
        if (src.open(QIODevice::ReadOnly)) {
            bytes = src.readAll();
        }
    }
    if (bytes.isEmpty()) {
        setLastError(i18n("No image data available to export."));
        return false;
    }
    QFile dst(filePath);
    if (!dst.open(QIODevice::WriteOnly)) {
        setLastError(i18n("Could not write image file: %1", filePath));
        return false;
    }
    if (dst.write(bytes) != bytes.size()) {
        setLastError(i18n("Failed to write image file: %1", filePath));
        return false;
    }
    return true;
}

bool NotebookDocument::copyImageCellToClipboard(int row)
{
    const NotebookCell *cell = m_cells.cellAt(row);
    if (!cell || cell->type != CellType::Image) {
        return false;
    }
    QClipboard *cb = QGuiApplication::clipboard();
    if (!cb) {
        return false;
    }
    QByteArray bytes;
    QString mime = cell->image.mimeType;
    if (cell->image.embedded) {
        bytes = cell->image.data;
    } else {
        const QString absPath = resolveImagePath(cell->image.filePath, m_filePath);
        QFile src(absPath);
        if (src.open(QIODevice::ReadOnly)) {
            bytes = src.readAll();
            if (mime.isEmpty()) {
                mime = detectImageMimeType(absPath, bytes);
            }
        }
    }
    if (bytes.isEmpty()) {
        return false;
    }
    if (mime == QStringLiteral("image/svg+xml")) {
        QSvgRenderer svg(bytes);
        if (!svg.isValid()) {
            return false;
        }
        QSize sz = svg.defaultSize();
        if (!sz.isValid() || sz.isEmpty()) {
            sz = QSize(800, 600);
        }
        QImage img(sz * 2, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        svg.render(&p);
        p.end();
        auto *md = new QMimeData();
        md->setImageData(img);
        md->setData(QStringLiteral("image/svg+xml"), bytes);
        cb->setMimeData(md);
        return true;
    }
    QImage img;
    if (!img.loadFromData(bytes)) {
        return false;
    }
    cb->setImage(img);
    return true;
}

void NotebookDocument::removeTempFileIfOwned(const QString &path) const
{
    if (path.isEmpty() || !m_plotTempDir || !m_plotTempDir->isValid()) {
        return;
    }
    const QString tempRoot = QDir::cleanPath(QDir(m_plotTempDir->path()).absolutePath());
    const QString fileDir = QDir::cleanPath(QFileInfo(path).absolutePath());
    if (fileDir == tempRoot) {
        QFile::remove(path);
    }
}

void NotebookDocument::refreshImageCell(int row)
{
    NotebookCell *cell = m_cells.mutableCellAt(row);
    if (!cell || cell->type != CellType::Image) {
        return;
    }
    const QString prevPreviewPath = cell->imagePreviewPath;
    cell->imageError.clear();
    cell->imagePreviewPath.clear();
    cell->imageNaturalWidth = 0;
    cell->imageNaturalHeight = 0;

    if (cell->image.embedded) {
        if (!cell->image.data.isEmpty()) {
            if (cell->image.mimeType.isEmpty()) {
                cell->image.mimeType = detectImageMimeType(cell->image.filePath, cell->image.data);
            }
            if (cell->image.mimeType == QStringLiteral("image/svg+xml")) {
                QSvgRenderer svg(cell->image.data);
                if (svg.isValid()) {
                    const QSize sz = svg.defaultSize();
                    cell->imageNaturalWidth = sz.width();
                    cell->imageNaturalHeight = sz.height();
                } else {
                    cell->imageError = i18n("Embedded SVG image is invalid.");
                }
            } else {
                QBuffer buf;
                buf.setData(cell->image.data);
                buf.open(QIODevice::ReadOnly);
                QImageReader reader(&buf);
                const QSize sz = reader.size();
                if (sz.isValid()) {
                    cell->imageNaturalWidth = sz.width();
                    cell->imageNaturalHeight = sz.height();
                }
            }

            if (cell->imageError.isEmpty() && m_plotTempDir->isValid()) {
                cell->imageRevision++;
                const QString ext = extensionForMimeType(cell->image.mimeType);
                const QString tempPath = m_plotTempDir->filePath(
                    QStringLiteral("img_%1_%2.%3").arg(cell->id).arg(cell->imageRevision).arg(ext));
                QFile out(tempPath);
                if (out.open(QIODevice::WriteOnly) && out.write(cell->image.data) == cell->image.data.size()) {
                    cell->imagePreviewPath = tempPath;
                } else {
                    cell->imageError = i18n("Could not create temporary preview for embedded image.");
                }
            }
        }
    } else {
        if (!cell->image.filePath.trimmed().isEmpty()) {
            const QString absPath = resolveImagePath(cell->image.filePath, m_filePath);
            const QFileInfo fi(absPath);
            if (!fi.exists() || !fi.isFile()) {
                cell->imageError = i18n("Linked image file not found: %1", cell->image.filePath);
            } else {
                QFile f(absPath);
                QByteArray head;
                if (f.open(QIODevice::ReadOnly)) {
                    head = f.read(1024);
                    f.close();
                }
                const QString mime = !cell->image.mimeType.isEmpty()
                                         ? cell->image.mimeType
                                         : detectImageMimeType(absPath, head);
                if (!isSupportedImageMimeType(mime)) {
                    cell->imageError = i18n("Unsupported linked image format: %1", cell->image.filePath);
                } else {
                    cell->image.mimeType = mime;
                    if (mime == QStringLiteral("image/svg+xml")) {
                        QSvgRenderer svg(absPath);
                        if (svg.isValid()) {
                            const QSize sz = svg.defaultSize();
                            cell->imageNaturalWidth = sz.width();
                            cell->imageNaturalHeight = sz.height();
                            cell->imageRevision++;
                            cell->imagePreviewPath = absPath;
                        } else {
                            cell->imageError = i18n("Invalid SVG image file: %1", cell->image.filePath);
                        }
                    } else {
                        QImageReader reader(absPath);
                        if (reader.canRead()) {
                            const QSize sz = reader.size();
                            cell->imageNaturalWidth = sz.width();
                            cell->imageNaturalHeight = sz.height();
                            cell->imageRevision++;
                            cell->imagePreviewPath = absPath;
                        } else {
                            cell->imageError = i18n("Could not read image file: %1", cell->image.filePath);
                        }
                    }
                }
            }
        }
    }

    m_cells.notifyCellChanged(row, {
        CellModel::ImageMimeTypeRole,
        CellModel::ImageFilePathRole,
        CellModel::ImagePreviewPathRole,
        CellModel::ImageErrorRole,
        CellModel::ImageRevisionRole,
        CellModel::ImageNaturalWidthRole,
        CellModel::ImageNaturalHeightRole,
        CellModel::ImageByteSizeRole,
        CellModel::ImageHasContentRole,
        CellModel::SummaryRole,
    });
    if (prevPreviewPath != cell->imagePreviewPath) {
        removeTempFileIfOwned(prevPreviewPath);
    }
}

void NotebookDocument::refreshAllImageCells()
{
    for (int i = 0; i < m_cells.rowCount(); ++i) {
        const NotebookCell *cell = m_cells.cellAt(i);
        if (cell && cell->type == CellType::Image) {
            refreshImageCell(i);
        }
    }
}
