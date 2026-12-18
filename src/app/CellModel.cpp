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
    static constexpr const char *kNames[] = {"math", "plot", "markdown", "latex", "image", "lua"};
    const int idx = static_cast<int>(type);
    return (idx >= 0 && idx < static_cast<int>(std::size(kNames))) ? QString::fromLatin1(kNames[idx]) : QStringLiteral("math");
}

bool isValidPlotStyle(const QString &s)
{
    return s == QStringLiteral("breeze_light") || s == QStringLiteral("breeze_dark")
        || s == QStringLiteral("breeze") || s == QStringLiteral("gnuplot")
        || s == QStringLiteral("auto");
}

void detachBoundPlot(NotebookCell &cell)
{
    cell.boundMathCellId.clear();
    if (!cell.boundPlotScript.isEmpty() && cell.plot.rawScript.trimmed().isEmpty()) {
        cell.plot.rawScript = cell.boundPlotScript;
    }
    if (cell.plot.expressions.trimmed().isEmpty() && !cell.plot.rawScript.trimmed().isEmpty()) {
        cell.plot.mode = QStringLiteral("script");
    }
}

struct CellRoleDesc {
    int role;
    const char *name;
    QVariant (*get)(const CellModel *, const NotebookCell &);
};

QVariant roleSummary(const CellModel *, const NotebookCell &c)
{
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
        if (const auto caption = firstLine(c.image.caption); !caption.isEmpty()) s = caption.left(42).toString();
        else if (!c.image.filePath.trimmed().isEmpty()) s = QFileInfo(c.image.filePath).fileName();
    } else {
        auto line = firstLine(c.input);
        if (c.type == CellType::Markdown) {
            while (line.startsWith(u'#')) line = line.sliced(1);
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

QVariant roleLuaDiagnostics(const CellModel *, const NotebookCell &c)
{
    // A list of maps keeps QML free of C++ metatype registration.
    QVariantList diagnostics;
    diagnostics.reserve(c.luaDiagnostics.size());
    for (const LuaDiagnostic &d : c.luaDiagnostics) {
        diagnostics.append(QVariantMap{
            {QStringLiteral("line"), d.line},
            {QStringLiteral("column"), d.column},
            {QStringLiteral("message"), d.message},
        });
    }
    return diagnostics;
}

const QVector<CellRoleDesc> &cellRoleTable()
{
    static const QVector<CellRoleDesc> table = {
        {CellModel::IdRole, "cellId", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.id; }},
        {CellModel::TypeRole, "cellType", [](const CellModel *, const NotebookCell &c) -> QVariant { return static_cast<int>(c.type); }},
        {CellModel::TypeNameRole, "cellTypeName", nullptr},
        {CellModel::InputRole, "cellInput", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.input; }},
        {CellModel::ExecutionCountRole, "executionCount", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.executionCount; }},
        {CellModel::BusyRole, "cellBusy", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.busy; }},
        {CellModel::OutputLatexRole, "outputLatex", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.outputLatex; }},
        {CellModel::OutputLinearRole, "outputLinear", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.outputLinear; }},
        {CellModel::Output2DRole, "output2D", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.output2D; }},
        {CellModel::ErrorMessageRole, "errorMessage", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.errorMessage; }},
        {CellModel::OutputViewModeRole, "outputViewMode", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.outputViewMode; }},
        {CellModel::CapturedPlotScriptRole, "capturedPlotScript", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.capturedPlotScript; }},
        {CellModel::CapturedPlotGeneratedScriptRole, "capturedPlotGeneratedScript", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.capturedPlotGeneratedScript; }},
        {CellModel::CapturedPlotSvgPathRole, "capturedPlotSvgPath", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.capturedPlotSvgPath; }},
        {CellModel::CapturedPlotErrorRole, "capturedPlotError", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.capturedPlotError; }},
        {CellModel::CapturedPlotRevisionRole, "capturedPlotRevision", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.capturedPlotRevision; }},
        {CellModel::PlotModeRole, "plotMode", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.mode; }},
        {CellModel::PlotExpressionsRole, "plotExpressions", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.expressions; }},
        {CellModel::PlotTitleRole, "plotTitle", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.title; }},
        {CellModel::PlotXLabelRole, "plotXLabel", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.xLabel; }},
        {CellModel::PlotYLabelRole, "plotYLabel", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.yLabel; }},
        {CellModel::PlotZLabelRole, "plotZLabel", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.zLabel; }},
        {CellModel::PlotXMinRole, "plotXMin", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.xMin; }},
        {CellModel::PlotXMaxRole, "plotXMax", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.xMax; }},
        {CellModel::PlotYMinRole, "plotYMin", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.yMin; }},
        {CellModel::PlotYMaxRole, "plotYMax", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.yMax; }},
        {CellModel::PlotTMinRole, "plotTMin", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.tMin; }},
        {CellModel::PlotTMaxRole, "plotTMax", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.tMax; }},
        {CellModel::PlotXMinExprRole, "plotXMinExpr", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.xMinExpr; }},
        {CellModel::PlotXMaxExprRole, "plotXMaxExpr", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.xMaxExpr; }},
        {CellModel::PlotYMinExprRole, "plotYMinExpr", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.yMinExpr; }},
        {CellModel::PlotYMaxExprRole, "plotYMaxExpr", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.yMaxExpr; }},
        {CellModel::PlotTMinExprRole, "plotTMinExpr", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.tMinExpr; }},
        {CellModel::PlotTMaxExprRole, "plotTMaxExpr", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.tMaxExpr; }},
        {CellModel::PlotAutoXRole, "plotAutoX", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.autoX; }},
        {CellModel::PlotAutoYRole, "plotAutoY", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.autoY; }},
        {CellModel::PlotShowGridRole, "plotShowGrid", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.showGrid; }},
        {CellModel::PlotShowLegendRole, "plotShowLegend", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.showLegend; }},
        {CellModel::PlotSamplesRole, "plotSamples", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.samples; }},
        {CellModel::PlotViewRotXRole, "plotViewRotX", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.viewRotX; }},
        {CellModel::PlotViewRotZRole, "plotViewRotZ", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.viewRotZ; }},
        {CellModel::PlotWidthRole, "plotWidth", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.width; }},
        {CellModel::PlotHeightRole, "plotHeight", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.height; }},
        {CellModel::PlotStyleRole, "plotStyle", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.style; }},
        {CellModel::PlotExportStyleRole, "plotExportStyle", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.exportStyle; }},
        {CellModel::PlotRawScriptRole, "plotRawScript", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plot.rawScript; }},
        {CellModel::PlotSvgPathRole, "plotSvgPath", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plotSvgPath; }},
        {CellModel::PlotGeneratedScriptRole, "plotGeneratedScript", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plotGeneratedScript; }},
        {CellModel::PlotErrorRole, "plotError", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plotError; }},
        {CellModel::PlotBusyRole, "plotBusy", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plotBusy; }},
        {CellModel::PlotRevisionRole, "plotRevision", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plotRevision; }},
        {CellModel::PlotCollapsedRole, "plotCollapsed", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.plotCollapsed; }},
        {CellModel::BoundMathCellIdRole, "boundMathCellId", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.boundMathCellId; }},
        {CellModel::BoundAutoUpdateRole, "boundAutoUpdate", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.boundAutoUpdate; }},
        {CellModel::BoundPlotScriptRole, "boundPlotScript", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.boundPlotScript; }},
        {CellModel::LinkedPlotCellIdRole, "linkedPlotCellId", nullptr},
        {CellModel::EditingRole, "cellEditing", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.editing; }},
        {CellModel::LatexSvgPathRole, "latexSvgPath", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.latexSvgPath; }},
        {CellModel::LatexErrorRole, "latexError", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.latexError; }},
        {CellModel::LatexBusyRole, "latexBusy", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.latexBusy; }},
        {CellModel::LatexRevisionRole, "latexRevision", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.latexRevision; }},
        {CellModel::LatexFallbackRole, "latexFallback", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.latexFallback; }},
        {CellModel::ImageEmbeddedRole, "imageEmbedded", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.image.embedded; }},
        {CellModel::ImageMimeTypeRole, "imageMimeType", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.image.mimeType; }},
        {CellModel::ImageFilePathRole, "imageFilePath", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.image.filePath; }},
        {CellModel::ImageCaptionRole, "imageCaption", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.image.caption; }},
        {CellModel::ImageWidthPercentRole, "imageWidthPercent", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.image.widthPercent; }},
        {CellModel::ImageAlignmentRole, "imageAlignment", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.image.alignment; }},
        {CellModel::ImagePreviewPathRole, "imagePreviewPath", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.imagePreviewPath; }},
        {CellModel::ImageErrorRole, "imageError", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.imageError; }},
        {CellModel::ImageRevisionRole, "imageRevision", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.imageRevision; }},
        {CellModel::ImageNaturalWidthRole, "imageNaturalWidth", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.imageNaturalWidth; }},
        {CellModel::ImageNaturalHeightRole, "imageNaturalHeight", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.imageNaturalHeight; }},
        {CellModel::ImageByteSizeRole, "imageByteSize", [](const CellModel *, const NotebookCell &c) -> QVariant { return static_cast<qint64>(c.image.data.size()); }},
        {CellModel::ImageHasContentRole, "imageHasContent", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.image.embedded ? !c.image.data.isEmpty() : !c.image.filePath.trimmed().isEmpty(); }},
        {CellModel::CollapsedRole, "cellCollapsed", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.collapsed; }},
        {CellModel::TitleRole, "cellTitle", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.title; }},
        {CellModel::SummaryRole, "cellSummary", roleSummary},
        {CellModel::OutdatedRole, "outdated", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.outdated; }},
        {CellModel::LuaOutputRole, "luaOutput", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.luaOutput; }},
        {CellModel::LuaHasValueRole, "luaHasValue", [](const CellModel *, const NotebookCell &c) -> QVariant { return c.luaHasValue; }},
        {CellModel::LuaDiagnosticsRole, "luaDiagnostics", roleLuaDiagnostics},
    };
    return table;
}

