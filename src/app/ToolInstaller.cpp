#include "ToolInstaller.h"
#include "AppSettings.h"

#include <KFormat>
#include <KLocalizedString>

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QUrl>
#include <QtConcurrent>
#include <utility>

namespace {

QString hostOf(const QString &url)
{
    return QUrl(url).host();
}

} // namespace

ToolInstaller::ToolInstaller(AppSettings &settings, Backend backend, QObject *parent)
    : QObject(parent)
    , m_settings(settings)
    , m_backend(std::move(backend))
{
    connect(&settings, &AppSettings::toolStatusChanged, this, [this]() {
        if (!m_busy && !m_awaitingConfirmation && !m_error.isEmpty()) {
            m_error.clear();
            Q_EMIT stateChanged();
        }
    });
    connect(&m_downloadWatcher, &QFutureWatcherBase::finished, this, [this]() {
        handleDownloadFinished(m_downloadWatcher.result());
    });
}

ToolInstaller::~ToolInstaller()
{
    m_cancelRequested = true;
    if (m_downloadCancel) {
        m_downloadCancel->store(true);
    }
    m_downloadWatcher.disconnect(this);
    if (m_downloadWatcher.isRunning()) {
        m_downloadWatcher.waitForFinished();
    }
}

void ToolInstaller::setFetcher(ToolPackageInstaller::Fetcher fetcher)
{
    m_packageInstaller = ToolPackageInstaller(std::move(fetcher));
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

QString ToolInstaller::downloadKey(Tool tool)
{
    switch (tool) {
    case Tool::Luacheck:
        return QStringLiteral("luacheck");
    case Tool::LuaLanguageServer:
        return QStringLiteral("lua-language-server");
    case Tool::Maxima:
    case Tool::Gnuplot:
        // Distributions install these themselves, and their releases are
        // installers or archives this app will not place for the user.
        return {};
    }
    return {};
}

QString ToolInstaller::managedDirectory()
{
    return ToolPackageInstaller::managedRoot();
}

QString ToolInstaller::stateName(RowState state)
{
    switch (state) {
    case RowState::Waiting:
        return QStringLiteral("waiting");
    case RowState::Installing:
        return QStringLiteral("installing");
    case RowState::Downloading:
        return QStringLiteral("downloading");
    case RowState::Approval:
        return QStringLiteral("approval");
    case RowState::Installed:
        return QStringLiteral("installed");
    case RowState::Failed:
        return QStringLiteral("failed");
    case RowState::Manual:
        return QStringLiteral("manual");
    }
    return {};
}

QString ToolInstaller::Backend::packageFor(Tool tool) const
{
    if (program.trimmed().isEmpty()) {
        return {};
    }
    if (winget) {
        switch (tool) {
        case Tool::Maxima:
            return QStringLiteral("MaximaTeam.Maxima");
        case Tool::Gnuplot:
            return QStringLiteral("gnuplot.gnuplot");
        case Tool::LuaLanguageServer:
            return QStringLiteral("LuaLS.lua-language-server");
        case Tool::Luacheck:
            // No verified winget identifier for luacheck.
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
    case Tool::Luacheck:
    case Tool::LuaLanguageServer:
        return {};
    }
    return {};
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
    case Tool::LuaLanguageServer:
        return m_settings.luaLanguageServerAvailable();
    }
    return false;
}

QString ToolInstaller::resolvedPath(Tool tool) const
{
    switch (tool) {
    case Tool::Maxima:
        return m_settings.resolvedMaximaPath();
    case Tool::Gnuplot:
        return m_settings.resolvedGnuplotPath();
    case Tool::Luacheck:
        return m_settings.resolvedLuacheckPath();
    case Tool::LuaLanguageServer:
        return m_settings.resolvedLuaLanguageServerPath();
    }
    return {};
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
    // Lua tooling is installed only for a feature the user enabled.
    if (m_settings.luaLintEnabled() && !m_settings.luacheckAvailable()) {
        missing << Tool::Luacheck;
    }
    if (m_settings.luaLanguageServerEnabled() && !m_settings.luaLanguageServerAvailable()) {
        missing << Tool::LuaLanguageServer;
    }
    return missing;
}

QVariantList ToolInstaller::progress() const
{
    QVariantList list;
    list.reserve(m_rows.size());
    for (const Row &row : m_rows) {
        QVariantMap entry;
        entry.insert(QStringLiteral("name"), row.name);
        entry.insert(QStringLiteral("state"), stateName(row.state));
        entry.insert(QStringLiteral("detail"), row.detail);
        entry.insert(QStringLiteral("percent"), row.percent);
        entry.insert(QStringLiteral("version"), row.package.version);
        list.append(entry);
    }
    return list;
}

QString ToolInstaller::activity() const
{
    if (m_awaitingConfirmation) {
        QList<Tool> tools;
        for (const Row &row : m_rows) {
            if (row.state == RowState::Approval) {
                tools << row.tool;
            }
        }
        return i18n("Ready to download %1.", toolList(tools));
    }
    if (!m_busy) {
        return {};
    }
    for (const Row &row : m_rows) {
        if (row.state == RowState::Downloading) {
            return i18n("Downloading %1…", row.name);
        }
        if (row.state == RowState::Installing) {
            return row.byPackage ? i18n("Installing %1 with %2…", row.name, m_backend.manager)
                                 : i18n("Installing %1…", row.name);
        }
    }
    return i18n("Installing tools…");
}

ToolInstaller::Row *ToolInstaller::rowFor(Tool tool)
{
    for (Row &row : m_rows) {
        if (row.tool == tool) {
            return &row;
        }
    }
    return nullptr;
}

void ToolInstaller::setRowState(Row &row, RowState state, const QString &detail)
{
    row.state = state;
    if (!detail.isNull()) {
        row.detail = detail;
    }
}

void ToolInstaller::buildRows(const QList<Tool> &missing)
{
    m_rows.clear();
    m_queue.clear();
    for (const Tool tool : missing) {
        Row row;
        row.tool = tool;
        row.name = toolName(tool);
        const QString package = m_backend.packageFor(tool);
        if (!package.isEmpty()) {
            row.byPackage = true;
            row.detail = m_backend.manager;
        } else {
            row.package = ToolPackageInstaller::packageFor(downloadKey(tool));
            if (row.package.url.isEmpty()) {
                setRowState(row, RowState::Manual,
                            i18n("No package and no download for this system. Install it by hand, then select "
                                 "Re-check Tools."));
            } else {
                // The name has a column of its own in the list, so the detail only
                // carries what the user cannot see there.
                setRowState(row, RowState::Approval,
                            i18n("%1 · %2 from %3", row.package.version,
                                 KFormat().formatByteSize(row.package.bytes), hostOf(row.package.url)));
            }
        }
        m_rows.append(row);
        if (row.byPackage) {
            m_queue.append(tool);
        }
    }
}

bool ToolInstaller::hasDownloadOffer() const
{
    for (const Row &row : m_rows) {
        if (!row.package.url.isEmpty() && !toolAvailable(row.tool)) {
            return true;
        }
    }
    return false;
}

void ToolInstaller::failRunningRows(const QString &detail)
{
    for (Row &row : m_rows) {
        if (row.state == RowState::Installing || row.state == RowState::Waiting) {
            setRowState(row, RowState::Failed, detail);
        }
    }
}

void ToolInstaller::installMissing()
{
    if (m_busy || m_awaitingConfirmation) {
        return;
    }
    m_settings.refreshToolStatus();
    const QList<Tool> missing = missingTools();
    if (missing.isEmpty()) {
        m_error.clear();
        m_rows.clear();
        Q_EMIT stateChanged();
        return;
    }

    m_cancelRequested = false;
    buildRows(missing);
    m_error.clear();

    bool canDownload = false;
    for (const Row &row : std::as_const(m_rows)) {
        if (!row.package.url.isEmpty()) {
            canDownload = true;
        }
    }
    if (!supported() && !canDownload) {
        const QString message = i18n("Automatic installation is unavailable. Install the missing tools and select "
                                     "Re-check Tools in Settings.");
        m_queue.clear();
        failRunningRows(message);
        finish(message);
        return;
    }

    if (m_queue.isEmpty()) {
        // Nothing the package manager can do; only downloads are left.
        askForDownloads();
        return;
    }
    m_busy = true;
    Q_EMIT stateChanged();
    startNext();
}

void ToolInstaller::startNext()
{
    // A tool can arrive with an earlier package: some Maxima distributions bundle
    // Gnuplot.
    while (!m_queue.isEmpty() && toolAvailable(m_queue.first())) {
        if (Row *row = rowFor(m_queue.first())) {
            setRowState(*row, RowState::Installed, resolvedPath(row->tool));
        }
        m_queue.removeFirst();
    }
    if (m_queue.isEmpty()) {
        askForDownloads();
        return;
    }

    QStringList packages;
    if (m_backend.winget) {
        // winget takes one identifier per invocation.
        const Tool tool = m_queue.takeFirst();
        const QString package = m_backend.packageFor(tool);
        if (!package.isEmpty()) {
            packages << package;
            if (Row *row = rowFor(tool)) {
                setRowState(*row, RowState::Installing);
            }
        }
    } else {
        for (const Tool tool : std::as_const(m_queue)) {
            const QString package = m_backend.packageFor(tool);
            if (!package.isEmpty()) {
                packages << package;
                if (Row *row = rowFor(tool)) {
                    setRowState(*row, RowState::Installing);
                }
            }
        }
        m_queue.clear();
    }
    if (packages.isEmpty()) {
        startNext();
        return;
    }
    Q_EMIT stateChanged();

    // Let a running package transaction outlive the window if the app exits.
    m_backendOutput.clear();
    auto *process = new QProcess;
    m_process = process;
    process->setStandardInputFile(QProcess::nullDevice());
    process->setProcessChannelMode(QProcess::MergedChannels);
    connect(process, &QProcess::readyRead, this, [this, process]() {
        // Keep the tail only: a package transaction can be chatty, and the point
        // is the last error line, not the whole log.
        const QString text = QString::fromLocal8Bit(process->readAll());
        m_backendOutput += text;
        if (m_backendOutput.size() > 8192) {
            m_backendOutput = m_backendOutput.right(8192);
        }
    });
    connect(process, &QProcess::errorOccurred, process, [process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            process->deleteLater();
        }
    });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) {
            return;
        }
        if (m_process == process) {
            m_process.clear();
        }
        const QString detail = process->errorString();
        failRunningRows(detail);
        m_queue.clear();
        if (m_cancelRequested) {
            m_cancelRequested = false;
            finish(i18n("Installation was canceled."));
            return;
        }
        if (hasDownloadOffer()) {
            askForDownloads();
            return;
        }
        finish(i18n("Could not start the installer. Install the missing tools manually and select Re-check Tools "
                    "in Settings."));
    });
    connect(process, &QProcess::finished, process, &QObject::deleteLater);
    connect(process, &QProcess::finished, this, [this, process](int code, QProcess::ExitStatus status) {
        if (m_process == process) {
            m_process.clear();
        }
        m_settings.refreshToolStatus();
        // Record tools that did install before judging the exit code, so one
        // failing package cannot mark its successful siblings as failed.
        for (Row &row : m_rows) {
            if (toolAvailable(row.tool)) {
                setRowState(row, RowState::Installed, resolvedPath(row.tool));
            }
        }
        if (m_cancelRequested) {
            m_cancelRequested = false;
            m_queue.clear();
            failRunningRows(i18n("Installation was canceled."));
            finish(i18n("Installation was canceled."));
            return;
        }
        const bool failed = status != QProcess::NormalExit || code != 0;
        if (failed) {
            QString detail;
            const QStringList lines = m_backendOutput.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
            if (!lines.isEmpty()) {
                detail = lines.last().trimmed();
            }
            failRunningRows(detail);
            m_queue.clear();
            // A package-manager failure must not hide a download offer for a
            // tool the manager does not carry.
            if (hasDownloadOffer()) {
                askForDownloads();
                return;
            }
            finish(i18n("Installation was canceled or failed. Check your connection and permissions, then try "
                        "again."));
            return;
        }
        startNext();
    });
    process->start(m_backend.program, m_backend.arguments(packages));
}

