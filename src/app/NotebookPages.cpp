#include "NotebookDocument.h"
#include "UndoCommands.h"

#include <KLocalizedString>
#include <QSortFilterProxyModel>
#include <algorithm>
#include <utility>

namespace {
// Keep the document's global row numbers (including all links, engine jobs and
// undo commands). Only the notebook ListView sees a page-local sequence.
class PageCells final : public QSortFilterProxyModel
{
public:
    explicit PageCells(CellModel *cells)
        : QSortFilterProxyModel(cells), m_cells(cells)
    {
        setSourceModel(cells);
        connect(cells, &CellModel::currentPageChanged, this, [this] {
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
            beginFilterChange();
            endFilterChange(Direction::Rows);
#else
            invalidateFilter();
#endif
        });
    }

private:
    bool filterAcceptsRow(int row, const QModelIndex &) const override
    {
        return row >= m_cells->pageStart() && row < m_cells->pageEnd();
    }
    CellModel *m_cells;
};

} // namespace

// Flatten only the visible tree for a virtualized ListView. Store one pair
// of offsets per page. Cell summaries come from the source model on demand.
class CellModel::OutlineModel final : public QAbstractListModel
{
    enum Role { Page = Qt::UserRole + 1, CellRow, Label, Type, Expanded, Count, Number };
    struct Offset {
        int header;
        int firstCell;
    };
public:
    explicit OutlineModel(CellModel *cells)
        : QAbstractListModel(cells), m_cells(cells)
    {
        rebuild();
        connect(cells, &CellModel::modelAboutToBeReset, this, [this] { beginResetModel(); });
        connect(cells, &CellModel::modelReset, this, [this] {
            rebuild();
            endResetModel();
        });
        connect(cells, &CellModel::rowsMoved, this, [this](const QModelIndex &, int from, int, const QModelIndex &, int dest) {
            changed(qMin(from, dest), qMax(from, dest - 1));
        });
        connect(cells, &CellModel::dataChanged, this, [this](const QModelIndex &first, const QModelIndex &last, const QList<int> &roles) {
            if (roles.isEmpty() || roles.contains(CellModel::SummaryRole) || roles.contains(CellModel::TypeRole))
                changed(first.row(), last.row());
        });
    }

    QHash<int, QByteArray> roleNames() const override
    {
        return {{Page, "pageIndex"}, {CellRow, "sourceRow"}, {Label, "entryTitle"},
                {Type, "cellType"}, {Expanded, "expanded"}, {Count, "cellCount"}, {Number, "cellNumber"}};
    }

    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : m_count; }
    int header(int page) const { return m_offsets.value(page, {-1, -1}).header; }

    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!index.isValid() || index.row() >= m_count) return {};
        const auto it = std::upper_bound(m_offsets.cbegin(), m_offsets.cend(), index.row(),
                                         [](int row, const Offset &o) { return row < o.header; }) - 1;
        const int page = it - m_offsets.cbegin();
        const auto &info = m_cells->pageLayout().entries.at(page);
        const int number = index.row() - it->header;
        const int row = number ? it->firstCell + number - 1 : -1;
        switch (role) {
        case Page: return page;
        case CellRow: return row;
        case Number: return number;
        case Count: return info.cellCount;
        case Expanded: return !info.collapsed;
        case Type: return number ? m_cells->index(row).data(CellModel::TypeRole) : QVariant(-1);
        case Qt::DisplayRole:
        case Label: return number ? m_cells->index(row).data(CellModel::SummaryRole) : info.title;
        default: return {};
        }
    }

    void beginChange(int page, int row, bool inserting)
    {
        if (m_cells->pageLayout().entries.at(page).collapsed) return;
        const auto &offset = m_offsets.at(page);
        const int at = offset.header + 1 + row - offset.firstCell;
        if (inserting) beginInsertRows({}, at, at);
        else beginRemoveRows({}, at, at);
    }

    void endChange(int page, bool inserting)
    {
        rebuild();
        if (!m_cells->pageLayout().entries.at(page).collapsed) {
            if (inserting) endInsertRows();
            else endRemoveRows();
        }
        // Later cells keep their titles and identities, but their absolute
        // source rows may have shifted, even when the edited page is closed.
        Q_EMIT dataChanged(index(header(page)), index(m_count - 1), {Count, Number, CellRow});
    }

    void updateHeader(int page)
    {
        const auto idx = index(header(page));
        Q_EMIT dataChanged(idx, idx);
    }

    void toggle(int page, NotebookPageInfo &info)
    {
        const int first = header(page) + 1;
        const int last = first + info.cellCount - 1;
        if (info.cellCount) {
            if (info.collapsed) beginInsertRows({}, first, last);
            else beginRemoveRows({}, first, last);
        }
        info.collapsed = !info.collapsed;
        rebuild();
        if (info.cellCount) {
            if (info.collapsed) endRemoveRows();
            else endInsertRows();
        }
        updateHeader(page);
    }

