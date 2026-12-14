#pragma once

#include "ToolPackageInstaller.h"

#include <QList>
#include <QObject>
#include <QStringList>
#include <QVariantList>

class AppSettings;

// Installs missing helper tools, either through the system package manager or,
// when it has no package for a tool, by downloading a pinned release into the
// SMaxPlus data directory.
//
// Every tool is a separate entry because package names differ per distribution:
// Debian and Ubuntu call luacheck "lua-check", and neither selene nor
// lua-language-server is packaged there at all.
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
        Selene,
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
    // Drops the pending downloads and says what is left to install by hand.
    Q_INVOKABLE void cancel();

    // Replaces the network for tests.
    void setFetcher(ToolPackageInstaller::Fetcher fetcher);

Q_SIGNALS:
    void stateChanged();

private:
    struct Row {
        Tool tool = Tool::Maxima;
        QString name;
        // "waiting", "installing", "downloading", "approval", "installed",
        // "failed" or "manual".
        QString state = QStringLiteral("waiting");
        QString detail;
        int percent = 0;
        bool byPackage = false;
        ToolPackageInstaller::Package package;
    };

    // Tools an enabled feature needs and that are not installed. Selene is never
    // part of this list: nothing consumes it at run time, so it stays a manual
    // install.
    QList<Tool> missingTools() const;
    bool toolAvailable(Tool tool) const;
    QString resolvedPath(Tool tool) const;

    void buildRows(const QList<Tool> &missing);
    Row *rowFor(Tool tool);
    void startNext();
    void askForDownloads();
    void runDownloads();
    void conclude();
    void finish(const QString &error);
    void setRowState(Row &row, const QString &state, const QString &detail = {});

    AppSettings &m_settings;
    const Backend m_backend;
    ToolPackageInstaller m_packageInstaller;
    bool m_busy = false;
    bool m_awaitingConfirmation = false;
    QString m_error;
    QList<Row> m_rows;
    QList<Tool> m_queue;
    // Text the last package manager run produced, for the failure message.
    QString m_backendOutput;
};
