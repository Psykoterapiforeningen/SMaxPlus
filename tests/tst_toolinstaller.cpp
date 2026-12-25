#include "app/AppSettings.h"
#include "app/ToolInstaller.h"
#include "app/ToolPackageInstaller.h"

#include <KLocalizedString>

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

static QString executableName(const QString &base)
{
#ifdef Q_OS_WIN
    return base + QStringLiteral(".exe");
#else
    return base;
#endif
}

static bool makeExecutable(const QString &path)
{
    QFile file(path);
    if (!QDir().mkpath(QFileInfo(path).absolutePath()) || !file.open(QIODevice::WriteOnly)) {
        return false;
    }
    file.close();
#ifdef Q_OS_WIN
    return true;
#else
    return file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
#endif
}

// Run this test executable as the package manager. Nothing in this suite needs
// network access, administrative rights, or a particular tool on PATH.
static int simulateInstall(const QStringList &args)
{
    const QDir dir(args.at(2));
    QFile log(dir.filePath(QStringLiteral("calls")));
    if (!log.open(QIODevice::Append)) {
        return 2;
    }
    log.write(args.mid(4).join(QLatin1Char(' ')).toUtf8() + '\n');
    const QString mode = args.at(3);
    if (mode == QStringLiteral("cancel")) return 126;
    if (mode == QStringLiteral("noop")) return 0;
    if (mode == QStringLiteral("slow-ok")) {
        QTest::qSleep(150);
        return 0;
    }
    if (args.contains(QStringLiteral("maxima")) || args.contains(QStringLiteral("MaximaTeam.Maxima"))) {
        if (!makeExecutable(dir.filePath(QStringLiteral("maxima.exe")))) return 3;
    }
    if (args.contains(QStringLiteral("luacheck")) || args.contains(QStringLiteral("lua-check"))) {
        if (!makeExecutable(dir.filePath(QStringLiteral("luacheck.exe")))) return 5;
    }
    if (args.contains(QStringLiteral("lua-language-server"))
        || args.contains(QStringLiteral("LuaLS.lua-language-server"))) {
        if (!makeExecutable(dir.filePath(QStringLiteral("lua-language-server.exe")))) return 6;
    }
    if (mode == QStringLiteral("partial")) return 1;
    if (mode == QStringLiteral("bundle") || args.contains(QStringLiteral("gnuplot"))
        || args.contains(QStringLiteral("gnuplot.gnuplot"))) {
        if (!makeExecutable(dir.filePath(QStringLiteral("gnuplot.exe")))) return 4;
    }
    return 0;
}

class TestToolInstaller : public QObject
{
    Q_OBJECT

    QTemporaryDir m_temp;
    QString m_dir;

    void removeManagedTool(const QString &key) const
    {
        QDir(QDir(ToolPackageInstaller::managedRoot()).filePath(key)).removeRecursively();
    }

    ToolInstaller::Backend fake(const QString &mode, bool winget = false) const
    {
        return {QCoreApplication::applicationFilePath(),
                {QStringLiteral("--simulate"), m_dir, mode}, winget};
    }

    QByteArray calls() const
    {
        QFile log(QDir(m_dir).filePath(QStringLiteral("calls")));
        return log.open(QIODevice::ReadOnly) ? log.readAll() : QByteArray();
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        KLocalizedString::setApplicationDomain(QByteArrayLiteral("smaxplus"));
        QVERIFY(m_temp.isValid());
    }

    void init()
    {
        m_dir = m_temp.filePath(QString::fromLatin1(QTest::currentTestFunction()) + QStringLiteral(" tools"));
        QVERIFY(QDir().mkpath(m_dir));
        AppSettings settings;
        settings.setMaximaPath(QDir(m_dir).filePath(QStringLiteral("maxima.exe")));
        settings.setGnuplotPath(QDir(m_dir).filePath(QStringLiteral("gnuplot.exe")));
        // These cases are about Maxima and Gnuplot. The Lua tools are installed only
        // for enabled features, and they have their own cases below.
        settings.setLuaLintEnabled(false);
        settings.setLuaLanguageServerEnabled(false);
    }

