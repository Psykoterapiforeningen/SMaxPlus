#include "NotebookDocument.h"
#include "engine/MaximaReference.h"

#include <QFileInfo>
#include <QUuid>
#include <algorithm>
#include <cmath>

NotebookDocument::NotebookDocument(AppSettings *settings, QObject *parent)
    : QObject(parent)
    , m_settings(settings)
    , m_id(QUuid::createUuid().toString(QUuid::WithoutBraces))
    , m_cells(this)
    , m_maxima(this)
    , m_gnuplot(this)
{
    syncToolPaths();

    connect(&m_cells, &CellModel::cellsModified, this, [this]() { setDirty(true); });

    connect(&m_maxima, &MaximaSession::runningChanged, this, &NotebookDocument::sessionStateChanged);
    connect(&m_maxima, &MaximaSession::busyChanged, this, &NotebookDocument::sessionStateChanged);
    connect(&m_maxima, &MaximaSession::statusTextChanged, this, &NotebookDocument::sessionStateChanged);
    connect(&m_maxima, &MaximaSession::evaluationStarted, this, &NotebookDocument::handleMaximaStarted);
    connect(&m_maxima, &MaximaSession::evaluationFinished, this, &NotebookDocument::handleMaximaFinished);
    connect(&m_maxima, &MaximaSession::sessionError, this, &NotebookDocument::setLastError);

    connect(&m_gnuplot, &GnuplotEngine::renderFinished, this, &NotebookDocument::handleGnuplotFinished);
}

NotebookDocument::~NotebookDocument()
{
    m_maxima.stop();
}

QString NotebookDocument::id() const { return m_id; }

QString NotebookDocument::title() const { return m_title; }
void NotebookDocument::setTitle(const QString &title)
{
    if (m_title == title) return;
    m_title = title;
    Q_EMIT titleChanged();
}

QString NotebookDocument::filePath() const { return m_filePath; }
void NotebookDocument::setFilePath(const QString &path)
{
    if (m_filePath == path) return;
    m_filePath = path;
    if (!path.isEmpty()) {
        setTitle(QFileInfo(path).completeBaseName());
    }
    Q_EMIT filePathChanged();
}

bool NotebookDocument::isDirty() const { return m_dirty; }
void NotebookDocument::setDirty(bool dirty)
{
    if (m_dirty == dirty) return;
    m_dirty = dirty;
    Q_EMIT dirtyChanged();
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
    m_theme = theme;
}

void NotebookDocument::syncToolPaths()
{
    if (!m_settings) return;
    m_maxima.setMaximaExecutable(m_settings->resolvedMaximaPath());
    m_gnuplot.setGnuplotExecutable(m_settings->resolvedGnuplotPath());
}

QString NotebookDocument::addMathCell(int insertRow)
{
    const QString view = m_settings ? m_settings->defaultOutputView() : QStringLiteral("math2d");
    return m_cells.addCell(CellType::Math, insertRow, view);
}

QString NotebookDocument::addPlotCell(int insertRow)
{
    return m_cells.addCell(CellType::Plot, insertRow);
}

QString NotebookDocument::addMarkdownCell(int insertRow)
{
    return m_cells.addCell(CellType::Markdown, insertRow);
}

void NotebookDocument::removeCell(int row)
{
    QString linkedMathId;
    if (const NotebookCell *c = m_cells.cellAt(row)) {
        linkedMathId = c->boundMathCellId;
    }
    m_cells.removeCell(row);
    if (!linkedMathId.isEmpty()) {
        const int mathRow = m_cells.indexOfId(linkedMathId);
        if (const NotebookCell *mathCell = m_cells.cellAt(mathRow)) {
            if (!mathCell->capturedPlotScript.isEmpty() && mathCell->capturedPlotSvgPath.isEmpty()) {
                renderPlotCell(mathRow);
            }
        }
    }
}

void NotebookDocument::moveCellUp(int row)
{
    if (row > 0) {
        m_cells.moveCell(row, row - 1);
    }
}