private:
    void rebuild()
    {
        m_count = 0;
        int offset = 0;
        m_offsets.clear();
        for (const auto &info : m_cells->pageLayout().entries) {
            m_offsets.append({m_count, offset});
            m_count += 1 + (info.collapsed ? 0 : info.cellCount);
            offset += info.cellCount;
        }
    }

    void changed(int first, int last)
    {
        const int page = m_cells->pageForRow(first);
        if (page < 0) return;
        const auto &offset = m_offsets.at(page);
        if (last < offset.firstCell + m_cells->pageSize(page)) {
            if (m_cells->pageLayout().entries.at(page).collapsed) return;
            const int delta = offset.header + 1 - offset.firstCell;
            Q_EMIT dataChanged(index(first + delta), index(last + delta));
        } else {
            Q_EMIT dataChanged(index(offset.header), index(m_count - 1));
        }
    }

    CellModel *m_cells;
    QVector<Offset> m_offsets;
    int m_count = 0;
};

namespace {
class PageCommand final : public QUndoCommand
{
public:
    PageCommand(const QString &label, std::function<void()> redo, std::function<void()> undo)
        : QUndoCommand(label), m_redo(std::move(redo)), m_undo(std::move(undo)) {}
    void redo() override { m_redo(); }
    void undo() override { m_undo(); }
private:
    std::function<void()> m_redo;
    std::function<void()> m_undo;
};
} // namespace

void CellModel::initPages()
{
    resetPages({});
    m_pageCells = new PageCells(this);
    m_outline = new OutlineModel(this);
}

void CellModel::resetPages(NotebookPages pages)
{
    int remaining = rowCount();
    for (const auto &page : std::as_const(pages.entries)) {
        if (page.cellCount < 0 || page.cellCount > remaining || page.title.trimmed().isEmpty()) {
            remaining = -1;
            break;
        }
        remaining -= page.cellCount;
    }
    if (pages.entries.isEmpty() || remaining != 0) {
        // Old files or inconsistent metadata must never hide notebook contents.
        pages.entries = {{i18n("Page %1", 1), rowCount()}};
    }
    if (pages.current < 0 || pages.current >= pages.entries.size()) pages.current = 0;
    m_pages = std::move(pages);
    m_pageStart = pageOffset(currentPage());
}

QStringList CellModel::pageTitles() const
{
    QStringList names;
    names.reserve(m_pages.entries.size());
    for (const auto &page : m_pages.entries) names.append(page.title);
    return names;
}

QList<int> CellModel::pageSizes() const
{
    QList<int> counts;
    counts.reserve(m_pages.entries.size());
    for (const auto &page : m_pages.entries) counts.append(page.cellCount);
    return counts;
}

int CellModel::pageOffset(int page) const
{
    if (page < 0 || page >= m_pages.entries.size()) return -1;
    int first = 0;
    for (int i = 0; i < page; ++i) first += m_pages.entries.at(i).cellCount;
    return first;
}

int CellModel::pageSize(int page) const
{
    return page >= 0 && page < m_pages.entries.size() ? m_pages.entries.at(page).cellCount : 0;
}

int CellModel::pageForRow(int row) const
{
    if (!cellAt(row)) return -1;
    if (row >= pageStart() && row < pageEnd()) return currentPage();
    for (int i = 0; i < m_pages.entries.size(); ++i) {
        row -= pageSize(i);
        if (row < 0) return i;
    }
    return -1;
}

int CellModel::insertionPage(int row) const
{
    if (row < 0 || row > rowCount() || (row >= pageStart() && row <= pageEnd())) return currentPage();
    return pageForRow(qMax(0, row - 1));
}

void CellModel::setCurrentPage(int page)
{
    if (page < 0 || page >= m_pages.entries.size() || currentPage() == page) return;
    m_pages.current = page;
    m_pageStart = pageOffset(page);
    Q_EMIT currentPageChanged();
    Q_EMIT pageRangeChanged();
}

QAbstractItemModel *CellModel::outlineModel() const
{
    return m_outline;
}

void CellModel::beginOutlineChange(int page, int row, bool inserting)
{
    m_outline->beginChange(page, row, inserting);
}

void CellModel::endOutlineChange(int page, bool inserting)
{
    m_outline->endChange(page, inserting);
}

