#include "CellModel.h"

#include <KLocalizedString>
#include <QFileInfo>
#include <QUuid>
#include <algorithm>
#include <cmath>

CellModel::CellModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int CellModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return m_cells.size();
}

QString CellModel::cellTypeToString(CellType type)
{
    switch (type) {
    case CellType::Math:
        return QStringLiteral("math");
    case CellType::Plot:
        return QStringLiteral("plot");
    case CellType::Markdown:
        return QStringLiteral("markdown");
    case CellType::Latex:
        return QStringLiteral("latex");
    case CellType::Image:
        return QStringLiteral("image");
    case CellType::Lua:
        return QStringLiteral("lua");
    }
    return QStringLiteral("math");
}

QVariant CellModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_cells.size()) {
        return {};
    }
    const NotebookCell &c = m_cells.at(index.row());
    switch (role) {
    case IdRole: return c.id;
    case TypeRole: return static_cast<int>(c.type);
    case TypeNameRole: return cellTypeToString(c.type);
    case InputRole: return c.input;
    case ExecutionCountRole: return c.executionCount;
    case BusyRole: return c.busy;
    case OutputLatexRole: return c.outputLatex;
    case OutputLinearRole: return c.outputLinear;
    case Output2DRole: return c.output2D;
    case ErrorMessageRole: return c.errorMessage;
    case OutputViewModeRole: return c.outputViewMode;
    case CapturedPlotScriptRole: return c.capturedPlotScript;
    case CapturedPlotGeneratedScriptRole: return c.capturedPlotGeneratedScript;
    case CapturedPlotSvgPathRole: return c.capturedPlotSvgPath;
    case CapturedPlotErrorRole: return c.capturedPlotError;
    case CapturedPlotRevisionRole: return c.capturedPlotRevision;
    case PlotModeRole: return c.plot.mode;
    case PlotExpressionsRole: return c.plot.expressions;
    case PlotTitleRole: return c.plot.title;
    case PlotXLabelRole: return c.plot.xLabel;
    case PlotYLabelRole: return c.plot.yLabel;
    case PlotZLabelRole: return c.plot.zLabel;
    case PlotXMinRole: return c.plot.xMin;
    case PlotXMaxRole: return c.plot.xMax;
    case PlotYMinRole: return c.plot.yMin;
    case PlotYMaxRole: return c.plot.yMax;
    case PlotTMinRole: return c.plot.tMin;
    case PlotTMaxRole: return c.plot.tMax;
    case PlotXMinExprRole: return c.plot.xMinExpr;
    case PlotXMaxExprRole: return c.plot.xMaxExpr;
    case PlotYMinExprRole: return c.plot.yMinExpr;
    case PlotYMaxExprRole: return c.plot.yMaxExpr;
    case PlotTMinExprRole: return c.plot.tMinExpr;
    case PlotTMaxExprRole: return c.plot.tMaxExpr;
    case PlotAutoXRole: return c.plot.autoX;
    case PlotAutoYRole: return c.plot.autoY;
    case PlotShowGridRole: return c.plot.showGrid;
    case PlotShowLegendRole: return c.plot.showLegend;
    case PlotSamplesRole: return c.plot.samples;
    case PlotViewRotXRole: return c.plot.viewRotX;
    case PlotViewRotZRole: return c.plot.viewRotZ;
    case PlotWidthRole: return c.plot.width;
    case PlotHeightRole: return c.plot.height;
    case PlotStyleRole: return c.plot.style;
    case PlotExportStyleRole: return c.plot.exportStyle;
    case PlotRawScriptRole: return c.plot.rawScript;
    case PlotSvgPathRole: return c.plotSvgPath;
    case PlotGeneratedScriptRole: return c.plotGeneratedScript;
    case PlotErrorRole: return c.plotError;
    case PlotBusyRole: return c.plotBusy;
    case PlotRevisionRole: return c.plotRevision;
    case PlotCollapsedRole: return c.plotCollapsed;
    case BoundMathCellIdRole: return c.boundMathCellId;
    case BoundAutoUpdateRole: return c.boundAutoUpdate;
    case BoundPlotScriptRole: return c.boundPlotScript;
    case LinkedPlotCellIdRole: {
        if (c.type != CellType::Math) {
            return QString();
        }
        if (m_linkedPlotResolver) {
            return m_linkedPlotResolver(c.id);
        }
        const int boundRow = findBoundPlotRow(c.id);
        return boundRow >= 0 ? m_cells.at(boundRow).id : QString();
    }
    case EditingRole: return c.editing;
    case LatexSvgPathRole: return c.latexSvgPath;
    case LatexErrorRole: return c.latexError;
    case LatexBusyRole: return c.latexBusy;
    case LatexRevisionRole: return c.latexRevision;
    case LatexFallbackRole: return c.latexFallback;
    case ImageEmbeddedRole: return c.image.embedded;
    case ImageMimeTypeRole: return c.image.mimeType;
    case ImageFilePathRole: return c.image.filePath;
    case ImageCaptionRole: return c.image.caption;
    case ImageWidthPercentRole: return c.image.widthPercent;
    case ImageAlignmentRole: return c.image.alignment;
    case ImagePreviewPathRole: return c.imagePreviewPath;
    case ImageErrorRole: return c.imageError;
    case ImageRevisionRole: return c.imageRevision;
    case ImageNaturalWidthRole: return c.imageNaturalWidth;
    case ImageNaturalHeightRole: return c.imageNaturalHeight;
    case ImageByteSizeRole: return static_cast<qint64>(c.image.data.size());
    case ImageHasContentRole: return c.image.embedded ? !c.image.data.isEmpty() : !c.image.filePath.trimmed().isEmpty();
    case CollapsedRole: return c.collapsed;
    case TitleRole: return c.title;
    case OutdatedRole: return c.outdated;
    case LuaOutputRole: return c.luaOutput;
    case LuaHasValueRole: return c.luaHasValue;
    case LuaDiagnosticsRole: {
        // A list of maps keeps QML free of C++ metatype registration.
        QVariantList diagnostics;
        diagnostics.reserve(c.luaDiagnostics.size());
        for (const LuaDiagnostic &diagnostic : c.luaDiagnostics) {
            diagnostics.append(QVariantMap{
                {QStringLiteral("line"), diagnostic.line},
                {QStringLiteral("column"), diagnostic.column},
                {QStringLiteral("message"), diagnostic.message},
            });
        }
        return diagnostics;
    }
    case SummaryRole: {
        auto firstLine = [](const QString &text) {
            const auto trimmed = QStringView(text).trimmed();
            const qsizetype nl = trimmed.indexOf(u'\n');
            return nl >= 0 ? trimmed.first(nl) : trimmed;
        };
        QString s;
        if (const auto customTitle = firstLine(c.title); !customTitle.isEmpty()) {
            s = customTitle.toString();
        } else if (c.type == CellType::Plot) {
            s = !c.plot.title.trimmed().isEmpty()
                    ? c.plot.title.trimmed()
                    : (c.plot.mode == QStringLiteral("script") ? i18n("Custom Gnuplot") : c.plot.expressions.trimmed());
        } else if (c.type == CellType::Image) {
            if (const auto caption = firstLine(c.image.caption); !caption.isEmpty()) {
                s = caption.left(42).toString();
            } else if (!c.image.filePath.trimmed().isEmpty()) {
                s = QFileInfo(c.image.filePath).fileName();
            }
        } else {
            auto line = firstLine(c.input);
            if (c.type == CellType::Markdown) {
                while (line.startsWith(u'#')) {
                    line = line.sliced(1);
                }
                line = line.trimmed();
            }
            s = line.left(42).toString();
        }
        if (s.isEmpty()) {
            return c.type == CellType::Math ? i18n("Empty Math Cell")
                 : c.type == CellType::Plot ? i18n("Plot Cell")
                 : c.type == CellType::Latex ? i18n("LaTeX Cell")
                 : c.type == CellType::Image ? i18n("Image Cell")
                 : c.type == CellType::Lua ? i18n("Empty Lua Cell")
                                             : i18n("Markdown Note");
        }
        return s.left(42);
    }
    }
    return {};
}