    void cleanup()
    {
        removeManagedTool(QStringLiteral("luacheck"));
        removeManagedTool(QStringLiteral("lua-language-server"));
        AppSettings settings;
        settings.resetToDefaults();
    }

    void linuxCommands()
    {
        QDir bin(m_dir);
        QVERIFY(ToolInstaller::linuxBackend(m_dir).program.isEmpty());
        QVERIFY(makeExecutable(bin.filePath(QStringLiteral("pkexec"))));
        QVERIFY(ToolInstaller::linuxBackend(m_dir).program.isEmpty());
        const QList<QStringList> managers = {
            {QStringLiteral("apt-get"), QStringLiteral("-y"), QStringLiteral("--no-remove"), QStringLiteral("install")},
            {QStringLiteral("dnf"), QStringLiteral("-y"), QStringLiteral("install")},
            {QStringLiteral("pacman"), QStringLiteral("-S"), QStringLiteral("--needed"), QStringLiteral("--noconfirm")},
            {QStringLiteral("zypper"), QStringLiteral("--non-interactive"), QStringLiteral("install")},
        };
        const QList<ToolInstaller::Tool> luaTools = {ToolInstaller::Tool::Luacheck,
                                                    ToolInstaller::Tool::LuaLanguageServer};
        for (auto manager : managers) {
            const QString path = bin.filePath(manager.takeFirst());
            const QString managerName = QFileInfo(path).fileName();
            QVERIFY(makeExecutable(path));
            const auto backend = ToolInstaller::linuxBackend(m_dir);
            QCOMPARE(backend.program, bin.filePath(QStringLiteral("pkexec")));
            QCOMPARE(backend.manager, managerName);
            const QStringList prefix = QStringList{QStringLiteral("--disable-internal-agent"), path} + manager;
            QCOMPARE(backend.arguments(backend.packagesFor({ToolInstaller::Tool::Maxima})),
                     prefix + QStringList{QStringLiteral("maxima")});
            QCOMPARE(backend.arguments(backend.packagesFor({ToolInstaller::Tool::Maxima, ToolInstaller::Tool::Gnuplot})),
                     prefix + QStringList({QStringLiteral("maxima"), QStringLiteral("gnuplot")}));
            QVERIFY(backend.arguments(backend.packagesFor({})).isEmpty());

            // Lua tools are packaged differently per distribution: apt calls
            // luacheck lua-check and carries no language server, while pacman has
            // both and the Red Hat family has neither.
            if (managerName == QStringLiteral("apt-get")) {
                QCOMPARE(backend.packagesFor(luaTools), QStringList{QStringLiteral("lua-check")});
            } else if (managerName == QStringLiteral("pacman")) {
                QCOMPARE(backend.packagesFor(luaTools),
                         QStringList({QStringLiteral("luacheck"), QStringLiteral("lua-language-server")}));
            } else {
                QVERIFY(backend.packagesFor(luaTools).isEmpty());
            }
            QCOMPARE(backend.installable(luaTools).size(), backend.packagesFor(luaTools).size());
            QVERIFY(QFile::remove(path));
        }
        QVERIFY(QFile::remove(bin.filePath(QStringLiteral("pkexec"))));
        QVERIFY(makeExecutable(bin.filePath(QStringLiteral("apt-get"))));
        QVERIFY(ToolInstaller::linuxBackend(m_dir).program.isEmpty());
    }

