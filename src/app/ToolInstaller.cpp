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

QString ToolInstaller::toolName(Tool tool)
{
    switch (tool) {
    case Tool::Maxima:
        return QStringLiteral("Maxima");
    case Tool::Gnuplot:
        return QStringLiteral("Gnuplot");
    case Tool::Luacheck:
        return QStringLiteral("Luacheck");
    case Tool::Selene:
        return QStringLiteral("Selene");
    case Tool::LuaLanguageServer:
        return i18n("Lua language server");
    }
    return {};
}

QString ToolInstaller::toolList(const QList<Tool> &tools)
{
    QStringList names;
    names.reserve(tools.size());
    for (const Tool tool : tools) {
        names << toolName(tool);
    }
    return names.join(i18nc("list separator", ", "));
}

QString ToolInstaller::Backend::packageFor(Tool tool) const
{
    if (winget) {
        switch (tool) {
        case Tool::Maxima:
            return QStringLiteral("MaximaTeam.Maxima");
        case Tool::Gnuplot:
            return QStringLiteral("gnuplot.gnuplot");
        case Tool::LuaLanguageServer:
            return QStringLiteral("LuaLS.lua-language-server");
        case Tool::Luacheck:
        case Tool::Selene:
            // No verified winget identifier for these two.
            return {};
        }
        return {};
    }

    if (manager == QLatin1String("pacman")) {
        switch (tool) {
        case Tool::Maxima:
            return QStringLiteral("maxima");
        case Tool::Gnuplot:
            return QStringLiteral("gnuplot");
        case Tool::Luacheck:
            return QStringLiteral("luacheck");
        case Tool::Selene:
            return QStringLiteral("selene");
        case Tool::LuaLanguageServer:
            return QStringLiteral("lua-language-server");
        }
        return {};
    }

    if (manager == QLatin1String("apt-get")) {
        switch (tool) {
        case Tool::Maxima:
            return QStringLiteral("maxima");
        case Tool::Gnuplot:
            return QStringLiteral("gnuplot");
        case Tool::Luacheck:
            // Debian and Ubuntu ship luacheck under this name.
            return QStringLiteral("lua-check");
        case Tool::Selene:
        case Tool::LuaLanguageServer:
            return {};
        }
        return {};
    }

    // dnf, zypper and every unrecognized manager: the official repositories carry
    // Maxima and Gnuplot only. luacheck is on LuaRocks, lua-language-server on
    // COPR, and both would need unofficial sources.
    switch (tool) {
    case Tool::Maxima:
        return QStringLiteral("maxima");
    case Tool::Gnuplot:
        return QStringLiteral("gnuplot");
    default:
        return {};
    }
}

QList<ToolInstaller::Tool> ToolInstaller::Backend::installable(const QList<Tool> &tools) const
{
    QList<Tool> supportedTools;
    for (const Tool tool : tools) {
        if (!packageFor(tool).isEmpty()) {
            supportedTools << tool;
        }
    }
    return supportedTools;
}

QStringList ToolInstaller::Backend::packagesFor(const QList<Tool> &tools) const
{
    QStringList packages;
    for (const Tool tool : installable(tools)) {
        packages << packageFor(tool);
    }
    return packages;
}

QStringList ToolInstaller::Backend::arguments(const QStringList &packages) const
{
    if (packages.isEmpty()) {
        return {};
    }
    return prefix + packages;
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
        const QString manager = command.first();
        command.first() = bin.filePath(command.first());
        if (QFileInfo(command.first()).isFile()) {
            command.prepend(QStringLiteral("--disable-internal-agent"));
            return {pkexec, command, false, manager};
        }
    }
    return {};
}