bool CellModel::setData(const QModelIndex &index, const QVariant &value, int role)
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_cells.size()) {
        return false;
    }
    NotebookCell &c = m_cells[index.row()];
    switch (role) {
    case InputRole: {
        const QString newText = value.toString();
        if (c.input == newText) return false;
        if (m_inputEditHandler) {
            const QString oldText = c.input;
            m_inputEditHandler(index.row(), oldText, newText);
            return true;
        }
        applyInputDirect(index.row(), newText);
        return true;
    }
    case OutputViewModeRole:
        if (c.outputViewMode == value.toString()) return false;
        c.outputViewMode = value.toString();
        Q_EMIT dataChanged(index, index, {OutputViewModeRole});
        Q_EMIT nonUndoableStateChanged();
        return true;
    case EditingRole:
        if (c.editing == value.toBool()) return false;
        c.editing = value.toBool();
        Q_EMIT dataChanged(index, index, {EditingRole});
        return true;
    case CollapsedRole:
        if (c.collapsed == value.toBool()) return false;
        c.collapsed = value.toBool();
        Q_EMIT dataChanged(index, index, {CollapsedRole});
        Q_EMIT nonUndoableStateChanged();
        return true;
    case TitleRole: {
        const QString newTitle = value.toString();
        if (c.title == newTitle) return false;
        if (m_titleEditHandler) {
            const QString oldTitle = c.title;
            m_titleEditHandler(index.row(), oldTitle, newTitle);
            return true;
        }
        applyTitleDirect(index.row(), newTitle);
        return true;
    }
    default:
        return false;
    }
}