QVariant CellModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_cells.size()) return {};
    const NotebookCell &c = m_cells.at(index.row());
    if (role == TypeNameRole) return cellTypeToString(c.type);
    if (role == LinkedPlotCellIdRole) {
        if (c.type != CellType::Math) return QString();
        if (m_linkedPlotResolver) return m_linkedPlotResolver(c.id);
        const int boundRow = findBoundPlotRow(c.id);
        return boundRow >= 0 ? m_cells.at(boundRow).id : QString();
    }
    static const QVector<const CellRoleDesc *> byOffset = [] {
        const auto &table = cellRoleTable();
        int maxRole = IdRole;
        for (const CellRoleDesc &d : table) maxRole = std::max(maxRole, d.role);
        QVector<const CellRoleDesc *> vec(maxRole - IdRole + 1, nullptr);
        for (const CellRoleDesc &d : table) vec[d.role - IdRole] = &d;
        return vec;
    }();
    const int offset = role - IdRole;
    if (offset < 0 || offset >= byOffset.size()) return {};
    const CellRoleDesc *d = byOffset.at(offset);
    return (d && d->get) ? d->get(this, c) : QVariant{};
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
    static const QHash<int, QByteArray> names = [] {
        QHash<int, QByteArray> map;
        const auto &table = cellRoleTable();
        map.reserve(table.size());
        for (const CellRoleDesc &d : table) {
            map.insert(d.role, QByteArray(d.name));
        }
        return map;
    }();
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
    if (row < 0 || row >= m_cells.size()) return false;
    const QString removedId = m_cells.at(row).id;
    takeCellCore(row, false);
    for (int i = findBoundPlotRow(removedId); i >= 0 && i < m_cells.size(); ++i) {
        if (m_cells.at(i).type == CellType::Plot && m_cells.at(i).boundMathCellId == removedId) {
            detachBoundPlot(m_cells[i]);
            notifyCellChanged(i, {BoundMathCellIdRole, PlotModeRole, PlotRawScriptRole});
        }
    }
    Q_EMIT cellsModified();
    return true;
}

