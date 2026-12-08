#include "CellModel.h"

#include <QUuid>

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
    case PlotAutoYRole: return c.plot.autoY;
    case PlotShowGridRole: return c.plot.showGrid;
    case PlotShowLegendRole: return c.plot.showLegend;
    case PlotSamplesRole: return c.plot.samples;
    case PlotViewRotXRole: return c.plot.viewRotX;
    case PlotViewRotZRole: return c.plot.viewRotZ;
    case PlotRawScriptRole: return c.plot.rawScript;
    case PlotSvgPathRole: return c.plotSvgPath;
    case PlotGeneratedScriptRole: return c.plotGeneratedScript;
    case PlotErrorRole: return c.plotError;
    case PlotBusyRole: return c.plotBusy;
    case PlotRevisionRole: return c.plotRevision;
    case EditingRole: return c.editing;
    case SummaryRole: {
        QString s;
        if (c.type == CellType::Plot) {
            s = !c.plot.title.trimmed().isEmpty()
                    ? c.plot.title.trimmed()
                    : (c.plot.mode == QStringLiteral("script") ? QStringLiteral("Custom Gnuplot") : c.plot.expressions.trimmed());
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
            return c.type == CellType::Math ? QStringLiteral("Empty Math Cell")
                 : c.type == CellType::Plot ? QStringLiteral("Plot Cell")
                                            : QStringLiteral("Markdown Note");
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
    case InputRole:
        if (c.input == value.toString()) return false;
        c.input = value.toString();
        Q_EMIT dataChanged(index, index, {InputRole, SummaryRole});
        Q_EMIT cellsModified();
        return true;
    case OutputViewModeRole:
        if (c.outputViewMode == value.toString()) return false;
        c.outputViewMode = value.toString();
        Q_EMIT dataChanged(index, index, {OutputViewModeRole});
        return true;
    case EditingRole:
        if (c.editing == value.toBool()) return false;
        c.editing = value.toBool();
        Q_EMIT dataChanged(index, index, {EditingRole});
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
        {PlotAutoYRole, "plotAutoY"},
        {PlotShowGridRole, "plotShowGrid"},
        {PlotShowLegendRole, "plotShowLegend"},
        {PlotSamplesRole, "plotSamples"},
        {PlotViewRotXRole, "plotViewRotX"},
        {PlotViewRotZRole, "plotViewRotZ"},
        {PlotRawScriptRole, "plotRawScript"},
        {PlotSvgPathRole, "plotSvgPath"},
        {PlotGeneratedScriptRole, "plotGeneratedScript"},
        {PlotErrorRole, "plotError"},
        {PlotBusyRole, "plotBusy"},
        {PlotRevisionRole, "plotRevision"},
        {EditingRole, "cellEditing"},
        {SummaryRole, "cellSummary"},
    };
}

const QVector<NotebookCell> &CellModel::cells() const { return m_cells; }

void CellModel::setCells(QVector<NotebookCell> cells)
{
    beginResetModel();
    m_cells = std::move(cells);
    for (auto &c : m_cells) {
        if (c.id.isEmpty()) {
            c.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        }
    }
    endResetModel();
    Q_EMIT countChanged();
}

