#include "UndoCommands.h"
#include "NotebookDocument.h"

#include <QDateTime>
#include <QtMath>

namespace {
constexpr qint64 kMergeWindowMs = 1000;

bool isSingleStepTextChange(const QString &before, const QString &after)
{
    if (qAbs(after.size() - before.size()) != 1) {
        return false;
    }
    if (before.count(QLatin1Char('\n')) != after.count(QLatin1Char('\n'))) {
        return false;
    }
    return true;
}

void resetRuntimeBusyFlags(NotebookCell &cell)
{
    cell.busy = false;
    cell.plotBusy = false;
    cell.latexBusy = false;
}
} // namespace

// ---------------------------------------------------------------------------
// InsertCellCommand
// ---------------------------------------------------------------------------

InsertCellCommand::InsertCellCommand(NotebookDocument *doc,
                                     NotebookCell cell,
                                     int row,
                                     int page,
                                     bool renderPlotAfterInsert,
                                     const QString &text,
                                     QUndoCommand *parent)
    : QUndoCommand(text, parent)
    , m_doc(doc)
    , m_cell(std::move(cell))
    , m_row(row)
    , m_page(page)
    , m_renderPlotAfterInsert(renderPlotAfterInsert)
{
    resetRuntimeBusyFlags(m_cell);
}

void InsertCellCommand::undo()
{
    if (!m_doc) return;
    CellModel *model = m_doc->cellModel();
    const int row = model->indexOfId(m_cell.id);
    if (row < 0) return;

    if (const NotebookCell *current = model->cellAt(row)) {
        m_cell = *current;
        resetRuntimeBusyFlags(m_cell);
    }
    m_row = row;
    m_doc->removeCellDirect(row);
}

void InsertCellCommand::redo()
{
    if (!m_doc) return;
    CellModel *model = m_doc->cellModel();
    const int insertAt = std::clamp(m_row, 0, model->rowCount());
    resetRuntimeBusyFlags(m_cell);
    model->insertCell(m_cell, insertAt, m_page);
    m_row = insertAt;

    if (m_renderPlotAfterInsert && m_cell.type == CellType::Plot) {
        m_doc->redrawPlotCell(insertAt);
    } else if (m_cell.type == CellType::Image) {
        m_doc->refreshImageCell(insertAt);
    }
}

// ---------------------------------------------------------------------------
// RemoveCellCommand
// ---------------------------------------------------------------------------

RemoveCellCommand::RemoveCellCommand(NotebookDocument *doc,
                                     int row,
                                     const QString &text,
                                     QUndoCommand *parent)
    : QUndoCommand(text, parent)
    , m_doc(doc)
    , m_row(row)
    , m_page(doc ? doc->cellModel()->pageForRow(row) : 0)
{
    if (!m_doc) return;
    const CellModel *model = m_doc->cellModel();
    if (const NotebookCell *cell = model->cellAt(row)) {
        m_removedCell = *cell;
        resetRuntimeBusyFlags(m_removedCell);
    }
}

void RemoveCellCommand::undo()
{
    if (!m_doc || m_removedCell.id.isEmpty()) return;
    CellModel *model = m_doc->cellModel();
    const int insertAt = std::clamp(m_row, 0, model->rowCount());
    resetRuntimeBusyFlags(m_removedCell);
    model->insertCell(m_removedCell, insertAt, m_page);

    for (const DetachedPlotState &state : std::as_const(m_detachedPlots)) {
        const int plotRow = model->indexOfId(state.plotCellId);
        if (NotebookCell *plotCell = model->mutableCellAt(plotRow)) {
            plotCell->boundMathCellId = state.boundMathCellId;
            plotCell->boundPlotScript = state.boundPlotScript;
            plotCell->plot.mode = state.plotMode;
            plotCell->plot.rawScript = state.plotRawScript;
            model->notifyCellChanged(plotRow, {
                CellModel::BoundMathCellIdRole,
                CellModel::BoundPlotScriptRole,
                CellModel::PlotModeRole,
                CellModel::PlotRawScriptRole,
                CellModel::SummaryRole,
            });
        }
    }
    if (!m_detachedPlots.isEmpty()) {
        model->notifyCellChanged(insertAt, {CellModel::LinkedPlotCellIdRole});
    }
    if (m_removedCell.type == CellType::Image) {
        m_doc->refreshImageCell(insertAt);
    }
}