    void windowsCommands()
    {
        const auto backend = ToolInstaller::wingetBackend(QStringLiteral("C:/WindowsApps/winget.exe"));
        const QStringList prefix{QStringLiteral("install"), QStringLiteral("--source"), QStringLiteral("winget"),
                                 QStringLiteral("--exact"), QStringLiteral("--no-upgrade"),
                                 QStringLiteral("--disable-interactivity"), QStringLiteral("--id")};
        QCOMPARE(backend.manager, QStringLiteral("winget"));
        QCOMPARE(backend.arguments(backend.packagesFor({ToolInstaller::Tool::Maxima})),
                 prefix + QStringList{QStringLiteral("MaximaTeam.Maxima")});
        QCOMPARE(backend.arguments(backend.packagesFor({ToolInstaller::Tool::Gnuplot})),
                 prefix + QStringList{QStringLiteral("gnuplot.gnuplot")});
        // The language server has a verified identifier; luacheck does not.
        QCOMPARE(backend.arguments(backend.packagesFor({ToolInstaller::Tool::LuaLanguageServer})),
                 prefix + QStringList{QStringLiteral("LuaLS.lua-language-server")});
        QVERIFY(backend.packagesFor({ToolInstaller::Tool::Luacheck}).isEmpty());
        QVERIFY(backend.arguments(backend.packagesFor({})).isEmpty());
    }

    void windowsInstallLocations()
    {
        QSettings registry(QDir(m_dir).filePath(QStringLiteral("uninstall.ini")), QSettings::IniFormat);
        const QDir maxima(QDir(m_dir).filePath(QStringLiteral("maxima-5.50.0")));
        const QDir gnuplot(QDir(m_dir).filePath(QStringLiteral("gnuplot")));
        const QString batch = maxima.filePath(QStringLiteral("bin/maxima.bat"));
        const QString bundled = maxima.filePath(QStringLiteral("gnuplot/bin/gnuplot.exe"));
        const QString standalone = gnuplot.filePath(QStringLiteral("bin/gnuplot.exe"));
        QVERIFY(makeExecutable(batch));
        QVERIFY(makeExecutable(bundled));
        QVERIFY(makeExecutable(standalone));
        registry.setValue(QStringLiteral("Other/InstallLocation"), maxima.path());
        QVERIFY(AppSettings::registeredToolPath(registry, QStringLiteral("maxima")).isEmpty());
        registry.setValue(QStringLiteral("maxima-5.50.0/InstallLocation"), maxima.path());
        QCOMPARE(AppSettings::registeredToolPath(registry, QStringLiteral("maxima")), batch);
        QCOMPARE(AppSettings::registeredToolPath(registry, QStringLiteral("gnuplot")), bundled);
        registry.remove(QStringLiteral("maxima-5.50.0/InstallLocation"));
        registry.setValue(QStringLiteral("maxima-5.50.0/UninstallString"),
                          QStringLiteral("\"%1\" /S").arg(maxima.filePath(QStringLiteral("uninstall.exe"))));
        QCOMPARE(AppSettings::registeredToolPath(registry, QStringLiteral("maxima")), batch);
        registry.setValue(QStringLiteral("{guid}_is1/DisplayName"), QStringLiteral("gnuplot 6.0"));
        registry.setValue(QStringLiteral("{guid}_is1/InstallLocation"), gnuplot.path());
        QCOMPARE(AppSettings::registeredToolPath(registry, QStringLiteral("gnuplot")), standalone);
        QVERIFY(AppSettings::registeredToolPath(registry, QStringLiteral("pdflatex")).isEmpty());
        QVERIFY(QFile::remove(batch));
        QVERIFY(AppSettings::registeredToolPath(registry, QStringLiteral("maxima")).isEmpty());
    }

    void installsOnceAndRefreshes()
    {
        AppSettings settings;
        ToolInstaller installer(settings, fake(QStringLiteral("ok")));
        QVERIFY(installer.supported());
        QVERIFY(!installer.busy());
        QVERIFY(calls().isEmpty());
        QSignalSpy paths(&settings, &AppSettings::toolStatusChanged);
        installer.installMissing();
        QVERIFY(installer.busy());
        installer.installMissing();
        QTRY_VERIFY(!installer.busy());
        QVERIFY2(installer.error().isEmpty(), qPrintable(installer.error()));
        QCOMPARE(calls(), QByteArray("maxima gnuplot\n"));
        QVERIFY(settings.maximaAvailable());
        QVERIFY(settings.gnuplotAvailable());
        QCOMPARE(paths.size(), 1);
        installer.installMissing();
        QVERIFY(!installer.busy());
        QCOMPARE(calls(), QByteArray("maxima gnuplot\n"));
    }

