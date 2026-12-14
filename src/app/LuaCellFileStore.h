#pragma once

#include <QHash>
#include <QLockFile>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <functional>
#include <memory>

// Materialises Lua cells as .lua files so an external editor can open them.
//
// The directory survives restarts; the files do not. Each notebook owns a
// subdirectory guarded by a QLockFile, which is what lets a startup sweep
// delete leftovers from a crashed session without touching the files of
// another running instance.
class LuaCellFileStore : public QObject
{
    Q_OBJECT

public:
    // Injecting the opener keeps tests from launching anything.
    using UrlOpener = std::function<bool(const QUrl &)>;

    explicit LuaCellFileStore(QObject *parent = nullptr);
    ~LuaCellFileStore() override;

    void setUrlOpener(UrlOpener opener);

    QString rootDirectory() const;
    void setRootDirectory(const QString &path);

    static QString defaultRootDirectory();

    // Pure path builders; they touch no files and are unit-tested directly.
    static QString sanitizedStem(const QString &notebookPath);
    static QString notebookKey(const QString &notebookPath, const QString &documentId);
    static QString notebookDirectoryName(const QString &notebookPath, const QString &documentId);
    // Cell ids come from untrusted .smax files, so only a conservative portable
    // subset may become a file name. Invalid ids yield an empty file name.
    static bool isValidCellId(const QString &cellId);
    static QString fileNameForCell(const QString &cellId);
    // Splits the configured template first and then substitutes %f inside each
    // argument, or appends the path as one argument when no %f is present. An
    // empty template means "not configured" and yields an empty list.
    static QStringList buildEditorArguments(const QString &commandTemplate, const QString &filePath);

    QString directoryForNotebook(const QString &notebookPath, const QString &documentId) const;
    QString cellFilePath(const QString &notebookPath, const QString &documentId,
                         const QString &cellId) const;

    bool ensureDirectory(const QString &directory, QString *error) const;
    bool writeCellFile(const QString &directory, const QString &cellId, const QString &text,
                       QString *error) const;
    bool readCellFile(const QString &directory, const QString &cellId, QString *text,
                      QString *error) const;
    bool removeCellFile(const QString &directory, const QString &cellId) const;

    // Deletes .lua files for cells that no longer exist. Returns how many.
    int pruneToLiveCells(const QString &directory, const QSet<QString> &liveCellIds) const;

    // Directory ownership: acquire once per open document, release on close.
    bool acquireNotebookDirectory(const QString &directory, QString *error);
    void releaseNotebookDirectory(const QString &directory);
    void removeNotebookDirectory(const QString &directory);

    // Removes notebook directories whose owner is gone; returns how many.
    // Static so startup cleanup can run before any document exists.
    static int sweepStale(const QString &rootDirectory);

    // Opens the file with the configured command, else the system handler.
    bool openInExternalEditor(const QString &filePath, const QString &commandTemplate,
                              QString *error) const;

    static QString ownerLockFileName();
    static QString ownershipMarkerFileName();

private:
    static QString lockPath(const QString &directory);

    QString m_rootDirectory;
    UrlOpener m_urlOpener;
    QHash<QString, std::shared_ptr<QLockFile>> m_locks;
};