void RemoveCellCommand::redo()
{
    if (!m_doc || m_removedCell.id.isEmpty()) return;
    CellModel *model = m_doc->cellModel();
    const int row = model->indexOfId(m_removedCell.id);
    if (row < 0) return;
    if (const NotebookCell *current = model->cellAt(row)) {
        m_removedCell = *current;
        m_detachedPlots.clear();
        if (m_removedCell.type == CellType::Math && model->findBoundPlotRow(m_removedCell.id) >= 0) {
            const auto &allCells = model->cells();
            for (const NotebookCell &other : allCells) {
                if (other.type == CellType::Plot && other.boundMathCellId == m_removedCell.id) {
                    DetachedPlotState state;
                    state.plotCellId = other.id;
                    state.boundMathCellId = other.boundMathCellId;
                    state.boundPlotScript = other.boundPlotScript;
                    state.plotMode = other.plot.mode;
                    state.plotRawScript = other.plot.rawScript;
                    m_detachedPlots.append(std::move(state));
                }
            }
        }
    }
    m_row = row;
    m_doc->removeCellDirect(row);
}

// ---------------------------------------------------------------------------
// MoveCellCommand
// ---------------------------------------------------------------------------

MoveCellCommand::MoveCellCommand(NotebookDocument *doc,
                                 int fromRow,
                                 int toRow,
                                 int toPage,
                                 const QString &text,
                                 QUndoCommand *parent)
    : QUndoCommand(text, parent)
    , m_doc(doc)
    , m_fromRow(fromRow)
    , m_toRow(toRow)
    , m_fromPage(doc ? doc->cellModel()->pageForRow(fromRow) : 0)
    , m_toPage(toPage)
{
}

void MoveCellCommand::undo()
{
    if (!m_doc) return;
    m_doc->cellModel()->moveCell(m_toRow, m_fromRow, m_fromPage);
}

void MoveCellCommand::redo()
{
    if (!m_doc) return;
    m_doc->cellModel()->moveCell(m_fromRow, m_toRow, m_toPage);
}

// ---------------------------------------------------------------------------
// EditCellInputCommand
// ---------------------------------------------------------------------------

EditCellInputCommand::EditCellInputCommand(NotebookDocument *doc,
                                           QString cellId,
                                           QString oldText,
                                           QString newText,
                                           const QString &text,
                                           QUndoCommand *parent)
    : QUndoCommand(text, parent)
    , m_doc(doc)
    , m_cellId(std::move(cellId))
    , m_oldText(std::move(oldText))
    , m_newText(std::move(newText))
    , m_mergeable(isSingleStepTextChange(m_oldText, m_newText))
    , m_timestampMs(QDateTime::currentMSecsSinceEpoch())
{
}

bool EditCellInputCommand::mergeWith(const QUndoCommand *other)
{
    if (other->id() != id() || !m_mergeable) {
        return false;
    }
    const auto *next = static_cast<const EditCellInputCommand *>(other);
    if (!next->m_mergeable || next->m_cellId != m_cellId) {
        return false;
    }
    if ((next->m_timestampMs - m_timestampMs) > kMergeWindowMs) {
        return false;
    }
    m_newText = next->m_newText;
    m_timestampMs = next->m_timestampMs;
    if (m_newText == m_oldText) {
        setObsolete(true);
    }
    return true;
}

void EditCellInputCommand::undo()
{
    if (!m_doc) return;
    const int row = m_doc->cellModel()->indexOfId(m_cellId);
    if (row >= 0) {
        m_doc->cellModel()->applyInputDirect(row, m_oldText);
    }
}

void EditCellInputCommand::redo()
{
    if (!m_doc) return;
    const int row = m_doc->cellModel()->indexOfId(m_cellId);
    if (row >= 0) {
        m_doc->cellModel()->applyInputDirect(row, m_newText);
    }
}