QHash<int, QByteArray> CellModel::roleNames() const
{
    static const QHash<int, QByteArray> names = {
        {IdRole, "cellId"},
        {TypeRole, "cellType"},
        {TypeNameRole, "cellTypeName"},
        {InputRole, "cellInput"},
        {ExecutionCountRole, "executionCount"},
        {BusyRole, "cellBusy"},
        {OutputLatexRole, "outputLatex"},
        {OutputLinearRole, "outputLinear"},
        {Output2DRole, "output2D"},
        {ErrorMessageRole, "errorMessage"},
        {OutputViewModeRole, "outputViewMode"},
        {CapturedPlotScriptRole, "capturedPlotScript"},
        {CapturedPlotGeneratedScriptRole, "capturedPlotGeneratedScript"},
        {CapturedPlotSvgPathRole, "capturedPlotSvgPath"},
        {CapturedPlotErrorRole, "capturedPlotError"},
        {CapturedPlotRevisionRole, "capturedPlotRevision"},
        {PlotModeRole, "plotMode"},
        {PlotExpressionsRole, "plotExpressions"},
        {PlotTitleRole, "plotTitle"},
        {PlotXLabelRole, "plotXLabel"},
        {PlotYLabelRole, "plotYLabel"},
        {PlotZLabelRole, "plotZLabel"},
        {PlotXMinRole, "plotXMin"},
        {PlotXMaxRole, "plotXMax"},
        {PlotYMinRole, "plotYMin"},
        {PlotYMaxRole, "plotYMax"},
        {PlotTMinRole, "plotTMin"},
        {PlotTMaxRole, "plotTMax"},
        {PlotXMinExprRole, "plotXMinExpr"},
        {PlotXMaxExprRole, "plotXMaxExpr"},
        {PlotYMinExprRole, "plotYMinExpr"},
        {PlotYMaxExprRole, "plotYMaxExpr"},
        {PlotTMinExprRole, "plotTMinExpr"},
        {PlotTMaxExprRole, "plotTMaxExpr"},
        {PlotAutoXRole, "plotAutoX"},
        {PlotAutoYRole, "plotAutoY"},
        {PlotShowGridRole, "plotShowGrid"},
        {PlotShowLegendRole, "plotShowLegend"},
        {PlotSamplesRole, "plotSamples"},
        {PlotViewRotXRole, "plotViewRotX"},
        {PlotViewRotZRole, "plotViewRotZ"},
        {PlotWidthRole, "plotWidth"},
        {PlotHeightRole, "plotHeight"},
        {PlotStyleRole, "plotStyle"},
        {PlotExportStyleRole, "plotExportStyle"},
        {PlotRawScriptRole, "plotRawScript"},
        {PlotSvgPathRole, "plotSvgPath"},
        {PlotGeneratedScriptRole, "plotGeneratedScript"},
        {PlotErrorRole, "plotError"},
        {PlotBusyRole, "plotBusy"},
        {PlotRevisionRole, "plotRevision"},
        {PlotCollapsedRole, "plotCollapsed"},
        {BoundMathCellIdRole, "boundMathCellId"},
        {BoundAutoUpdateRole, "boundAutoUpdate"},
        {BoundPlotScriptRole, "boundPlotScript"},
        {LinkedPlotCellIdRole, "linkedPlotCellId"},
        {EditingRole, "cellEditing"},
        {LatexSvgPathRole, "latexSvgPath"},
        {LatexErrorRole, "latexError"},
        {LatexBusyRole, "latexBusy"},
        {LatexRevisionRole, "latexRevision"},
        {LatexFallbackRole, "latexFallback"},
        {ImageEmbeddedRole, "imageEmbedded"},
        {ImageMimeTypeRole, "imageMimeType"},
        {ImageFilePathRole, "imageFilePath"},
        {ImageCaptionRole, "imageCaption"},
        {ImageWidthPercentRole, "imageWidthPercent"},
        {ImageAlignmentRole, "imageAlignment"},
        {ImagePreviewPathRole, "imagePreviewPath"},
        {ImageErrorRole, "imageError"},
        {ImageRevisionRole, "imageRevision"},
        {ImageNaturalWidthRole, "imageNaturalWidth"},
        {ImageNaturalHeightRole, "imageNaturalHeight"},
        {ImageByteSizeRole, "imageByteSize"},
        {ImageHasContentRole, "imageHasContent"},
        {CollapsedRole, "cellCollapsed"},
        {TitleRole, "cellTitle"},
        {SummaryRole, "cellSummary"},
        {OutdatedRole, "outdated"},
        {LuaOutputRole, "luaOutput"},
        {LuaHasValueRole, "luaHasValue"},
        {LuaDiagnosticsRole, "luaDiagnostics"},
    };
    return names;
}

