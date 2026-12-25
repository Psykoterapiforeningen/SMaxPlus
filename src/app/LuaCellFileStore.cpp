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
#include <QUuid>

namespace {

constexpr int kMaxStemLength = 40;
constexpr qsizetype kMaxCellIdLength = 128;

QString normalizedPathForContainment(const QString &path)
{
    QString cleaned = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
#ifdef Q_OS_WIN
    cleaned = cleaned.toLower();
#endif
    return cleaned;
}

bool pathStaysInside(const QString &directory, const QString &path)
{
    const QString root = normalizedPathForContainment(directory);
    const QString resolved = normalizedPathForContainment(path);
    if (root.isEmpty() || resolved.isEmpty()) {
        return false;
    }
    const QString prefix = root.endsWith(QLatin1Char('/')) ? root : root + QLatin1Char('/');
#ifdef Q_OS_WIN
    return resolved.startsWith(prefix, Qt::CaseInsensitive);
#else
    return resolved.startsWith(prefix, Qt::CaseSensitive);
#endif
}

QString resolvedCellPath(const QString &directory, const QString &cellId)
{
    const QString fileName = LuaCellFileStore::fileNameForCell(cellId);
    if (fileName.isEmpty() || directory.isEmpty()) {
        return {};
    }
    const QString path = QDir(directory).filePath(fileName);
    return pathStaysInside(directory, path) ? path : QString();
}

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
    for (auto &lock : m_locks) {
        if (lock) {
            lock->unlock();
        }
    }
    m_locks.clear();
}

void LuaCellFileStore::setUrlOpener(UrlOpener opener)
{
    if (opener) {
        m_urlOpener = std::move(opener);
    }
}

QString LuaCellFileStore::defaultRootDirectory()
{
    const QString data = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (data.isEmpty()) {
        return {};
    }
    return QDir(data).filePath(QStringLiteral("lua-cells"));
}

QString LuaCellFileStore::rootDirectory() const
{
    return m_rootDirectory.isEmpty() ? defaultRootDirectory() : m_rootDirectory;
}

void LuaCellFileStore::setRootDirectory(const QString &path)
{
    m_rootDirectory = path.trimmed();
    if (!m_rootDirectory.isEmpty()) {
        m_rootDirectory = QDir::cleanPath(m_rootDirectory);
    }
}

QString LuaCellFileStore::ownerLockFileName()
{
    return QStringLiteral(".owner.lock");
}

QString LuaCellFileStore::ownershipMarkerFileName()
{
    return QStringLiteral(".smaxplus-owned");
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

bool LuaCellFileStore::isValidCellId(const QString &cellId)
{
    if (cellId.isEmpty() || cellId == QLatin1String(".") || cellId == QLatin1String("..")
        || cellId.size() > kMaxCellIdLength) {
        return false;
    }
    for (const QChar ch : cellId) {
        const ushort code = ch.unicode();
        const bool allowed = (code >= 'a' && code <= 'z') || (code >= 'A' && code <= 'Z')
            || (code >= '0' && code <= '9') || code == '_' || code == '-';
        if (!allowed) {
            return false;
        }
    }
    static const QRegularExpression reserved(
        QStringLiteral("^(con|prn|aux|nul|com[1-9]|lpt[1-9])$"),
        QRegularExpression::CaseInsensitiveOption);
    return !reserved.match(cellId).hasMatch();
}

QString LuaCellFileStore::fileNameForCell(const QString &cellId)
{
    if (!isValidCellId(cellId)) {
        return {};
    }
    return cellId + QStringLiteral(".lua");
}

QStringList LuaCellFileStore::buildEditorArguments(const QString &commandTemplate,
                                                   const QString &filePath)
{
    const QString trimmed = commandTemplate.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }
    QStringList arguments = QProcess::splitCommand(trimmed);
    if (arguments.isEmpty()) {
        return {};
    }
    bool substituted = false;
    for (QString &argument : arguments) {
        if (argument.contains(QStringLiteral("%f"))) {
            argument.replace(QStringLiteral("%f"), filePath);
            substituted = true;
        }
    }
    if (!substituted) {
        arguments.append(filePath);
    }
    return arguments;
}

QString LuaCellFileStore::directoryForNotebook(const QString &notebookPath,
                                               const QString &documentId) const
{
    const QString root = rootDirectory();
    if (root.isEmpty()) {
        return {};
    }
    return QDir(root).filePath(notebookDirectoryName(notebookPath, documentId));
}

QString LuaCellFileStore::cellFilePath(const QString &notebookPath, const QString &documentId,
                                       const QString &cellId) const
{
    const QString directory = directoryForNotebook(notebookPath, documentId);
    return resolvedCellPath(directory, cellId);
}

