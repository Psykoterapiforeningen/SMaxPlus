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
    return qAbs(after.size() - before.size()) == 1
        && before.count(QLatin1Char('\n')) == after.count(QLatin1Char('\n'));
}

void resetRuntimeBusyFlags(NotebookCell &cell)
{
    cell.busy = false;
    cell.plotBusy = false;
    cell.latexBusy = false;
}

void activatePage(NotebookDocument *doc, const QString &pageId)
{
    if (doc && !pageId.isEmpty()) doc->setActivePageById(pageId);
}

void applyPlotBinding(NotebookDocument *doc,
                      const CellLocation &plotLoc,
                      const QString &boundMathCellId,
                      const QString &boundPlotScript,
                      const QString &plotMode,
                      const QString &plotRawScript,
                      const QString &notifyMathCellId)
{
    plotLoc.cell->boundMathCellId = boundMathCellId;
    plotLoc.cell->boundPlotScript = boundPlotScript;
    plotLoc.cell->plot.mode = plotMode;
    plotLoc.cell->plot.rawScript = plotRawScript;
    plotLoc.model->notifyCellChanged(plotLoc.row, {
        CellModel::BoundMathCellIdRole,
        CellModel::BoundPlotScriptRole,
        CellModel::PlotModeRole,
        CellModel::PlotRawScriptRole,
        CellModel::SummaryRole,
    });
    if (const CellLocation mathLoc = doc->findCellById(notifyMathCellId)) {
        mathLoc.model->notifyCellChanged(mathLoc.row, {CellModel::LinkedPlotCellIdRole});
    }
    doc->invalidateSliderDependencies();
}

QVector<RemoveCellCommand::DetachedPlotState> collectDetachedPlots(
    NotebookDocument *doc, const QSet<QString> &mathIds, int skipPageIndex = -1)
{
    QVector<RemoveCellCommand::DetachedPlotState> detached;
    for (int pageIndex = 0; pageIndex < doc->pageCount(); ++pageIndex) {
        if (pageIndex == skipPageIndex) continue;
        const CellModel *model = doc->cellModelForPage(pageIndex);
        if (!model) continue;
        for (int row = 0; row < model->rowCount(); ++row) {
            const NotebookCell *cell = model->cellAt(row);
            if (!cell || cell->type != CellType::Plot || !mathIds.contains(cell->boundMathCellId)) continue;
            detached.append({cell->id, cell->boundMathCellId, cell->boundPlotScript, cell->plot.mode, cell->plot.rawScript});
        }
    }
    return detached;
}

void restoreDetachedPlots(NotebookDocument *doc,
                          const QVector<RemoveCellCommand::DetachedPlotState> &detached)
{
    for (const auto &state : detached) {
        if (const CellLocation plotLoc = doc->findCellById(state.plotCellId)) {
            applyPlotBinding(doc, plotLoc, state.boundMathCellId, state.boundPlotScript,
                             state.plotMode, state.plotRawScript, state.boundMathCellId);
        }
    }
}

QHash<QString, QVector<SymbolEntry>> snapshotPageSymbols(NotebookDocument *doc, const CellModel *model)
{
    QHash<QString, QVector<SymbolEntry>> symbols;
    if (!model) return symbols;
    for (int row = 0; row < model->rowCount(); ++row) {
        if (const NotebookCell *cell = model->cellAt(row)) {
            symbols.insert(cell->id, doc->snapshotSymbolsForCell(cell->id));
        }
    }
    return symbols;
}

void restorePageSymbols(NotebookDocument *doc, const QHash<QString, QVector<SymbolEntry>> &symbols)
{
    for (auto it = symbols.cbegin(); it != symbols.cend(); ++it) {
        doc->restoreSymbolsForCell(it.key(), it.value());
    }
}
} // namespace