    void rechecksBeforeStartingAndPreservesOverrides()
    {
        AppSettings settings;
        const QString custom = QDir(m_dir).filePath(QStringLiteral("my custom maxima.exe"));
        settings.setMaximaPath(custom);
        QVERIFY(!settings.maximaAvailable());
        QVERIFY(makeExecutable(custom));
        ToolInstaller installer(settings, fake(QStringLiteral("ok")));
        installer.installMissing();
        QTRY_VERIFY(!installer.busy());
        QCOMPARE(calls(), QByteArray("gnuplot\n"));
        QCOMPARE(settings.maximaPath(), custom);
        QCOMPARE(settings.resolvedMaximaPath(), custom);
        QVERIFY(settings.gnuplotAvailable());
    }

    void windowsSkipsBundledGnuplot()
    {
        AppSettings settings;
        ToolInstaller installer(settings, fake(QStringLiteral("bundle"), true));
        installer.installMissing();
        QTRY_VERIFY(!installer.busy());
        QCOMPARE(calls(), QByteArray("MaximaTeam.Maxima\n"));
        QVERIFY(settings.gnuplotAvailable());
        QVERIFY(installer.error().isEmpty());
    }

    void windowsInstallsSeparatelyWhenNeeded()
    {
        AppSettings settings;
        ToolInstaller installer(settings, fake(QStringLiteral("ok"), true));
        installer.installMissing();
        QTRY_VERIFY(!installer.busy());
        QCOMPARE(calls(), QByteArray("MaximaTeam.Maxima\ngnuplot.gnuplot\n"));
        QVERIFY(settings.maximaAvailable());
        QVERIFY(settings.gnuplotAvailable());
        QVERIFY(installer.error().isEmpty());
    }

    void partialFailureAndRetry()
    {
        AppSettings settings;
        ToolInstaller installer(settings, fake(QStringLiteral("partial")));
        installer.installMissing();
        QTRY_VERIFY(!installer.busy());
        QVERIFY(!installer.error().isEmpty());
        QVERIFY(settings.maximaAvailable());
        QVERIFY(!settings.gnuplotAvailable());
        installer.installMissing();
        QVERIFY(installer.error().isEmpty());
        QTRY_VERIFY(!installer.busy());
        QCOMPARE(calls(), QByteArray("maxima gnuplot\ngnuplot\n"));
        QVERIFY(!installer.error().isEmpty());
        QVERIFY(makeExecutable(settings.gnuplotPath()));
        settings.refreshToolStatus();
        QVERIFY(installer.error().isEmpty());
    }

    void luaToolsInstalledOnlyForEnabledFeatures()
    {
        AppSettings settings;
        // Maxima and Gnuplot are already installed; only luacheck is missing.
        QVERIFY(makeExecutable(settings.maximaPath()));
        QVERIFY(makeExecutable(settings.gnuplotPath()));
        settings.setLuaLintEnabled(true);
        settings.setLuacheckPath(QDir(m_dir).filePath(QStringLiteral("luacheck.exe")));

        auto backend = fake(QStringLiteral("ok"));
        backend.manager = QStringLiteral("pacman");
        ToolInstaller installer(settings, backend);
        installer.installMissing();
        QTRY_VERIFY(!installer.busy());
        QCOMPARE(calls(), QByteArray("luacheck\n"));
        QVERIFY(settings.luacheckAvailable());
        QVERIFY2(installer.error().isEmpty(), qPrintable(installer.error()));
    }

