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
    case SummaryRole: {
        QString s;
        if (c.type == CellType::Plot) {
            s = !c.plot.title.trimmed().isEmpty()
                    ? c.plot.title.trimmed()
                    : (c.plot.mode == QStringLiteral("script") ? i18n("Custom Gnuplot") : c.plot.expressions.trimmed());
        } else if (c.type == CellType::Image) {
            if (!c.image.caption.trimmed().isEmpty()) {
                s = c.image.caption.trimmed().section(QLatin1Char('\n'), 0, 0);
            } else if (!c.image.filePath.trimmed().isEmpty()) {
                s = QFileInfo(c.image.filePath).fileName();
            }
        } else {
            s = c.input.trimmed().section(QLatin1Char('\n'), 0, 0);
            if (c.type == CellType::Markdown) {
                while (s.startsWith(QLatin1Char('#'))) {
                    s.remove(0, 1);
                }
                s = s.trimmed();
            }
        }
        if (s.isEmpty()) {
            return c.type == CellType::Math ? i18n("Empty Math Cell")
                 : c.type == CellType::Plot ? i18n("Plot Cell")
                 : c.type == CellType::Latex ? i18n("LaTeX Cell")
                 : c.type == CellType::Image ? i18n("Image Cell")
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
    default:
        return false;
    }
}

QHash<int, QByteArray> CellModel::roleNames() const
{
    return {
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
        {SummaryRole, "cellSummary"},
    };
}

const QVector<NotebookCell> &CellModel::cells() const { return m_cells; }

void CellModel::rebuildIndices()
{
    m_idToRow.clear();
    m_boundMathIdToPlotRow.clear();
    m_idToRow.reserve(m_cells.size());
    for (int i = 0; i < m_cells.size(); ++i) {
        const NotebookCell &c = m_cells.at(i);
        if (!c.id.isEmpty()) {
            m_idToRow.insert(c.id, i);
        }
        if (c.type == CellType::Plot
            && !c.boundMathCellId.isEmpty()
            && !m_boundMathIdToPlotRow.contains(c.boundMathCellId)) {
            m_boundMathIdToPlotRow.insert(c.boundMathCellId, i);
        }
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
    rebuildIndices();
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
    for (int i = 0; i < m_cells.size(); ++i) {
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
    if (roles.isEmpty() || roles.contains(IdRole) || roles.contains(BoundMathCellIdRole)) {
        rebuildIndices();
    }
    const QModelIndex idx = index(row);
    Q_EMIT dataChanged(idx, idx, roles);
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

void CellModel::setUndoHandlers(InputEditHandler onInputEdit, PlotFieldEditHandler onPlotFieldEdit)
{
    m_inputEditHandler = std::move(onInputEdit);
    m_plotFieldEditHandler = std::move(onPlotFieldEdit);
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
    const QModelIndex idx = index(row);
    Q_EMIT dataChanged(idx, idx, {InputRole, SummaryRole});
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
    notifyCellChanged(row, {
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
        BoundAutoUpdateRole, SummaryRole,
    });
    Q_EMIT cellsModified();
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
    } else if (field == QStringLiteral("xMin")) {
        c.plot.xMin = value.toDouble();
        c.plot.xMinExpr.clear();
        c.plot.autoX = false;
        roles << PlotXMinRole << PlotXMinExprRole << PlotAutoXRole;
        markCustom(QStringLiteral("xRange"));
    } else if (field == QStringLiteral("xMax")) {
        c.plot.xMax = value.toDouble();
        c.plot.xMaxExpr.clear();
        c.plot.autoX = false;
        roles << PlotXMaxRole << PlotXMaxExprRole << PlotAutoXRole;
        markCustom(QStringLiteral("xRange"));
    } else if (field == QStringLiteral("yMin")) {
        c.plot.yMin = value.toDouble();
        c.plot.yMinExpr.clear();
        roles << PlotYMinRole << PlotYMinExprRole;
        markCustom(QStringLiteral("yRange"));
    } else if (field == QStringLiteral("yMax")) {
        c.plot.yMax = value.toDouble();
        c.plot.yMaxExpr.clear();
        roles << PlotYMaxRole << PlotYMaxExprRole;
        markCustom(QStringLiteral("yRange"));
    } else if (field == QStringLiteral("tMin")) {
        c.plot.tMin = value.toDouble();
        c.plot.tMinExpr.clear();
        roles << PlotTMinRole << PlotTMinExprRole;
        markCustom(QStringLiteral("tRange"));
    } else if (field == QStringLiteral("tMax")) {
        c.plot.tMax = value.toDouble();
        c.plot.tMaxExpr.clear();
        roles << PlotTMaxRole << PlotTMaxExprRole;
        markCustom(QStringLiteral("tRange"));
    } else if (field == QStringLiteral("xMinExpr") || field == QStringLiteral("xMaxExpr")
               || field == QStringLiteral("yMinExpr") || field == QStringLiteral("yMaxExpr")
               || field == QStringLiteral("tMinExpr") || field == QStringLiteral("tMaxExpr")) {
        const QString trimmed = value.toString().trimmed();
        bool ok = false;
        const double num = trimmed.toDouble(&ok);
        const bool isPlainNum = ok && std::isfinite(num);
        if (field == QStringLiteral("xMinExpr")) {
            if (isPlainNum) {
                c.plot.xMin = num;
                c.plot.xMinExpr.clear();
            } else {
                c.plot.xMinExpr = trimmed;
            }
            c.plot.autoX = false;
            roles << PlotXMinRole << PlotXMinExprRole << PlotAutoXRole;
            markCustom(QStringLiteral("xRange"));
        } else if (field == QStringLiteral("xMaxExpr")) {
            if (isPlainNum) {
                c.plot.xMax = num;
                c.plot.xMaxExpr.clear();
            } else {
                c.plot.xMaxExpr = trimmed;
            }
            c.plot.autoX = false;
            roles << PlotXMaxRole << PlotXMaxExprRole << PlotAutoXRole;
            markCustom(QStringLiteral("xRange"));
        } else if (field == QStringLiteral("yMinExpr")) {
            if (isPlainNum) {
                c.plot.yMin = num;
                c.plot.yMinExpr.clear();
            } else {
                c.plot.yMinExpr = trimmed;
            }
            roles << PlotYMinRole << PlotYMinExprRole;
            markCustom(QStringLiteral("yRange"));
        } else if (field == QStringLiteral("yMaxExpr")) {
            if (isPlainNum) {
                c.plot.yMax = num;
                c.plot.yMaxExpr.clear();
            } else {
                c.plot.yMaxExpr = trimmed;
            }
            roles << PlotYMaxRole << PlotYMaxExprRole;
            markCustom(QStringLiteral("yRange"));
        } else if (field == QStringLiteral("tMinExpr")) {
            if (isPlainNum) {
                c.plot.tMin = num;
                c.plot.tMinExpr.clear();
            } else {
                c.plot.tMinExpr = trimmed;
            }
            roles << PlotTMinRole << PlotTMinExprRole;
            markCustom(QStringLiteral("tRange"));
        } else if (field == QStringLiteral("tMaxExpr")) {
            if (isPlainNum) {
                c.plot.tMax = num;
                c.plot.tMaxExpr.clear();
            } else {
                c.plot.tMaxExpr = trimmed;
            }
            roles << PlotTMaxRole << PlotTMaxExprRole;
            markCustom(QStringLiteral("tRange"));
        }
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