// InsertCellCommand
InsertCellCommand::InsertCellCommand(NotebookDocument *doc, NotebookCell cell, int row,
                                     bool renderPlotAfterInsert, const QString &text, QUndoCommand *parent)
    : QUndoCommand(text, parent), m_doc(doc), m_cell(std::move(cell)), m_row(row)
    , m_renderPlotAfterInsert(renderPlotAfterInsert), m_pageId(doc ? doc->activePageId() : QString())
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
    if (restoreSymbols) m_doc->restoreSymbolsForCell(m_cell.id, m_removedSymbols);
    m_row = insertAt;
    m_firstRedo = false;
    if (m_renderPlotAfterInsert && m_cell.type == CellType::Plot) m_doc->redrawPlotCell(insertAt);
    else if (m_cell.type == CellType::Image) m_doc->refreshImageCell(insertAt);
}

// RemoveCellCommand
RemoveCellCommand::RemoveCellCommand(NotebookDocument *doc, int row, const QString &text, QUndoCommand *parent)
    : QUndoCommand(text, parent), m_doc(doc), m_row(row), m_pageId(doc ? doc->activePageId() : QString())
{
    if (!m_doc) return;
    if (const CellModel *model = m_doc->cellModelForPageId(m_pageId)) {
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
    restoreDetachedPlots(m_doc, m_detachedPlots);
    if (!m_detachedPlots.isEmpty()) model->notifyCellChanged(insertAt, {CellModel::LinkedPlotCellIdRole});
    if (m_removedCell.type == CellType::Image) m_doc->refreshImageCell(insertAt);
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
        m_detachedPlots = (m_removedCell.type == CellType::Math)
                              ? collectDetachedPlots(m_doc, {m_removedCell.id})
                              : QVector<DetachedPlotState>{};
    }
    m_row = row;
    m_removedSymbols = m_doc->snapshotSymbolsForCell(m_removedCell.id);
    m_doc->removeCellDirect(m_pageId, row);
}

// MoveCellCommand
MoveCellCommand::MoveCellCommand(NotebookDocument *doc, const QString &pageId, int fromRow, int toRow,
                                 const QString &text, QUndoCommand *parent)
    : QUndoCommand(text, parent), m_doc(doc), m_pageId(pageId), m_fromRow(fromRow), m_toRow(toRow)
{}

void MoveCellCommand::undo()
{
    if (!m_doc) return;
    activatePage(m_doc, m_pageId);
    if (CellModel *model = m_doc->cellModelForPageId(m_pageId)) model->moveCell(m_toRow, m_fromRow);
}

void MoveCellCommand::redo()
{
    if (!m_doc) return;
    activatePage(m_doc, m_pageId);
    if (CellModel *model = m_doc->cellModelForPageId(m_pageId)) model->moveCell(m_fromRow, m_toRow);
}

// CellTextEditCommand / EditCellInputCommand / EditCellTitleCommand
CellTextEditCommand::CellTextEditCommand(NotebookDocument *doc, QString cellId, QString oldText,
                                         QString newText, const QString &text, QUndoCommand *parent)
    : QUndoCommand(text, parent), m_doc(doc), m_cellId(std::move(cellId))
    , m_oldText(std::move(oldText)), m_newText(std::move(newText))
    , m_mergeable(isSingleStepTextChange(m_oldText, m_newText))
    , m_timestampMs(QDateTime::currentMSecsSinceEpoch())
{}

bool CellTextEditCommand::mergeWith(const QUndoCommand *other)
{
    if (other->id() != id() || !m_mergeable) return false;
    const auto *next = static_cast<const CellTextEditCommand *>(other);
    if (!next->m_mergeable || next->m_cellId != m_cellId
        || (next->m_timestampMs - m_timestampMs) > kMergeWindowMs) {
        return false;
    }
    m_newText = next->m_newText;
    m_timestampMs = next->m_timestampMs;
    if (m_newText == m_oldText) setObsolete(true);
    return true;
}

void CellTextEditCommand::undo()
{
    if (!m_doc) return;
    const CellLocation loc = m_doc->findCellById(m_cellId);
    if (!loc) return;
    activatePage(m_doc, loc.pageId);
    applyText(loc.model, loc.row, m_oldText);
}

void CellTextEditCommand::redo()
{
    if (!m_doc) return;
    const CellLocation loc = m_doc->findCellById(m_cellId);
    if (!loc) return;
    if (!m_firstRedo) activatePage(m_doc, loc.pageId);
    m_firstRedo = false;
    applyText(loc.model, loc.row, m_newText);
}