const QVector<NotebookCell> &CellModel::cells() const { return m_cells; }

void CellModel::indexCell(int row)
{
    const NotebookCell &cell = m_cells.at(row);
    if (!cell.id.isEmpty()) {
        m_idToRow.insert(cell.id, row);
    }
    if (cell.type == CellType::Plot && !cell.boundMathCellId.isEmpty()
        && !m_boundMathIdToPlotRow.contains(cell.boundMathCellId)) {
        m_boundMathIdToPlotRow.insert(cell.boundMathCellId, row);
    }
}

void CellModel::rebuildIndices()
{
    m_idToRow.clear();
    m_boundMathIdToPlotRow.clear();
    m_idToRow.reserve(m_cells.size());
    for (int i = 0; i < m_cells.size(); ++i) {
        indexCell(i);
    }
}

void CellModel::setCells(QVector<NotebookCell> cells)
{
    beginResetModel();
    m_cells = std::move(cells);
    for (auto &c : m_cells) {
        if (c.id.isEmpty()) {
            c.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        }
    }
    rebuildIndices();
    endResetModel();
    Q_EMIT countChanged();
}

int CellModel::indexOfId(const QString &id) const
{
    if (id.isEmpty()) {
        return -1;
    }
    return m_idToRow.value(id, -1);
}

int CellModel::rowOfId(const QString &id) const
{
    return indexOfId(id);
}

int CellModel::findBoundPlotRow(const QString &mathCellId) const
{
    if (mathCellId.isEmpty()) {
        return -1;
    }
    return m_boundMathIdToPlotRow.value(mathCellId, -1);
}

int CellModel::findInspectableRow(int preferredRow) const
{
    if (preferredRow >= 0 && preferredRow < m_cells.size()) {
        const NotebookCell &selected = m_cells.at(preferredRow);
        if (selected.type == CellType::Plot
            || selected.type == CellType::Image
            || (selected.type == CellType::Math && !selected.capturedPlotScript.isEmpty())) {
            return preferredRow;
        }
    }
    int fallbackMathRow = -1;
    for (int i = 0; i < m_cells.size(); ++i) {
        const NotebookCell &c = m_cells.at(i);
        if (c.type == CellType::Plot || c.type == CellType::Image) {
            return i;
        }
        if (!c.capturedPlotScript.isEmpty()) {
            if (findBoundPlotRow(c.id) < 0) {
                return i;
            }
            if (fallbackMathRow < 0) {
                fallbackMathRow = i;
            }
        }
    }
    return fallbackMathRow;
}

const NotebookCell *CellModel::cellAt(int row) const
{
    if (row < 0 || row >= m_cells.size()) {
        return nullptr;
    }
    return &m_cells.at(row);
}

NotebookCell *CellModel::mutableCellAt(int row)
{
    if (row < 0 || row >= m_cells.size()) {
        return nullptr;
    }
    return &m_cells[row];
}

NotebookCell CellModel::createDefaultCell(CellType type, const QString &defaultOutputView)
{
    NotebookCell cell;
    cell.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    cell.type = type;
    cell.outputViewMode = defaultOutputView;
    if (type == CellType::Markdown) {
        cell.editing = true;
        cell.input = QStringLiteral("### Section Notes\nWrite your derivations or commentary here.");
    } else if (type == CellType::Latex) {
        cell.editing = true;
        cell.input = QStringLiteral("\\int_0^{\\infty} e^{-x^2}\\,dx = \\frac{\\sqrt{\\pi}}{2}");
    } else if (type == CellType::Plot) {
        cell.plot.mode = QStringLiteral("plot2d");
        cell.plot.expressions = QStringLiteral("sin(x), cos(x)");
        cell.plot.title = QStringLiteral("Trigonometric Waves");
        cell.plot.rawScript = QStringLiteral("set title \"Custom Gnuplot\"\nset grid\nplot [-10:10] sin(x)/x with lines lw 2 title \"sinc(x)\"");
    }
    return cell;
}

QString CellModel::addCell(CellType type, int insertRow, const QString &defaultOutputView)
{
    return insertCell(createDefaultCell(type, defaultOutputView), insertRow);
}