void NotebookDocument::moveCellDown(int row)
{
    if (row >= 0 && row + 1 < m_cells.rowCount()) {
        m_cells.moveCell(row, row + 1);
    }
}

void NotebookDocument::evaluateCell(int row)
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

    // Intercept Maxima ? topic (exact) and ?? topic (search) queries into the Reference panel
    const MaximaHelpQuery helpQuery = MaximaReference::parseHelpQuery(cell->input);
    if (helpQuery.isHelpQuery) {
        cell->errorMessage.clear();
        m_cells.notifyCellChanged(row, {CellModel::ErrorMessageRole});
        Q_EMIT helpLookupRequested(helpQuery.topic, helpQuery.exact);
        return;
    }

    syncToolPaths();
    clearLastError();
    cell->busy = true;
    cell->errorMessage.clear();
    m_cells.notifyCellChanged(row, {CellModel::BusyRole, CellModel::ErrorMessageRole});

    const bool preferFloat = m_settings ? m_settings->preferFloatOutput() : false;
    const int precision = m_settings ? m_settings->numericPrecision() : 16;
    m_maxima.evaluate(cell->id, cell->input, preferFloat, precision);
}

void NotebookDocument::evaluateAll()
{
    syncToolPaths();
    clearLastError();
    for (int i = 0; i < m_cells.rowCount(); ++i) {
        const NotebookCell *cell = m_cells.cellAt(i);
        if (!cell) continue;
        if (cell->type == CellType::Math && !cell->input.trimmed().isEmpty()) {
            evaluateCell(i);
        } else if (cell->type == CellType::Plot) {
            renderPlotCell(i);
        } else if (cell->type == CellType::Markdown) {
            m_cells.setEditing(i, false);
        }
    }
}

GnuplotTheme NotebookDocument::resolvedThemeForPlot(const PlotSpec &spec) const
{
    const QString appDefault = m_settings ? m_settings->defaultPlotStyle() : QStringLiteral("breeze");
    const QString effectiveStyle = GnuplotEngine::resolvePlotStyle(spec.style, appDefault);
    return GnuplotEngine::resolveThemeForStyle(effectiveStyle, m_theme);
}

