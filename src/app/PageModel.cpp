#include "PageModel.h"
#include "NotebookDocument.h"

PageModel::PageModel(NotebookDocument *doc, QObject *parent)
    : QAbstractListModel(parent)
    , m_doc(doc)
{
}

int PageModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid() || !m_doc) {
        return 0;
    }
    return m_doc->pageCount();
}

QVariant PageModel::data(const QModelIndex &index, int role) const
{
    if (!m_doc || !index.isValid() || index.row() < 0 || index.row() >= m_doc->pageCount()) {
        return {};
    }
    const NotebookPage *page = m_doc->pageAt(index.row());
    if (!page) {
        return {};
    }
    switch (role) {
    case Qt::DisplayRole:
    case TitleRole:
        return page->title;
    case IdRole:
        return page->id;
    case CellCountRole:
        return page->cells ? page->cells->rowCount() : 0;
    case ActiveRole:
        return index.row() == m_doc->activePageIndex();
    case OutlineCollapsedRole:
        return page->outlineCollapsed;
    case PageIndexRole:
        return index.row();
    }
    return {};
}

QHash<int, QByteArray> PageModel::roleNames() const
{
    static const QHash<int, QByteArray> names = {
        {IdRole, "pageId"},
        {TitleRole, "pageTitle"},
        {CellCountRole, "cellCount"},
        {ActiveRole, "isActive"},
        {OutlineCollapsedRole, "outlineCollapsed"},
        {PageIndexRole, "pageIndex"},
    };
    return names;
}

QVariantMap PageModel::getPageMap(int row) const
{
    QVariantMap map;
    const QModelIndex idx = index(row, 0);
    const auto names = roleNames();
    for (auto it = names.cbegin(); it != names.cend(); ++it) {
        map.insert(QString::fromUtf8(it.value()), data(idx, it.key()));
    }
    return map;
}

int PageModel::rowOfId(const QString &id) const
{
    if (!m_doc || id.isEmpty()) {
        return -1;
    }
    return m_doc->pageIndexOfId(id);
}

void PageModel::beginInsertPage(int index)
{
    beginInsertRows(QModelIndex(), index, index);
}

void PageModel::endInsertPage()
{
    endInsertRows();
    Q_EMIT countChanged();
}

void PageModel::beginRemovePage(int index)
{
    beginRemoveRows(QModelIndex(), index, index);
}

void PageModel::endRemovePage()
{
    endRemoveRows();
    Q_EMIT countChanged();
}

bool PageModel::beginMovePage(int fromIndex, int toIndex)
{
    if (!m_doc || fromIndex == toIndex || fromIndex < 0 || toIndex < 0
        || fromIndex >= m_doc->pageCount() || toIndex >= m_doc->pageCount()) {
        return false;
    }
    const int destination = toIndex > fromIndex ? toIndex + 1 : toIndex;
    return beginMoveRows(QModelIndex(), fromIndex, fromIndex, QModelIndex(), destination);
}

void PageModel::endMovePage()
{
    endMoveRows();
}

void PageModel::notifyPageChanged(int index, const QVector<int> &roles)
{
    if (!m_doc || index < 0 || index >= m_doc->pageCount()) {
        return;
    }
    const QModelIndex idx = this->index(index, 0);
    Q_EMIT dataChanged(idx, idx, roles);
}

void PageModel::notifyAllChanged()
{
    if (!m_doc || m_doc->pageCount() == 0) {
        return;
    }
    Q_EMIT dataChanged(index(0, 0), index(m_doc->pageCount() - 1, 0));
}

void PageModel::notifyReset(const std::function<void()> &mutate)
{
    beginResetModel();
    if (mutate) {
        mutate();
    }
    endResetModel();
    Q_EMIT countChanged();
}