QString CellModel::insertCell(NotebookCell cell, int insertRow)
{
    if (insertRow < 0 || insertRow > m_cells.size()) {
        insertRow = m_cells.size();
    }
    if (cell.id.isEmpty()) {
        cell.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    }
    const QString boundMathId = cell.boundMathCellId;

    beginInsertRows(QModelIndex(), insertRow, insertRow);
    m_cells.insert(insertRow, std::move(cell));
    if (insertRow == m_cells.size() - 1) {
        indexCell(insertRow);
    } else {
        rebuildIndices();
    }
    endInsertRows();
    Q_EMIT countChanged();
    if (!boundMathId.isEmpty()) {
        const int mathRow = indexOfId(boundMathId);
        if (mathRow >= 0) {
            notifyCellChanged(mathRow, {LinkedPlotCellIdRole});
        }
    }
    Q_EMIT cellsModified();
    return m_cells.at(insertRow).id;
}

bool CellModel::removeCell(int row)
{
    if (row < 0 || row >= m_cells.size()) {
        return false;
    }
    const QString removedId = m_cells.at(row).id;
    const QString removedBoundMathId = m_cells.at(row).boundMathCellId;

    beginRemoveRows(QModelIndex(), row, row);
    m_cells.removeAt(row);
    rebuildIndices();
    endRemoveRows();
    Q_EMIT countChanged();

    // If a bound plot cell was removed, notify its source Math cell
    if (!removedBoundMathId.isEmpty()) {
        const int mathRow = indexOfId(removedBoundMathId);
        if (mathRow >= 0) {
            notifyCellChanged(mathRow, {LinkedPlotCellIdRole});
        }
    }

    // If a source Math cell was removed, auto-detach any plot cells bound to it
    for (int i = findBoundPlotRow(removedId); i >= 0 && i < m_cells.size(); ++i) {
        if (m_cells.at(i).type == CellType::Plot && m_cells.at(i).boundMathCellId == removedId) {
            m_cells[i].boundMathCellId.clear();
            if (!m_cells.at(i).boundPlotScript.isEmpty() && m_cells.at(i).plot.rawScript.trimmed().isEmpty()) {
                m_cells[i].plot.rawScript = m_cells.at(i).boundPlotScript;
            }
            if (m_cells.at(i).plot.expressions.trimmed().isEmpty() && !m_cells.at(i).plot.rawScript.trimmed().isEmpty()) {
                m_cells[i].plot.mode = QStringLiteral("script");
            }
            notifyCellChanged(i, {BoundMathCellIdRole, PlotModeRole, PlotRawScriptRole});
        }
    }

    Q_EMIT cellsModified();
    return true;
}

std::optional<NotebookCell> CellModel::takeCell(int row)
{
    if (row < 0 || row >= m_cells.size()) {
        return std::nullopt;
    }
    const QString removedId = m_cells.at(row).id;
    const QString removedBoundMathId = m_cells.at(row).boundMathCellId;

    beginRemoveRows(QModelIndex(), row, row);
    NotebookCell cell = std::move(m_cells[row]);
    m_cells.removeAt(row);
    rebuildIndices();
    endRemoveRows();
    Q_EMIT countChanged();

    if (!removedBoundMathId.isEmpty()) {
        const int mathRow = indexOfId(removedBoundMathId);
        if (mathRow >= 0) {
            notifyCellChanged(mathRow, {LinkedPlotCellIdRole});
        }
    }
    Q_UNUSED(removedId);
    Q_EMIT cellsModified();
    return cell;
}

bool CellModel::moveCell(int fromRow, int toRow)
{
    if (fromRow < 0 || fromRow >= m_cells.size() || toRow < 0 || toRow >= m_cells.size() || fromRow == toRow) {
        return false;
    }
    const int dest = toRow > fromRow ? toRow + 1 : toRow;
    if (!beginMoveRows(QModelIndex(), fromRow, fromRow, QModelIndex(), dest)) {
        return false;
    }
    m_cells.move(fromRow, toRow);
    rebuildIndices();
    endMoveRows();
    Q_EMIT cellsModified();
    return true;
}

void CellModel::notifyCellChanged(int row, const QVector<int> &roles)
{
    if (row < 0 || row >= m_cells.size()) {
        return;
    }
    if (roles.isEmpty() || roles.contains(IdRole) || roles.contains(BoundMathCellIdRole) || roles.contains(TypeRole)) {
        rebuildIndices();
    }
    const QModelIndex idx = index(row);
    Q_EMIT dataChanged(idx, idx, roles);
}