GnuplotTheme NotebookDocument::resolvedThemeForPlotExport(const PlotSpec &spec) const
{
    const QString appDefault = m_settings ? m_settings->defaultExportPlotStyle() : QStringLiteral("gnuplot");
    const QString effectiveStyle = GnuplotEngine::resolvePlotStyle(spec.exportStyle, appDefault);
    return GnuplotEngine::resolveThemeForStyle(effectiveStyle, m_theme);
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

void NotebookDocument::renderPlotCell(int row)
{
    NotebookCell *cell = m_cells.mutableCellAt(row);
    if (!cell) return;

    syncToolPaths();
    const QSize sz = resolvedSizeForPlot(cell->plot);
    const GnuplotTheme effectiveTheme = resolvedThemeForPlot(cell->plot);

    if (cell->type == CellType::Math && !cell->capturedPlotScript.isEmpty()) {
        const QString outPath = m_plotTempDir.filePath(QStringLiteral("cap_%1.svg").arg(cell->id));
        const QString script = GnuplotEngine::restyleMaximaPlotScript(
            cell->capturedPlotScript, effectiveTheme, outPath, QStringLiteral("svg"),
            sz.width(), sz.height(), &cell->plot);
        cell->capturedPlotGeneratedScript = script;
        cell->capturedPlotError.clear();
        m_cells.notifyCellChanged(row, {
            CellModel::CapturedPlotGeneratedScriptRole,
            CellModel::CapturedPlotErrorRole,
        });
        m_gnuplot.renderScriptAsync(QStringLiteral("cap:%1").arg(cell->id), script, outPath);
        return;
    }

    if (cell->type != CellType::Plot) {
        return;
    }

    // If bound to a Maxima Math cell, pull the latest captured script on manual Plot/render
    if (!cell->boundMathCellId.isEmpty()) {
        const int srcRow = m_cells.indexOfId(cell->boundMathCellId);
        if (const NotebookCell *srcCell = m_cells.cellAt(srcRow)) {
            if (!srcCell->capturedPlotScript.isEmpty() && srcCell->capturedPlotScript != cell->boundPlotScript) {
                cell->boundPlotScript = srcCell->capturedPlotScript;
                applyMaximaMetadataToCell(cell, srcCell->input, srcCell->capturedPlotScript, true);
                m_cells.notifyCellChanged(row);
            }
        }
    }

    const QString outPath = m_plotTempDir.filePath(QStringLiteral("plot_%1.svg").arg(cell->id));
    QString script;
    if (!cell->boundMathCellId.isEmpty() && !cell->boundPlotScript.isEmpty()) {
        const QSize updatedSz = resolvedSizeForPlot(cell->plot);
        const GnuplotTheme updatedTheme = resolvedThemeForPlot(cell->plot);
        script = GnuplotEngine::restyleMaximaPlotScript(
            cell->boundPlotScript, updatedTheme, outPath, QStringLiteral("svg"),
            updatedSz.width(), updatedSz.height(), &cell->plot);
    } else {
        script = GnuplotEngine::buildScript(
            cell->plot, effectiveTheme, outPath, QStringLiteral("svg"), sz.width(), sz.height());
    }

    cell->plotGeneratedScript = script;
    cell->plotBusy = true;
    cell->plotError.clear();
    m_cells.notifyCellChanged(row, {
        CellModel::PlotGeneratedScriptRole,
        CellModel::PlotBusyRole,
        CellModel::PlotErrorRole,
    });
    m_gnuplot.renderScriptAsync(QStringLiteral("plot:%1").arg(cell->id), script, outPath);
}

void NotebookDocument::renderPlotCellById(const QString &cellId)
{
    const int row = m_cells.indexOfId(cellId);
    if (row >= 0) {
        renderPlotCell(row);
    }
}

void NotebookDocument::zoomPlotCell(int row, double factor)
{
    NotebookCell *cell = m_cells.mutableCellAt(row);
    const bool isPlotTarget = cell && (cell->type == CellType::Plot
                                       || (cell->type == CellType::Math && !cell->capturedPlotScript.isEmpty()));
    if (!isPlotTarget || factor <= 0.0) return;

    const double cx = 0.5 * (cell->plot.xMin + cell->plot.xMax);
    const double halfX = 0.5 * (cell->plot.xMax - cell->plot.xMin) * factor;
    cell->plot.xMin = cx - halfX;
    cell->plot.xMax = cx + halfX;
    cell->plot.autoX = false;
    if (!cell->plotCustomFields.contains(QStringLiteral("xRange"))) {
        cell->plotCustomFields.append(QStringLiteral("xRange"));
    }

    if (!cell->plot.autoY) {
        const double cy = 0.5 * (cell->plot.yMin + cell->plot.yMax);
        const double halfY = 0.5 * (cell->plot.yMax - cell->plot.yMin) * factor;
        cell->plot.yMin = cy - halfY;
        cell->plot.yMax = cy + halfY;
        if (!cell->plotCustomFields.contains(QStringLiteral("yRange"))) {
            cell->plotCustomFields.append(QStringLiteral("yRange"));
        }
    }
    m_cells.notifyCellChanged(row, {
        CellModel::PlotXMinRole, CellModel::PlotXMaxRole, CellModel::PlotAutoXRole,
        CellModel::PlotYMinRole, CellModel::PlotYMaxRole,
    });
    setDirty(true);
    renderPlotCell(row);
}

void NotebookDocument::panPlotCell(int row, double dxFraction, double dyFraction)
{
    NotebookCell *cell = m_cells.mutableCellAt(row);
    const bool isPlotTarget = cell && (cell->type == CellType::Plot
                                       || (cell->type == CellType::Math && !cell->capturedPlotScript.isEmpty()));
    if (!isPlotTarget) return;

    const double spanX = cell->plot.xMax - cell->plot.xMin;
    cell->plot.xMin += spanX * dxFraction;
    cell->plot.xMax += spanX * dxFraction;
    cell->plot.autoX = false;
    if (!cell->plotCustomFields.contains(QStringLiteral("xRange"))) {
        cell->plotCustomFields.append(QStringLiteral("xRange"));
    }

    if (!cell->plot.autoY) {
        const double spanY = cell->plot.yMax - cell->plot.yMin;
        cell->plot.yMin += spanY * dyFraction;
        cell->plot.yMax += spanY * dyFraction;
        if (!cell->plotCustomFields.contains(QStringLiteral("yRange"))) {
            cell->plotCustomFields.append(QStringLiteral("yRange"));
        }
    }
    m_cells.notifyCellChanged(row, {
        CellModel::PlotXMinRole, CellModel::PlotXMaxRole, CellModel::PlotAutoXRole,
        CellModel::PlotYMinRole, CellModel::PlotYMaxRole,
    });
    setDirty(true);
    renderPlotCell(row);
}

void NotebookDocument::resetPlotView(int row)
{
    NotebookCell *cell = m_cells.mutableCellAt(row);
    const bool isCaptured = cell && cell->type == CellType::Math && !cell->capturedPlotScript.isEmpty();
    const bool isBound = cell && cell->type == CellType::Plot && !cell->boundMathCellId.isEmpty() && !cell->boundPlotScript.isEmpty();
    if (!cell || (cell->type != CellType::Plot && !isCaptured)) return;

    if (isCaptured || isBound) {
        cell->plotCustomFields.removeAll(QStringLiteral("xRange"));
        cell->plotCustomFields.removeAll(QStringLiteral("yRange"));
        cell->plotCustomFields.removeAll(QStringLiteral("viewRot"));
        const QString &gp = isCaptured ? cell->capturedPlotScript : cell->boundPlotScript;
        QString inputStr = isCaptured ? cell->input : QString();
        if (isBound) {
            if (const NotebookCell *src = m_cells.cellAt(m_cells.indexOfId(cell->boundMathCellId))) {
                inputStr = src->input;
            }
        }
        applyMaximaMetadataToCell(cell, inputStr, gp, true);
    } else {
        cell->plot.xMin = -10.0;
        cell->plot.xMax = 10.0;
        cell->plot.yMin = -2.0;
        cell->plot.yMax = 2.0;
        cell->plot.autoX = false;
        cell->plot.autoY = true;
        cell->plot.viewRotX = 60.0;
        cell->plot.viewRotZ = 30.0;
    }

    m_cells.notifyCellChanged(row, {
        CellModel::PlotXMinRole, CellModel::PlotXMaxRole, CellModel::PlotAutoXRole,
        CellModel::PlotYMinRole, CellModel::PlotYMaxRole,
        CellModel::PlotAutoYRole, CellModel::PlotViewRotXRole, CellModel::PlotViewRotZRole,
    });
    setDirty(true);
    renderPlotCell(row);
}

void NotebookDocument::rotatePlot3D(int row, double dRotX, double dRotZ)
{
    NotebookCell *cell = m_cells.mutableCellAt(row);
    const bool isPlotTarget = cell && (cell->type == CellType::Plot
                                       || (cell->type == CellType::Math && !cell->capturedPlotScript.isEmpty()));
    if (!isPlotTarget) return;

    cell->plot.viewRotX = std::clamp(cell->plot.viewRotX + dRotX, 5.0, 175.0);
    cell->plot.viewRotZ = std::fmod(cell->plot.viewRotZ + dRotZ + 360.0, 360.0);
    if (!cell->plotCustomFields.contains(QStringLiteral("viewRot"))) {
        cell->plotCustomFields.append(QStringLiteral("viewRot"));
    }
    m_cells.notifyCellChanged(row, {CellModel::PlotViewRotXRole, CellModel::PlotViewRotZRole});
    setDirty(true);
    renderPlotCell(row);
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
            m_cells.notifyCellChanged(existingRow);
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

    const int insertAt = mathRow + 1;
    const QString newId = m_cells.insertCell(std::move(plotCell), insertAt);
    setDirty(true);
    renderPlotCell(insertAt);
    return newId;
}

void NotebookDocument::unbindPlotCell(int row)
{
    NotebookCell *cell = m_cells.mutableCellAt(row);
    if (!cell || cell->type != CellType::Plot || cell->boundMathCellId.isEmpty()) {
        return;
    }

    const QString oldMathId = cell->boundMathCellId;
    cell->boundMathCellId.clear();

    if (!cell->boundPlotScript.isEmpty()) {
        const QString cleaned = GnuplotEngine::cleanMaximaRawScript(cell->boundPlotScript);
        if (!cleaned.isEmpty()) {
            cell->plot.rawScript = cleaned;
        }
    }
    // If no structured expressions could be extracted (e.g. discrete data), switch cleanly to Raw Script mode
    if (cell->plot.expressions.trimmed().isEmpty() && !cell->plot.rawScript.trimmed().isEmpty()) {
        cell->plot.mode = QStringLiteral("script");
    }
    cell->boundPlotScript.clear();

    m_cells.notifyCellChanged(row, {
        CellModel::BoundMathCellIdRole,
        CellModel::BoundPlotScriptRole,
        CellModel::PlotModeRole,
        CellModel::PlotRawScriptRole,
        CellModel::SummaryRole,
    });

    const int mathRow = m_cells.indexOfId(oldMathId);
    if (mathRow >= 0) {
        m_cells.notifyCellChanged(mathRow, {CellModel::LinkedPlotCellIdRole});
        if (const NotebookCell *mathCell = m_cells.cellAt(mathRow)) {
            if (!mathCell->capturedPlotScript.isEmpty() && mathCell->capturedPlotSvgPath.isEmpty()) {
                renderPlotCell(mathRow);
            }
        }
    }

    setDirty(true);
    renderPlotCell(row);
}

bool NotebookDocument::exportPlotImage(int row, const QString &filePath, const QString &format)
{
    const NotebookCell *cell = m_cells.cellAt(row);
    if (!cell) return false;

    syncToolPaths();
    const QSize baseSz = resolvedSizeForPlot(cell->plot);
    const int scale = (format == QStringLiteral("png")) ? 2 : 1;
    const int w = baseSz.width() * scale;
    const int h = baseSz.height() * scale;
    const GnuplotTheme effectiveTheme = resolvedThemeForPlotExport(cell->plot);

    QString script;
    if (cell->type == CellType::Plot) {
        if (!cell->boundMathCellId.isEmpty() && !cell->boundPlotScript.isEmpty()) {
            script = GnuplotEngine::restyleMaximaPlotScript(
                cell->boundPlotScript, effectiveTheme, filePath, format, w, h, &cell->plot);
        } else {
            script = GnuplotEngine::buildScript(cell->plot, effectiveTheme, filePath, format, w, h);
        }
    } else if (!cell->capturedPlotScript.isEmpty()) {
        script = GnuplotEngine::restyleMaximaPlotScript(
            cell->capturedPlotScript, effectiveTheme, filePath, format, w, h, &cell->plot);
    } else {
        setLastError(QStringLiteral("This cell does not contain a plot to export."));
        return false;
    }

    QString err;
    if (!m_gnuplot.renderScriptSync(script, filePath, &err)) {
        setLastError(err);
        return false;
    }
    return true;
}

void NotebookDocument::interruptMaxima()
{
    m_maxima.interrupt();
}

void NotebookDocument::restartMaxima()
{
    syncToolPaths();
    m_maxima.restart();
    m_variables.clear();
    m_functions.clear();
    m_sessionSymbols.clear();
    Q_EMIT symbolsChanged();
}

void NotebookDocument::clearOutputs()
{
    for (int i = 0; i < m_cells.rowCount(); ++i) {
        NotebookCell *c = m_cells.mutableCellAt(i);
        if (!c) continue;
        c->executionCount = 0;
        c->outputLatex.clear();
        c->outputLinear.clear();
        c->output2D.clear();
        c->errorMessage.clear();
        c->capturedPlotScript.clear();
        c->capturedPlotGeneratedScript.clear();
        c->capturedPlotSvgPath.clear();
        c->capturedPlotError.clear();
        c->plotSvgPath.clear();
        c->plotError.clear();
        m_cells.notifyCellChanged(i);
    }
    setDirty(true);
}

void NotebookDocument::handleMaximaStarted(const QString &cellId)
{
    const int row = m_cells.indexOfId(cellId);
    if (row < 0) return;
    if (NotebookCell *cell = m_cells.mutableCellAt(row)) {
        cell->busy = true;
        m_cells.notifyCellChanged(row, {CellModel::BusyRole});
    }
}

void NotebookDocument::handleMaximaFinished(const MaximaEvalResult &result)
{
    const int row = m_cells.indexOfId(result.cellId);
    if (row >= 0) {
        if (NotebookCell *cell = m_cells.mutableCellAt(row)) {
            cell->busy = false;
            cell->executionCount = result.executionCount;
            if (result.success) {
                cell->outputLatex = result.latex;
                cell->outputLinear = result.linear;
                cell->output2D = result.pretty2D;
                cell->errorMessage.clear();
                cell->capturedPlotScript = result.capturedPlotScript;
                if (result.capturedPlotScript.isEmpty()) {
                    cell->capturedPlotGeneratedScript.clear();
                    cell->capturedPlotSvgPath.clear();
                    cell->capturedPlotError.clear();
                } else {
                    applyMaximaMetadataToCell(cell, cell->input, result.capturedPlotScript, !cell->plotCustomFields.isEmpty());
                }
            } else {
                cell->errorMessage = result.errorMessage;
            }
            m_cells.notifyCellChanged(row);
            setDirty(true);

            // If Maxima produced a plot2d/plot3d script, render inline or update linked bound Plot cell
            if (result.success && !result.capturedPlotScript.isEmpty()) {
                const int boundRow = m_cells.findBoundPlotRow(cell->id);
                if (boundRow >= 0) {
                    if (NotebookCell *boundCell = m_cells.mutableCellAt(boundRow)) {
                        if (boundCell->boundAutoUpdate) {
                            boundCell->boundPlotScript = result.capturedPlotScript;
                            applyMaximaMetadataToCell(boundCell, cell->input, result.capturedPlotScript, true);
                            m_cells.notifyCellChanged(boundRow);
                            renderPlotCell(boundRow);
                        }
                    }
                } else {
                    renderPlotCell(row);
                }
            }
        }
    }

    if (result.success) {
        m_variables = result.variables;
        m_functions = result.functions;
        if (result.symbolsRefreshed) {
            m_sessionSymbols = result.discoveredSymbols;
        }
        Q_EMIT symbolsChanged();
    }
}

void NotebookDocument::handleGnuplotFinished(const QString &requestId,
                                             const QString &outputPath,
                                             const QString &script,
                                             const QString &errorMessage)
{
    const bool isCaptured = requestId.startsWith(QStringLiteral("cap:"));
    const QString cellId = requestId.mid(isCaptured ? 4 : 5);
    const int row = m_cells.indexOfId(cellId);
    if (row < 0) return;

    NotebookCell *cell = m_cells.mutableCellAt(row);
    if (!cell) return;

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
        cell->plotGeneratedScript = script;
        cell->plotSvgPath = outputPath;
        cell->plotError = errorMessage;
        cell->plotRevision++;
        m_cells.notifyCellChanged(row, {
            CellModel::PlotBusyRole,
            CellModel::PlotGeneratedScriptRole,
            CellModel::PlotSvgPathRole,
            CellModel::PlotErrorRole,
            CellModel::PlotRevisionRole,
        });
    }
    Q_EMIT plotUpdated(cellId);
}