void EditCellInputCommand::applyText(CellModel *model, int row, const QString &value) const
{
    model->applyInputDirect(row, value);
}

void EditCellTitleCommand::applyText(CellModel *model, int row, const QString &value) const
{
    model->applyTitleDirect(row, value);
}

// KeyedCellEditCommand
KeyedCellEditCommand::KeyedCellEditCommand(NotebookDocument *doc, QString cellId, QString mergeKey,
                                           const QString &text, QUndoCommand *parent)
    : QUndoCommand(text, parent), m_doc(doc), m_cellId(std::move(cellId))
    , m_mergeKey(std::move(mergeKey)), m_timestampMs(QDateTime::currentMSecsSinceEpoch())
{}

template <typename Derived>
const Derived *KeyedCellEditCommand::matchMerge(const QUndoCommand *other) const
{
    if (other->id() != id() || m_mergeKey.isEmpty()) return nullptr;
    const auto *next = static_cast<const Derived *>(other);
    if (next->m_cellId != m_cellId || next->m_mergeKey != m_mergeKey
        || (next->m_timestampMs - m_timestampMs) > kMergeWindowMs) {
        return nullptr;
    }
    return next;
}

CellLocation KeyedCellEditCommand::locateCell(bool activate) const
{
    if (!m_doc) return {};
    const CellLocation loc = m_doc->findCellById(m_cellId);
    if (loc && activate) activatePage(m_doc, loc.pageId);
    return loc;
}

// EditPlotStateCommand
EditPlotStateCommand::EditPlotStateCommand(NotebookDocument *doc, QString cellId, QString mergeKey,
                                           PlotSpec beforePlot, QStringList beforeCustomFields,
                                           bool beforeBoundAutoUpdate, PlotSpec afterPlot,
                                           QStringList afterCustomFields, bool afterBoundAutoUpdate,
                                           bool renderOnInitialRedo, const QString &text,
                                           QUndoCommand *parent)
    : KeyedCellEditCommand(doc, std::move(cellId), std::move(mergeKey), text, parent)
    , m_beforePlot(std::move(beforePlot)), m_beforeCustomFields(std::move(beforeCustomFields))
    , m_beforeBoundAutoUpdate(beforeBoundAutoUpdate), m_afterPlot(std::move(afterPlot))
    , m_afterCustomFields(std::move(afterCustomFields)), m_afterBoundAutoUpdate(afterBoundAutoUpdate)
    , m_renderOnInitialRedo(renderOnInitialRedo)
{}

bool EditPlotStateCommand::mergeWith(const QUndoCommand *other)
{
    const auto *next = matchMerge<EditPlotStateCommand>(other);
    if (!next) return false;
    m_afterPlot = next->m_afterPlot;
    m_afterCustomFields = next->m_afterCustomFields;
    m_afterBoundAutoUpdate = next->m_afterBoundAutoUpdate;
    m_renderOnInitialRedo = m_renderOnInitialRedo || next->m_renderOnInitialRedo;
    m_timestampMs = next->m_timestampMs;
    if (m_afterPlot == m_beforePlot && m_afterCustomFields == m_beforeCustomFields
        && m_afterBoundAutoUpdate == m_beforeBoundAutoUpdate) {
        setObsolete(true);
    }
    return true;
}

void EditPlotStateCommand::applyState(const PlotSpec &spec, const QStringList &customFields,
                                      bool boundAutoUpdate, bool triggerRender, bool activate)
{
    const CellLocation loc = locateCell(activate);
    if (!loc) return;
    loc.model->restorePlotState(loc.row, spec, customFields, boundAutoUpdate);
    if (triggerRender) {
        const bool hasRenderedPlot = !loc.cell->plotSvgPath.isEmpty() || !loc.cell->capturedPlotSvgPath.isEmpty();
        if (m_renderOnInitialRedo || hasRenderedPlot) document()->redrawPlotCellById(cellId());
    }
}