    void aptInstallsLuacheckUnderItsPackageName()
    {
        AppSettings settings;
        QVERIFY(makeExecutable(settings.maximaPath()));
        QVERIFY(makeExecutable(settings.gnuplotPath()));
        settings.setLuaLintEnabled(true);
        settings.setLuacheckPath(QDir(m_dir).filePath(QStringLiteral("luacheck.exe")));
        settings.setLuaLanguageServerEnabled(true);
        settings.setLuaLanguageServerPath(QDir(m_dir).filePath(QStringLiteral("lua-language-server.exe")));

        auto backend = fake(QStringLiteral("ok"));
        backend.manager = QStringLiteral("apt-get");
        ToolInstaller installer(settings, backend);
        installer.installMissing();
        QTRY_VERIFY(!installer.busy());
        // Only the package that exists on Debian is requested. The language server
        // is not packaged there, so it is offered as a download instead of being
        // dropped silently, and nothing is fetched before the user allows it.
        QCOMPARE(calls(), QByteArray("lua-check\n"));
        QVERIFY(settings.luacheckAvailable());
        QVERIFY(!settings.luaLanguageServerAvailable());
        QVERIFY(installer.error().isEmpty());
        QVERIFY(installer.awaitingConfirmation());
        QVERIFY(installer.activity().contains(QStringLiteral("Lua language server")));
        // TWO rows: luacheck is done, the language server waits for consent.
        const auto rows = installer.progress();
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.at(0).toMap().value(QStringLiteral("state")).toString(), QStringLiteral("installed"));
        const auto serverRow = rows.at(1).toMap();
        QCOMPARE(serverRow.value(QStringLiteral("name")).toString(), QStringLiteral("Lua language server"));
        QCOMPARE(serverRow.value(QStringLiteral("state")).toString(), QStringLiteral("approval"));