void ToolInstaller::askForDownloads()
{
    m_settings.refreshToolStatus();
    for (Row &row : m_rows) {
        if (row.byPackage && toolAvailable(row.tool)) {
            setRowState(row, RowState::Installed, resolvedPath(row.tool));
        }
    }
    bool anyDownload = false;
    for (Row &row : m_rows) {
        if (!row.package.url.isEmpty() && !toolAvailable(row.tool)) {
            row.percent = 0;
            setRowState(row, RowState::Approval);
            anyDownload = true;
        }
    }
    m_busy = false;
    m_awaitingConfirmation = anyDownload;
    if (anyDownload) {
        // Nothing leaves the machine before the user allows the download.
        Q_EMIT stateChanged();
        return;
    }
    conclude();
}

void ToolInstaller::confirmDownloads()
{
    if (!m_awaitingConfirmation || m_busy) {
        return;
    }
    m_awaitingConfirmation = false;
    m_busy = true;
    m_cancelRequested = false;
    Q_EMIT stateChanged();
    runDownloads();
}

void ToolInstaller::runDownloads()
{
    m_downloadJobs.clear();
    m_downloadWarnings.clear();
    for (const Row &row : std::as_const(m_rows)) {
        if (row.package.url.isEmpty() || toolAvailable(row.tool)) {
            continue;
        }
        DownloadJob job;
        job.tool = row.tool;
        job.name = row.name;
        job.package = row.package;
        m_downloadJobs.append(job);
    }
    startNextDownload();
}