// ---------------------------------------------------------------------------
// EditCellTitleCommand
// ---------------------------------------------------------------------------

EditCellTitleCommand::EditCellTitleCommand(NotebookDocument *doc,
                                           QString cellId,
                                           QString oldTitle,
                                           QString newTitle,
                                           const QString &text,
                                           QUndoCommand *parent)
    : QUndoCommand(text, parent)
    , m_doc(doc)
    , m_cellId(std::move(cellId))
    , m_oldTitle(std::move(oldTitle))
    , m_newTitle(std::move(newTitle))
    , m_mergeable(isSingleStepTextChange(m_oldTitle, m_newTitle))
    , m_timestampMs(QDateTime::currentMSecsSinceEpoch())
{
}

bool EditCellTitleCommand::mergeWith(const QUndoCommand *other)
{
    if (other->id() != id() || !m_mergeable) {
        return false;
    }
    const auto *next = static_cast<const EditCellTitleCommand *>(other);
    if (!next->m_mergeable || next->m_cellId != m_cellId) {
        return false;
    }
    if ((next->m_timestampMs - m_timestampMs) > kMergeWindowMs) {
        return false;
    }
    m_newTitle = next->m_newTitle;
    m_timestampMs = next->m_timestampMs;
    if (m_newTitle == m_oldTitle) {
        setObsolete(true);
    }
    return true;
}

void EditCellTitleCommand::undo()
{
    if (!m_doc) return;
    const int row = m_doc->cellModel()->indexOfId(m_cellId);
    if (row >= 0) {
        m_doc->cellModel()->applyTitleDirect(row, m_oldTitle);
    }
}

void EditCellTitleCommand::redo()
{
    if (!m_doc) return;
    const int row = m_doc->cellModel()->indexOfId(m_cellId);
    if (row >= 0) {
        m_doc->cellModel()->applyTitleDirect(row, m_newTitle);
    }
}

// ---------------------------------------------------------------------------
// EditPlotStateCommand
// ---------------------------------------------------------------------------

EditPlotStateCommand::EditPlotStateCommand(NotebookDocument *doc,
                                           QString cellId,
                                           QString mergeKey,
                                           PlotSpec beforePlot,
                                           QStringList beforeCustomFields,
                                           bool beforeBoundAutoUpdate,
                                           PlotSpec afterPlot,
                                           QStringList afterCustomFields,
                                           bool afterBoundAutoUpdate,
                                           bool renderOnInitialRedo,
                                           const QString &text,
                                           QUndoCommand *parent)
    : QUndoCommand(text, parent)
    , m_doc(doc)
    , m_cellId(std::move(cellId))
    , m_mergeKey(std::move(mergeKey))
    , m_beforePlot(std::move(beforePlot))
    , m_beforeCustomFields(std::move(beforeCustomFields))
    , m_beforeBoundAutoUpdate(beforeBoundAutoUpdate)
    , m_afterPlot(std::move(afterPlot))
    , m_afterCustomFields(std::move(afterCustomFields))
    , m_afterBoundAutoUpdate(afterBoundAutoUpdate)
    , m_renderOnInitialRedo(renderOnInitialRedo)
    , m_timestampMs(QDateTime::currentMSecsSinceEpoch())
{
}

bool EditPlotStateCommand::mergeWith(const QUndoCommand *other)
{
    if (other->id() != id() || m_mergeKey.isEmpty()) {
        return false;
    }
    const auto *next = static_cast<const EditPlotStateCommand *>(other);
    if (next->m_cellId != m_cellId || next->m_mergeKey != m_mergeKey) {
        return false;
    }
    if ((next->m_timestampMs - m_timestampMs) > kMergeWindowMs) {
        return false;
    }
    m_afterPlot = next->m_afterPlot;
    m_afterCustomFields = next->m_afterCustomFields;
    m_afterBoundAutoUpdate = next->m_afterBoundAutoUpdate;
    m_renderOnInitialRedo = m_renderOnInitialRedo || next->m_renderOnInitialRedo;
    m_timestampMs = next->m_timestampMs;
    if (m_afterPlot == m_beforePlot
        && m_afterCustomFields == m_beforeCustomFields
        && m_afterBoundAutoUpdate == m_beforeBoundAutoUpdate) {
        setObsolete(true);
    }
    return true;
}

