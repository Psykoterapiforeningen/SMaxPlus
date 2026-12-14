#include "LuaCellFileStore.h"

#include <KLocalizedString>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

namespace {

constexpr int kStaleLockTimeMs = 30000;
constexpr int kMaxStemLength = 40;

#ifndef Q_OS_WIN
// Directories hold user cell text, so only the owner may read them.
void applyDirectoryPermissions(const QString &path)
{
    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                    | QFileDevice::ExeOwner);
}
#endif

} // namespace

LuaCellFileStore::LuaCellFileStore(QObject *parent)
    : QObject(parent)
{
    m_urlOpener = [](const QUrl &url) { return QDesktopServices::openUrl(url); };
}

LuaCellFileStore::~LuaCellFileStore()
{
    const QStringList directories = m_locks.keys();
    for (const QString &directory : directories) {
        releaseNotebookDirectory(directory);
    }
}

void LuaCellFileStore::setUrlOpener(UrlOpener opener)
{
    if (opener) {
        m_urlOpener = std::move(opener);
    }
}

QString LuaCellFileStore::defaultRootDirectory()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
        + QStringLiteral("/lua-cells");
}

QString LuaCellFileStore::rootDirectory() const
{
    return m_rootDirectory.isEmpty() ? defaultRootDirectory() : m_rootDirectory;
}

void LuaCellFileStore::setRootDirectory(const QString &path)
{
    m_rootDirectory = path.trimmed();
}

QString LuaCellFileStore::ownerLockFileName()
{
    return QStringLiteral(".owner.lock");
}

QString LuaCellFileStore::sanitizedStem(const QString &notebookPath)
{
    // Windows separators are normalised so the stem is the same on every
    // platform and the sanitiser never has to know where it is running.
    QString normalized = notebookPath;
    normalized.replace(QLatin1Char('\\'), QLatin1Char('/'));

    QString name = QFileInfo(normalized).fileName();
    const qsizetype dot = name.lastIndexOf(QLatin1Char('.'));
    if (dot > 0) {
        name.truncate(dot);
    } else if (dot == 0) {
        // A pure hidden name such as ".smax" carries no stem of its own.
        name.remove(0, 1);
    }

    // Trim before and after replacing: a trailing space would otherwise become
    // an underscore that can no longer be recognised as padding.
    const auto trimEdges = [](QString &value) {
        while (!value.isEmpty() && (value.endsWith(QLatin1Char('.')) || value.endsWith(QLatin1Char(' ')))) {
            value.chop(1);
        }
        while (!value.isEmpty() && (value.startsWith(QLatin1Char('.')) || value.startsWith(QLatin1Char(' ')))) {
            value.remove(0, 1);
        }
    };
    trimEdges(name);

    static const QRegularExpression unsafe(QStringLiteral("[^A-Za-z0-9._-]"));
    name.replace(unsafe, QStringLiteral("_"));
    trimEdges(name);
    name = name.left(kMaxStemLength);
    return name.isEmpty() ? QStringLiteral("Untitled") : name;
}

QString LuaCellFileStore::notebookKey(const QString &notebookPath, const QString &documentId)
{
    // A saved notebook is identified by its path so the directory is stable
    // across sessions; an unsaved one only has its document id, which makes
    // that directory a documented per-session exception.
    const QByteArray identity = notebookPath.isEmpty() ? documentId.toUtf8() : notebookPath.toUtf8();
    return QString::fromLatin1(
        QCryptographicHash::hash(identity, QCryptographicHash::Sha256).toHex().left(8));
}

QString LuaCellFileStore::notebookDirectoryName(const QString &notebookPath,
                                                const QString &documentId)
{
    return sanitizedStem(notebookPath) + QLatin1Char('-') + notebookKey(notebookPath, documentId);
}

QString LuaCellFileStore::fileNameForCell(const QString &cellId)
{
    return cellId + QStringLiteral(".lua");
}

QString LuaCellFileStore::buildEditorCommand(const QString &commandTemplate, const QString &filePath)
{
    const QString trimmed = commandTemplate.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }
    if (trimmed.contains(QStringLiteral("%f"))) {
        return QString(trimmed).replace(QStringLiteral("%f"), filePath);
    }
    return trimmed + QLatin1Char(' ') + filePath;
}

QString LuaCellFileStore::directoryForNotebook(const QString &notebookPath,
                                               const QString &documentId) const
{
    return rootDirectory() + QLatin1Char('/') + notebookDirectoryName(notebookPath, documentId);
}

QString LuaCellFileStore::cellFilePath(const QString &notebookPath, const QString &documentId,
                                       const QString &cellId) const
{
    return directoryForNotebook(notebookPath, documentId) + QLatin1Char('/') + fileNameForCell(cellId);
}

QString LuaCellFileStore::lockPath(const QString &directory) const
{
    return directory + QLatin1Char('/') + ownerLockFileName();
}

bool LuaCellFileStore::ensureDirectory(const QString &directory, QString *error) const
{
    if (directory.isEmpty()) {
        if (error) {
            *error = i18n("The Lua cell file directory is not set.");
        }
        return false;
    }
    if (!QDir().mkpath(directory)) {
        if (error) {
            *error = i18n("Could not create the Lua cell file directory %1.", directory);
        }
        return false;
    }
#ifndef Q_OS_WIN
    applyDirectoryPermissions(directory);
#endif
    return true;
}