void ToolInstaller::startNextDownload()
{
    while (!m_downloadJobs.isEmpty()) {
        const DownloadJob job = m_downloadJobs.takeFirst();
        if (toolAvailable(job.tool)) {
            if (Row *row = rowFor(job.tool)) {
                setRowState(*row, RowState::Installed, resolvedPath(job.tool));
                row->percent = 100;
            }
            continue;
        }
        m_currentDownload = job;
        if (Row *row = rowFor(job.tool)) {
            row->percent = 0;
            setRowState(*row, RowState::Downloading);
        }
        Q_EMIT stateChanged();

        auto cancelFlag = std::make_shared<std::atomic_bool>(false);
        m_downloadCancel = cancelFlag;
        ToolPackageInstaller installer = m_packageInstaller;
        const QString root = managedDirectory();
        const Tool tool = job.tool;
        const qint64 expectedBytes = job.package.bytes;
        m_downloadWatcher.setFuture(QtConcurrent::run(
            [this, installer, job, root, cancelFlag, tool, expectedBytes]() mutable {
                int lastEmitted = -1;
                const ToolPackageInstaller::Progress progress =
                    [this, cancelFlag, tool, expectedBytes, lastEmitted](qint64 received,
                                                                         qint64 total) mutable {
                        if (cancelFlag->load()) {
                            return;
                        }
                        const qint64 effective = total > 0 ? total : expectedBytes;
                        if (effective <= 0) {
                            return;
                        }
                        const int percent = int(qBound<qint64>(qint64(0), received * 100 / effective, qint64(100)));
                        if (percent == lastEmitted
                            || (lastEmitted >= 0 && percent < 100 && percent - lastEmitted < 10)) {
                            return;
                        }
                        lastEmitted = percent;
                        QMetaObject::invokeMethod(
                            this,
                            [this, tool, percent]() {
                                if (Row *row = rowFor(tool); row && row->state == RowState::Downloading) {
                                    row->percent = percent;
                                    Q_EMIT stateChanged();
                                }
                            },
                            Qt::QueuedConnection);
                    };
                const ToolPackageInstaller::Cancel cancel = [cancelFlag]() { return cancelFlag->load(); };
                return installer.install(job.package, root, progress, cancel);
            }));
        return;
    }

    m_downloadCancel.reset();
    if (m_downloadWarnings.isEmpty()) {
        conclude();
        return;
    }
    m_settings.refreshToolStatus();
    const QList<Tool> stillMissing = missingTools();
    QString message = m_downloadWarnings.join(QLatin1Char(' '));
    if (!stillMissing.isEmpty()) {
        message = i18n("%1 Install %2 manually, then select Re-check Tools in Settings.", message,
                       toolList(stillMissing));
    }
    finish(message);
}