ToolInstaller::Backend ToolInstaller::wingetBackend(const QString &program)
{
    return {program,
            {QStringLiteral("install"), QStringLiteral("--source"), QStringLiteral("winget"),
             QStringLiteral("--exact"), QStringLiteral("--no-upgrade"), QStringLiteral("--disable-interactivity"),
             QStringLiteral("--id")},
            true,
            QStringLiteral("winget")};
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

bool ToolInstaller::toolAvailable(Tool tool) const
{
    switch (tool) {
    case Tool::Maxima:
        return m_settings.maximaAvailable();
    case Tool::Gnuplot:
        return m_settings.gnuplotAvailable();
    case Tool::Luacheck:
        return m_settings.luacheckAvailable();
    case Tool::Selene:
        return m_settings.seleneAvailable();
    case Tool::LuaLanguageServer:
        return m_settings.luaLanguageServerAvailable();
    }
    return false;
}

QList<ToolInstaller::Tool> ToolInstaller::missingTools() const
{
    QList<Tool> missing;
    if (!m_settings.maximaAvailable()) {
        missing << Tool::Maxima;
    }
    if (!m_settings.gnuplotAvailable()) {
        missing << Tool::Gnuplot;
    }
    // Lua tooling is installed only for a feature the user enabled, and selene is
    // never installed for them: nothing consumes it at run time.
    if (m_settings.luaLintEnabled() && !m_settings.luacheckAvailable()) {
        missing << Tool::Luacheck;
    }
    if (m_settings.luaLanguageServerEnabled() && !m_settings.luaLanguageServerAvailable()) {
        missing << Tool::LuaLanguageServer;
    }
    return missing;
}

void ToolInstaller::installMissing()
{
    if (m_busy) {
        return;
    }
    m_settings.refreshToolStatus();
    const QList<Tool> missing = missingTools();
    if (missing.isEmpty()) {
        return;
    }
    if (!supported()) {
        finish(i18n("Automatic installation is unavailable. Install the missing tools and select Re-check Tools in Settings."));
        return;
    }

    m_queue = m_backend.installable(missing);
    if (m_queue.isEmpty()) {
        // Reporting this is the point: silently doing nothing would look like a
        // successful install.
        finish(i18n("Install %1 manually, then select Re-check Tools in Settings.",
                    toolList(missing)));
        return;
    }

    m_error.clear();
    m_busy = true;
    Q_EMIT stateChanged();
    startNext();
}

void ToolInstaller::startNext()
{
    // A tool can arrive with an earlier package: some Maxima distributions bundle
    // Gnuplot.
    while (!m_queue.isEmpty() && toolAvailable(m_queue.first())) {
        m_queue.removeFirst();
    }
    if (m_queue.isEmpty()) {
        conclude();
        return;
    }

    QStringList packages;
    if (m_backend.winget) {
        // winget takes one identifier per invocation.
        const QString package = m_backend.packageFor(m_queue.takeFirst());
        if (!package.isEmpty()) {
            packages << package;
        }
    } else {
        for (const Tool tool : std::as_const(m_queue)) {
            const QString package = m_backend.packageFor(tool);
            if (!package.isEmpty()) {
                packages << package;
            }
        }
        m_queue.clear();
    }
    if (packages.isEmpty()) {
        startNext();
        return;
    }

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
    connect(process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        m_settings.refreshToolStatus();
        // A failing package must not hide one that did install, and a manager can
        // report an error for a tool another package already brought along.
        if ((status != QProcess::NormalExit || code != 0) && !missingTools().isEmpty()) {
            m_queue.clear();
            finish(i18n("Installation was canceled or failed. Check your connection and permissions, then try again."));
            return;
        }
        startNext();
    });
    process->start(m_backend.program, m_backend.arguments(packages));
}

void ToolInstaller::conclude()
{
    m_settings.refreshToolStatus();
    const QList<Tool> stillMissing = missingTools();
    if (stillMissing.isEmpty()) {
        finish({});
        return;
    }
    finish(i18n("Installed what this system provides. Install %1 manually, then select Re-check Tools in Settings.",
                toolList(stillMissing)));
}

void ToolInstaller::finish(const QString &error)
{
    m_error = error;
    m_busy = false;
    Q_EMIT stateChanged();
}
