#include "app/AppSettings.h"
#include "app/ToolInstaller.h"

#include <KLocalizedString>

#include <QDir>
#include <QFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

static bool makeExecutable(const QString &path)
{
    QFile file(path);
    if (!QDir().mkpath(QFileInfo(path).absolutePath()) || !file.open(QIODevice::WriteOnly)) {
        return false;
    }
    file.close();
    return file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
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
    if (args.contains(QStringLiteral("maxima")) || args.contains(QStringLiteral("MaximaTeam.Maxima"))) {
        if (!makeExecutable(dir.filePath(QStringLiteral("maxima.exe")))) return 3;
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
    }

    void cleanup()
    {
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
        for (auto manager : managers) {
            const QString path = bin.filePath(manager.takeFirst());
            QVERIFY(makeExecutable(path));
            const auto backend = ToolInstaller::linuxBackend(m_dir);
            QCOMPARE(backend.program, bin.filePath(QStringLiteral("pkexec")));
            const QStringList prefix = QStringList{QStringLiteral("--disable-internal-agent"), path} + manager;
            QCOMPARE(backend.arguments(true, false), prefix + QStringList{QStringLiteral("maxima")});
            QCOMPARE(backend.arguments(false, true), prefix + QStringList{QStringLiteral("gnuplot")});
            QCOMPARE(backend.arguments(true, true), prefix + QStringList({QStringLiteral("maxima"), QStringLiteral("gnuplot")}));
            QVERIFY(backend.arguments(false, false).isEmpty());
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
        QCOMPARE(backend.arguments(true, true), prefix + QStringList{QStringLiteral("MaximaTeam.Maxima")});
        QCOMPARE(backend.arguments(false, true), prefix + QStringList{QStringLiteral("gnuplot.gnuplot")});
        QVERIFY(backend.arguments(false, false).isEmpty());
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
        }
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