void CellModel::notifyOutputsChanged(int firstRow, int lastRow)
{
    if (firstRow < 0 || lastRow < firstRow || lastRow >= m_cells.size()) {
        return;
    }
    static const QVector<int> roles = {
        OutdatedRole, ExecutionCountRole, OutputLatexRole, OutputLinearRole, Output2DRole, ErrorMessageRole,
        CapturedPlotScriptRole, CapturedPlotGeneratedScriptRole, CapturedPlotSvgPathRole,
        CapturedPlotErrorRole, PlotSvgPathRole, PlotGeneratedScriptRole, PlotErrorRole,
        LuaOutputRole, LuaHasValueRole, LuaDiagnosticsRole,
    };
    Q_EMIT dataChanged(index(firstRow), index(lastRow), roles);
}

QVariantMap CellModel::getCellMap(int row) const
{
    QVariantMap m;
    if (row < 0 || row >= m_cells.size()) {
        return m;
    }
    const QModelIndex idx = index(row);
    const auto names = roleNames();
    for (auto it = names.cbegin(); it != names.cend(); ++it) {
        m.insert(QString::fromUtf8(it.value()), data(idx, it.key()));
    }
    return m;
}

void CellModel::updateInput(int row, const QString &text)
{
    setData(index(row), text, InputRole);
}

void CellModel::updateTitle(int row, const QString &title)
{
    setData(index(row), title, TitleRole);
}

void CellModel::updateOutputViewMode(int row, const QString &mode)
{
    setData(index(row), mode, OutputViewModeRole);
}

void CellModel::setEditing(int row, bool editing)
{
    setData(index(row), editing, EditingRole);
}

void CellModel::setCollapsed(int row, bool collapsed)
{
    setData(index(row), collapsed, CollapsedRole);
}

void CellModel::setUndoHandlers(InputEditHandler onInputEdit,
                                PlotFieldEditHandler onPlotFieldEdit,
                                TitleEditHandler onTitleEdit)
{
    m_inputEditHandler = std::move(onInputEdit);
    m_plotFieldEditHandler = std::move(onPlotFieldEdit);
    m_titleEditHandler = std::move(onTitleEdit);
}

void CellModel::setLinkedPlotResolver(LinkedPlotResolver resolver)
{
    m_linkedPlotResolver = std::move(resolver);
}

void CellModel::applyInputDirect(int row, const QString &text)
{
    if (row < 0 || row >= m_cells.size()) {
        return;
    }
    NotebookCell &c = m_cells[row];
    if (c.input == text) {
        return;
    }
    c.input = text;
    // Diagnostics describe the old text, so they are invalidated here; the
    // document schedules a fresh check for Lua cells.
    const bool hadDiagnostics = !c.luaDiagnostics.isEmpty();
    c.luaDiagnostics.clear();
    const QModelIndex idx = index(row);
    QVector<int> roles = {InputRole, SummaryRole};
    if (hadDiagnostics) {
        roles.append(LuaDiagnosticsRole);
    }
    Q_EMIT dataChanged(idx, idx, roles);
    Q_EMIT cellsModified();
}

void CellModel::applyTitleDirect(int row, const QString &title)
{
    if (row < 0 || row >= m_cells.size()) {
        return;
    }
    NotebookCell &c = m_cells[row];
    if (c.title == title) {
        return;
    }
    c.title = title;
    const QModelIndex idx = index(row);
    Q_EMIT dataChanged(idx, idx, {TitleRole, SummaryRole});
    Q_EMIT cellsModified();
}

void CellModel::restorePlotState(int row, const PlotSpec &spec, const QStringList &customFields, bool boundAutoUpdate)
{
    if (row < 0 || row >= m_cells.size()) {
        return;
    }
    NotebookCell &c = m_cells[row];
    c.plot = spec;
    c.plotCustomFields = customFields;
    c.boundAutoUpdate = boundAutoUpdate;
    notifyPlotMetadataChanged(row);
    Q_EMIT cellsModified();
}

void CellModel::notifyPlotMetadataChanged(int row, QVector<int> extraRoles)
{
    static const QVector<int> roles = {
        PlotModeRole, PlotExpressionsRole, PlotTitleRole,
        PlotXLabelRole, PlotYLabelRole, PlotZLabelRole,
        PlotXMinRole, PlotXMaxRole, PlotYMinRole, PlotYMaxRole,
        PlotTMinRole, PlotTMaxRole,
        PlotXMinExprRole, PlotXMaxExprRole, PlotYMinExprRole, PlotYMaxExprRole,
        PlotTMinExprRole, PlotTMaxExprRole,
        PlotAutoXRole, PlotAutoYRole,
        PlotShowGridRole, PlotShowLegendRole, PlotSamplesRole,
        PlotViewRotXRole, PlotViewRotZRole, PlotWidthRole, PlotHeightRole,
        PlotStyleRole, PlotExportStyleRole, PlotRawScriptRole,
        BoundAutoUpdateRole, BoundPlotScriptRole, SummaryRole,
    };
    if (extraRoles.isEmpty()) {
        notifyCellChanged(row, roles);
    } else {
        extraRoles.append(roles);
        notifyCellChanged(row, extraRoles);
    }
}

