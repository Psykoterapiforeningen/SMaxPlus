#include "NotebookRecovery.h"
#include "AppSettings.h"
#include "NotebookDocument.h"
#include "NotebookSerializer.h"

#include <KLocalizedString>
#include <QDir>
#include <QLockFile>
#include <QUuid>
#include <QtConcurrentRun>

struct NotebookRecovery::File {
    explicit File(const QString &filePath)
        : path(filePath)
        , lock(path + QStringLiteral(".lock"))
    {
        // A live instance can have a notebook open for days. Only reclaim a
        // stale lock when its owner has gone away, never just because of age.
        lock.setStaleLockTime(0);
    }

    QString path;
    QLockFile lock;
    QVariantMap preview;
    bool retired = false;
};

NotebookRecovery::NotebookRecovery(QObject *parent)
    : QObject(parent)
{
    connect(&m_timer, &QTimer::timeout, this, &NotebookRecovery::autosave);
    connect(&m_worker, &QFutureWatcher<QString>::finished, this, &NotebookRecovery::writeFinished);
}

NotebookRecovery::~NotebookRecovery()
{
    // An unconfirmed exit must leave dirty snapshots in place.
    m_due.clear();
    if (m_writing) {
        m_worker.waitForFinished();
        if (m_writing->retired) QFile::remove(m_writing->path);
    }
}

void NotebookRecovery::start(const QString &directory, AppSettings *settings)
{
    if (directory.isEmpty() || !m_directory.isEmpty()) return;
    m_directory = directory;
    const auto files = QDir(directory).entryInfoList({QStringLiteral("draft-*.smax")},
                                                     QDir::Files | QDir::NoSymLinks, QDir::Time);
    for (const QFileInfo &info : files) {
        auto file = std::make_shared<File>(info.absoluteFilePath());
        if (!file->lock.tryLock() || !QFile::exists(file->path)) continue;
        file->preview = NotebookSerializer::recoveryPreview(file->path);
        file->preview.insert(QStringLiteral("modified"), info.lastModified());
        m_available.append(file);
    }
    if (!m_available.isEmpty()) Q_EMIT entriesChanged();

    auto updateTimer = [this, settings]() {
        const int seconds = settings ? settings->autosaveSeconds() : 30;
        if (seconds > 0) {
            m_timer.start(seconds * 1000);
        } else {
            m_timer.stop();
            m_due.clear();
        }
    };
    if (settings) connect(settings, &AppSettings::autosaveSecondsChanged, this, updateTimer);
    updateTimer();
}

void NotebookRecovery::track(NotebookDocument *doc)
{
    if (m_directory.isEmpty() || !doc) return;
    auto changed = [this, doc]() { m_changed.insert(doc); };
    connect(doc, &NotebookDocument::contentModified, this, changed);
    connect(doc, &NotebookDocument::titleChanged, this, changed);
    connect(doc, &NotebookDocument::latexPreambleChanged, this, changed);
    connect(doc, &NotebookDocument::exportOptionsChanged, this, changed);
    connect(doc, &NotebookDocument::slidersChanged, this, changed);
    connect(doc, &NotebookDocument::dirtyChanged, this, [this, doc]() {
        if (doc->isDirty()) m_changed.insert(doc);
        else clearSnapshot(doc);
    });
    connect(doc, &QObject::destroyed, this, [this, doc]() {
        clearSnapshot(doc);
    });
    if (doc->isDirty()) changed();
}

void NotebookRecovery::clearSnapshot(NotebookDocument *doc)
{
    m_due.remove(doc);
    m_changed.remove(doc);
    const auto file = m_active.take(doc);
    if (!file) return;
    // Keep the lock until a pending atomic replacement has finished.
    if (file == m_writing) {
        file->retired = true;
    } else if (QFile::exists(file->path) && !QFile::remove(file->path)) {
        Q_EMIT error(i18n("Could not remove the recovery copy at %1.", file->path));
    }
}

void NotebookRecovery::forget(NotebookDocument *doc)
{
    doc->disconnect(this);
    clearSnapshot(doc);
}

void NotebookRecovery::finish()
{
    m_timer.stop();
    m_due.clear();
    for (auto *doc : m_active.keys()) clearSnapshot(doc);
}