        // Declining is reported: the tool stays missing and is named.
        installer.cancel();
        QVERIFY(!installer.awaitingConfirmation());
        QCOMPARE(installer.progress().at(1).toMap().value(QStringLiteral("state")).toString(),
                 QStringLiteral("manual"));
        QVERIFY2(installer.error().contains(QStringLiteral("Lua language server")), qPrintable(installer.error()));
    }

    void pacmanInstallsEveryLuaTool()
    {
        AppSettings settings;
        QVERIFY(makeExecutable(settings.maximaPath()));
        QVERIFY(makeExecutable(settings.gnuplotPath()));
        settings.setLuaLintEnabled(true);
        settings.setLuacheckPath(QDir(m_dir).filePath(QStringLiteral("luacheck.exe")));
        settings.setLuaLanguageServerEnabled(true);
        settings.setLuaLanguageServerPath(QDir(m_dir).filePath(QStringLiteral("lua-language-server.exe")));

        auto backend = fake(QStringLiteral("ok"));
        backend.manager = QStringLiteral("pacman");
        ToolInstaller installer(settings, backend);
        installer.installMissing();
        QTRY_VERIFY(!installer.busy());
        QCOMPARE(calls(), QByteArray("luacheck lua-language-server\n"));
        QVERIFY(settings.luacheckAvailable());
        QVERIFY(settings.luaLanguageServerAvailable());
        QVERIFY2(installer.error().isEmpty(), qPrintable(installer.error()));
    }

    void uninstallableToolsAreReportedNotSkipped()
    {
        AppSettings settings;
        QVERIFY(makeExecutable(settings.maximaPath()));
        QVERIFY(makeExecutable(settings.gnuplotPath()));
        settings.setLuaLintEnabled(true);
        settings.setLuacheckPath(QDir(m_dir).filePath(QStringLiteral("luacheck.exe")));

        // A manager with no Lua packages offers the pinned download instead of
        // finishing quietly, and asks first.
        ToolInstaller installer(settings, fake(QStringLiteral("ok")));
        installer.installMissing();
        QVERIFY(!installer.busy());
        QVERIFY(calls().isEmpty());
        QVERIFY(installer.awaitingConfirmation());
        const auto row = installer.progress().first().toMap();
        QCOMPARE(row.value(QStringLiteral("name")).toString(), QStringLiteral("Luacheck"));
        QCOMPARE(row.value(QStringLiteral("version")).toString(), QStringLiteral("1.2.0"));
        QVERIFY(row.value(QStringLiteral("detail")).toString().contains(QStringLiteral("github.com")));
        QVERIFY(installer.error().isEmpty());
    }

    void progressRowsFollowTheInstall()
    {
        AppSettings settings;
        ToolInstaller installer(settings, fake(QStringLiteral("ok")));
        QVERIFY(installer.progress().isEmpty());
        installer.installMissing();
        QTRY_VERIFY(!installer.busy());
        QVERIFY2(installer.error().isEmpty(), qPrintable(installer.error()));
        const auto rows = installer.progress();
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.at(0).toMap().value(QStringLiteral("name")).toString(), QStringLiteral("Maxima"));
        for (const auto &entry : rows) {
            const auto row = entry.toMap();
            QCOMPARE(row.value(QStringLiteral("state")).toString(), QStringLiteral("installed"));
            QCOMPARE(row.value(QStringLiteral("percent")).toInt(), 100);
            // The row says where the tool ended up, which is what the user needs
            // when the package manager picked the location.
            QVERIFY2(!row.value(QStringLiteral("detail")).toString().isEmpty(),
                     qPrintable(row.value(QStringLiteral("name")).toString()));
        }
    }

    void downloadedToolNeedsConsentAndRejectsBadChecksum()
    {
        AppSettings settings;
        QVERIFY(makeExecutable(settings.maximaPath()));
        QVERIFY(makeExecutable(settings.gnuplotPath()));
        removeManagedTool(QStringLiteral("luacheck"));
        settings.setLuaLintEnabled(true);
        settings.setLuacheckPath(QDir(m_dir).filePath(QStringLiteral("luacheck.exe")));
        settings.refreshToolStatus();
        QVERIFY(!settings.luacheckAvailable());

        const QString managed = QDir(QDir(ToolPackageInstaller::managedRoot()).filePath(QStringLiteral("luacheck")))
                                    .filePath(QStringLiteral("bin/") + executableName(QStringLiteral("luacheck")));

        ToolInstaller installer(settings, fake(QStringLiteral("ok")));
        // A fake payload can never match the pinned checksum, so the download
        // must be refused instead of installing an unverified file.
        installer.setFetcher([](const QUrl &, const ToolPackageInstaller::Progress &progress, QString *) {
            const QByteArray payload = QByteArrayLiteral("#!/bin/sh\nexit 0\n");
            if (progress) {
                progress(payload.size(), payload.size());
            }
            return payload;
        });
        installer.installMissing();
        QVERIFY(installer.awaitingConfirmation());
        QVERIFY(!installer.busy());
        QVERIFY2(!QFileInfo::exists(managed), "nothing may be downloaded before the user allows it");
        QCOMPARE(installer.progress().size(), 1);

        installer.confirmDownloads();
        QVERIFY(!installer.awaitingConfirmation());
        QTRY_VERIFY(!installer.busy());
        QVERIFY2(!QFileInfo::exists(managed), qPrintable(managed));
        QVERIFY(!settings.luacheckAvailable());
        const auto row = installer.progress().first().toMap();
        QCOMPARE(row.value(QStringLiteral("state")).toString(), QStringLiteral("failed"));
        QVERIFY2(row.value(QStringLiteral("detail")).toString().contains(QStringLiteral("checksum")),
                 qPrintable(row.value(QStringLiteral("detail")).toString()));
        QVERIFY2(installer.error().contains(QStringLiteral("checksum")), qPrintable(installer.error()));

        removeManagedTool(QStringLiteral("luacheck"));
        settings.refreshToolStatus();
    }

    void cancelingADownloadLeavesNoInstallation()
    {
        AppSettings settings;
        QVERIFY(makeExecutable(settings.maximaPath()));
        QVERIFY(makeExecutable(settings.gnuplotPath()));
        removeManagedTool(QStringLiteral("luacheck"));
        settings.setLuaLintEnabled(true);
        settings.setLuacheckPath(QDir(m_dir).filePath(QStringLiteral("luacheck.exe")));
        settings.refreshToolStatus();
        QVERIFY(!settings.luacheckAvailable());

        ToolInstaller installer(settings, fake(QStringLiteral("ok")));
        installer.setFetcher([](const QUrl &, const ToolPackageInstaller::Progress &, QString *) {
            QTest::qSleep(200);
            return QByteArrayLiteral("late payload");
        });
        installer.installMissing();
        QVERIFY(installer.awaitingConfirmation());
        installer.confirmDownloads();
        QVERIFY(installer.busy());
        installer.cancel();
        QTRY_VERIFY(!installer.busy());
        QVERIFY(!installer.awaitingConfirmation());
        QVERIFY(!settings.luacheckAvailable());
        const auto row = installer.progress().first().toMap();
        QCOMPARE(row.value(QStringLiteral("state")).toString(), QStringLiteral("manual"));
        QVERIFY2(row.value(QStringLiteral("detail")).toString().contains(QStringLiteral("cancel")),
                 qPrintable(row.value(QStringLiteral("detail")).toString()));
        QVERIFY2(installer.error().contains(QStringLiteral("Luacheck")), qPrintable(installer.error()));
        QVERIFY(!QDir(QDir(ToolPackageInstaller::managedRoot()).filePath(QStringLiteral("luacheck"))).exists());
    }

    void failedPackageManagerStillOffersMissingDownload()
    {
        AppSettings settings;
        QVERIFY(makeExecutable(settings.maximaPath()));
        QVERIFY(makeExecutable(settings.gnuplotPath()));
        removeManagedTool(QStringLiteral("lua-language-server"));
        settings.setLuaLintEnabled(true);
        settings.setLuaLanguageServerEnabled(true);
        settings.setLuacheckPath(QDir(m_dir).filePath(QStringLiteral("luacheck.exe")));
        settings.setLuaLanguageServerPath(
            QDir(m_dir).filePath(QStringLiteral("missing-lua-language-server.exe")));

        auto backend = fake(QStringLiteral("partial"));
        backend.manager = QStringLiteral("apt-get");
        ToolInstaller installer(settings, backend);
        installer.installMissing();
        QElapsedTimer wait;
        wait.start();
        while (!installer.awaitingConfirmation() && wait.elapsed() < 5000) {
            QTest::qWait(20);
        }
        QVERIFY2(installer.awaitingConfirmation(),
                 qPrintable(QStringLiteral("busy=%1 error=%2 activity=%3 calls=%4")
                                .arg(installer.busy())
                                .arg(installer.error(), installer.activity(), QString::fromLatin1(calls()))));
        QVERIFY(!installer.busy());
        QVERIFY(settings.luacheckAvailable());
        QVERIFY(!settings.luaLanguageServerAvailable());
        const auto rows = installer.progress();
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.at(0).toMap().value(QStringLiteral("state")).toString(), QStringLiteral("installed"));
        QCOMPARE(rows.at(1).toMap().value(QStringLiteral("state")).toString(), QStringLiteral("approval"));
        installer.cancel();
        QVERIFY2(installer.error().contains(QStringLiteral("Lua language server")), qPrintable(installer.error()));
        QVERIFY2(!installer.error().contains(QStringLiteral("Luacheck")), qPrintable(installer.error()));
    }

    void nothingIsInstalledWhenEveryToolIsPresent()
    {
        AppSettings settings;
        QVERIFY(makeExecutable(settings.maximaPath()));
        QVERIFY(makeExecutable(settings.gnuplotPath()));
        const QString luacheck = QDir(m_dir).filePath(executableName(QStringLiteral("luacheck")));
        QVERIFY(makeExecutable(luacheck));
        settings.setLuaLintEnabled(true);
        settings.setLuacheckPath(luacheck);

        auto backend = fake(QStringLiteral("ok"));
        backend.manager = QStringLiteral("pacman");
        ToolInstaller installer(settings, backend);
        installer.installMissing();
        // Everything the enabled feature needs is there, so nothing is started.
        QVERIFY(!installer.busy());
        QVERIFY(calls().isEmpty());
        QVERIFY2(installer.error().isEmpty(), qPrintable(installer.error()));
    }

    void unavailableFailedStartCancelAndUndetected()
    {
        AppSettings settings;
        const QList<ToolInstaller::Backend> backends = {
            {}, {QDir(m_dir).filePath(QStringLiteral("missing-installer.exe")), {}, false},
            fake(QStringLiteral("cancel")), fake(QStringLiteral("noop"))};
        for (const auto &backend : backends) {
            ToolInstaller installer(settings, backend);
            QCOMPARE(installer.supported(), !backend.program.isEmpty());
            installer.installMissing();
            QTRY_VERIFY(!installer.busy());
            QVERIFY(!installer.error().isEmpty());
            QVERIFY(!settings.maximaAvailable());
            QVERIFY(!settings.gnuplotAvailable());
            for (const QVariant &entry : installer.progress()) {
                const QString state = entry.toMap().value(QStringLiteral("state")).toString();
                QVERIFY2(state != QStringLiteral("installing") && state != QStringLiteral("waiting"),
                         qPrintable(state));
            }
        }

        // An unsupported backend must not queue an empty package-manager command
        // for a tool that has a download offer: Maxima becomes manual and the
        // download question is asked immediately.
        AppSettings luaSettings;
        luaSettings.resetToDefaults();
        luaSettings.setMaximaPath(QDir(m_dir).filePath(QStringLiteral("missing-maxima.exe")));
        luaSettings.setGnuplotPath(QDir(m_dir).filePath(QStringLiteral("gnuplot.exe")));
        QVERIFY(makeExecutable(luaSettings.gnuplotPath()));
        removeManagedTool(QStringLiteral("luacheck"));
        luaSettings.setLuaLintEnabled(true);
        luaSettings.setLuaLanguageServerEnabled(false);
        luaSettings.setLuacheckPath(QDir(m_dir).filePath(QStringLiteral("missing-luacheck.exe")));
        luaSettings.refreshToolStatus();
        QVERIFY(!luaSettings.maximaAvailable());
        QVERIFY(!luaSettings.luacheckAvailable());

        ToolInstaller luaInstaller(luaSettings, {});
        QVERIFY(!luaInstaller.supported());
        luaInstaller.installMissing();
        QVERIFY(!luaInstaller.busy());
        QVERIFY(luaInstaller.awaitingConfirmation());
        const QVariantList luaRows = luaInstaller.progress();
        QCOMPARE(luaRows.size(), 2);
        QCOMPARE(luaRows.at(0).toMap().value(QStringLiteral("state")).toString(), QStringLiteral("manual"));
        QCOMPARE(luaRows.at(1).toMap().value(QStringLiteral("state")).toString(), QStringLiteral("approval"));
        luaInstaller.cancel();
    }

    void cancelStopsQueuedInstallsEvenOnZeroExit()
    {
        AppSettings settings;
        auto backend = fake(QStringLiteral("slow-ok"), true); // winget runs one package per invocation
        ToolInstaller installer(settings, backend);
        installer.installMissing();
        QVERIFY(installer.busy());
        // Request cancellation once the first process has started; even if it
        // finishes with exit code 0, the second queued tool must not start.
        QTRY_VERIFY(!calls().isEmpty());
        installer.cancel();
        QTRY_VERIFY(!installer.busy());
        const QStringList lines = QString::fromUtf8(calls()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        QCOMPARE(lines.size(), 1);
        QVERIFY2(installer.error().contains(QStringLiteral("cancel"), Qt::CaseInsensitive),
                 qPrintable(installer.error()));
    }
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() >= 5 && args.at(1) == QStringLiteral("--simulate")) {
        return simulateInstall(args);
    }
    TestToolInstaller test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_toolinstaller.moc"