int CellModel::indexOfId(const QString &id) const
{
    for (int i = 0; i < m_cells.size(); ++i) {
        if (m_cells.at(i).id == id) {
            return i;
        }
    }
    return -1;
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

QString CellModel::addCell(CellType type, int insertRow, const QString &defaultOutputView)
{
    if (insertRow < 0 || insertRow > m_cells.size()) {
        insertRow = m_cells.size();
    }
    NotebookCell cell;
    cell.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    cell.type = type;
    cell.outputViewMode = defaultOutputView;
    if (type == CellType::Markdown) {
        cell.editing = true;
        cell.input = QStringLiteral("### Section Notes\nWrite your derivations or commentary here.");
    } else if (type == CellType::Plot) {
        cell.plot.mode = QStringLiteral("plot2d");
        cell.plot.expressions = QStringLiteral("sin(x), cos(x)");
        cell.plot.title = QStringLiteral("Trigonometric Waves");
        cell.plot.rawScript = QStringLiteral("set title \"Custom Gnuplot\"\nset grid\nplot [-10:10] sin(x)/x with lines lw 2 title \"sinc(x)\"");
    }

    beginInsertRows(QModelIndex(), insertRow, insertRow);
    m_cells.insert(insertRow, std::move(cell));
    endInsertRows();
    Q_EMIT countChanged();
    Q_EMIT cellsModified();
    return m_cells.at(insertRow).id;
}

bool CellModel::removeCell(int row)
{
    if (row < 0 || row >= m_cells.size()) {
        return false;
    }
    beginRemoveRows(QModelIndex(), row, row);
    m_cells.removeAt(row);
    endRemoveRows();
    Q_EMIT countChanged();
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
    endMoveRows();
    Q_EMIT cellsModified();
    return true;
}

void CellModel::notifyCellChanged(int row, const QVector<int> &roles)
{
    if (row < 0 || row >= m_cells.size()) {
        return;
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

void CellModel::updatePlotField(int row, const QString &field, const QVariant &value)
{
    if (row < 0 || row >= m_cells.size()) {
        return;
    }
    NotebookCell &c = m_cells[row];
    QVector<int> roles;
    if (field == QStringLiteral("mode")) {
        c.plot.mode = value.toString();
        roles << PlotModeRole << SummaryRole;
    } else if (field == QStringLiteral("expressions")) {
        c.plot.expressions = value.toString();
        roles << PlotExpressionsRole << SummaryRole;
    } else if (field == QStringLiteral("title")) {
        c.plot.title = value.toString();
        roles << PlotTitleRole << SummaryRole;
    } else if (field == QStringLiteral("xLabel")) {
        c.plot.xLabel = value.toString();
        roles << PlotXLabelRole;
    } else if (field == QStringLiteral("yLabel")) {
        c.plot.yLabel = value.toString();
        roles << PlotYLabelRole;
    } else if (field == QStringLiteral("zLabel")) {
        c.plot.zLabel = value.toString();
        roles << PlotZLabelRole;
    } else if (field == QStringLiteral("xMin")) {
        c.plot.xMin = value.toDouble();
        roles << PlotXMinRole;
    } else if (field == QStringLiteral("xMax")) {
        c.plot.xMax = value.toDouble();
        roles << PlotXMaxRole;
    } else if (field == QStringLiteral("yMin")) {
        c.plot.yMin = value.toDouble();
        roles << PlotYMinRole;
    } else if (field == QStringLiteral("yMax")) {
        c.plot.yMax = value.toDouble();
        roles << PlotYMaxRole;
    } else if (field == QStringLiteral("tMin")) {
        c.plot.tMin = value.toDouble();
        roles << PlotTMinRole;
    } else if (field == QStringLiteral("tMax")) {
        c.plot.tMax = value.toDouble();
        roles << PlotTMaxRole;
    } else if (field == QStringLiteral("autoY")) {
        c.plot.autoY = value.toBool();
        roles << PlotAutoYRole;
    } else if (field == QStringLiteral("showGrid")) {
        c.plot.showGrid = value.toBool();
        roles << PlotShowGridRole;
    } else if (field == QStringLiteral("showLegend")) {
        c.plot.showLegend = value.toBool();
        roles << PlotShowLegendRole;
    } else if (field == QStringLiteral("samples")) {
        c.plot.samples = std::clamp(value.toInt(), 30, 5000);
        roles << PlotSamplesRole;
    } else if (field == QStringLiteral("viewRotX")) {
        c.plot.viewRotX = value.toDouble();
        roles << PlotViewRotXRole;
    } else if (field == QStringLiteral("viewRotZ")) {
        c.plot.viewRotZ = value.toDouble();
        roles << PlotViewRotZRole;
    } else if (field == QStringLiteral("rawScript")) {
        c.plot.rawScript = value.toString();
        roles << PlotRawScriptRole;
    }
    if (!roles.isEmpty()) {
        notifyCellChanged(row, roles);
        Q_EMIT cellsModified();
    }
}