QVariantList NotebookRecovery::entries() const
{
    QVariantList result;
    for (const auto &file : m_available) result.append(file->preview);
    return result;
}

QString NotebookRecovery::pathAt(int index) const
{
    const auto file = m_available.value(index);
    return file ? file->path : QString();
}

void NotebookRecovery::adopt(int index, NotebookDocument *doc)
{
    if (!doc || index < 0 || index >= m_available.size()) {
        return;
    }
    // Reuse the last known good file, even if the app exits before the next tick.
    clearSnapshot(doc);
    m_active.insert(doc, m_available.takeAt(index));
    Q_EMIT entriesChanged();
}

void NotebookRecovery::discard(int index)
{
    const auto file = m_available.value(index);
    if (!file) return;
    if (QFile::exists(file->path) && !QFile::remove(file->path)) {
        Q_EMIT error(i18n("Could not remove the recovery copy at %1.", file->path));
        return;
    }
    m_available.removeAt(index);
    Q_EMIT entriesChanged();
}

bool NotebookRecovery::ownsPath(const QString &path) const
{
    return !m_directory.isEmpty() && QFileInfo(path).fileName().startsWith(QStringLiteral("draft-"))
        && QFileInfo(QFileInfo(path).absolutePath()) == QFileInfo(m_directory);
}

void NotebookRecovery::autosave()
{
    if (!m_timer.isActive()) return;
    m_due.unite(m_changed);
    writeNext();
}

void NotebookRecovery::writeNext()
{
    // Queue only document pointers. Snapshot one notebook at a time, immediately
    // before dispatch, so large image notebooks cannot pile up in the thread pool.
    while (!m_writing && !m_due.isEmpty()) {
        auto *doc = *m_due.begin();
        m_due.remove(doc);
        if (!m_changed.remove(doc) || !doc->isDirty()) continue;
        auto file = m_active.value(doc);
        if (!file) {
            const QString name = QStringLiteral("draft-%1.smax").arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
            file = std::make_shared<File>(QDir(m_directory).filePath(name));
            if (!QDir().mkpath(m_directory) || !file->lock.tryLock()) {
                m_changed.insert(doc);
                Q_EMIT error(i18n("Could not create a recovery copy in %1. Save your notebook manually.", m_directory));
                continue;
            }
            m_active.insert(doc, file);
        }

        SerializedNotebook snapshot{doc->title(), doc->latexPreamble(), doc->exportOptions(),
                                     doc->activePageId(), doc->snapshotPages(), doc->sliderSettings()};
        const QString source = doc->filePath().isEmpty()
            ? file->preview.value(QStringLiteral("source")).toString()
            : QFileInfo(doc->filePath()).absoluteFilePath();
        m_writing = file;
        m_worker.setFuture(QtConcurrent::run([path = file->path, source, snapshot = std::move(snapshot)]() mutable {
            // A recovered document has no save destination. Resolve links while
            // their original base directory is known.
            for (SerializedPage &page : snapshot.pages) {
                for (qsizetype i = 0; i < page.cells.size(); ++i) {
                    const auto &cell = page.cells.at(i);
                    if (cell.type == CellType::Image && !cell.image.filePath.isEmpty()) {
                        const auto absolute = NotebookDocument::resolveImagePath(cell.image.filePath, source);
                        page.cells[i].image.filePath = absolute;
                    }
                }
            }
            QString detail;
            if (!NotebookSerializer::saveRecovery(path, snapshot, source, &detail)) {
                return i18n("Could not autosave %1. Save it manually. %2", snapshot.title, detail);
            }
            return QString();
        }));
    }
}

void NotebookRecovery::writeFinished()
{
    const QString message = m_worker.result();
    const auto file = std::move(m_writing);
    if (!file) {
        writeNext();
        return;
    }
    if (file->retired) {
        if (QFile::exists(file->path) && !QFile::remove(file->path)) {
            Q_EMIT error(i18n("Could not remove the recovery copy at %1.", file->path));
        }
    } else if (!message.isEmpty()) {
        if (NotebookDocument *doc = m_active.key(file, nullptr)) {
            m_changed.insert(doc);
        }
        Q_EMIT error(message);
    }
    writeNext();
}