void EditPlotStateCommand::undo()
{
    applyState(m_beforePlot, m_beforeCustomFields, m_beforeBoundAutoUpdate, true, true);
}

void EditPlotStateCommand::redo()
{
    const bool first = consumeFirstRedo();
    applyState(m_afterPlot, m_afterCustomFields, m_afterBoundAutoUpdate,
               first ? m_renderOnInitialRedo : true, !first);
}

// UnbindPlotCellCommand
UnbindPlotCellCommand::UnbindPlotCellCommand(NotebookDocument *doc, int row,
                                             const QString &text, QUndoCommand *parent)
    : QUndoCommand(text, parent), m_doc(doc)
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
            if (!cleaned.isEmpty()) m_afterRawScript = cleaned;
        }
        m_afterPlotMode = (cell->plot.expressions.trimmed().isEmpty() && !m_afterRawScript.trimmed().isEmpty())
                              ? QStringLiteral("script")
                              : m_beforePlotMode;
    }
}

void UnbindPlotCellCommand::undo()
{
    if (!m_doc || m_plotCellId.isEmpty()) return;
    const CellLocation loc = m_doc->findCellById(m_plotCellId);
    if (!loc) return;
    activatePage(m_doc, loc.pageId);
    applyPlotBinding(m_doc, loc, m_beforeBoundMathCellId, m_beforeBoundPlotScript,
                     m_beforePlotMode, m_beforeRawScript, m_beforeBoundMathCellId);
    if (!loc.cell->plotSvgPath.isEmpty()) m_doc->redrawPlotCellById(m_plotCellId);
}

void UnbindPlotCellCommand::redo()
{
    if (!m_doc || m_plotCellId.isEmpty()) return;
    const CellLocation loc = m_doc->findCellById(m_plotCellId);
    if (!loc) return;
    if (!m_firstRedo) activatePage(m_doc, loc.pageId);
    m_firstRedo = false;
    applyPlotBinding(m_doc, loc, {}, {}, m_afterPlotMode, m_afterRawScript, m_beforeBoundMathCellId);
    const CellLocation mathLoc = m_doc->findCellById(m_beforeBoundMathCellId);
    if (mathLoc && !mathLoc.cell->capturedPlotScript.isEmpty() && mathLoc.cell->capturedPlotSvgPath.isEmpty()) {
        m_doc->redrawPlotCellById(mathLoc.cell->id);
    }
    m_doc->redrawPlotCellById(m_plotCellId);
}

// ClearOutputsCommand
ClearOutputsCommand::ClearOutputsCommand(NotebookDocument *doc, QVector<CellOutputSnapshot> snapshots,
                                         const QString &text, QUndoCommand *parent)
    : QUndoCommand(text, parent), m_doc(doc), m_snapshots(std::move(snapshots))
{}

void ClearOutputsCommand::undo() { apply(true); }
void ClearOutputsCommand::redo() { apply(false); }

void ClearOutputsCommand::apply(bool restore)
{
    if (!m_doc) return;
    const CellOutputSnapshot empty;
    struct Range { int first = std::numeric_limits<int>::max(); int last = -1; };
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
        if (it.value().last >= it.value().first) it.key()->notifyOutputsChanged(it.value().first, it.value().last);
    }
}

// EditImageStateCommand
EditImageStateCommand::EditImageStateCommand(NotebookDocument *doc, QString cellId, QString mergeKey,
                                             ImageSpec beforeImage, ImageSpec afterImage,
                                             const QString &text, QUndoCommand *parent)
    : KeyedCellEditCommand(doc, std::move(cellId), std::move(mergeKey), text, parent)
    , m_beforeImage(std::move(beforeImage)), m_afterImage(std::move(afterImage))
    , m_beforeAbsPath(doc ? NotebookDocument::resolveImagePath(m_beforeImage.filePath, doc->filePath()) : QString())
    , m_afterAbsPath(doc ? NotebookDocument::resolveImagePath(m_afterImage.filePath, doc->filePath()) : QString())
{}

