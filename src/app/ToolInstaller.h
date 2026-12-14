#pragma once

#include <QList>
#include <QObject>
#include <QStringList>

class AppSettings;

// Installs missing helper tools through the system package manager.
//
// Every tool is a separate entry because package names differ per distribution:
// Debian and Ubuntu call luacheck "lua-check", and neither selene nor
// lua-language-server is packaged there at all. A tool the active manager cannot
// install is reported to the caller as needing a manual install rather than being
// skipped silently.
class ToolInstaller : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool supported READ supported CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)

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

    explicit ToolInstaller(AppSettings &settings, Backend backend = systemBackend(), QObject *parent = nullptr);

    bool supported() const { return !m_backend.program.isEmpty(); }
    bool busy() const { return m_busy; }
    QString error() const { return m_error; }

    Q_INVOKABLE void installMissing();

Q_SIGNALS:
    void stateChanged();

private:
    // Tools an enabled feature needs and that are not installed. Selene is never
    // part of this list: nothing consumes it at run time, so it stays a manual
    // install.
    QList<Tool> missingTools() const;
    bool toolAvailable(Tool tool) const;
    void startNext();
    void conclude();
    void finish(const QString &error);

    AppSettings &m_settings;
    const Backend m_backend;
    bool m_busy = false;
    QString m_error;
    QList<Tool> m_queue;
};