int CellModel::outlineIndex(int page) const
{
    return m_outline->header(page);
}

void CellModel::togglePage(int page)
{
    if (page < 0 || page >= m_pages.entries.size()) return;
    m_outline->toggle(page, m_pages.entries[page]);
}

void CellModel::renamePage(int page, const QString &title)
{
    m_pages.entries[page].title = title;
    m_outline->updateHeader(page);
    Q_EMIT pagesChanged();
    Q_EMIT cellsModified();
}

void CellModel::finishPageChange(int current)
{
    m_pages.current = current;
    m_pageStart = pageOffset(current);
    endResetModel();
    Q_EMIT pagesChanged();
    Q_EMIT currentPageChanged();
    Q_EMIT pageRangeChanged();
    Q_EMIT cellsModified();
}

void CellModel::insertPage(int page, const NotebookPageInfo &info, int current)
{
    beginResetModel();
    m_pages.entries.insert(page, info);
    finishPageChange(current);
}

void CellModel::removeEmptyPage(int page, int current)
{
    Q_ASSERT(pageSize(page) == 0 && m_pages.entries.size() > 1);
    beginResetModel();
    m_pages.entries.removeAt(page);
    finishPageChange(current);
}

void CellModel::movePage(int from, int to)
{
    const int first = pageOffset(from);
    const int end = first + pageSize(from);
    const int dest = pageOffset(to) + (to > from ? pageSize(to) : 0);
    int current = currentPage();
    if (current == from) current = to;
    else if (from < current && current <= to) --current;
    else if (to <= current && current < from) ++current;

    beginResetModel();
    auto begin = m_cells.begin();
    if (to > from) std::rotate(begin + first, begin + end, begin + dest);
    else std::rotate(begin + dest, begin + first, begin + end);
    m_pages.entries.move(from, to);
    rebuildIndices();
    finishPageChange(current);
}

void NotebookDocument::addPage()
{
    const auto names = m_cells.pageTitles();
    const int page = names.size();
    int number = page + 1;
    QString title;
    do {
        title = i18n("Page %1", number++);
    } while (names.contains(title));
    const int previous = m_cells.currentPage();
    m_undoStack.push(new PageCommand(i18n("Add Page"),
        [this, page, title] { m_cells.insertPage(page, {title}, page); },
        [this, page, previous] { m_cells.removeEmptyPage(page, previous); }));
}

void NotebookDocument::renamePage(int page, const QString &title)
{
    const auto names = m_cells.pageTitles();
    const auto name = title.simplified();
    if (page < 0 || page >= names.size() || name.isEmpty() || names.contains(name)) return;
    const auto previous = names.at(page);
    m_undoStack.push(new PageCommand(i18n("Rename Page"),
        [this, page, name] { m_cells.renamePage(page, name); },
        [this, page, previous] { m_cells.renamePage(page, previous); }));
}

void NotebookDocument::movePage(int from, int to)
{
    const int size = m_cells.pageLayout().entries.size();
    if (from == to || from < 0 || to < 0 || from >= size || to >= size) return;
    m_undoStack.push(new PageCommand(i18n("Move Page"),
        [this, from, to] { m_cells.movePage(from, to); },
        [this, from, to] { m_cells.movePage(to, from); }));
}

void NotebookDocument::removePage(int page)
{
    const int size = m_cells.pageLayout().entries.size();
    if (size <= 1 || page < 0 || page >= size) return;
    const int previous = m_cells.currentPage();
    const int current = previous > page ? previous - 1 : qMin(previous, size - 2);
    auto info = m_cells.pageLayout().entries.at(page);
    const int start = m_cells.pageOffset(page);
    // Reuse ordinary cell removal so linked plots, pending jobs and undo
    // snapshots follow exactly the same lifecycle as single-cell deletion.
    beginUndoMacro(i18n("Delete Page"));
    for (int i = info.cellCount - 1; i >= 0; --i) removeCell(start + i);
    info.cellCount = 0;
    m_undoStack.push(new PageCommand(i18n("Delete Page"),
        [this, page, current] { m_cells.removeEmptyPage(page, current); },
        [this, page, previous, info] { m_cells.insertPage(page, info, previous); }));
    endUndoMacro();
}

void NotebookDocument::moveCellToPage(int row, int page)
{
    const int from = m_cells.pageForRow(row);
    const int first = m_cells.pageOffset(page);
    if (first < 0 || from < 0 || page == from) return;
    const int to = first + m_cells.pageSize(page) - (from < page ? 1 : 0);
    m_undoStack.push(new MoveCellCommand(this, row, to, page, i18n("Move Cell to Page")));
}