QString LuaCellFileStore::lockPath(const QString &directory)
{
    if (directory.isEmpty()) {
        return {};
    }
    const QString absolute = QDir::cleanPath(QFileInfo(directory).absoluteFilePath());
    const QFileInfo info(absolute);
    const QString name = info.fileName();
    if (name.isEmpty()) {
        return {};
    }
    // Keep the lock file beside the directory, not inside it: on Windows an open
    // handle inside the directory prevents rename() and removeRecursively().
    const QString parent = info.absolutePath();
    const QString canonicalParent = QDir(parent).canonicalPath();
    const QString lockParent = canonicalParent.isEmpty() ? parent : canonicalParent;
    return QDir(lockParent).filePath(QLatin1Char('.') + name + ownerLockFileName());
}

bool LuaCellFileStore::ensureDirectory(const QString &directory, QString *error) const
{
    if (directory.isEmpty()) {
        if (error) {
            *error = i18n("The Lua cell file directory is not set.");
        }
        return false;
    }
    const bool existed = QDir(directory).exists();
    if (!QDir().mkpath(directory)) {
        if (error) {
            *error = i18n("Could not create the Lua cell file directory %1.", directory);
        }
        return false;
    }
    const QString markerPath = QDir(directory).filePath(ownershipMarkerFileName());
    const QFileInfo markerInfo(markerPath);
    const bool markerValid = markerInfo.exists() && markerInfo.isFile() && !markerInfo.isSymLink();
    if (!markerValid) {
        if (existed) {
            // Never claim an existing directory that we did not create: it may
            // contain the user's own files and must never be swept or deleted.
            if (error) {
                *error = i18n("The Lua cell file directory %1 exists but is not marked as owned by SMaxPlus.",
                              directory);
            }
            return false;
        }
        const QByteArray markerText = QByteArrayLiteral("SMaxPlus Lua cell directory\n");
        QSaveFile marker(markerPath);
        if (!marker.open(QIODevice::WriteOnly) || marker.write(markerText) != markerText.size()
            || !marker.commit()) {
            if (error) {
                *error = i18n("Could not mark the Lua cell file directory %1 as owned by SMaxPlus.",
                              directory);
            }
            return false;
        }
    }
#ifndef Q_OS_WIN
    applyDirectoryPermissions(directory);
#endif
    return true;
}

bool LuaCellFileStore::writeCellFile(const QString &directory, const QString &cellId,
                                     const QString &text, QString *error) const
{
    const QString path = resolvedCellPath(directory, cellId);
    if (path.isEmpty()) {
        if (error) {
            *error = i18n("The cell id is not valid for a Lua cell file.");
        }
        return false;
    }
    if (!ensureDirectory(directory, error)) {
        return false;
    }

    QString content = text;
    content.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    if (!content.isEmpty() && !content.endsWith(QLatin1Char('\n'))) {
        content += QLatin1Char('\n');
    }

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
    const QString path = resolvedCellPath(directory, cellId);
    if (path.isEmpty()) {
        if (error) {
            *error = i18n("The cell id is not valid for a Lua cell file.");
        }
        return false;
    }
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
    const QString path = resolvedCellPath(directory, cellId);
    return !path.isEmpty() && QFile::remove(path);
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
    if (directory.isEmpty()) {
        if (error) {
            *error = i18n("The Lua cell file directory is not set.");
        }
        return false;
    }
    const QString parent = QFileInfo(QDir::cleanPath(QFileInfo(directory).absoluteFilePath())).absolutePath();
    if (!parent.isEmpty() && !QDir().mkpath(parent)) {
        if (error) {
            *error = i18n("Could not create the Lua cell file directory %1.", directory);
        }
        return false;
    }
    const QString path = lockPath(directory);
    if (path.isEmpty()) {
        if (error) {
            *error = i18n("Could not use the Lua cell file directory %1.", directory);
        }
        return false;
    }
    const auto existing = m_locks.find(path);
    if (existing != m_locks.end() && existing.value()->isLocked()) {
        return ensureDirectory(directory, error);
    }

    auto lock = std::make_shared<QLockFile>(path);
    lock->setStaleLockTime(0);
    if (!lock->tryLock(0)) {
        if (error) {
            *error = i18n("Another SMaxPlus window is using the Lua cell files in %1.", directory);
        }
        return false;
    }
    if (!ensureDirectory(directory, error)) {
        lock->unlock();
        return false;
    }
    m_locks.insert(path, std::move(lock));
    return true;
}