void EditPlotStateCommand::applyState(const PlotSpec &spec,
                                      const QStringList &customFields,
                                      bool boundAutoUpdate,
                                      bool triggerRender)
{
    if (!m_doc) return;
    CellModel *model = m_doc->cellModel();
    const int row = model->indexOfId(m_cellId);
    if (row < 0) return;

    model->restorePlotState(row, spec, customFields, boundAutoUpdate);

    if (triggerRender) {
        if (const NotebookCell *cell = model->cellAt(row)) {
            const bool hasRenderedPlot = !cell->plotSvgPath.isEmpty() || !cell->capturedPlotSvgPath.isEmpty();
            if (m_renderOnInitialRedo || hasRenderedPlot) {
                m_doc->redrawPlotCell(row);
            }
        }
    }
}

void EditPlotStateCommand::undo()
{
    applyState(m_beforePlot, m_beforeCustomFields, m_beforeBoundAutoUpdate, true);
}

void EditPlotStateCommand::redo()
{
    const bool shouldRender = m_firstRedo ? m_renderOnInitialRedo : true;
    m_firstRedo = false;
    applyState(m_afterPlot, m_afterCustomFields, m_afterBoundAutoUpdate, shouldRender);
}

// ---------------------------------------------------------------------------
// UnbindPlotCellCommand
// ---------------------------------------------------------------------------

UnbindPlotCellCommand::UnbindPlotCellCommand(NotebookDocument *doc,
                                             int row,
                                             const QString &text,
                                             QUndoCommand *parent)
    : QUndoCommand(text, parent)
    , m_doc(doc)
{
    if (!m_doc) return;
    if (const NotebookCell *cell = m_doc->cellModel()->cellAt(row)) {
        m_plotCellId = cell->id;
        m_beforeBoundMathCellId = cell->boundMathCellId;
        m_beforeBoundPlotScript = cell->boundPlotScript;
        m_beforePlotMode = cell->plot.mode;
        m_beforeRawScript = cell->plot.rawScript;

        m_afterRawScript = m_beforeRawScript;
        if (!m_beforeBoundPlotScript.isEmpty()) {
            const QString cleaned = GnuplotEngine::cleanMaximaRawScript(m_beforeBoundPlotScript);
            if (!cleaned.isEmpty()) {
                m_afterRawScript = cleaned;
            }
        }
        m_afterPlotMode = m_beforePlotMode;
        if (cell->plot.expressions.trimmed().isEmpty() && !m_afterRawScript.trimmed().isEmpty()) {
            m_afterPlotMode = QStringLiteral("script");
        }
    }
}

void UnbindPlotCellCommand::undo()
{
    if (!m_doc || m_plotCellId.isEmpty()) return;
    CellModel *model = m_doc->cellModel();
    const int row = model->indexOfId(m_plotCellId);
    NotebookCell *cell = model->mutableCellAt(row);
    if (!cell) return;

    cell->boundMathCellId = m_beforeBoundMathCellId;
    cell->boundPlotScript = m_beforeBoundPlotScript;
    cell->plot.mode = m_beforePlotMode;
    cell->plot.rawScript = m_beforeRawScript;

    model->notifyCellChanged(row, {
        CellModel::BoundMathCellIdRole,
        CellModel::BoundPlotScriptRole,
        CellModel::PlotModeRole,
        CellModel::PlotRawScriptRole,
        CellModel::SummaryRole,
    });
    const int mathRow = model->indexOfId(m_beforeBoundMathCellId);
    if (mathRow >= 0) {
        model->notifyCellChanged(mathRow, {CellModel::LinkedPlotCellIdRole});
    }
    if (!cell->plotSvgPath.isEmpty()) {
        m_doc->redrawPlotCell(row);
    }
}

