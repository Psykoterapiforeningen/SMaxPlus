#include "ToolInstaller.h"
#include "AppSettings.h"

#include <KLocalizedString>

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <utility>

ToolInstaller::ToolInstaller(AppSettings &settings, Backend backend, QObject *parent)
    : QObject(parent)
    , m_settings(settings)
    , m_backend(std::move(backend))
{
    connect(&settings, &AppSettings::toolStatusChanged, this, [this]() {
        if (!m_busy && !m_error.isEmpty()) {
            m_error.clear();
            Q_EMIT stateChanged();
        }
    });
}

QStringList ToolInstaller::Backend::arguments(bool maxima, bool gnuplot) const
{
    if (!maxima && !gnuplot) {
        return {};
    }
    QStringList args = prefix;
    if (winget) {
        args << (maxima ? QStringLiteral("MaximaTeam.Maxima") : QStringLiteral("gnuplot.gnuplot"));
    } else {
        if (maxima) args << QStringLiteral("maxima");
        if (gnuplot) args << QStringLiteral("gnuplot");
    }
    return args;
}

ToolInstaller::Backend ToolInstaller::linuxBackend(const QString &binDir)
{
    const QDir bin(binDir);
    const QString pkexec = bin.filePath(QStringLiteral("pkexec"));
    if (!QFileInfo(pkexec).isFile()) {
        return {};
    }
    const QList<QStringList> commands = {
        {QStringLiteral("apt-get"), QStringLiteral("-y"), QStringLiteral("--no-remove"), QStringLiteral("install")},
        {QStringLiteral("dnf"), QStringLiteral("-y"), QStringLiteral("install")},
        {QStringLiteral("pacman"), QStringLiteral("-S"), QStringLiteral("--needed"), QStringLiteral("--noconfirm")},
        {QStringLiteral("zypper"), QStringLiteral("--non-interactive"), QStringLiteral("install")},
    };
    for (auto command : commands) {
        command.first() = bin.filePath(command.first());
        if (QFileInfo(command.first()).isFile()) {
            command.prepend(QStringLiteral("--disable-internal-agent"));
            return {pkexec, command};
        }
    }
    return {};
}

ToolInstaller::Backend ToolInstaller::wingetBackend(const QString &program)
{
    return {program, {QStringLiteral("install"), QStringLiteral("--source"), QStringLiteral("winget"),
                      QStringLiteral("--exact"), QStringLiteral("--no-upgrade"),
                      QStringLiteral("--disable-interactivity"), QStringLiteral("--id")}, true};
}

ToolInstaller::Backend ToolInstaller::systemBackend()
{
#ifdef Q_OS_LINUX
    // Never use PATH, notebook data or user-supplied paths for elevated commands.
    return linuxBackend(QStringLiteral("/usr/bin"));
#elif defined(Q_OS_WIN)
    const QString local = qEnvironmentVariable("LOCALAPPDATA");
    const QString winget = QDir(local).filePath(QStringLiteral("Microsoft/WindowsApps/winget.exe"));
    if (QDir::isAbsolutePath(local) && QFileInfo::exists(winget)) {
        return wingetBackend(winget);
    }
#endif
    return {};
}

void ToolInstaller::installMissing()
{
    if (m_busy) {
        return;
    }
    m_settings.refreshToolStatus();
    const bool maxima = !m_settings.maximaAvailable();
    const bool gnuplot = !m_settings.gnuplotAvailable();
    if (!maxima && !gnuplot) {
        return;
    }
    if (!supported()) {
        finish(i18n("Automatic installation is unavailable. Install the missing tools and select Re-check Tools in Settings."));
        return;
    }
    m_error.clear();
    m_busy = true;
    Q_EMIT stateChanged();
    start(maxima, gnuplot);
}

void ToolInstaller::start(bool maxima, bool gnuplot)
{
    // Let a running package transaction outlive the window if the app exits.
    auto *process = new QProcess;
    process->setStandardInputFile(QProcess::nullDevice());
    process->setStandardOutputFile(QProcess::nullDevice());
    process->setStandardErrorFile(QProcess::nullDevice());
    connect(process, &QProcess::errorOccurred, process, [process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            process->deleteLater();
        }
    });
    connect(process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            finish(i18n("Could not start the installer. Install the missing tools manually and select Re-check Tools in Settings."));
        }
    });
    connect(process, &QProcess::finished, process, &QObject::deleteLater);
    connect(process, &QProcess::finished, this, [this, maxima, gnuplot](int code, QProcess::ExitStatus status) {
        m_settings.refreshToolStatus();
        if (m_settings.maximaAvailable() && m_settings.gnuplotAvailable()) {
            finish({});
        } else if (status != QProcess::NormalExit || code != 0) {
            finish(i18n("Installation was canceled or failed. Check your connection and permissions, then try again."));
        } else if (m_backend.winget && maxima && gnuplot && m_settings.maximaAvailable()) {
            // Some Maxima distributions already include Gnuplot.
            start(false, true);
        } else {
            finish(i18n("The installer finished, but some tools are still missing. Check their paths in Settings."));
        }
    });
    process->start(m_backend.program, m_backend.arguments(maxima, gnuplot));
}

void ToolInstaller::finish(const QString &error)
{
    m_error = error;
    m_busy = false;
    Q_EMIT stateChanged();
}