void LuaCellFileStore::releaseNotebookDirectory(const QString &directory)
{
    const QString path = lockPath(directory);
    if (path.isEmpty()) {
        return;
    }
    const auto it = m_locks.find(path);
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
    const QString path = lockPath(directory);
    if (path.isEmpty()) {
        return;
    }
    const auto it = m_locks.find(path);
    if (it == m_locks.end()) {
        // Never delete a directory this instance does not own: another window
        // may be using it, and a path without a lock is not ours to remove.
        return;
    }
    // Move the directory aside while still holding the lock, so another
    // instance cannot acquire it between unlocking and deleting. The lock file
    // is a sibling, so the open handle does not block rename() on Windows.
    const QFileInfo info(directory);
    const QString parent = info.absolutePath();
    const QString tombstone = QDir(parent).filePath(
        QStringLiteral(".%1.delete-%2")
            .arg(info.fileName(), QUuid::createUuid().toString(QUuid::WithoutBraces)));
    const bool moved = QDir().rename(directory, tombstone);
    if (!moved) {
        QDir(directory).removeRecursively();
    }
    it.value()->unlock();
    m_locks.erase(it);
    if (moved) {
        QDir(tombstone).removeRecursively();
    }
}

int LuaCellFileStore::sweepStale(const QString &rootDirectoryPath)
{
    if (rootDirectoryPath.trimmed().isEmpty()) {
        return 0;
    }
    const QFileInfo rootInfo(rootDirectoryPath.trimmed());
    if (!rootInfo.exists() || !rootInfo.isDir() || rootInfo.isSymLink()) {
        return 0;
    }
    const QString canonicalRoot = rootInfo.canonicalFilePath();
    if (canonicalRoot.isEmpty()) {
        return 0;
    }
    const QString rootAbsolute = normalizedPathForContainment(canonicalRoot);
    const auto canonicalOrAbsolute = [](const QString &path) {
        const QFileInfo info(path);
        const QString canonical = info.canonicalFilePath();
        return normalizedPathForContainment(canonical.isEmpty() ? info.absoluteFilePath() : canonical);
    };
    const QString home = canonicalOrAbsolute(QDir::homePath());
    const QString filesystemRoot = canonicalOrAbsolute(QDir::rootPath());
    if (rootAbsolute.isEmpty() || rootAbsolute == home || rootAbsolute == filesystemRoot
        || QDir(rootAbsolute).isRoot()) {
        return 0;
    }

    // Only directories marked as ours whose lock can be acquired are leftovers:
    // a held lock means another live instance is still using the files.
    QDir root(rootAbsolute);
    if (!root.exists()) {
        return 0;
    }
    int removed = 0;

    // Interrupted deletions leave a hidden tombstone behind. Only remove names
    // that match the tombstones this class creates.
    static const QRegularExpression tombstonePattern(
        QStringLiteral("^\\..+\\.delete-[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$"));
    const QFileInfoList tombstones = root.entryInfoList(
        QDir::Dirs | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDir::Name);
    for (const QFileInfo &info : tombstones) {
        if (info.isSymLink() || !tombstonePattern.match(info.fileName()).hasMatch()) {
            continue;
        }
        const QString path = info.absoluteFilePath();
        if (!pathStaysInside(rootAbsolute, path)) {
            continue;
        }
        if (QDir(path).removeRecursively()) {
            ++removed;
        }
    }

    const QFileInfoList children = root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QFileInfo &info : children) {
        if (info.isSymLink()) {
            continue;
        }
        const QString directory = info.absoluteFilePath();
        if (!pathStaysInside(rootAbsolute, directory)) {
            continue;
        }
        const QString markerPath = QDir(directory).filePath(ownershipMarkerFileName());
        const auto hasOwnershipMarker = [&markerPath]() {
            const QFileInfo marker(markerPath);
            return marker.exists() && marker.isFile() && !marker.isSymLink();
        };
        if (!hasOwnershipMarker()) {
            continue;
        }
        const QString lockFile = lockPath(directory);
        if (lockFile.isEmpty()) {
            continue;
        }
        QLockFile lock(lockFile);
        lock.setStaleLockTime(0);
        if (!lock.tryLock(0)) {
            continue;
        }
        if (!hasOwnershipMarker()) {
            lock.unlock();
            continue;
        }
        const QString tombstone = root.filePath(
            QStringLiteral(".%1.delete-%2")
                .arg(info.fileName(), QUuid::createUuid().toString(QUuid::WithoutBraces)));
        const bool moved = QDir().rename(directory, tombstone);
        bool deleted = moved;
        if (!moved) {
            deleted = QDir(directory).removeRecursively();
        }
        lock.unlock();
        if (moved) {
            deleted = QDir(tombstone).removeRecursively();
        }
        if (deleted) {
            ++removed;
        }
    }
    return removed;
}

bool LuaCellFileStore::openInExternalEditor(const QString &filePath, const QString &commandTemplate,
                                            QString *error) const
{
    const QStringList arguments = buildEditorArguments(commandTemplate, filePath);
    if (!arguments.isEmpty()) {
        // No shell: only the user's own configuration is ever executed, so a
        // notebook can never smuggle a command in through a cell.
        QStringList processArguments = arguments;
        const QString program = processArguments.takeFirst();
        if (QProcess::startDetached(program, processArguments)) {
            return true;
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
