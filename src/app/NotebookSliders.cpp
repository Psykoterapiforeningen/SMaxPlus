#include "NotebookDocument.h"

#include <QUuid>
#include <cmath>

void NotebookDocument::loadSliderSettings(const SliderSettings &settings)
{
    m_sliders = settings;
    Q_EMIT slidersChanged();
}

QVariantList NotebookDocument::sliders() const
{
    QVariantList result;
    for (const auto &slider : m_sliders.items) result.append(slider.toMap());
    return result;
}

void NotebookDocument::setAutoRecalculate(bool enabled)
{
    if (enabled == autoRecalculate()) return;
    m_sliders.autoRecalculate = enabled;
    if (enabled && !m_pendingUpdates.isEmpty()) m_sliderTimer.start();
    else m_sliderTimer.stop();
    m_undoStack.resetClean();
    setDirty(true);
    Q_EMIT slidersChanged();
}

bool NotebookDocument::configureSlider(const QString &name, double minimum, double maximum, double step,
                                       double value, int speed)
{
    const int index = m_sliders.indexOf(name);
    const auto previous = m_sliders;
    if (!m_sliders.configure({name, minimum, maximum, step, value, speed})) return false;
    if (previous != m_sliders) {
        sliderChanged(name, index < 0 || previous.items.at(index).value != m_sliders.items.at(index).value);
    }
    return true;
}

void NotebookDocument::setSliderValue(const QString &name, double value)
{
    const int index = m_sliders.indexOf(name);
    if (index < 0 || !std::isfinite(value)) return;
    auto &slider = m_sliders.items[index];
    const double snapped = slider.snapped(value);
    if (slider.value == snapped) return;
    slider.value = snapped;
    sliderChanged(name, true);
}

void NotebookDocument::removeSlider(const QString &name)
{
    const int index = m_sliders.indexOf(name);
    if (index < 0) return;
    m_sliders.items.removeAt(index);
    sliderChanged(name, true);
    m_sliderDependencies.remove(name);
}

void NotebookDocument::sliderChanged(const QString &name, bool valueChanged)
{
    m_undoStack.resetClean();
    setDirty(true);
    if (valueChanged) {
        if (!m_sliderDependencies.contains(name)) {
            QVector<NotebookCell> allCells;
            for (const NotebookPage &page : m_pages) {
                if (page.cells) allCells.append(page.cells->cells());
            }
            m_sliderDependencies.insert(name, SliderSettings::dependentCells(allCells, name));
        }
        const auto affected = m_sliderDependencies.value(name);
        for (const auto &id : affected) {
            const CellLocation loc = findCellById(id);
            if (!loc) continue;
            NotebookCell *cell = loc.cell;
            // Do not repopulate empty or explicitly cleared cells on a drag.
            if (!cell->busy && !cell->plotBusy && !cell->executionCount && cell->outputLinear.isEmpty()
                && cell->errorMessage.isEmpty() && cell->plotError.isEmpty() && cell->plotSvgPath.isEmpty()
                && cell->capturedPlotScript.isEmpty() && cell->boundPlotScript.isEmpty()) continue;
            m_pendingUpdates.insert(id);
            if (!cell->outdated) {
                cell->outdated = true;
                loc.model->notifyCellChanged(loc.row, {CellModel::OutdatedRole});
            }
        }
        // Throttle instead of restarting on every move, so continuous drags still update.
        if (autoRecalculate() && !m_pendingUpdates.isEmpty() && !m_sliderTimer.isActive()) m_sliderTimer.start();
    }
    Q_EMIT slidersChanged();
}

void NotebookDocument::recalculateOutdated()
{
    if (!autoRecalculate() || m_pendingUpdates.isEmpty()) return;
    if (m_maxima.isBusy() || m_lua.isBusy() || m_gnuplot.isRendering()) {
        m_sliderTimer.start();
        return;
    }
    // A single set of IDs covers all intervening changes. Use notebook order
    // and only replay the exact Maxima inputs already run in this session.
    for (int pageIndex = 0; pageIndex < pageCount(); ++pageIndex) {
        CellModel *model = cellModelForPage(pageIndex);
        if (!model) continue;
        for (int row = 0; row < model->rowCount(); ++row) {
            const auto *cell = model->cellAt(row);
            if (!cell || !m_pendingUpdates.contains(cell->id) || !m_evaluatedSources.contains(cell->id)) continue;
            const auto source = m_evaluatedSources.value(cell->id);
            if (cell->type == CellType::Math && source == QStringList{cell->input}) {
                evaluateCellInPageForRequest(pageIndex, row,
                                             QUuid::createUuid().toString(QUuid::WithoutBraces));
            } else if (cell->type == CellType::Plot && cell->boundMathCellId.isEmpty()
                       && !source.isEmpty() && source == GnuplotEngine::extractPlotSpecPlaceholders(cell->plot)) {
                renderPlotInPage(pageIndex, row, true);
            }
        }
    }
}
