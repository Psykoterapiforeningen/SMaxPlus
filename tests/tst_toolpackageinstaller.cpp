#include "app/ToolPackageInstaller.h"

#include <KLocalizedString>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

// Everything here runs offline: the fetcher is injected, so no test depends on
// network access or on which tool this machine happens to have installed.
class TestToolPackageInstaller : public QObject
{
    Q_OBJECT

    QTemporaryDir m_temp;

    static QByteArray payload(const char *text) { return QByteArray(text).repeated(64); }

    static QString executableName(const QString &base)
    {
#ifdef Q_OS_WIN
        return base + QStringLiteral(".exe");
#else
        return base;
#endif
    }

    static bool isExecutableFile(const QString &path)
    {
#ifdef Q_OS_WIN
        return QFileInfo(path).isFile();
#else
        return QFileInfo(path).isExecutable();
#endif
    }

    static QString tarProgram()
    {
#ifdef Q_OS_WIN
        for (const char *variable : {"SystemRoot", "WINDIR"}) {
            const QString systemRoot = qEnvironmentVariable(variable);
            if (!systemRoot.isEmpty()) {
                const QString candidate = QDir(systemRoot).filePath(QStringLiteral("System32/tar.exe"));
                if (QFileInfo::exists(candidate)) {
                    return candidate;
                }
            }
        }
#endif
        const QString tar = QStandardPaths::findExecutable(QStringLiteral("tar"));
        if (!tar.isEmpty()) {
            return tar;
        }
        for (const QString &candidate : {QStringLiteral("/usr/bin/tar"), QStringLiteral("/bin/tar"),
                                         QStringLiteral("C:/Windows/System32/tar.exe")}) {
            if (QFileInfo::exists(candidate)) {
                return candidate;
            }
        }
        return {};
    }

    static bool writeFile(const QString &path, const QByteArray &content, bool executable = false)
    {
        if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
            return false;
        }
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(content) != content.size()) {
            return false;
        }
        file.close();
        if (executable) {
#ifndef Q_OS_WIN
            return file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                       | QFileDevice::ExeOwner);
#else
            return true;
