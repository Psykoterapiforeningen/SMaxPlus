#pragma once

#include <QAbstractListModel>
#include <QString>
#include <QVariantMap>

#include <functional>

class NotebookDocument;

// Lightweight list model projecting NotebookDocument's pages for the Pages dock view.
class PageModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Roles {
        IdRole = Qt::UserRole + 1,
        TitleRole,
        CellCountRole,
        ActiveRole,
        OutlineCollapsedRole,
        PageIndexRole,
    };
    Q_ENUM(Roles)

    explicit PageModel(NotebookDocument *doc, QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    Q_INVOKABLE QVariantMap getPageMap(int row) const;
    Q_INVOKABLE int rowOfId(const QString &id) const;

    // Called by NotebookDocument when pages mutate.
    void beginInsertPage(int index);
    void endInsertPage();
    void beginRemovePage(int index);
    void endRemovePage();
    void beginMovePage(int fromIndex, int toIndex);
    void endMovePage();
    void notifyPageChanged(int index, const QVector<int> &roles = {});
    void notifyAllChanged();
    void notifyReset(const std::function<void()> &mutate);

Q_SIGNALS:
    void countChanged();

private:
    NotebookDocument *m_doc = nullptr;
};
