#include "UndoCommands.h"
#include "NotebookDocument.h"

#include <QDateTime>
#include <QSet>
#include <QtMath>
#include <algorithm>
#include <limits>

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

void activatePage(NotebookDocument *doc, const QString &pageId)
{
    if (doc && !pageId.isEmpty()) {
        doc->setActivePageById(pageId);
    }
}
} // namespace

// ---------------------------------------------------------------------------
// InsertCellCommand
// ---------------------------------------------------------------------------

InsertCellCommand::InsertCellCommand(NotebookDocument *doc,
                                     NotebookCell cell,
                                     int row,
                                     bool renderPlotAfterInsert,
                                     const QString &text,
                                     QUndoCommand *parent)
    : QUndoCommand(text, parent)
    , m_doc(doc)
    , m_cell(std::move(cell))
    , m_row(row)
    , m_renderPlotAfterInsert(renderPlotAfterInsert)
    , m_pageId(doc ? doc->activePageId() : QString())
{
    resetRuntimeBusyFlags(m_cell);
}

void InsertCellCommand::undo()
{
    if (!m_doc) return;
    activatePage(m_doc, m_pageId);
    CellModel *model = m_doc->cellModelForPageId(m_pageId);
    if (!model) return;
    const int row = model->indexOfId(m_cell.id);
    if (row < 0) return;

    if (const NotebookCell *current = model->cellAt(row)) {
        m_cell = *current;
        resetRuntimeBusyFlags(m_cell);
    }
    m_removedSymbols = m_doc->snapshotSymbolsForCell(m_cell.id);
    m_row = row;
    m_doc->removeCellDirect(m_pageId, row);
}