bool EditImageStateCommand::mergeWith(const QUndoCommand *other)
{
    const auto *next = matchMerge<EditImageStateCommand>(other);
    if (!next) return false;
    m_afterImage = next->m_afterImage;
    m_afterAbsPath = next->m_afterAbsPath;
    m_timestampMs = next->m_timestampMs;
    if (m_afterImage == m_beforeImage && m_afterAbsPath == m_beforeAbsPath) setObsolete(true);
    return true;
}

void EditImageStateCommand::applyState(const ImageSpec &spec, const QString &absPath, bool activate)
{
    const CellLocation loc = locateCell(activate);
    if (!loc) return;
    ImageSpec applied = spec;
    if (!absPath.isEmpty()) applied.filePath = NotebookDocument::makeStoredImagePath(absPath, document()->filePath());
    const bool sourceChanged = loc.cell->image.embedded != applied.embedded
        || loc.cell->image.data != applied.data
        || loc.cell->image.mimeType != applied.mimeType
        || loc.cell->image.filePath != applied.filePath;
    loc.model->restoreImageState(loc.row, applied);
    if (sourceChanged) document()->refreshImageCellById(cellId());
}

void EditImageStateCommand::undo() { applyState(m_beforeImage, m_beforeAbsPath, true); }
void EditImageStateCommand::redo() { applyState(m_afterImage, m_afterAbsPath, !consumeFirstRedo()); }

// EditImageMetadataCommand
EditImageMetadataCommand::EditImageMetadataCommand(NotebookDocument *doc, QString cellId, QString mergeKey,
                                                   ImageMetadata beforeMetadata, ImageMetadata afterMetadata,
                                                   const QString &text, QUndoCommand *parent)
    : KeyedCellEditCommand(doc, std::move(cellId), std::move(mergeKey), text, parent)
    , m_before(std::move(beforeMetadata)), m_after(std::move(afterMetadata))
{}

bool EditImageMetadataCommand::mergeWith(const QUndoCommand *other)
{
    const auto *next = matchMerge<EditImageMetadataCommand>(other);
    if (!next) return false;
    m_after = next->m_after;
    m_timestampMs = next->m_timestampMs;
    if (m_after == m_before) setObsolete(true);
    return true;
}

void EditImageMetadataCommand::applyMetadata(const ImageMetadata &meta, bool activate)
{
    if (const CellLocation loc = locateCell(activate)) {
        loc.model->restoreImageMetadata(loc.row, meta.caption, meta.widthPercent, meta.alignment);
    }
}

void EditImageMetadataCommand::undo() { applyMetadata(m_before, true); }
void EditImageMetadataCommand::redo() { applyMetadata(m_after, !consumeFirstRedo()); }

// AddPageCommand
AddPageCommand::AddPageCommand(NotebookDocument *doc, int pageIndex, QString pageId, QString title,
                               QVector<NotebookCell> initialCells, bool outlineCollapsed,
                               bool switchToNew, const QString &text, QUndoCommand *parent)
    : QUndoCommand(text, parent), m_doc(doc), m_pageIndex(pageIndex), m_pageId(std::move(pageId))
    , m_title(std::move(title)), m_initialCells(std::move(initialCells))
    , m_outlineCollapsed(outlineCollapsed), m_switchToNew(switchToNew)
    , m_previousActivePageId(doc ? doc->activePageId() : QString())
{}

