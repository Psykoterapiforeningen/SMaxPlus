#pragma once

#include <QFutureWatcher>
#include <QHash>
#include <QSet>
#include <QTimer>
#include <QVariantList>
#include <memory>

class AppSettings;
class NotebookDocument;

// Owns the recovery files and their per-file locks for one workspace.
class NotebookRecovery : public QObject
{
    Q_OBJECT

public:
    explicit NotebookRecovery(QObject *parent = nullptr);
    ~NotebookRecovery() override;

    void start(const QString &directory, AppSettings *settings);
    void track(NotebookDocument *doc);
    void forget(NotebookDocument *doc);
    void autosave();
    void finish();

    QVariantList entries() const;
    QString pathAt(int index) const;
    void adopt(int index, NotebookDocument *doc);
    void discard(int index);
    bool ownsPath(const QString &path) const;

Q_SIGNALS:
    void entriesChanged();
    void error(const QString &message);

private:
    struct File;
    void clearSnapshot(NotebookDocument *doc);
    void writeNext();
    void writeFinished();

    QString m_directory;
    QTimer m_timer;
    QList<std::shared_ptr<File>> m_available;
    QHash<NotebookDocument *, std::shared_ptr<File>> m_active;
    QSet<NotebookDocument *> m_changed;
    QSet<NotebookDocument *> m_due;
    QFutureWatcher<QString> m_worker;
    std::shared_ptr<File> m_writing;
};
