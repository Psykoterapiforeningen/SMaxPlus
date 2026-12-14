#include "app/LuaCellFileStore.h"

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
    }

    void testEditorCommandTemplate()
    {
        const QString path = QStringLiteral("/tmp/cell.lua");
        QCOMPARE(LuaCellFileStore::buildEditorCommand(QStringLiteral("code %f"), path),
                 QStringLiteral("code /tmp/cell.lua"));
        QCOMPARE(LuaCellFileStore::buildEditorCommand(QStringLiteral("code --wait %f"), path),
                 QStringLiteral("code --wait /tmp/cell.lua"));
        // No placeholder: the path is appended.
        QCOMPARE(LuaCellFileStore::buildEditorCommand(QStringLiteral("gedit"), path),
                 QStringLiteral("gedit /tmp/cell.lua"));
        // Empty means "not configured", so the system handler is used.
        QCOMPARE(LuaCellFileStore::buildEditorCommand(QString(), path), QString());
        QCOMPARE(LuaCellFileStore::buildEditorCommand(QStringLiteral("   "), path), QString());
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
                 QStringList({QStringLiteral("cell-1.lua"), QStringLiteral("cell-2.lua")}));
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
        QCOMPARE(entries(directory),
                 QStringList({QStringLiteral(".owner.lock"), QStringLiteral("live-1.lua"),
                              QStringLiteral("live-2.lua"), QStringLiteral("notes.txt")}));
        store.releaseNotebookDirectory(directory);
    }

    void testDirectoryLockIsExclusive()
    {
        LuaCellFileStore store;
        const QString directory = m_root.filePath(QStringLiteral("lock"));
        QString error;
        QVERIFY(store.acquireNotebookDirectory(directory, &error));
        QVERIFY(QFile::exists(directory + QStringLiteral("/.owner.lock")));

        // A second owner is refused while the first still holds the directory.
        LuaCellFileStore other;
        QString otherError;
        QVERIFY(!other.acquireNotebookDirectory(directory, &otherError));
        QVERIFY(!otherError.isEmpty());

        store.releaseNotebookDirectory(directory);
        QVERIFY(!QFile::exists(directory + QStringLiteral("/.owner.lock")));
        QVERIFY(other.acquireNotebookDirectory(directory, &otherError));
        other.releaseNotebookDirectory(directory);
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

        const int removed = store.sweepStale(root);
        QCOMPARE(removed, 1);
        QVERIFY(!QDir(stale).exists());
        QVERIFY(QDir(held).exists());
        QVERIFY(QFile::exists(held + QStringLiteral("/cell.lua")));
        QVERIFY(QDir(root).exists());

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

QTEST_MAIN(TestLuaCellFiles)
#include "tst_luacellfiles.moc"