std::optional<NotebookCell> CellModel::takeCell(int row)
{
    return takeCellCore(row, true);
}

std::optional<NotebookCell> CellModel::takeCellCore(int row, bool emitModified)
{
    if (row < 0 || row >= m_cells.size()) return std::nullopt;
    const QString removedBoundMathId = m_cells.at(row).boundMathCellId;

    beginRemoveRows(QModelIndex(), row, row);
    NotebookCell cell = std::move(m_cells[row]);
    m_cells.removeAt(row);
    rebuildIndices();
    endRemoveRows();
    Q_EMIT countChanged();

    if (!removedBoundMathId.isEmpty()) {
        if (const int mathRow = indexOfId(removedBoundMathId); mathRow >= 0) {
            notifyCellChanged(mathRow, {LinkedPlotCellIdRole});
        }
    }
    if (emitModified) Q_EMIT cellsModified();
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
    auto setStr = [&](QString &target, int role, bool summary = false) {
        target = value.toString();
        roles << role;
        if (summary) roles << SummaryRole;
        markCustom(field);
    };
    auto setBool = [&](bool &target, int role, const QString &customKey) {
        target = value.toBool();
        roles << role;
        markCustom(customKey);
    };
    if (field == QStringLiteral("mode")) setStr(c.plot.mode, PlotModeRole, true);
    else if (field == QStringLiteral("expressions")) setStr(c.plot.expressions, PlotExpressionsRole, true);
    else if (field == QStringLiteral("title")) setStr(c.plot.title, PlotTitleRole, true);
    else if (field == QStringLiteral("xLabel")) setStr(c.plot.xLabel, PlotXLabelRole);
    else if (field == QStringLiteral("yLabel")) setStr(c.plot.yLabel, PlotYLabelRole);
    else if (field == QStringLiteral("zLabel")) setStr(c.plot.zLabel, PlotZLabelRole);
    else if (field == QStringLiteral("xMin") || field == QStringLiteral("xMinExpr")) setRangeBound(c.plot.xMin, c.plot.xMinExpr, PlotXMinRole, PlotXMinExprRole);
    else if (field == QStringLiteral("xMax") || field == QStringLiteral("xMaxExpr")) setRangeBound(c.plot.xMax, c.plot.xMaxExpr, PlotXMaxRole, PlotXMaxExprRole);
    else if (field == QStringLiteral("yMin") || field == QStringLiteral("yMinExpr")) setRangeBound(c.plot.yMin, c.plot.yMinExpr, PlotYMinRole, PlotYMinExprRole);
    else if (field == QStringLiteral("yMax") || field == QStringLiteral("yMaxExpr")) setRangeBound(c.plot.yMax, c.plot.yMaxExpr, PlotYMaxRole, PlotYMaxExprRole);
    else if (field == QStringLiteral("tMin") || field == QStringLiteral("tMinExpr")) setRangeBound(c.plot.tMin, c.plot.tMinExpr, PlotTMinRole, PlotTMinExprRole);
    else if (field == QStringLiteral("tMax") || field == QStringLiteral("tMaxExpr")) setRangeBound(c.plot.tMax, c.plot.tMaxExpr, PlotTMaxRole, PlotTMaxExprRole);
    else if (field == QStringLiteral("autoX")) setBool(c.plot.autoX, PlotAutoXRole, QStringLiteral("xRange"));
    else if (field == QStringLiteral("autoY")) setBool(c.plot.autoY, PlotAutoYRole, QStringLiteral("yRange"));
    else if (field == QStringLiteral("showGrid")) setBool(c.plot.showGrid, PlotShowGridRole, field);
    else if (field == QStringLiteral("showLegend")) setBool(c.plot.showLegend, PlotShowLegendRole, field);
    else if (field == QStringLiteral("samples")) {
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
    } else if (field == QStringLiteral("style") || field == QStringLiteral("exportStyle")) {
        const QString s = value.toString();
        if (isValidPlotStyle(s)) {
            const bool isExport = (field == QStringLiteral("exportStyle"));
            (isExport ? c.plot.exportStyle : c.plot.style) = s;
            roles << (isExport ? PlotExportStyleRole : PlotStyleRole);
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