void ToolInstaller::handleDownloadFinished(const ToolPackageInstaller::Result &result)
{
    m_downloadCancel.reset();
    m_settings.refreshToolStatus();
    Row *row = rowFor(m_currentDownload.tool);
    if (m_cancelRequested) {
        if (row && row->state == RowState::Downloading) {
            setRowState(*row, RowState::Manual, i18n("Download canceled."));
        }
        for (const DownloadJob &job : std::as_const(m_downloadJobs)) {
            if (Row *remaining = rowFor(job.tool)) {
                if (remaining->state == RowState::Approval || remaining->state == RowState::Downloading) {
                    setRowState(*remaining, RowState::Manual, i18n("Download canceled."));
                }
            }
        }
        m_downloadJobs.clear();
        m_cancelRequested = false;
        m_busy = false;
        m_awaitingConfirmation = false;
        Q_EMIT stateChanged();
        conclude();
        return;
    }
    if (row) {
        if (toolAvailable(row->tool)) {
            setRowState(*row, RowState::Installed, resolvedPath(row->tool));
            row->percent = 100;
            if (!result.message.isEmpty()) {
                row->detail = result.message;
                m_downloadWarnings << i18nc("%1 is the tool name, %2 is the error message", "%1: %2",
                                            row->name, result.message);
            }
        } else {
            setRowState(*row, RowState::Failed,
                        result.message.isEmpty() ? i18n("The download did not install the tool.") : result.message);
            if (!result.message.isEmpty()) {
                m_downloadWarnings << result.message;
            }
        }
    }
    Q_EMIT stateChanged();
    startNextDownload();
}