bool LuaCellFileStore::writeCellFile(const QString &directory, const QString &cellId,
                                     const QString &text, QString *error) const
{
    if (!ensureDirectory(directory, error)) {
        return false;
    }

    QString content = text;
    content.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    if (!content.isEmpty() && !content.endsWith(QLatin1Char('\n'))) {
        content += QLatin1Char('\n');
    }

    const QString path = directory + QLatin1Char('/') + fileNameForCell(cellId);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error) {
            *error = i18n("Could not write %1: %2", path, file.errorString());
        }
        return false;
    }
    const QByteArray bytes = content.toUtf8();
    if (file.write(bytes) != bytes.size()) {
        file.cancelWriting();
        if (error) {
            *error = i18n("Could not write %1: %2", path, file.errorString());
        }
        return false;
    }
    if (!file.commit()) {
        if (error) {
            *error = i18n("Could not write %1: %2", path, file.errorString());
        }
        return false;
    }
#ifndef Q_OS_WIN
    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
#endif
    return true;
}

bool LuaCellFileStore::readCellFile(const QString &directory, const QString &cellId, QString *text,
                                    QString *error) const
{
    const QString path = directory + QLatin1Char('/') + fileNameForCell(cellId);
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) {
            *error = i18n("Could not read %1: %2", path, file.errorString());
        }
        return false;
    }
    const QByteArray bytes = file.readAll();
    if (text) {
        *text = QString::fromUtf8(bytes);
    }
    return true;
}

bool LuaCellFileStore::removeCellFile(const QString &directory, const QString &cellId) const
{
    return QFile::remove(directory + QLatin1Char('/') + fileNameForCell(cellId));
}

int LuaCellFileStore::pruneToLiveCells(const QString &directory, const QSet<QString> &liveCellIds) const
{
    QDir dir(directory);
    if (!dir.exists()) {
        return 0;
    }
    int removed = 0;
    const QStringList files =
        dir.entryList({QStringLiteral("*.lua")}, QDir::Files | QDir::Hidden | QDir::System);
    for (const QString &name : files) {
        const QString cellId = name.left(name.size() - 4);
        if (liveCellIds.contains(cellId)) {
            continue;
        }
        if (dir.remove(name)) {
            ++removed;
        }
    }
    return removed;
}

bool LuaCellFileStore::acquireNotebookDirectory(const QString &directory, QString *error)
{
    if (!ensureDirectory(directory, error)) {
        return false;
    }
    const QString path = lockPath(directory);
    const auto existing = m_locks.find(path);
    if (existing != m_locks.end() && existing.value()->isLocked()) {
        return true;
    }

    auto lock = std::make_shared<QLockFile>(path);
    lock->setStaleLockTime(kStaleLockTimeMs);
    if (!lock->tryLock(0)) {
        if (error) {
            *error = i18n("Another SMaxPlus window is using the Lua cell files in %1.", directory);
        }
        return false;
    }
    m_locks.insert(path, std::move(lock));
    return true;
}

void LuaCellFileStore::releaseNotebookDirectory(const QString &directory)
{
    const auto it = m_locks.find(lockPath(directory));
    if (it == m_locks.end()) {
        return;
    }
    it.value()->unlock();
    m_locks.erase(it);
}

void LuaCellFileStore::removeNotebookDirectory(const QString &directory)
{
    if (directory.isEmpty()) {
        return;
    }
    releaseNotebookDirectory(directory);
    QDir(directory).removeRecursively();
}

int LuaCellFileStore::sweepStale(const QString &rootDirectoryPath)
{
    // Only directories whose lock can be acquired are leftovers: a held lock
    // means another live instance is still using the files.
    QDir root(rootDirectoryPath);
    if (!root.exists()) {
        return 0;
    }
    int removed = 0;
    const QStringList names =
        root.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
    for (const QString &name : names) {
        const QString directory = root.filePath(name);
        QLockFile lock(lockPath(directory));
        lock.setStaleLockTime(kStaleLockTimeMs);
        if (!lock.tryLock(0)) {
            continue;
        }
        lock.unlock();
        if (QDir(directory).removeRecursively()) {
            ++removed;
        }
    }
    return removed;
}

bool LuaCellFileStore::openInExternalEditor(const QString &filePath, const QString &commandTemplate,
                                            QString *error) const
{
    const QString commandLine = buildEditorCommand(commandTemplate, filePath);
    if (!commandLine.isEmpty()) {
        // No shell: only the user's own configuration is ever executed, so a
        // notebook can never smuggle a command in through a cell.
        QStringList arguments = QProcess::splitCommand(commandLine);
        if (!arguments.isEmpty()) {
            const QString program = arguments.takeFirst();
            if (QProcess::startDetached(program, arguments)) {
                return true;
            }
        }
    }

    if (m_urlOpener && m_urlOpener(QUrl::fromLocalFile(filePath))) {
        return true;
    }

    if (error) {
        *error = i18n("Could not open %1 in an external editor. Check the editor command in "
                      "Settings.", filePath);
    }
    return false;
}
