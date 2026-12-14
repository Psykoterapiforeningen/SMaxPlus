#include "app/LuaCellFileStore.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QLockFile>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

class TestLuaCellFiles : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_root;

    static QString readFile(const QString &path)
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            return {};
        }
        return QString::fromUtf8(file.readAll());
    }

    static QStringList entries(const QString &path)
    {
        return QDir(path).entryList(QDir::Files | QDir::Hidden | QDir::System, QDir::Name);
    }

    static QString siblingLockPath(const QString &directory)
    {
        const QFileInfo info(QDir::cleanPath(QFileInfo(directory).absoluteFilePath()));
        const QString parent = info.absolutePath();
        const QString canonicalParent = QDir(parent).canonicalPath();
        return QDir(canonicalParent.isEmpty() ? parent : canonicalParent)
            .filePath(QStringLiteral(".") + info.fileName()
                      + LuaCellFileStore::ownerLockFileName());
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QVERIFY(m_root.isValid());
    }

    void testDefaultRootIsInAppLocalData()
    {
        QVERIFY(LuaCellFileStore::defaultRootDirectory().endsWith(QStringLiteral("/lua-cells")));
        QCOMPARE(LuaCellFileStore::defaultRootDirectory(),
                 QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
                     + QStringLiteral("/lua-cells"));
    }

    void testStemSanitisation()
    {
        QCOMPARE(LuaCellFileStore::sanitizedStem(QStringLiteral("/tmp/My Notebook.smax")),
                 QStringLiteral("My_Notebook"));
        QCOMPARE(LuaCellFileStore::sanitizedStem(QStringLiteral("/tmp/a/b/c/analysis.smax")),
                 QStringLiteral("analysis"));
        QCOMPARE(LuaCellFileStore::sanitizedStem(QStringLiteral("C:\\\\Users\\\\me\\\\report.smax")),
                 QStringLiteral("report"));
        QCOMPARE(LuaCellFileStore::sanitizedStem(QString()), QStringLiteral("Untitled"));
        QCOMPARE(LuaCellFileStore::sanitizedStem(QStringLiteral("Ünïcode.smax")),
                 QStringLiteral("_n_code"));
        QCOMPARE(LuaCellFileStore::sanitizedStem(QStringLiteral("/tmp/.smax")), QStringLiteral("smax"));
        QCOMPARE(LuaCellFileStore::sanitizedStem(QStringLiteral("/tmp/trailing. .smax")),
                 QStringLiteral("trailing"));
        QVERIFY(LuaCellFileStore::sanitizedStem(QString(80, QLatin1Char('x')) + QStringLiteral(".smax")).size()
                <= 40);
    }

    void testNotebookKeyIsStableAndPathSpecific()
    {
        const QString first =
            LuaCellFileStore::notebookKey(QStringLiteral("/tmp/one.smax"), QStringLiteral("doc-1"));
        const QString again =
            LuaCellFileStore::notebookKey(QStringLiteral("/tmp/one.smax"), QStringLiteral("doc-1"));
        const QString other =
            LuaCellFileStore::notebookKey(QStringLiteral("/tmp/two.smax"), QStringLiteral("doc-1"));
        QCOMPARE(first, again);
        QCOMPARE(first.size(), 8);
        QVERIFY(first != other);
        QVERIFY(first.contains(QRegularExpression(QStringLiteral("^[0-9a-f]{8}$"))));

        // An unsaved notebook has no path, so its identity is the document id.
        const QString unsavedA = LuaCellFileStore::notebookKey(QString(), QStringLiteral("doc-a"));
        const QString unsavedB = LuaCellFileStore::notebookKey(QString(), QStringLiteral("doc-b"));
        QCOMPARE(unsavedA.size(), 8);
        QVERIFY(unsavedA != unsavedB);
    }

    void testFileNameForCell()
    {
        QCOMPARE(LuaCellFileStore::fileNameForCell(QStringLiteral("2b1f")),
                 QStringLiteral("2b1f.lua"));
        QVERIFY(LuaCellFileStore::isValidCellId(QStringLiteral("123e4567-e89b-12d3-a456-426614174000")));
        for (const QString &bad : {QString(), QStringLiteral("."), QStringLiteral(".."),
                                   QStringLiteral("../escape"), QStringLiteral("a/b"),
                                   QStringLiteral("a\\b"), QStringLiteral("C:escape"),
                                   QStringLiteral("CON"), QStringLiteral("lpt1"),
                                   QStringLiteral("with space"), QStringLiteral("quote\"")}) {
            QVERIFY2(!LuaCellFileStore::isValidCellId(bad), qPrintable(bad));
            QVERIFY2(LuaCellFileStore::fileNameForCell(bad).isEmpty(), qPrintable(bad));
        }
    }

    void testEditorCommandTemplate()
    {
        const QString path = QStringLiteral("/tmp/cell.lua");
        QCOMPARE(LuaCellFileStore::buildEditorArguments(QStringLiteral("code %f"), path),
                 QStringList({QStringLiteral("code"), path}));
        QCOMPARE(LuaCellFileStore::buildEditorArguments(QStringLiteral("code --wait %f"), path),
                 QStringList({QStringLiteral("code"), QStringLiteral("--wait"), path}));
        // No placeholder: the path is appended as a separate argument.
        QCOMPARE(LuaCellFileStore::buildEditorArguments(QStringLiteral("gedit"), path),
                 QStringList({QStringLiteral("gedit"), path}));
        // Empty means "not configured", so the system handler is used.
        QVERIFY(LuaCellFileStore::buildEditorArguments(QString(), path).isEmpty());
        QVERIFY(LuaCellFileStore::buildEditorArguments(QStringLiteral("   "), path).isEmpty());

        // Paths with spaces stay one argument, and a path with quotes/flags can
        // never split into extra command-line arguments.
        const QString spaced = QStringLiteral("/tmp/My Cells/a cell.lua");
        QCOMPARE(LuaCellFileStore::buildEditorArguments(QStringLiteral("code %f"), spaced),
                 QStringList({QStringLiteral("code"), spaced}));
        const QString hostile = QStringLiteral("x.lua\" --cmd \"!sh\" \"b");
        QCOMPARE(LuaCellFileStore::buildEditorArguments(QStringLiteral("nvim --clean %f"), hostile),
                 QStringList({QStringLiteral("nvim"), QStringLiteral("--clean"), hostile}));
        QCOMPARE(LuaCellFileStore::buildEditorArguments(QStringLiteral("code --file=%f"), spaced),
                 QStringList({QStringLiteral("code"), QStringLiteral("--file=") + spaced}));
    }

    void testOpenInExternalEditorWithTemplate()
    {
        LuaCellFileStore store;
        QTemporaryDir dir(m_root.filePath(QStringLiteral("editor test-XXXXXX")));
        QVERIFY(dir.isValid());
        const QString cellPath = dir.filePath(QStringLiteral("my cell.lua"));
        {
            QFile cell(cellPath);
            QVERIFY(cell.open(QIODevice::WriteOnly));
            QVERIFY(cell.write("x = 1\n") > 0);
        }
        const QString logPath = dir.filePath(QStringLiteral("args.log"));
        auto quote = [](QString argument) {
            argument.replace(QStringLiteral("\""), QStringLiteral("\\\""));
            return QStringLiteral("\"") + argument + QStringLiteral("\"");
        };
        const QString command = quote(QCoreApplication::applicationFilePath())
            + QStringLiteral(" --capture-editor-args ") + quote(logPath) + QStringLiteral(" %f");
        QString error;
        QVERIFY2(store.openInExternalEditor(cellPath, command, &error), qPrintable(error));
        auto loggedText = [&logPath]() {
            QFile log(logPath);
            if (!log.open(QIODevice::ReadOnly)) {
                return QString();
            }
            return QString::fromUtf8(log.readAll());
        };
        QTRY_VERIFY_WITH_TIMEOUT(loggedText().contains(cellPath), 5000);
        const QString logged = loggedText();
        QVERIFY2(logged.contains(QStringLiteral("--capture-editor-args")), qPrintable(logged));
    }

    void testWriteCellFileNormalisesNewlines()
    {
        LuaCellFileStore store;
        const QString directory = m_root.filePath(QStringLiteral("write"));
        QString error;
        QVERIFY2(store.ensureDirectory(directory, &error), qPrintable(error));

        QVERIFY2(store.writeCellFile(directory, QStringLiteral("cell-1"),
                                     QStringLiteral("print(1)\r\nprint(2)"), &error),
                 qPrintable(error));
        QCOMPARE(readFile(directory + QStringLiteral("/cell-1.lua")),
                 QStringLiteral("print(1)\nprint(2)\n"));

        // A trailing newline is not doubled and no atomically-written sibling
        // file is left behind.
        QVERIFY(store.writeCellFile(directory, QStringLiteral("cell-2"),
                                    QStringLiteral("return 2\n"), &error));
        QCOMPARE(readFile(directory + QStringLiteral("/cell-2.lua")), QStringLiteral("return 2\n"));
        QCOMPARE(entries(directory),
                 QStringList({LuaCellFileStore::ownershipMarkerFileName(),
                              QStringLiteral("cell-1.lua"), QStringLiteral("cell-2.lua")}));
    }

    void testWriteAndReadRoundTrip()
    {
        LuaCellFileStore store;
        const QString directory = m_root.filePath(QStringLiteral("roundtrip"));
        QString error;
        QVERIFY(store.ensureDirectory(directory, &error));
        QVERIFY(store.writeCellFile(directory, QStringLiteral("cell"), QStringLiteral("x = 1"), &error));

        QString text;
        QVERIFY2(store.readCellFile(directory, QStringLiteral("cell"), &text, &error), qPrintable(error));
        QCOMPARE(text, QStringLiteral("x = 1\n"));

        QVERIFY(!store.readCellFile(directory, QStringLiteral("missing"), &text, &error));
        QVERIFY(!error.isEmpty());
    }

    void testPruneKeepsLiveCellsAndLock()
    {
        LuaCellFileStore store;
        const QString directory = m_root.filePath(QStringLiteral("prune"));
        QString error;
        QVERIFY(store.ensureDirectory(directory, &error));
        QVERIFY(store.acquireNotebookDirectory(directory, &error));
        for (const QString &id : {QStringLiteral("live-1"), QStringLiteral("live-2"),
                                  QStringLiteral("gone")}) {
            QVERIFY2(store.writeCellFile(directory, id, QStringLiteral("a = 1"), &error),
                     qPrintable(error));
        }
        QFile extra(directory + QStringLiteral("/notes.txt"));
        QVERIFY(extra.open(QIODevice::WriteOnly));
        extra.close();

        const QSet<QString> live = {QStringLiteral("live-1"), QStringLiteral("live-2")};
        QCOMPARE(store.pruneToLiveCells(directory, live), 1);
        // The lock is a sibling of the directory, never inside it: an open
        // handle inside blocks rename/removal on Windows.
        QVERIFY(!QFile::exists(directory + QStringLiteral("/.owner.lock")));
        QCOMPARE(entries(directory),
                 QStringList({LuaCellFileStore::ownershipMarkerFileName(),
                              QStringLiteral("live-1.lua"), QStringLiteral("live-2.lua"),
                              QStringLiteral("notes.txt")}));
        store.releaseNotebookDirectory(directory);
    }

    void testDirectoryLockIsExclusive()
    {
        LuaCellFileStore store;
        const QString directory = m_root.filePath(QStringLiteral("lock"));
        const QString lockPath = siblingLockPath(directory);
        QString error;
        QVERIFY(store.acquireNotebookDirectory(directory, &error));
        QVERIFY(QFile::exists(lockPath));
        QVERIFY(!QFile::exists(directory + QStringLiteral("/.owner.lock")));

        // A second owner is refused while the first still holds the directory.
        LuaCellFileStore other;
        QString otherError;
        QVERIFY(!other.acquireNotebookDirectory(directory, &otherError));
        QVERIFY(!otherError.isEmpty());

        store.releaseNotebookDirectory(directory);
        QVERIFY(!QFile::exists(lockPath));
        QVERIFY(other.acquireNotebookDirectory(directory, &otherError));
        QVERIFY(QFile::exists(lockPath));
        other.releaseNotebookDirectory(directory);
        QVERIFY(!QFile::exists(lockPath));
    }

    void testRemoveNotebookDirectoryKeepsRoot()
    {
        LuaCellFileStore store;
        const QString root = m_root.filePath(QStringLiteral("remove-root"));
        const QString directory = root + QStringLiteral("/book-1234abcd");
        QString error;
        QVERIFY(store.acquireNotebookDirectory(directory, &error));
        QVERIFY(store.writeCellFile(directory, QStringLiteral("cell"), QStringLiteral("a = 1"), &error));

        store.removeNotebookDirectory(directory);
        QVERIFY(!QDir(directory).exists());
        QVERIFY(QDir(root).exists());
        QVERIFY(!QFile::exists(siblingLockPath(directory)));
        QVERIFY(QDir(root).entryList(QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty());
    }

    void testRemoveNotebookDirectoryRequiresOwnership()
    {
        LuaCellFileStore owner;
        const QString directory = m_root.filePath(QStringLiteral("owned"));
        QString error;
        QVERIFY(owner.acquireNotebookDirectory(directory, &error));
        QVERIFY(owner.writeCellFile(directory, QStringLiteral("cell"), QStringLiteral("a = 1"), &error));

        // A store that never acquired the lock must not delete the directory.
        LuaCellFileStore bystander;
        bystander.removeNotebookDirectory(directory);
        QVERIFY(QDir(directory).exists());
        QVERIFY(QFile::exists(directory + QStringLiteral("/cell.lua")));
    }

    void testUnsafeCellIdCannotEscapeDirectory()
    {
        LuaCellFileStore store;
        const QString directory = m_root.filePath(QStringLiteral("unsafe"));
        QString error;
        QVERIFY(store.ensureDirectory(directory, &error));
        QVERIFY(!store.writeCellFile(directory, QStringLiteral("../outside"), QStringLiteral("x = 1"), &error));
        QVERIFY(!QFile::exists(m_root.filePath(QStringLiteral("outside.lua"))));
        QVERIFY(!store.readCellFile(directory, QStringLiteral("../outside"), nullptr, &error));
        QVERIFY(!store.removeCellFile(directory, QStringLiteral("../outside")));
    }

    void testSweepRemovesUnownedDirectoriesOnly()
    {
        LuaCellFileStore store;
        const QString root = m_root.filePath(QStringLiteral("sweep-root"));
        const QString stale = root + QStringLiteral("/stale-00000000");
        QString error;
        QVERIFY(store.ensureDirectory(stale, &error));
        QVERIFY(store.writeCellFile(stale, QStringLiteral("cell"), QStringLiteral("a = 1"), &error));

        // A live instance holds this directory; the sweep must leave it alone.
        const QString held = root + QStringLiteral("/held-11111111");
        QVERIFY(store.acquireNotebookDirectory(held, &error));
        QVERIFY(store.writeCellFile(held, QStringLiteral("cell"), QStringLiteral("a = 1"), &error));

        // An arbitrary folder without the SMaxPlus marker is never touched, even
        // when its name is not hidden and no lock exists.
        const QString foreign = root + QStringLiteral("/foreign");
        QVERIFY(QDir().mkpath(foreign));
        {
            QFile file(foreign + QStringLiteral("/keep.txt"));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("keep");
        }

        // A tombstone left by an interrupted delete is reclaimed by a later sweep.
        const QString tombstone = root
            + QStringLiteral("/.old-book.delete-123e4567-e89b-12d3-a456-426614174000");
        QVERIFY(QDir().mkpath(tombstone));
        {
            QFile file(tombstone + QStringLiteral("/cell.lua"));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("x = 1");
        }

        const int removed = store.sweepStale(root);
        QCOMPARE(removed, 2);
        QVERIFY(!QDir(stale).exists());
        QVERIFY(!QDir(tombstone).exists());
        QVERIFY(QDir(held).exists());
        QVERIFY(QFile::exists(held + QStringLiteral("/cell.lua")));
        QVERIFY(QDir(foreign).exists());
        QVERIFY(QFile::exists(foreign + QStringLiteral("/keep.txt")));
        QVERIFY(QDir(root).exists());

        // Dangerous roots are refused outright.
        QCOMPARE(LuaCellFileStore::sweepStale(QString()), 0);
        QCOMPARE(LuaCellFileStore::sweepStale(QDir::homePath()), 0);
        QCOMPARE(LuaCellFileStore::sweepStale(QDir::rootPath()), 0);
#ifdef Q_OS_UNIX
        // A symlink pointing at the home directory must not bypass the guard.
        const QString linkRoot = m_root.filePath(QStringLiteral("sweep-root-link"));
        QVERIFY(QFile::link(QDir::homePath(), linkRoot));
        QCOMPARE(LuaCellFileStore::sweepStale(linkRoot), 0);
        QVERIFY(QDir(QDir::homePath()).exists());
        QVERIFY(QFile::remove(linkRoot));
#endif

        store.releaseNotebookDirectory(held);
    }

    void testOpenUsesInjectedOpener()
    {
        LuaCellFileStore store;
        QUrl opened;
        bool openerResult = true;
        store.setUrlOpener([&opened, &openerResult](const QUrl &url) {
            opened = url;
            return openerResult;
        });

        const QString directory = m_root.filePath(QStringLiteral("open"));
        QString error;
        QVERIFY(store.ensureDirectory(directory, &error));
        QVERIFY(store.writeCellFile(directory, QStringLiteral("cell"), QStringLiteral("a = 1"), &error));
        const QString path = directory + QStringLiteral("/cell.lua");

        QVERIFY2(store.openInExternalEditor(path, QString(), &error), qPrintable(error));
        QCOMPARE(opened, QUrl::fromLocalFile(path));

        // A failing opener is reported instead of being swallowed.
        openerResult = false;
        error.clear();
        QVERIFY(!store.openInExternalEditor(path, QString(), &error));
        QVERIFY(!error.isEmpty());
    }

    void testUnixPermissions()
    {
#ifdef Q_OS_WIN
        QSKIP("POSIX permission bits are not enforced on Windows");
#else
        LuaCellFileStore store;
        const QString directory = m_root.filePath(QStringLiteral("perms"));
        QString error;
        QVERIFY2(store.ensureDirectory(directory, &error), qPrintable(error));
        QVERIFY2(store.writeCellFile(directory, QStringLiteral("cell"), QStringLiteral("a = 1"), &error),
                 qPrintable(error));

        const QFile::Permissions dirPermissions = QFile::permissions(directory);
        QVERIFY(dirPermissions.testFlag(QFileDevice::ReadOwner));
        QVERIFY(dirPermissions.testFlag(QFileDevice::WriteOwner));
        QVERIFY(!dirPermissions.testFlag(QFileDevice::ReadGroup));
        QVERIFY(!dirPermissions.testFlag(QFileDevice::ReadOther));

        const QFile::Permissions filePermissions =
            QFile::permissions(directory + QStringLiteral("/cell.lua"));
        QVERIFY(filePermissions.testFlag(QFileDevice::ReadOwner));
        QVERIFY(filePermissions.testFlag(QFileDevice::WriteOwner));
        QVERIFY(!filePermissions.testFlag(QFileDevice::ExeOwner));
        QVERIFY(!filePermissions.testFlag(QFileDevice::ReadGroup));
        QVERIFY(!filePermissions.testFlag(QFileDevice::ReadOther));
#endif
    }
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.size() >= 4 && args.at(1) == QStringLiteral("--capture-editor-args")) {
        QFile log(args.at(2));
        if (!log.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            return 1;
        }
        for (int i = 1; i < args.size(); ++i) {
            log.write(args.at(i).toUtf8());
            log.write("\n");
        }
        return 0;
    }
    TestLuaCellFiles test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_luacellfiles.moc"
