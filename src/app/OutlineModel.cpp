#include "OutlineModel.h"
#include "CellModel.h"
#include "NotebookDocument.h"

#include <QMetaObject>

OutlineModel::OutlineModel(NotebookDocument *doc, QObject *parent)
    : QAbstractListModel(parent)
    , m_doc(doc)
{
    rebuild();
}

int OutlineModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return m_entries.size();
}

QVariant OutlineModel::data(const QModelIndex &index, int role) const
{
    if (!m_doc || !index.isValid() || index.row() < 0 || index.row() >= m_entries.size()) {
        return {};
    }
    const Entry &entry = m_entries.at(index.row());
    const NotebookPage *page = m_doc->pageAt(entry.pageIndex);
    if (!page) {
        return {};
    }
    if (entry.isPage) {
        switch (role) {
        case Qt::DisplayRole:
        case PageTitleRole:
            return page->title;
        case IsPageRole:
            return true;
        case PageIdRole:
            return entry.pageId;
        case PageIndexRole:
            return entry.pageIndex;
        case PageActiveRole:
            return entry.pageIndex == m_doc->activePageIndex();
        case PageCollapsedRole:
            return page->outlineCollapsed;
        case PageCellCountRole:
            return page->cells ? page->cells->rowCount() : 0;
        default:
            return {};
        }
    }

    const NotebookCell *cell = page->cells ? page->cells->cellAt(entry.cellRow) : nullptr;
    if (!cell) {
        return {};
    }
    switch (role) {
    case IsPageRole:
        return false;
    case PageIdRole:
        return entry.pageId;
    case PageIndexRole:
        return entry.pageIndex;
    case CellIdRole:
        return entry.cellId;
    case CellRowRole:
        return entry.cellRow;
    case CellTypeRole:
        return static_cast<int>(cell->type);
    case CellSummaryRole:
        return page->cells->data(page->cells->index(entry.cellRow), CellModel::SummaryRole);
    case Qt::DisplayRole:
        return QStringLiteral("%1. %2").arg(entry.cellRow + 1).arg(
            page->cells->data(page->cells->index(entry.cellRow), CellModel::SummaryRole).toString());
    default:
        return {};
    }
}

QHash<int, QByteArray> OutlineModel::roleNames() const
{
    static const QHash<int, QByteArray> names = {
        {IsPageRole, "isPage"},
        {PageIdRole, "pageId"},
        {PageIndexRole, "pageIndex"},
        {PageTitleRole, "pageTitle"},
        {PageActiveRole, "pageActive"},
        {PageCollapsedRole, "pageCollapsed"},
        {PageCellCountRole, "pageCellCount"},
        {CellIdRole, "cellId"},
        {CellRowRole, "cellRow"},
        {CellTypeRole, "cellType"},
        {CellSummaryRole, "cellSummary"},
    };
    return names;
}

int OutlineModel::rowOfPage(const QString &pageId) const
{
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries.at(i).isPage && m_entries.at(i).pageId == pageId) {
            return i;
        }
    }
    return -1;
}

int OutlineModel::rowOfCell(const QString &cellId) const
{
    return entryRowForCell(cellId);
}

int OutlineModel::entryRowForCell(const QString &cellId) const
{
    for (int i = 0; i < m_entries.size(); ++i) {
        if (!m_entries.at(i).isPage && m_entries.at(i).cellId == cellId) {
            return i;
        }
    }
    return -1;
}

void OutlineModel::connectCellModels()
{
    for (const QMetaObject::Connection &connection : std::as_const(m_connections)) {
        QObject::disconnect(connection);
    }
    m_connections.clear();
    if (!m_doc) {
        return;
    }
    for (int pageIndex = 0; pageIndex < m_doc->pageCount(); ++pageIndex) {
        const NotebookPage *page = m_doc->pageAt(pageIndex);
        if (!page || !page->cells) {
            continue;
        }
        CellModel *model = page->cells.get();
        m_connections.append(connect(model, &QAbstractItemModel::dataChanged, this,
                                     [this, model](const QModelIndex &topLeft, const QModelIndex &bottomRight, const QVector<int> &) {
                                         if (!topLeft.isValid()) {
                                             return;
                                         }
                                         const int lastRow = bottomRight.isValid() ? bottomRight.row() : topLeft.row();
                                         for (int row = topLeft.row(); row <= lastRow; ++row) {
                                             if (const NotebookCell *cell = model->cellAt(row)) {
                                                 notifyCellRowChanged(cell->id);
                                             }
                                         }
                                     }));
        m_connections.append(connect(model, &QAbstractItemModel::rowsInserted, this,
                                     [this]() { rebuild(); }));
        m_connections.append(connect(model, &QAbstractItemModel::rowsRemoved, this,
                                     [this]() { rebuild(); }));
        m_connections.append(connect(model, &QAbstractItemModel::rowsMoved, this,
                                     [this]() { rebuild(); }));
        m_connections.append(connect(model, &QAbstractItemModel::modelReset, this,
                                     [this]() { rebuild(); }));
    }
}

void OutlineModel::rebuild()
{
    if (!m_doc) {
        return;
    }
    beginResetModel();
    m_entries.clear();
    for (int pageIndex = 0; pageIndex < m_doc->pageCount(); ++pageIndex) {
        const NotebookPage *page = m_doc->pageAt(pageIndex);
        if (!page) {
            continue;
        }
        Entry header;
        header.isPage = true;
        header.pageId = page->id;
        header.pageIndex = pageIndex;
        m_entries.append(header);
        if (page->outlineCollapsed || !page->cells) {
            continue;
        }
        for (int row = 0; row < page->cells->rowCount(); ++row) {
            const NotebookCell *cell = page->cells->cellAt(row);
            if (!cell) {
                continue;
            }
            Entry cellEntry;
            cellEntry.isPage = false;
            cellEntry.pageId = page->id;
            cellEntry.pageIndex = pageIndex;
            cellEntry.cellId = cell->id;
            cellEntry.cellRow = row;
            m_entries.append(cellEntry);
        }
    }
    endResetModel();
    connectCellModels();
    Q_EMIT countChanged();
}

void OutlineModel::notifyPageHeaderChanged(const QString &pageId)
{
    const int row = rowOfPage(pageId);
    if (row < 0) {
        return;
    }
    const QModelIndex idx = index(row, 0);
    Q_EMIT dataChanged(idx, idx);
}

void OutlineModel::notifyCellRowChanged(const QString &cellId)
{
    const int row = entryRowForCell(cellId);
    if (row < 0) {
        return;
    }
    const QModelIndex idx = index(row, 0);
    Q_EMIT dataChanged(idx, idx);
}