#endif
        }
        return true;
    }

    // Builds a .tar.gz the way the pinned language-server release is laid out.
    QByteArray languageServerArchive(const QString &stage)
    {
        const QDir root(stage);
        if (!writeFile(root.filePath(QStringLiteral("bin/") + executableName(QStringLiteral("lua-language-server"))),
                       QByteArrayLiteral("#!/bin/sh\n"), true)
            || !writeFile(root.filePath(QStringLiteral("main.lua")), QByteArrayLiteral("-- runtime\n"))) {
            return {};
        }
        QProcess tar;
        tar.setWorkingDirectory(stage);
        tar.start(tarProgram(), {QStringLiteral("-czf"), root.filePath(QStringLiteral("payload.tar.gz")),
                                 QStringLiteral("bin"), QStringLiteral("main.lua")});
        if (!tar.waitForStarted() || !tar.waitForFinished(60000) || tar.exitCode() != 0) {
            return {};
        }
        QFile file(root.filePath(QStringLiteral("payload.tar.gz")));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    ToolPackageInstaller::Package serverPackage(const QByteArray &archive)
    {
        ToolPackageInstaller::Package package;
        package.key = QStringLiteral("lua-language-server");
        package.version = QStringLiteral("3.19.4");
        package.url = QStringLiteral("https://example.invalid/lua-language-server-3.19.4.tar.gz");
        package.sha256 = ToolPackageInstaller::sha256Hex(archive);
        package.bytes = archive.size();
        package.archive = true;
        package.executable = QStringLiteral("bin/") + executableName(QStringLiteral("lua-language-server"));
        return package;
    }

    ToolPackageInstaller::Package filePackage(const QByteArray &content)
    {
        ToolPackageInstaller::Package package;
        package.key = QStringLiteral("luacheck");
        package.version = QStringLiteral("1.2.0");
        package.url = QStringLiteral("https://example.invalid/luacheck");
        package.sha256 = ToolPackageInstaller::sha256Hex(content);
        package.bytes = content.size();
        package.executable = QStringLiteral("bin/") + executableName(QStringLiteral("luacheck"));
        return package;
    }

    ToolPackageInstaller installerReturning(const QByteArray &content, QString *error = nullptr,
                                            const ToolPackageInstaller::Progress &beforeReturn = {})
    {
        return ToolPackageInstaller([content, error, beforeReturn](const QUrl &, const ToolPackageInstaller::Progress &sent,
                                                                  QString *fetchError) -> QByteArray {
            if (sent) {
                sent(content.size(), content.size());
            }
            if (beforeReturn) {
                beforeReturn(content.size(), content.size());
            }
            if (fetchError && error) {
                *fetchError = *error;
            }
            return content;
        });
    }

    QString root() const
    {
        return m_temp.filePath(QStringLiteral("tools-")
                               + QString::fromLatin1(QTest::currentTestFunction()));
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        KLocalizedString::setApplicationDomain(QByteArrayLiteral("smaxplus"));
        QVERIFY(m_temp.isValid());
    }

    void cleanup()
    {
        QDir(root()).removeRecursively();
        QDir(root() + QStringLiteral("-other")).removeRecursively();
    }

    void digestHandling()
    {
        const QByteArray data = payload("luacheck");
        QCOMPARE(ToolPackageInstaller::sha256Hex(QByteArrayLiteral("abc")),
                 QByteArrayLiteral("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
        QCOMPARE(ToolPackageInstaller::sha256Hex(data).size(), 64);
        QVERIFY(ToolPackageInstaller::digestMatches(data, ToolPackageInstaller::sha256Hex(data)));
        QVERIFY(ToolPackageInstaller::digestMatches(data, ToolPackageInstaller::sha256Hex(data).toUpper()));
        QVERIFY(!ToolPackageInstaller::digestMatches(data, QByteArray(64, '0')));
        // An unpinned package fails closed.
        QVERIFY(!ToolPackageInstaller::digestMatches(data, QByteArray()));
        QVERIFY(ToolPackageInstaller::packageFor(QStringLiteral("luacheck"),
                                                 {QStringLiteral("plan9"), QStringLiteral("x86_64")})
                    .url.isEmpty());
    }

    void pinnedTableCoversThePlatformsThatHaveAssets()
    {
        const QList<ToolPackageInstaller::Platform> x64 = {
            {QStringLiteral("linux"), QStringLiteral("x86_64")},
            {QStringLiteral("windows"), QStringLiteral("x86_64")},
            {QStringLiteral("macos"), QStringLiteral("arm64")},
        };
        for (const auto &platform : x64) {
            for (const QString &key : ToolPackageInstaller::keys()) {
                const auto package = ToolPackageInstaller::packageFor(key, platform);
                // Upstream publishes no macOS build of luacheck, so that one
                // combination stays a manual install.
                if (key == QStringLiteral("luacheck") && platform.os == QStringLiteral("macos")) {
                    QVERIFY(package.url.isEmpty());
                    continue;
                }
                QVERIFY2(!package.url.isEmpty(), qPrintable(key + QLatin1Char(' ') + platform.os));
                QCOMPARE(package.key, key);
                QVERIFY(package.url.startsWith(QStringLiteral("https://github.com/")));
                QVERIFY(package.url.contains(package.version));
                QCOMPARE(package.sha256.size(), 64);
                QVERIFY(package.bytes > 100000);
                QVERIFY(package.executable.startsWith(QStringLiteral("bin/")));
                QCOMPARE(package.archive, key == QStringLiteral("lua-language-server"));
            }
        }

        // luacheck has no macOS asset and its Linux build is x86-64 only.
        const ToolPackageInstaller::Platform macos{QStringLiteral("macos"), QStringLiteral("x86_64")};
        QVERIFY(ToolPackageInstaller::packageFor(QStringLiteral("luacheck"), macos).url.isEmpty());
        const ToolPackageInstaller::Platform linuxArm{QStringLiteral("linux"), QStringLiteral("arm64")};
        QVERIFY(ToolPackageInstaller::packageFor(QStringLiteral("luacheck"), linuxArm).url.isEmpty());
        QCOMPARE(ToolPackageInstaller::packageFor(QStringLiteral("lua-language-server"), linuxArm).version,
                 QStringLiteral("3.19.4"));
        // Windows 32-bit keeps the ia32 build.
        const ToolPackageInstaller::Platform win32{QStringLiteral("windows"), QStringLiteral("x86")};
        QVERIFY(ToolPackageInstaller::packageFor(QStringLiteral("lua-language-server"), win32).url.endsWith(
            QStringLiteral("win32-ia32.zip")));
        // Nothing is invented for tools that have no portable download.
        for (const QString &key : {QStringLiteral("maxima"), QStringLiteral("gnuplot"), QString()}) {
            QVERIFY(ToolPackageInstaller::packageFor(key, x64.first()).url.isEmpty());
        }
    }

    void currentPlatformMatchesTheRunningMachine()
    {
        const auto platform = ToolPackageInstaller::currentPlatform();
#if defined(Q_OS_WIN)
        QCOMPARE(platform.os, QStringLiteral("windows"));
#elif defined(Q_OS_MACOS)
        QCOMPARE(platform.os, QStringLiteral("macos"));
#else
        QCOMPARE(platform.os, QStringLiteral("linux"));
#endif
        QVERIFY(platform.architecture == QStringLiteral("x86_64")
                || platform.architecture == QStringLiteral("arm64")
                || platform.architecture == QStringLiteral("x86"));
    }

    void managedRootSitsInTheShareDirectory()
    {
        const QString managed = ToolPackageInstaller::managedRoot();
        const QString data = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        QVERIFY(!managed.isEmpty());
        QCOMPARE(managed, QDir(data).filePath(QStringLiteral("tools")));
        QVERIFY(QDir(data).filePath(QStringLiteral("tools")) == managed);
        QCOMPARE(ToolPackageInstaller::installDirectory(QStringLiteral("luacheck"), managed),
                 QDir(managed).filePath(QStringLiteral("luacheck")));
        QVERIFY(ToolPackageInstaller::installDirectory({}, managed).isEmpty());
        QVERIFY(ToolPackageInstaller::installDirectory(QStringLiteral("luacheck"), {}).isEmpty());
    }

    void singleFileInstallWritesAnExecutable()
    {
        const QByteArray content = payload("luacheck");
        const auto package = filePackage(content);
        const auto result = installerReturning(content).install(package, root());
        QVERIFY2(result.installed, qPrintable(result.message));
        QVERIFY2(result.message.isEmpty(), qPrintable(result.message));

        const QString executable = ToolPackageInstaller::executablePath(package, root());
        QCOMPARE(executable, QDir(root()).filePath(QStringLiteral("luacheck/bin/") + executableName(QStringLiteral("luacheck"))));
        QFile file(executable);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), content);
        QVERIFY(isExecutableFile(executable));
#ifndef Q_OS_WIN
        const QFile::Permissions permissions = QFile::permissions(executable);
        QVERIFY(permissions.testFlag(QFileDevice::ReadOwner));
        QVERIFY(permissions.testFlag(QFileDevice::WriteOwner));
        QVERIFY(permissions.testFlag(QFileDevice::ExeOwner));
        QVERIFY(!permissions.testFlag(QFileDevice::ReadGroup));
        QVERIFY(!permissions.testFlag(QFileDevice::ReadOther));
#endif
    }

    void digestMismatchIsRejectedWithoutTouchingDisk()
    {
        const QByteArray content = payload("luacheck");
        auto package = filePackage(content);
        package.sha256 = QByteArray(64, '0');
        const auto result = installerReturning(content).install(package, root());
        QVERIFY(!result.installed);
        QVERIFY2(result.message.contains(QStringLiteral("checksum")), qPrintable(result.message));
        QVERIFY(!QFileInfo::exists(ToolPackageInstaller::executablePath(package, root())));
        QVERIFY(!QFileInfo::exists(ToolPackageInstaller::installDirectory(package.key, root())));

        auto unpinned = package;
        unpinned.sha256.clear();
        const auto emptyDigest = installerReturning(content).install(unpinned, root());
        QVERIFY(!emptyDigest.installed);
        QVERIFY2(emptyDigest.message.contains(QStringLiteral("checksum")), qPrintable(emptyDigest.message));
        QVERIFY(!QFileInfo::exists(ToolPackageInstaller::installDirectory(package.key, root())));
    }

    void failedReinstallKeepsTheWorkingInstallation()
    {
        const QByteArray first = payload("first");
        const auto package = filePackage(first);
        QVERIFY(installerReturning(first).install(package, root()).installed);
        const QString executable = ToolPackageInstaller::executablePath(package, root());
        QFile before(executable);
        QVERIFY(before.open(QIODevice::ReadOnly));
        const QByteArray installedBefore = before.readAll();
        before.close();

        auto tampered = package;
        tampered.sha256 = QByteArray(64, '0');
        const auto result = installerReturning(payload("tampered")).install(tampered, root());
        QVERIFY(!result.installed);
        QFile after(executable);
        QVERIFY(after.open(QIODevice::ReadOnly));
        QCOMPARE(after.readAll(), installedBefore);
        const QDir rootDir(root());
        QVERIFY(rootDir.entryList({QStringLiteral(".staging-*"), QStringLiteral(".*-old-*")},
                                  QDir::Dirs | QDir::Hidden).isEmpty());
    }

    void emptyAndFailedDownloadsInstallNothing()
    {
        const auto package = filePackage(payload("luacheck"));
        auto empty = ToolPackageInstaller([](const QUrl &, const ToolPackageInstaller::Progress &, QString *) {
            return QByteArray();
        }).install(package, root());
        QVERIFY(!empty.installed);
        QVERIFY2(!empty.message.isEmpty(), qPrintable(empty.message));
        QVERIFY(!QFileInfo::exists(ToolPackageInstaller::executablePath(package, root())));

        QString error = QStringLiteral("No route to host");
        auto failed = installerReturning(QByteArray(), &error).install(package, root());
        QVERIFY(!failed.installed);
        QCOMPARE(failed.message, error);
    }

    void oversizedDownloadsAreRefused()
    {
        const QByteArray huge(int(ToolPackageInstaller::maximumDownload + 1), 'x');
        auto package = filePackage(huge);
        const auto result = installerReturning(huge).install(package, root());
        QVERIFY(!result.installed);
        QVERIFY2(!result.message.isEmpty(), qPrintable(result.message));
    }

    void progressIsReportedDuringTheDownload()
    {
        const QByteArray content = payload("luacheck");
        qint64 received = 0;
        qint64 total = 0;
        ToolPackageInstaller installer([&](const QUrl &, const ToolPackageInstaller::Progress &progress, QString *) {
            if (progress) {
                progress(1, content.size());
                progress(content.size(), content.size());
            }
            return content;
        });
        const auto result =
            installer.install(filePackage(content), root(), [&](qint64 got, qint64 all) {
                received = got;
                total = all;
            });
        QVERIFY(result.installed);
        QCOMPARE(received, qint64(content.size()));
        QCOMPARE(total, qint64(content.size()));
    }

    void archiveInstallUnpacksNextToTheExecutable()
    {
        if (tarProgram().isEmpty()) {
            QSKIP("No tar program on this machine");
        }
        const QString stage = m_temp.filePath(QStringLiteral("stage"));
        const QByteArray archive = languageServerArchive(stage);
        QVERIFY(!archive.isEmpty());
        const auto package = serverPackage(archive);
        const auto result = installerReturning(archive).install(package, root());
        QVERIFY2(result.installed, qPrintable(result.message));
        const QString executable = ToolPackageInstaller::executablePath(package, root());
        QVERIFY(QFileInfo(executable).isFile());
        QVERIFY(isExecutableFile(executable));
        // The runtime the executable needs is unpacked with it.
        QVERIFY(QFileInfo::exists(QDir(root()).filePath(QStringLiteral("lua-language-server/main.lua"))));
        // The archive itself is not left behind.
        QVERIFY(QDir(root()).entryList({QStringLiteral("*.tar.gz"), QStringLiteral("download-*")}, QDir::Files).isEmpty());

        // extractArchive clears a stale error message on success.
        QTemporaryDir directRoot;
        QVERIFY(directRoot.isValid());
        QTemporaryFile archiveFile(QDir(directRoot.path()).filePath(QStringLiteral("download-XXXXXX")));
        QVERIFY(archiveFile.open());
        QVERIFY(archiveFile.write(archive) == archive.size());
        archiveFile.close();
        QString error = QStringLiteral("stale error");
        const QString destination = directRoot.filePath(QStringLiteral("unpacked"));
        QVERIFY2(ToolPackageInstaller::extractArchive(archiveFile.fileName(), destination, &error),
                 qPrintable(error));
        QVERIFY(error.isEmpty());
    }

    void archiveWithoutTheExecutableIsRejected()
    {
        if (tarProgram().isEmpty()) {
            QSKIP("No tar program on this machine");
        }
        const QString stage = m_temp.filePath(QStringLiteral("stage-empty"));
        QVERIFY(writeFile(QDir(stage).filePath(QStringLiteral("main.lua")), QByteArrayLiteral("-- runtime\n")));
        QProcess tar;
        tar.setWorkingDirectory(stage);
        tar.start(tarProgram(), {QStringLiteral("-czf"), QDir(stage).filePath(QStringLiteral("payload.tar.gz")),
                                 QStringLiteral("main.lua")});
        QVERIFY(tar.waitForFinished(60000));
        QFile file(QDir(stage).filePath(QStringLiteral("payload.tar.gz")));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray archive = file.readAll();
        const auto result = installerReturning(archive).install(serverPackage(archive), root());
        QVERIFY(!result.installed);
        QVERIFY2(result.message.contains(QStringLiteral("bin/lua-language-server")), qPrintable(result.message));
    }

    void archiveMembersThatEscapeAreRefused()
    {
        // GNU tar strips a leading "../" while writing, so a hostile archive cannot
        // be produced with the tool under test; the guard is checked directly.
        QVERIFY(ToolPackageInstaller::entriesStayInside({QStringLiteral("bin/lua-language-server"),
                                                         QStringLiteral("main.lua"),
                                                         QStringLiteral("./bin/x")}));
        QVERIFY(ToolPackageInstaller::entriesStayInside({}));
        QVERIFY(!ToolPackageInstaller::entriesStayInside({QStringLiteral("../escape.txt")}));
        QVERIFY(!ToolPackageInstaller::entriesStayInside({QStringLiteral("bin/../../escape.txt")}));
        QVERIFY(!ToolPackageInstaller::entriesStayInside({QStringLiteral("/etc/passwd")}));
        QVERIFY(!ToolPackageInstaller::entriesStayInside({QStringLiteral("C:/Windows/system32/x.dll")}));
        QVERIFY(!ToolPackageInstaller::entriesStayInside({QStringLiteral("bin\\..\\..\\x")}));
        QVERIFY(!ToolPackageInstaller::entriesStayInside({QStringLiteral("bin/trailing.")}));
        QVERIFY(!ToolPackageInstaller::entriesStayInside({QStringLiteral("bin/trailing ")}));
        QVERIFY(!ToolPackageInstaller::entriesStayInside({QStringLiteral("bin/stream:ads")}));
        QVERIFY(!ToolPackageInstaller::entriesStayInside({QStringLiteral("bin/evil\nname")}));
    }

    void verboseListingRejectsLinksSpecialFilesAndBombs()
    {
        const QByteArray gnu =
            QByteArrayLiteral("-rw-r--r-- owner/group 5 2026-12-14 12:00 ./bin/a\n"
                              "drwxr-xr-x owner/group 0 2026-12-14 12:00 ./bin/\n");
        qint64 total = 0;
        int count = 0;
        QVERIFY(ToolPackageInstaller::parseVerboseListing(gnu, &total, &count));
        QCOMPARE(total, 5);
        QCOMPARE(count, 2);

        const QByteArray bsdtar =
            QByteArrayLiteral("-rw-r--r--  0 1000   1000        7 dec 14 17:08 bin/z file\n");
        QVERIFY(ToolPackageInstaller::parseVerboseListing(bsdtar, &total, &count));
        QCOMPARE(total, 7);
        QCOMPARE(count, 1);

        // Windows tar.exe localizes month names even when LC_ALL/LANG are C.
        const QByteArray localized = QByteArrayLiteral("-rw-r--r--  0 1000 1000 42 M")
            + "\xc3\xa4" + QByteArrayLiteral("r 14 2024 bin/datei\n");
        QVERIFY(ToolPackageInstaller::parseVerboseListing(localized, &total, &count));
        QCOMPARE(total, 42);
        QCOMPARE(count, 1);
        const QByteArray localizedFrench = QByteArrayLiteral("-rw-r--r--  0 1000 1000 42 d")
            + "\xc3\xa9" + QByteArrayLiteral("c. 14 17:08 bin/fichier\n");
        QVERIFY(ToolPackageInstaller::parseVerboseListing(localizedFrench, &total, &count));
        QCOMPARE(total, 42);
        QCOMPARE(count, 1);

        // A month-like owner/group name must never be mistaken for the date; the
        // real size field still feeds the decompression-bomb limit.
        const QByteArray monthOwner =
            "-rw-r--r--  0 jan mar 12345 2026-12-14 12:00 bin/x\n";
        QVERIFY(ToolPackageInstaller::parseVerboseListing(monthOwner, &total, &count));
        QCOMPARE(total, 12345);
        QCOMPARE(count, 1);
        const QByteArray monthOwnerTraditional = QByteArrayLiteral("-rw-r--r--  0 jan mar 12345 d")
            + "\xc3\xa9" + QByteArrayLiteral("c. 14 2024 bin/x\n");
        QVERIFY(ToolPackageInstaller::parseVerboseListing(monthOwnerTraditional, &total, &count));
        QCOMPARE(total, 12345);
        QVERIFY(!ToolPackageInstaller::parseVerboseListing(
            QByteArrayLiteral("-rw-r--r--  0 jan mar %1 2026-12-14 12:00 bin/huge\n")
                .replace("%1", QByteArray::number(ToolPackageInstaller::maximumArchiveBytes + 1))));

        QVERIFY(!ToolPackageInstaller::parseVerboseListing(
            QByteArrayLiteral("lrwxrwxrwx owner/group 0 2026-12-14 12:00 ./link -> /etc/passwd\n")));
        QVERIFY(!ToolPackageInstaller::parseVerboseListing(
            QByteArrayLiteral("hrw-r--r-- owner/group 0 2026-12-14 12:00 ./hard link to ./a\n")));
        QVERIFY(!ToolPackageInstaller::parseVerboseListing(
            QByteArrayLiteral("crw-rw-rw- owner/group 0 2026-12-14 12:00 ./dev\n")));
        QVERIFY(!ToolPackageInstaller::parseVerboseListing(
            QByteArrayLiteral("-rw-r--r-- owner/group %1 2026-12-14 12:00 ./huge\n")
                .replace("%1", QByteArray::number(ToolPackageInstaller::maximumArchiveBytes + 1))));
        QVERIFY(!ToolPackageInstaller::parseVerboseListing(QByteArrayLiteral("not a tar listing\n")));
        QByteArray tooMany;
        for (int i = 0; i <= ToolPackageInstaller::maximumArchiveEntries; ++i) {
            tooMany += QByteArrayLiteral("drwxr-xr-x owner/group 0 2026-12-14 12:00 ./d\n");
        }
        QVERIFY(!ToolPackageInstaller::parseVerboseListing(tooMany));
    }

    void cjkMonthTokensInVerboseListingAreAccepted()
    {
        const QByteArray listing = QByteArrayLiteral(
            "-rw-r--r-- 1 user group 123 1\xE6\x9C\x88 5 12:34 bin/a\n"
            "-rw-r--r-- 1 user group 456 12\xEC\x9B\x94 19 2026 bin/b\n");
        qint64 totalBytes = 0;
        int count = 0;
        QString error;
        QVERIFY2(ToolPackageInstaller::parseVerboseListing(listing, &totalBytes, &count, &error),
                 qPrintable(error));
        QCOMPARE(count, 2);
        QCOMPARE(totalBytes, qint64(579));
    }

    void unsafePackageKeyIsRejected()
    {
        const QStringList badKeys = {
            QString(),
            QStringLiteral("."),
            QStringLiteral(".."),
            QStringLiteral("../escape"),
            QStringLiteral("a/b"),
            QStringLiteral("a\\b"),
            QStringLiteral("pkg."),
            QStringLiteral("pkg "),
        };
        for (const QString &key : badKeys) {
            QVERIFY2(ToolPackageInstaller::installDirectory(key, root()).isEmpty(), qPrintable(key));
            auto package = filePackage(payload("x"));
            package.key = key;
            const auto result = installerReturning(payload("x")).install(package, root());
            QVERIFY2(!result.installed, qPrintable(key));
        }
    }

    void archiveWithASymlinkIsRefused()
    {
        if (tarProgram().isEmpty()) {
            QSKIP("No tar program on this machine");
        }
#ifndef Q_OS_WIN
        const QString stage = m_temp.filePath(QStringLiteral("stage-link"));
        QVERIFY(QDir().mkpath(QDir(stage).filePath(QStringLiteral("bin"))));
        QVERIFY(writeFile(QDir(stage).filePath(QStringLiteral("bin/target")), QByteArrayLiteral("payload\n")));
        QVERIFY(QFile::link(QDir(stage).filePath(QStringLiteral("bin/target")),
                            QDir(stage).filePath(QStringLiteral("bin/link"))));
        QProcess tar;
        tar.setWorkingDirectory(stage);
        tar.start(tarProgram(), {QStringLiteral("-czf"), QDir(stage).filePath(QStringLiteral("hostile.tar.gz")),
                                 QStringLiteral("bin")});
        QVERIFY(tar.waitForFinished(60000));
        QCOMPARE(tar.exitCode(), 0);
        QFile archiveFile(QDir(stage).filePath(QStringLiteral("hostile.tar.gz")));
        QVERIFY(archiveFile.open(QIODevice::ReadOnly));
        const QByteArray archive = archiveFile.readAll();
        const auto result = installerReturning(archive).install(serverPackage(archive), root());
        QVERIFY(!result.installed);
        QVERIFY2(!result.message.isEmpty(), qPrintable(result.message));
        QVERIFY(!QFileInfo::exists(ToolPackageInstaller::installDirectory(
            QStringLiteral("lua-language-server"), root())));
#else
        QSKIP("Creating symlinks in archive fixtures needs extra privileges on Windows");
#endif
    }

    // The real network, off by default so the suite stays offline in CI.
    void liveDownloadOfThePinnedAsset()
    {
        if (qEnvironmentVariableIsEmpty("SMAX_LIVE_DOWNLOAD")) {
            QSKIP("Set SMAX_LIVE_DOWNLOAD=1 to fetch the pinned release");
        }
        const auto package = ToolPackageInstaller::packageFor(QStringLiteral("luacheck"));
        if (package.url.isEmpty()) {
            QSKIP("No luacheck asset for this platform");
        }
        QTemporaryDir target;
        ToolPackageInstaller installer;
        const auto result = installer.install(package, target.filePath(QStringLiteral("tools")));
        QVERIFY2(result.installed, qPrintable(result.message));
        // The pinned digest has to match the file the release serves right now.
        QVERIFY2(result.message.isEmpty(), qPrintable(result.message));
        QVERIFY(isExecutableFile(
            ToolPackageInstaller::executablePath(package, target.filePath(QStringLiteral("tools")))));
    }

    void reinstallingReplacesStaleFiles()
    {
        const auto package = filePackage(payload("first"));
        QVERIFY(installerReturning(payload("first")).install(package, root()).installed);
        const QString stale = QDir(root()).filePath(QStringLiteral("luacheck/stale.txt"));
        QVERIFY(writeFile(stale, QByteArrayLiteral("old")));
        const auto second = filePackage(payload("second"));
        QVERIFY(installerReturning(payload("second")).install(second, root()).installed);
        QVERIFY(!QFileInfo::exists(stale));
    }
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    TestToolPackageInstaller test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_toolpackageinstaller.moc"