void CellModel::restoreImageState(int row, const ImageSpec &spec)
{
    if (row < 0 || row >= m_cells.size()) {
        return;
    }
    m_cells[row].image = spec;
    notifyCellChanged(row, {
        ImageEmbeddedRole, ImageMimeTypeRole, ImageFilePathRole,
        ImageCaptionRole, ImageWidthPercentRole, ImageAlignmentRole,
        ImageByteSizeRole, ImageHasContentRole, SummaryRole,
    });
    Q_EMIT cellsModified();
}

void CellModel::restoreImageMetadata(int row, const QString &caption, int widthPercent, const QString &alignment)
{
    if (row < 0 || row >= m_cells.size()) {
        return;
    }
    ImageSpec &img = m_cells[row].image;
    img.caption = caption;
    img.widthPercent = widthPercent;
    img.alignment = alignment;
    notifyCellChanged(row, {
        ImageCaptionRole, ImageWidthPercentRole, ImageAlignmentRole, SummaryRole,
    });
    Q_EMIT cellsModified();
}

void CellModel::updatePlotField(int row, const QString &field, const QVariant &value)
{
    if (row < 0 || row >= m_cells.size()) {
        return;
    }
    if (field != QStringLiteral("collapsed") && m_plotFieldEditHandler) {
        m_plotFieldEditHandler(row, field, value);
        return;
    }
    applyPlotFieldDirect(row, field, value);
}

