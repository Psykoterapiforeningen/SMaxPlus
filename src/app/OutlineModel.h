#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QString>
#include <QVector>

class NotebookDocument;

// Flattened page/cell outline for the Outline dock view. Page headers are always
// present; their cells are listed underneath while the page is expanded.
class OutlineModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Roles {
        IsPageRole = Qt::UserRole + 1,
        PageIdRole,
        PageIndexRole,
        PageTitleRole,
        PageActiveRole,
        PageCollapsedRole,
        PageCellCountRole,
        CellIdRole,
        CellRowRole,
        CellTypeRole,
        CellSummaryRole,
    };
    Q_ENUM(Roles)

    struct Entry {
        bool isPage = false;
        QString pageId;
        int pageIndex = 0;
        QString cellId;
        int cellRow = -1;
    };

    explicit OutlineModel(NotebookDocument *doc, QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    Q_INVOKABLE int rowOfPage(const QString &pageId) const;
    Q_INVOKABLE int rowOfCell(const QString &cellId) const;

    void rebuild();
    void notifyPageHeaderChanged(const QString &pageId);
    void notifyCellRowChanged(const QString &cellId);

Q_SIGNALS:
    void countChanged();

private:
    void connectCellModels();
    int entryRowForCell(const QString &cellId) const;

    NotebookDocument *m_doc = nullptr;
    QVector<Entry> m_entries;
    QHash<QString, int> m_pageRowMap;
    QHash<QString, int> m_cellRowMap;
    QVector<QMetaObject::Connection> m_connections;
};