void ToolInstaller::cancel()
{
    if (m_awaitingConfirmation) {
        for (Row &row : m_rows) {
            if (row.state == RowState::Approval) {
                setRowState(row, RowState::Manual, i18n("Download declined."));
            }
        }
        m_awaitingConfirmation = false;
        m_cancelRequested = false;
        conclude();
        return;
    }
    if (!m_busy) {
        return;
    }
    m_cancelRequested = true;
    if (m_downloadCancel) {
        m_downloadCancel->store(true);
    }
    if (m_process) {
        m_process->kill();
    }
    Q_EMIT stateChanged();
}

void ToolInstaller::conclude()
{
    m_settings.refreshToolStatus();
    for (Row &row : m_rows) {
        if (toolAvailable(row.tool)) {
            setRowState(row, RowState::Installed, resolvedPath(row.tool));
            row.percent = 100;
        } else if (row.state != RowState::Failed && row.state != RowState::Manual) {
            setRowState(row, RowState::Manual,
                        i18n("No package and no download for this system. Install it by hand, then select Re-check "
                             "Tools."));
        }
    }
    const QList<Tool> stillMissing = missingTools();
    if (stillMissing.isEmpty()) {
        finish({});
        return;
    }
    finish(i18n("Install %1 manually, then select Re-check Tools in Settings.", toolList(stillMissing)));
}

void ToolInstaller::finish(const QString &error)
{
    m_error = error;
    m_busy = false;
    m_awaitingConfirmation = false;
    m_cancelRequested = false;
    m_downloadCancel.reset();
    Q_EMIT stateChanged();
}