void UnbindPlotCellCommand::redo()
{
    if (!m_doc || m_plotCellId.isEmpty()) return;
    CellModel *model = m_doc->cellModel();
    const int row = model->indexOfId(m_plotCellId);
    NotebookCell *cell = model->mutableCellAt(row);
    if (!cell) return;

    cell->boundMathCellId.clear();
    cell->boundPlotScript.clear();
    cell->plot.mode = m_afterPlotMode;
    cell->plot.rawScript = m_afterRawScript;

    model->notifyCellChanged(row, {
        CellModel::BoundMathCellIdRole,
        CellModel::BoundPlotScriptRole,
        CellModel::PlotModeRole,
        CellModel::PlotRawScriptRole,
        CellModel::SummaryRole,
    });

    const int mathRow = model->indexOfId(m_beforeBoundMathCellId);
    if (mathRow >= 0) {
        model->notifyCellChanged(mathRow, {CellModel::LinkedPlotCellIdRole});
        if (const NotebookCell *mathCell = model->cellAt(mathRow)) {
            if (!mathCell->capturedPlotScript.isEmpty() && mathCell->capturedPlotSvgPath.isEmpty()) {
                m_doc->redrawPlotCell(mathRow);
            }
        }
    }
    m_doc->redrawPlotCell(row);
}

// ---------------------------------------------------------------------------
// ClearOutputsCommand
// ---------------------------------------------------------------------------

ClearOutputsCommand::ClearOutputsCommand(NotebookDocument *doc,
                                         QVector<CellOutputSnapshot> snapshots,
                                         const QString &text,
                                         QUndoCommand *parent)
    : QUndoCommand(text, parent)
    , m_doc(doc)
    , m_snapshots(std::move(snapshots))
{
}

void ClearOutputsCommand::undo()
{
    apply(true);
}

void ClearOutputsCommand::redo()
{
    apply(false);
}

void ClearOutputsCommand::apply(bool restore)
{
    if (!m_doc) return;
    CellModel *model = m_doc->cellModel();
    const CellOutputSnapshot empty;
    int first = model->rowCount();
    int last = -1;
    for (const CellOutputSnapshot &snap : std::as_const(m_snapshots)) {
        const int row = model->indexOfId(snap.cellId);
        NotebookCell *c = model->mutableCellAt(row);
        if (!c) continue;
        const auto &state = restore ? snap : empty;
        c->executionCount = state.executionCount;
        c->outputLatex = state.outputLatex;
        c->outputLinear = state.outputLinear;
        c->output2D = state.output2D;
        c->errorMessage = state.errorMessage;
        c->capturedPlotScript = state.capturedPlotScript;
        c->capturedPlotGeneratedScript = state.capturedPlotGeneratedScript;
        c->capturedPlotSvgPath = state.capturedPlotSvgPath;
        c->capturedPlotError = state.capturedPlotError;
        c->plotGeneratedScript = state.plotGeneratedScript;
        c->plotResolvedPlaceholders = state.plotResolvedPlaceholders;
        c->plotRenderedBounds = state.plotRenderedBounds;
        c->plotSvgPath = state.plotSvgPath;
        c->plotError = state.plotError;
        first = std::min(first, row);
        last = std::max(last, row);
    }
    model->notifyOutputsChanged(first, last);
}

// ---------------------------------------------------------------------------
// EditImageStateCommand
// ---------------------------------------------------------------------------

EditImageStateCommand::EditImageStateCommand(NotebookDocument *doc,
                                             QString cellId,
                                             QString mergeKey,
                                             ImageSpec beforeImage,
                                             ImageSpec afterImage,
                                             const QString &text,
                                             QUndoCommand *parent)
    : QUndoCommand(text, parent)
    , m_doc(doc)
    , m_cellId(std::move(cellId))
    , m_mergeKey(std::move(mergeKey))
    , m_beforeImage(std::move(beforeImage))
    , m_afterImage(std::move(afterImage))
    , m_beforeAbsPath(doc ? NotebookDocument::resolveImagePath(m_beforeImage.filePath, doc->filePath()) : QString())
    , m_afterAbsPath(doc ? NotebookDocument::resolveImagePath(m_afterImage.filePath, doc->filePath()) : QString())
    , m_timestampMs(QDateTime::currentMSecsSinceEpoch())
{
}