void AddPageCommand::undo()
{
    if (!m_doc) return;
    const int index = m_doc->pageIndexOfId(m_pageId);
    if (index < 0) return;
    if (const NotebookPage *page = m_doc->pageAt(index)) {
        if (page->cells) {
            m_initialCells = page->cells->cells();
            m_removedSymbols = snapshotPageSymbols(m_doc, page->cells.get());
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
    if (restoreSymbols) restorePageSymbols(m_doc, m_removedSymbols);
    m_firstRedo = false;
}

// RemovePageCommand
RemovePageCommand::RemovePageCommand(NotebookDocument *doc, int pageIndex, const QString &text, QUndoCommand *parent)
    : QUndoCommand(text, parent), m_doc(doc), m_pageIndex(pageIndex)
    , m_previousActivePageId(doc ? doc->activePageId() : QString())
{
    if (!m_doc) return;
    if (const NotebookPage *page = m_doc->pageAt(pageIndex)) {
        m_pageId = page->id;
        m_title = page->title;
        m_outlineCollapsed = page->outlineCollapsed;
        if (page->cells) m_removedCells = page->cells->cells();
    }
}

void RemovePageCommand::redo()
{
    if (!m_doc) return;
    const int index = m_doc->pageIndexOfId(m_pageId);
    if (index < 0) return;
    m_pageIndex = index;
    QSet<QString> mathIds;
    if (const NotebookPage *page = m_doc->pageAt(index)) {
        m_title = page->title;
        m_outlineCollapsed = page->outlineCollapsed;
        if (page->cells) {
            m_removedCells = page->cells->cells();
            for (const NotebookCell &cell : std::as_const(m_removedCells)) {
                if (cell.type == CellType::Math) mathIds.insert(cell.id);
            }
            m_removedSymbols = snapshotPageSymbols(m_doc, page->cells.get());
        } else {
            m_removedSymbols.clear();
        }
    }
    m_detachedPlots = collectDetachedPlots(m_doc, mathIds, index);
    m_doc->removePageDirect(index);
}

void RemovePageCommand::undo()
{
    if (!m_doc) return;
    m_doc->insertPageDirect(m_pageIndex, m_pageId, m_title, m_removedCells, m_outlineCollapsed, true);
    restorePageSymbols(m_doc, m_removedSymbols);
    restoreDetachedPlots(m_doc, m_detachedPlots);
    if (CellModel *model = m_doc->cellModelForPageId(m_pageId)) {
        for (int row = 0; row < model->rowCount(); ++row) {
            const NotebookCell *cell = model->cellAt(row);
            if (!cell) continue;
            if (cell->type == CellType::Image) m_doc->refreshImageCell(row);
            else if (cell->type == CellType::Latex) m_doc->renderLatexCell(row, false);
            else if (cell->type == CellType::Plot && !cell->boundMathCellId.isEmpty()) {
                if (const CellLocation mathLoc = m_doc->findCellById(cell->boundMathCellId)) {
                    mathLoc.model->notifyCellChanged(mathLoc.row, {CellModel::LinkedPlotCellIdRole});
                }
            }
        }
    }
    m_doc->setActivePageById(m_pageId);
}

// RenamePageCommand / MovePageCommand / MoveCellToPageCommand
RenamePageCommand::RenamePageCommand(NotebookDocument *doc, QString pageId, QString oldTitle,
                                     QString newTitle, const QString &text, QUndoCommand *parent)
    : QUndoCommand(text, parent), m_doc(doc), m_pageId(std::move(pageId))
    , m_oldTitle(std::move(oldTitle)), m_newTitle(std::move(newTitle))
{}
void RenamePageCommand::undo() { if (m_doc) m_doc->renamePageDirect(m_pageId, m_oldTitle); }
void RenamePageCommand::redo() { if (m_doc) m_doc->renamePageDirect(m_pageId, m_newTitle); }

MovePageCommand::MovePageCommand(NotebookDocument *doc, int fromIndex, int toIndex,
                                 const QString &text, QUndoCommand *parent)
    : QUndoCommand(text, parent), m_doc(doc), m_fromIndex(fromIndex), m_toIndex(toIndex)
{}
void MovePageCommand::undo() { if (m_doc) m_doc->movePageDirect(m_toIndex, m_fromIndex); }
void MovePageCommand::redo() { if (m_doc) m_doc->movePageDirect(m_fromIndex, m_toIndex); }

MoveCellToPageCommand::MoveCellToPageCommand(NotebookDocument *doc, QString cellId, QString sourcePageId,
                                             int sourceRow, QString targetPageId, int targetRow,
                                             const QString &text, QUndoCommand *parent)
    : QUndoCommand(text, parent), m_doc(doc), m_cellId(std::move(cellId))
    , m_sourcePageId(std::move(sourcePageId)), m_sourceRow(sourceRow)
    , m_targetPageId(std::move(targetPageId)), m_targetRow(targetRow)
{}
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