bool CellModel::applyPlotFieldToCell(NotebookCell &c,
                                     const QString &field,
                                     const QVariant &value,
                                     QVector<int> *rolesOut)
{
    const PlotSpec prevPlot = c.plot;
    const QStringList prevCustom = c.plotCustomFields;
    const bool prevAutoUpdate = c.boundAutoUpdate;
    const bool prevCollapsed = c.plotCollapsed;
    QVector<int> roles;
    auto markCustom = [&](const QString &name) {
        if (!c.plotCustomFields.contains(name)) {
            c.plotCustomFields.append(name);
        }
    };
    auto setRangeBound = [&](double &number, QString &expression, int numberRole, int expressionRole) {
        const bool expressionField = field.endsWith(QStringLiteral("Expr"));
        const QString text = expressionField ? value.toString().trimmed() : QString();
        bool ok = false;
        const double parsed = expressionField ? text.toDouble(&ok) : value.toDouble(&ok);
        if (ok && std::isfinite(parsed)) {
            number = parsed;
            expression.clear();
        } else if (expressionField && c.type == CellType::Plot && c.boundMathCellId.isEmpty()) {
            expression = text;
        } else {
            return;
        }
        roles << numberRole << expressionRole;
        if (field.startsWith(QLatin1Char('x'))) {
            c.plot.autoX = false;
            roles << PlotAutoXRole;
        }
        markCustom(field.left(1) + QStringLiteral("Range"));
    };
    if (field == QStringLiteral("mode")) {
        c.plot.mode = value.toString();
        roles << PlotModeRole << SummaryRole;
        markCustom(field);
    } else if (field == QStringLiteral("expressions")) {
        c.plot.expressions = value.toString();
        roles << PlotExpressionsRole << SummaryRole;
        markCustom(field);
    } else if (field == QStringLiteral("title")) {
        c.plot.title = value.toString();
        roles << PlotTitleRole << SummaryRole;
        markCustom(field);
    } else if (field == QStringLiteral("xLabel")) {
        c.plot.xLabel = value.toString();
        roles << PlotXLabelRole;
        markCustom(field);
    } else if (field == QStringLiteral("yLabel")) {
        c.plot.yLabel = value.toString();
        roles << PlotYLabelRole;
        markCustom(field);
    } else if (field == QStringLiteral("zLabel")) {
        c.plot.zLabel = value.toString();
        roles << PlotZLabelRole;
        markCustom(field);
    } else if (field == QStringLiteral("xMin") || field == QStringLiteral("xMinExpr")) {
        setRangeBound(c.plot.xMin, c.plot.xMinExpr, PlotXMinRole, PlotXMinExprRole);
    } else if (field == QStringLiteral("xMax") || field == QStringLiteral("xMaxExpr")) {
        setRangeBound(c.plot.xMax, c.plot.xMaxExpr, PlotXMaxRole, PlotXMaxExprRole);
    } else if (field == QStringLiteral("yMin") || field == QStringLiteral("yMinExpr")) {
        setRangeBound(c.plot.yMin, c.plot.yMinExpr, PlotYMinRole, PlotYMinExprRole);
    } else if (field == QStringLiteral("yMax") || field == QStringLiteral("yMaxExpr")) {
        setRangeBound(c.plot.yMax, c.plot.yMaxExpr, PlotYMaxRole, PlotYMaxExprRole);
    } else if (field == QStringLiteral("tMin") || field == QStringLiteral("tMinExpr")) {
        setRangeBound(c.plot.tMin, c.plot.tMinExpr, PlotTMinRole, PlotTMinExprRole);
    } else if (field == QStringLiteral("tMax") || field == QStringLiteral("tMaxExpr")) {
        setRangeBound(c.plot.tMax, c.plot.tMaxExpr, PlotTMaxRole, PlotTMaxExprRole);
    } else if (field == QStringLiteral("autoX")) {
        c.plot.autoX = value.toBool();
        roles << PlotAutoXRole;
        markCustom(QStringLiteral("xRange"));
    } else if (field == QStringLiteral("autoY")) {
        c.plot.autoY = value.toBool();
        roles << PlotAutoYRole;
        markCustom(QStringLiteral("yRange"));
    } else if (field == QStringLiteral("showGrid")) {
        c.plot.showGrid = value.toBool();
        roles << PlotShowGridRole;
        markCustom(field);
    } else if (field == QStringLiteral("showLegend")) {
        c.plot.showLegend = value.toBool();
        roles << PlotShowLegendRole;
        markCustom(field);
    } else if (field == QStringLiteral("samples")) {
        c.plot.samples = std::clamp(value.toInt(), 30, 20000);
        roles << PlotSamplesRole;
        markCustom(field);
    } else if (field == QStringLiteral("viewRotX")) {
        c.plot.viewRotX = std::clamp(value.toDouble(), 0.0, 180.0);
        roles << PlotViewRotXRole;
        markCustom(QStringLiteral("viewRot"));
    } else if (field == QStringLiteral("viewRotZ")) {
        c.plot.viewRotZ = value.toDouble();
        roles << PlotViewRotZRole;
        markCustom(QStringLiteral("viewRot"));
    } else if (field == QStringLiteral("width")) {
        const int w = value.toInt();
        c.plot.width = (w <= 0) ? 0 : std::clamp(w, 200, 3000);
        roles << PlotWidthRole;
        markCustom(QStringLiteral("size"));
    } else if (field == QStringLiteral("height")) {
        const int h = value.toInt();
        c.plot.height = (h <= 0) ? 0 : std::clamp(h, 160, 2400);
        roles << PlotHeightRole;
        markCustom(QStringLiteral("size"));
    } else if (field == QStringLiteral("style")) {
        const QString s = value.toString();
        if (s == QStringLiteral("breeze_light")
            || s == QStringLiteral("breeze_dark")
            || s == QStringLiteral("breeze")
            || s == QStringLiteral("gnuplot")
            || s == QStringLiteral("auto")) {
            c.plot.style = s;
            roles << PlotStyleRole;
            markCustom(field);
        }
    } else if (field == QStringLiteral("exportStyle")) {
        const QString s = value.toString();
        if (s == QStringLiteral("breeze_light")
            || s == QStringLiteral("breeze_dark")
            || s == QStringLiteral("breeze")
            || s == QStringLiteral("gnuplot")
            || s == QStringLiteral("auto")) {
            c.plot.exportStyle = s;
            roles << PlotExportStyleRole;
            markCustom(field);
        }
    } else if (field == QStringLiteral("rawScript")) {
        c.plot.rawScript = value.toString();
        roles << PlotRawScriptRole;
    } else if (field == QStringLiteral("boundAutoUpdate")) {
        c.boundAutoUpdate = value.toBool();
        roles << BoundAutoUpdateRole;
    } else if (field == QStringLiteral("collapsed")) {
        c.plotCollapsed = value.toBool();
        roles << PlotCollapsedRole;
    }
    if (rolesOut) {
        *rolesOut = roles;
    }
    if (roles.isEmpty()) {
        return false;
    }
    return (c.plot != prevPlot)
        || (c.plotCustomFields != prevCustom)
        || (c.boundAutoUpdate != prevAutoUpdate)
        || (c.plotCollapsed != prevCollapsed);
}

bool CellModel::applyPlotFieldDirect(int row, const QString &field, const QVariant &value)
{
    if (row < 0 || row >= m_cells.size()) {
        return false;
    }
    QVector<int> roles;
    const bool changed = applyPlotFieldToCell(m_cells[row], field, value, &roles);
    if (!roles.isEmpty()) {
        notifyCellChanged(row, roles);
        if (changed) {
            if (field == QStringLiteral("collapsed")) {
                Q_EMIT nonUndoableStateChanged();
            } else {
                Q_EMIT cellsModified();
            }
        }
    }
    return changed;
}