bool EditImageStateCommand::mergeWith(const QUndoCommand *other)
{
    if (other->id() != id() || m_mergeKey.isEmpty()) {
        return false;
    }
    const auto *next = static_cast<const EditImageStateCommand *>(other);
    if (next->m_cellId != m_cellId || next->m_mergeKey != m_mergeKey) {
        return false;
    }
    if ((next->m_timestampMs - m_timestampMs) > kMergeWindowMs) {
        return false;
    }
    m_afterImage = next->m_afterImage;
    m_afterAbsPath = next->m_afterAbsPath;
    m_timestampMs = next->m_timestampMs;
    if (m_afterImage == m_beforeImage && m_afterAbsPath == m_beforeAbsPath) {
        setObsolete(true);
    }
    return true;
}

void EditImageStateCommand::applyState(const ImageSpec &spec, const QString &absPath)
{
    if (!m_doc) return;
    CellModel *model = m_doc->cellModel();
    const int row = model->indexOfId(m_cellId);
    if (row < 0) return;
    ImageSpec applied = spec;
    if (!absPath.isEmpty()) {
        applied.filePath = NotebookDocument::makeStoredImagePath(absPath, m_doc->filePath());
    }
    const NotebookCell *cell = model->cellAt(row);
    const bool sourceChanged = !cell
        || cell->image.embedded != applied.embedded
        || cell->image.data != applied.data
        || cell->image.mimeType != applied.mimeType
        || cell->image.filePath != applied.filePath;
    model->restoreImageState(row, applied);
    if (sourceChanged) {
        m_doc->refreshImageCell(row);
    }
}

void EditImageStateCommand::undo()
{
    applyState(m_beforeImage, m_beforeAbsPath);
}

void EditImageStateCommand::redo()
{
    applyState(m_afterImage, m_afterAbsPath);
}

// ---------------------------------------------------------------------------
// EditImageMetadataCommand
// ---------------------------------------------------------------------------

EditImageMetadataCommand::EditImageMetadataCommand(NotebookDocument *doc,
                                                   QString cellId,
                                                   QString mergeKey,
                                                   ImageMetadata beforeMetadata,
                                                   ImageMetadata afterMetadata,
                                                   const QString &text,
                                                   QUndoCommand *parent)
    : QUndoCommand(text, parent)
    , m_doc(doc)
    , m_cellId(std::move(cellId))
    , m_mergeKey(std::move(mergeKey))
    , m_before(std::move(beforeMetadata))
    , m_after(std::move(afterMetadata))
    , m_timestampMs(QDateTime::currentMSecsSinceEpoch())
{
}

bool EditImageMetadataCommand::mergeWith(const QUndoCommand *other)
{
    if (other->id() != id() || m_mergeKey.isEmpty()) {
        return false;
    }
    const auto *next = static_cast<const EditImageMetadataCommand *>(other);
    if (next->m_cellId != m_cellId || next->m_mergeKey != m_mergeKey) {
        return false;
    }
    if ((next->m_timestampMs - m_timestampMs) > kMergeWindowMs) {
        return false;
    }
    m_after = next->m_after;
    m_timestampMs = next->m_timestampMs;
    if (m_after == m_before) {
        setObsolete(true);
    }
    return true;
}

void EditImageMetadataCommand::applyMetadata(const ImageMetadata &meta)
{
    if (!m_doc) return;
    CellModel *model = m_doc->cellModel();
    const int row = model->indexOfId(m_cellId);
    if (row < 0) return;
    model->restoreImageMetadata(row, meta.caption, meta.widthPercent, meta.alignment);
}

void EditImageMetadataCommand::undo()
{
    applyMetadata(m_before);
}

void EditImageMetadataCommand::redo()
{
    applyMetadata(m_after);
}