void InsertCellCommand::redo()
{
    if (!m_doc) return;
    activatePage(m_doc, m_pageId);
    CellModel *model = m_doc->cellModelForPageId(m_pageId);
    if (!model) return;
    const bool restoreSymbols = !m_firstRedo;
    const int insertAt = std::clamp(m_row, 0, model->rowCount());
    resetRuntimeBusyFlags(m_cell);
    model->insertCell(m_cell, insertAt);
    if (restoreSymbols) {
        m_doc->restoreSymbolsForCell(m_cell.id, m_removedSymbols);
    }
    m_row = insertAt;
    m_firstRedo = false;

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
    , m_pageId(doc ? doc->activePageId() : QString())
{
    if (!m_doc) return;
    const CellModel *model = m_doc->cellModelForPageId(m_pageId);
    if (model) {
        if (const NotebookCell *cell = model->cellAt(row)) {
            m_removedCell = *cell;
            resetRuntimeBusyFlags(m_removedCell);
        }
    }
}

void RemoveCellCommand::undo()
{
    if (!m_doc || m_removedCell.id.isEmpty()) return;
    activatePage(m_doc, m_pageId);
    CellModel *model = m_doc->cellModelForPageId(m_pageId);
    if (!model) return;
    const int insertAt = std::clamp(m_row, 0, model->rowCount());
    resetRuntimeBusyFlags(m_removedCell);
    model->insertCell(m_removedCell, insertAt);
    m_doc->restoreSymbolsForCell(m_removedCell.id, m_removedSymbols);

    for (const DetachedPlotState &state : std::as_const(m_detachedPlots)) {
        const CellLocation plotLoc = m_doc->findCellById(state.plotCellId);
        if (!plotLoc) {
            continue;
        }
        plotLoc.cell->boundMathCellId = state.boundMathCellId;
        plotLoc.cell->boundPlotScript = state.boundPlotScript;
        plotLoc.cell->plot.mode = state.plotMode;
        plotLoc.cell->plot.rawScript = state.plotRawScript;
        plotLoc.model->notifyCellChanged(plotLoc.row, {
            CellModel::BoundMathCellIdRole,
            CellModel::BoundPlotScriptRole,
            CellModel::PlotModeRole,
            CellModel::PlotRawScriptRole,
            CellModel::SummaryRole,
        });
        const CellLocation mathLoc = m_doc->findCellById(state.boundMathCellId);
        if (mathLoc) {
            mathLoc.model->notifyCellChanged(mathLoc.row, {CellModel::LinkedPlotCellIdRole});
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
    activatePage(m_doc, m_pageId);
    CellModel *model = m_doc->cellModelForPageId(m_pageId);
    if (!model) return;
    const int row = model->indexOfId(m_removedCell.id);
    if (row < 0) return;
    if (const NotebookCell *current = model->cellAt(row)) {
        m_removedCell = *current;
        m_detachedPlots.clear();
        if (m_removedCell.type == CellType::Math) {
            for (int pageIndex = 0; pageIndex < m_doc->pageCount(); ++pageIndex) {
                const CellModel *pageModel = m_doc->cellModelForPage(pageIndex);
                if (!pageModel) continue;
                for (int otherRow = 0; otherRow < pageModel->rowCount(); ++otherRow) {
                    const NotebookCell *other = pageModel->cellAt(otherRow);
                    if (!other || other->type != CellType::Plot
                        || other->boundMathCellId != m_removedCell.id) {
                        continue;
                    }
                    DetachedPlotState state;
                    state.plotCellId = other->id;
                    state.boundMathCellId = other->boundMathCellId;
                    state.boundPlotScript = other->boundPlotScript;
                    state.plotMode = other->plot.mode;
                    state.plotRawScript = other->plot.rawScript;
                    m_detachedPlots.append(std::move(state));
                }
            }
        }
    }
    m_row = row;
    m_removedSymbols = m_doc->snapshotSymbolsForCell(m_removedCell.id);
    m_doc->removeCellDirect(m_pageId, row);
}

// ---------------------------------------------------------------------------
// MoveCellCommand
// ---------------------------------------------------------------------------

MoveCellCommand::MoveCellCommand(NotebookDocument *doc,
                                 const QString &pageId,
                                 int fromRow,
                                 int toRow,
                                 const QString &text,
                                 QUndoCommand *parent)
    : QUndoCommand(text, parent)
    , m_doc(doc)
    , m_pageId(pageId)
    , m_fromRow(fromRow)
    , m_toRow(toRow)
{
}

void MoveCellCommand::undo()
{
    if (!m_doc) return;
    activatePage(m_doc, m_pageId);
    if (CellModel *model = m_doc->cellModelForPageId(m_pageId)) {
        model->moveCell(m_toRow, m_fromRow);
    }
}

void MoveCellCommand::redo()
{
    if (!m_doc) return;
    activatePage(m_doc, m_pageId);
    if (CellModel *model = m_doc->cellModelForPageId(m_pageId)) {
        model->moveCell(m_fromRow, m_toRow);
    }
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
    const CellLocation loc = m_doc->findCellById(m_cellId);
    if (!loc) return;
    activatePage(m_doc, loc.pageId);
    loc.model->applyInputDirect(loc.row, m_oldText);
}

void EditCellInputCommand::redo()
{
    if (!m_doc) return;
    const CellLocation loc = m_doc->findCellById(m_cellId);
    if (!loc) return;
    if (!m_firstRedo) {
        activatePage(m_doc, loc.pageId);
    }
    m_firstRedo = false;
    loc.model->applyInputDirect(loc.row, m_newText);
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
    const CellLocation loc = m_doc->findCellById(m_cellId);
    if (!loc) return;
    activatePage(m_doc, loc.pageId);
    loc.model->applyTitleDirect(loc.row, m_oldTitle);
}

void EditCellTitleCommand::redo()
{
    if (!m_doc) return;
    const CellLocation loc = m_doc->findCellById(m_cellId);
    if (!loc) return;
    if (!m_firstRedo) {
        activatePage(m_doc, loc.pageId);
    }
    m_firstRedo = false;
    loc.model->applyTitleDirect(loc.row, m_newTitle);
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
                                      bool triggerRender,
                                      bool activate)
{
    if (!m_doc) return;
    const CellLocation loc = m_doc->findCellById(m_cellId);
    if (!loc) return;
    if (activate) {
        activatePage(m_doc, loc.pageId);
    }
    loc.model->restorePlotState(loc.row, spec, customFields, boundAutoUpdate);

    if (triggerRender) {
        const bool hasRenderedPlot = !loc.cell->plotSvgPath.isEmpty() || !loc.cell->capturedPlotSvgPath.isEmpty();
        if (m_renderOnInitialRedo || hasRenderedPlot) {
            m_doc->redrawPlotCellById(m_cellId);
        }
    }
}

void EditPlotStateCommand::undo()
{
    applyState(m_beforePlot, m_beforeCustomFields, m_beforeBoundAutoUpdate, true, true);
}

void EditPlotStateCommand::redo()
{
    const bool shouldRender = m_firstRedo ? m_renderOnInitialRedo : true;
    const bool activate = !m_firstRedo;
    m_firstRedo = false;
    applyState(m_afterPlot, m_afterCustomFields, m_afterBoundAutoUpdate, shouldRender, activate);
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
    const CellLocation loc = m_doc->findCellById(m_plotCellId);
    if (!loc) return;
    activatePage(m_doc, loc.pageId);
    loc.cell->boundMathCellId = m_beforeBoundMathCellId;
    loc.cell->boundPlotScript = m_beforeBoundPlotScript;
    loc.cell->plot.mode = m_beforePlotMode;
    loc.cell->plot.rawScript = m_beforeRawScript;

    loc.model->notifyCellChanged(loc.row, {
        CellModel::BoundMathCellIdRole,
        CellModel::BoundPlotScriptRole,
        CellModel::PlotModeRole,
        CellModel::PlotRawScriptRole,
        CellModel::SummaryRole,
    });
    m_doc->invalidateSliderDependencies();
    const CellLocation mathLoc = m_doc->findCellById(m_beforeBoundMathCellId);
    if (mathLoc) {
        mathLoc.model->notifyCellChanged(mathLoc.row, {CellModel::LinkedPlotCellIdRole});
    }
    if (!loc.cell->plotSvgPath.isEmpty()) {
        m_doc->redrawPlotCellById(m_plotCellId);
    }
}

void UnbindPlotCellCommand::redo()
{
    if (!m_doc || m_plotCellId.isEmpty()) return;
    const CellLocation loc = m_doc->findCellById(m_plotCellId);
    if (!loc) return;
    if (!m_firstRedo) {
        activatePage(m_doc, loc.pageId);
    }
    m_firstRedo = false;
    loc.cell->boundMathCellId.clear();
    loc.cell->boundPlotScript.clear();
    loc.cell->plot.mode = m_afterPlotMode;
    loc.cell->plot.rawScript = m_afterRawScript;

    loc.model->notifyCellChanged(loc.row, {
        CellModel::BoundMathCellIdRole,
        CellModel::BoundPlotScriptRole,
        CellModel::PlotModeRole,
        CellModel::PlotRawScriptRole,
        CellModel::SummaryRole,
    });
    m_doc->invalidateSliderDependencies();

    const CellLocation mathLoc = m_doc->findCellById(m_beforeBoundMathCellId);
    if (mathLoc) {
        mathLoc.model->notifyCellChanged(mathLoc.row, {CellModel::LinkedPlotCellIdRole});
        if (!mathLoc.cell->capturedPlotScript.isEmpty() && mathLoc.cell->capturedPlotSvgPath.isEmpty()) {
            m_doc->redrawPlotCellById(mathLoc.cell->id);
        }
    }
    m_doc->redrawPlotCellById(m_plotCellId);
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
    const CellOutputSnapshot empty;
    struct Range {
        int first = std::numeric_limits<int>::max();
        int last = -1;
    };
    QHash<CellModel *, Range> ranges;
    for (const CellOutputSnapshot &snap : std::as_const(m_snapshots)) {
        const CellLocation loc = m_doc->findCellById(snap.cellId);
        if (!loc) continue;
        const auto &state = restore ? snap : empty;
        NotebookCell *c = loc.cell;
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
        c->outdated = state.outdated;
        c->plotSvgPath = state.plotSvgPath;
        c->plotError = state.plotError;
        c->luaOutput = state.luaOutput;
        c->luaHasValue = state.luaHasValue;
        Range &range = ranges[loc.model];
        range.first = std::min(range.first, loc.row);
        range.last = std::max(range.last, loc.row);
    }
    for (auto it = ranges.cbegin(); it != ranges.cend(); ++it) {
        if (it.value().last >= it.value().first) {
            it.key()->notifyOutputsChanged(it.value().first, it.value().last);
        }
    }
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

void EditImageStateCommand::applyState(const ImageSpec &spec, const QString &absPath, bool activate)
{
    if (!m_doc) return;
    const CellLocation loc = m_doc->findCellById(m_cellId);
    if (!loc) return;
    if (activate) {
        activatePage(m_doc, loc.pageId);
    }
    ImageSpec applied = spec;
    if (!absPath.isEmpty()) {
        applied.filePath = NotebookDocument::makeStoredImagePath(absPath, m_doc->filePath());
    }
    const bool sourceChanged = loc.cell->image.embedded != applied.embedded
        || loc.cell->image.data != applied.data
        || loc.cell->image.mimeType != applied.mimeType
        || loc.cell->image.filePath != applied.filePath;
    loc.model->restoreImageState(loc.row, applied);
    if (sourceChanged) {
        m_doc->refreshImageCellById(m_cellId);
    }
}

void EditImageStateCommand::undo()
{
    applyState(m_beforeImage, m_beforeAbsPath, true);
}

void EditImageStateCommand::redo()
{
    const bool activate = !m_firstRedo;
    m_firstRedo = false;
    applyState(m_afterImage, m_afterAbsPath, activate);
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

void EditImageMetadataCommand::applyMetadata(const ImageMetadata &meta, bool activate)
{
    if (!m_doc) return;
    const CellLocation loc = m_doc->findCellById(m_cellId);
    if (!loc) return;
    if (activate) {
        activatePage(m_doc, loc.pageId);
    }
    loc.model->restoreImageMetadata(loc.row, meta.caption, meta.widthPercent, meta.alignment);
}

void EditImageMetadataCommand::undo()
{
    applyMetadata(m_before, true);
}

void EditImageMetadataCommand::redo()
{
    const bool activate = !m_firstRedo;
    m_firstRedo = false;
    applyMetadata(m_after, activate);
}

// ---------------------------------------------------------------------------
// AddPageCommand
// ---------------------------------------------------------------------------

AddPageCommand::AddPageCommand(NotebookDocument *doc,
                               int pageIndex,
                               QString pageId,
                               QString title,
                               QVector<NotebookCell> initialCells,
                               bool outlineCollapsed,
                               bool switchToNew,
                               const QString &text,
                               QUndoCommand *parent)
    : QUndoCommand(text, parent)
    , m_doc(doc)
    , m_pageIndex(pageIndex)
    , m_pageId(std::move(pageId))
    , m_title(std::move(title))
    , m_initialCells(std::move(initialCells))
    , m_outlineCollapsed(outlineCollapsed)
    , m_switchToNew(switchToNew)
    , m_previousActivePageId(doc ? doc->activePageId() : QString())
{
}

void AddPageCommand::undo()
{
    if (!m_doc) return;
    const int index = m_doc->pageIndexOfId(m_pageId);
    if (index < 0) return;
    if (const NotebookPage *page = m_doc->pageAt(index)) {
        if (page->cells) {
            m_initialCells = page->cells->cells();
            m_removedSymbols.clear();
            for (int row = 0; row < page->cells->rowCount(); ++row) {
                if (const NotebookCell *cell = page->cells->cellAt(row)) {
                    m_removedSymbols.insert(cell->id, m_doc->snapshotSymbolsForCell(cell->id));
                }
            }
        }
        m_title = page->title;
        m_outlineCollapsed = page->outlineCollapsed;
    }
    m_pageIndex = index;
    m_doc->removePageDirect(index);
    if (!m_previousActivePageId.isEmpty() && m_doc->pageIndexOfId(m_previousActivePageId) >= 0) {
        m_doc->setActivePageById(m_previousActivePageId);
    }
}

void AddPageCommand::redo()
{
    if (!m_doc) return;
    const bool restoreSymbols = !m_firstRedo;
    m_doc->insertPageDirect(m_pageIndex, m_pageId, m_title, m_initialCells, m_outlineCollapsed, m_switchToNew);
    if (restoreSymbols) {
        for (auto it = m_removedSymbols.cbegin(); it != m_removedSymbols.cend(); ++it) {
            m_doc->restoreSymbolsForCell(it.key(), it.value());
        }
    }
    m_firstRedo = false;
}

// ---------------------------------------------------------------------------
// RemovePageCommand
// ---------------------------------------------------------------------------

RemovePageCommand::RemovePageCommand(NotebookDocument *doc,
                                     int pageIndex,
                                     const QString &text,
                                     QUndoCommand *parent)
    : QUndoCommand(text, parent)
    , m_doc(doc)
    , m_pageIndex(pageIndex)
    , m_previousActivePageId(doc ? doc->activePageId() : QString())
{
    if (!m_doc) return;
    if (const NotebookPage *page = m_doc->pageAt(pageIndex)) {
        m_pageId = page->id;
        m_title = page->title;
        m_outlineCollapsed = page->outlineCollapsed;
        if (page->cells) {
            m_removedCells = page->cells->cells();
        }
    }
}

void RemovePageCommand::redo()
{
    if (!m_doc) return;
    const int index = m_doc->pageIndexOfId(m_pageId);
    if (index < 0) return;
    m_pageIndex = index;
    if (const NotebookPage *page = m_doc->pageAt(index)) {
        m_title = page->title;
        m_outlineCollapsed = page->outlineCollapsed;
        if (page->cells) {
            m_removedCells = page->cells->cells();
        }
    }
    m_detachedPlots.clear();
    QSet<QString> mathIds;
    if (const NotebookPage *page = m_doc->pageAt(index)) {
        if (page->cells) {
            for (int row = 0; row < page->cells->rowCount(); ++row) {
                if (const NotebookCell *cell = page->cells->cellAt(row)) {
                    if (cell->type == CellType::Math) {
                        mathIds.insert(cell->id);
                    }
                }
            }
        }
    }
    for (int pageIndex = 0; pageIndex < m_doc->pageCount(); ++pageIndex) {
        if (pageIndex == index) continue;
        const CellModel *model = m_doc->cellModelForPage(pageIndex);
        if (!model) continue;
        for (int row = 0; row < model->rowCount(); ++row) {
            const NotebookCell *cell = model->cellAt(row);
            if (!cell || cell->type != CellType::Plot
                || !mathIds.contains(cell->boundMathCellId)) {
                continue;
            }
            RemoveCellCommand::DetachedPlotState state;
            state.plotCellId = cell->id;
            state.boundMathCellId = cell->boundMathCellId;
            state.boundPlotScript = cell->boundPlotScript;
            state.plotMode = cell->plot.mode;
            state.plotRawScript = cell->plot.rawScript;
            m_detachedPlots.append(std::move(state));
        }
    }
    m_removedSymbols.clear();
    if (const NotebookPage *page = m_doc->pageAt(index)) {
        if (page->cells) {
            for (int row = 0; row < page->cells->rowCount(); ++row) {
                if (const NotebookCell *cell = page->cells->cellAt(row)) {
                    m_removedSymbols.insert(cell->id, m_doc->snapshotSymbolsForCell(cell->id));
                }
            }
        }
    }
    m_doc->removePageDirect(index);
}

void RemovePageCommand::undo()
{
    if (!m_doc) return;
    m_doc->insertPageDirect(m_pageIndex, m_pageId, m_title, m_removedCells, m_outlineCollapsed, true);
    for (auto it = m_removedSymbols.cbegin(); it != m_removedSymbols.cend(); ++it) {
        m_doc->restoreSymbolsForCell(it.key(), it.value());
    }
    for (const RemoveCellCommand::DetachedPlotState &state : std::as_const(m_detachedPlots)) {
        const CellLocation plotLoc = m_doc->findCellById(state.plotCellId);
        if (!plotLoc) {
            continue;
        }
        plotLoc.cell->boundMathCellId = state.boundMathCellId;
        plotLoc.cell->boundPlotScript = state.boundPlotScript;
        plotLoc.cell->plot.mode = state.plotMode;
        plotLoc.cell->plot.rawScript = state.plotRawScript;
        plotLoc.model->notifyCellChanged(plotLoc.row, {
            CellModel::BoundMathCellIdRole,
            CellModel::BoundPlotScriptRole,
            CellModel::PlotModeRole,
            CellModel::PlotRawScriptRole,
            CellModel::SummaryRole,
        });
        const CellLocation mathLoc = m_doc->findCellById(state.boundMathCellId);
        if (mathLoc) {
            mathLoc.model->notifyCellChanged(mathLoc.row, {CellModel::LinkedPlotCellIdRole});
        }
    }
    if (CellModel *model = m_doc->cellModelForPageId(m_pageId)) {
        for (int row = 0; row < model->rowCount(); ++row) {
            const NotebookCell *cell = model->cellAt(row);
            if (!cell) continue;
            if (cell->type == CellType::Image) {
                m_doc->refreshImageCell(row);
            } else if (cell->type == CellType::Latex) {
                m_doc->renderLatexCell(row, false);
            } else if (cell->type == CellType::Plot && !cell->boundMathCellId.isEmpty()) {
                const CellLocation mathLoc = m_doc->findCellById(cell->boundMathCellId);
                if (mathLoc) {
                    mathLoc.model->notifyCellChanged(mathLoc.row, {CellModel::LinkedPlotCellIdRole});
                }
            }
        }
    }
    m_doc->setActivePageById(m_pageId);
}

// ---------------------------------------------------------------------------
// RenamePageCommand
// ---------------------------------------------------------------------------

RenamePageCommand::RenamePageCommand(NotebookDocument *doc,
                                     QString pageId,
                                     QString oldTitle,
                                     QString newTitle,
                                     const QString &text,
                                     QUndoCommand *parent)
    : QUndoCommand(text, parent)
    , m_doc(doc)
    , m_pageId(std::move(pageId))
    , m_oldTitle(std::move(oldTitle))
    , m_newTitle(std::move(newTitle))
{
}

void RenamePageCommand::undo()
{
    if (m_doc) {
        m_doc->renamePageDirect(m_pageId, m_oldTitle);
    }
}

void RenamePageCommand::redo()
{
    if (m_doc) {
        m_doc->renamePageDirect(m_pageId, m_newTitle);
    }
}

// ---------------------------------------------------------------------------
// MovePageCommand
// ---------------------------------------------------------------------------

MovePageCommand::MovePageCommand(NotebookDocument *doc,
                                 int fromIndex,
                                 int toIndex,
                                 const QString &text,
                                 QUndoCommand *parent)
    : QUndoCommand(text, parent)
    , m_doc(doc)
    , m_fromIndex(fromIndex)
    , m_toIndex(toIndex)
{
}

void MovePageCommand::undo()
{
    if (m_doc) {
        m_doc->movePageDirect(m_toIndex, m_fromIndex);
    }
}

void MovePageCommand::redo()
{
    if (m_doc) {
        m_doc->movePageDirect(m_fromIndex, m_toIndex);
    }
}

// ---------------------------------------------------------------------------
// MoveCellToPageCommand
// ---------------------------------------------------------------------------

MoveCellToPageCommand::MoveCellToPageCommand(NotebookDocument *doc,
                                             QString cellId,
                                             QString sourcePageId,
                                             int sourceRow,
                                             QString targetPageId,
                                             int targetRow,
                                             const QString &text,
                                             QUndoCommand *parent)
    : QUndoCommand(text, parent)
    , m_doc(doc)
    , m_cellId(std::move(cellId))
    , m_sourcePageId(std::move(sourcePageId))
    , m_sourceRow(sourceRow)
    , m_targetPageId(std::move(targetPageId))
    , m_targetRow(targetRow)
{
}

void MoveCellToPageCommand::undo()
{
    if (!m_doc) return;
    m_doc->moveCellToPageDirect(m_cellId, m_sourcePageId, m_sourceRow);
    m_doc->setActivePageById(m_sourcePageId);
}

void MoveCellToPageCommand::redo()
{
    if (!m_doc) return;
    m_doc->moveCellToPageDirect(m_cellId, m_targetPageId, m_targetRow);
}
