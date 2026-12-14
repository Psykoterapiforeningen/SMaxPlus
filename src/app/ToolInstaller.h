#pragma once

#include "ToolPackageInstaller.h"

#include <QFutureWatcher>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QVariantList>

#include <atomic>
#include <memory>

class AppSettings;
class QProcess;

// Installs missing helper tools, either through the system package manager or,
// when it has no package for a tool, by downloading a pinned release into the
// SMaxPlus data directory.
//
// Every tool is a separate entry because package names differ per distribution:
// Debian and Ubuntu call luacheck "lua-check", and lua-language-server is not
// packaged there at all.
//
// The caller gets one row per missing tool ("progress"), a one-line "activity"
// text for the current step, and the final message in "error". A download never
// starts on its own: "installMissing" installs what the package manager has,
// then waits with "awaitingConfirmation" until "confirmDownloads" is called, so
// the user sees the URL before anything leaves the machine.
class ToolInstaller : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool supported READ supported CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    // One entry per missing tool: name, state, detail, percent, version.
    Q_PROPERTY(QVariantList progress READ progress NOTIFY stateChanged)
    // True while a download waits for the user to allow it.
    Q_PROPERTY(bool awaitingConfirmation READ awaitingConfirmation NOTIFY stateChanged)
    // One line for the banner and the Settings label.
    Q_PROPERTY(QString activity READ activity NOTIFY stateChanged)
    // Where a downloaded tool is placed.
    Q_PROPERTY(QString managedDirectory READ managedDirectory CONSTANT)

public:
    enum class Tool {
        Maxima,
        Gnuplot,
        Luacheck,
        LuaLanguageServer,
    };
    Q_ENUM(Tool)

    struct Backend {
        QString program;
        QStringList prefix;
        bool winget = false;
        // Identifies the package manager so package names can differ. Empty means
        // "no packages beyond Maxima and Gnuplot", which keeps the test fakes and
        // any unrecognized manager from offering Lua tools it may not have.
        QString manager;

        // Package name for one tool, or an empty string when this manager has no
        // such package.
        QString packageFor(Tool tool) const;
        // The subset of "tools" this manager can install, in the given order.
        QList<Tool> installable(const QList<Tool> &tools) const;
        QStringList packagesFor(const QList<Tool> &tools) const;
        QStringList arguments(const QStringList &packages) const;
    };

    static Backend linuxBackend(const QString &binDir);
    static Backend wingetBackend(const QString &program);
    static Backend systemBackend();

    // Name shown to the user, used by the messages that list what has to be
    // installed by hand.
    static QString toolName(Tool tool);
    static QString toolList(const QList<Tool> &tools);
    // Key in the download table: "luacheck", "lua-language-server", or empty for
    // a tool that has no portable download.
    static QString downloadKey(Tool tool);

    explicit ToolInstaller(AppSettings &settings, Backend backend = systemBackend(), QObject *parent = nullptr);
    ~ToolInstaller() override;

    bool supported() const { return !m_backend.program.isEmpty(); }
    bool busy() const { return m_busy; }
    QString error() const { return m_error; }
    QVariantList progress() const;
    bool awaitingConfirmation() const { return m_awaitingConfirmation; }
    QString activity() const;
    static QString managedDirectory();

    Q_INVOKABLE void installMissing();
    // Starts the downloads the user was asked about.
    Q_INVOKABLE void confirmDownloads();
    // Drops the pending downloads or cancels one that is running.
    Q_INVOKABLE void cancel();

    // Replaces the network for tests.
    void setFetcher(ToolPackageInstaller::Fetcher fetcher);

Q_SIGNALS:
    void stateChanged();

private:
    enum class RowState {
        Waiting,
        Installing,
        Downloading,
        Approval,
        Installed,
        Failed,
        Manual,
    };
    static QString stateName(RowState state);

    struct Row {
        Tool tool = Tool::Maxima;
        QString name;
        RowState state = RowState::Waiting;
        QString detail;
        int percent = 0;
        bool byPackage = false;
        ToolPackageInstaller::Package package;
    };

    struct DownloadJob {
        Tool tool = Tool::Maxima;
        QString name;
        ToolPackageInstaller::Package package;
    };

    // Tools an enabled feature needs and that are not installed.
    QList<Tool> missingTools() const;
    bool toolAvailable(Tool tool) const;
    QString resolvedPath(Tool tool) const;

    void buildRows(const QList<Tool> &missing);
    Row *rowFor(Tool tool);
    void startNext();
    void askForDownloads();
    void runDownloads();
    void startNextDownload();
    void handleDownloadFinished(const ToolPackageInstaller::Result &result);
    void conclude();
    void finish(const QString &error);
    void setRowState(Row &row, RowState state, const QString &detail = {});
    bool hasDownloadOffer() const;
    void failRunningRows(const QString &detail);

    AppSettings &m_settings;
    const Backend m_backend;
    ToolPackageInstaller m_packageInstaller;
    bool m_busy = false;
    bool m_awaitingConfirmation = false;
    bool m_cancelRequested = false;
    QString m_error;
    QList<Row> m_rows;
    QList<Tool> m_queue;
    // Text the last package manager run produced, for the failure message.
    QString m_backendOutput;
    QPointer<QProcess> m_process;

    QList<DownloadJob> m_downloadJobs;
    DownloadJob m_currentDownload;
    QStringList m_downloadWarnings;
    QFutureWatcher<ToolPackageInstaller::Result> m_downloadWatcher;
    std::shared_ptr<std::atomic_bool> m_downloadCancel;
};
