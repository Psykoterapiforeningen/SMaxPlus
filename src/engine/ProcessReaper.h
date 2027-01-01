#pragma once

#include <QProcess>
#include <QString>
#include <QTimer>

namespace ProcessReaper {

constexpr int kDefaultTaskkillTimeoutMs = 2000;
constexpr int kDefaultKillTimeoutMs = 500;

inline void detach(QProcess *proc)
{
    proc->disconnect();
    for (QTimer *t : proc->findChildren<QTimer *>()) {
        t->stop();
        t->disconnect();
    }
}

inline void terminateProcessTree(QProcess *process, int taskkillTimeoutMs = kDefaultTaskkillTimeoutMs)
{
    if (!process) {
        return;
    }
#ifdef Q_OS_WIN
    const qint64 pid = process->processId();
    if (pid > 0) {
        // On Windows, Maxima is typically launched through a .bat/.cmd shim via cmd.exe.
        // Killing cmd.exe alone leaves the child Lisp process running, so terminate the
        // entire process tree first (matching LuaLinter's pattern).
        QProcess killer;
        killer.start(QStringLiteral("taskkill"),
                     {QStringLiteral("/F"), QStringLiteral("/T"), QStringLiteral("/PID"),
                      QString::number(pid)});
        killer.waitForFinished(taskkillTimeoutMs);
    }
#else
    Q_UNUSED(taskkillTimeoutMs);
#endif
    process->kill();
}

inline void killAndWait(QProcess *process,
                        int killTimeoutMs = kDefaultKillTimeoutMs,
                        int taskkillTimeoutMs = kDefaultTaskkillTimeoutMs)
{
    if (!process) {
        return;
    }
    if (process->state() != QProcess::NotRunning) {
        terminateProcessTree(process, taskkillTimeoutMs);
        process->waitForFinished(killTimeoutMs);
    }
}

inline void reapAsync(QProcess *proc)
{
    if (!proc) return;
    detach(proc);
    if (proc->state() == QProcess::NotRunning) {
        proc->deleteLater();
        return;
    }
    QObject::connect(proc, &QProcess::finished, proc, &QObject::deleteLater);
    QObject::connect(proc, &QProcess::errorOccurred, proc, [proc](QProcess::ProcessError err) {
        if (err == QProcess::FailedToStart || proc->state() == QProcess::NotRunning) {
            proc->deleteLater();
        }
    });
    terminateProcessTree(proc);
    if (proc->state() == QProcess::NotRunning) proc->deleteLater();
}

inline void reapSync(QProcess *proc, int timeoutMs = kDefaultKillTimeoutMs)
{
    if (!proc) return;
    detach(proc);
    if (proc->state() != QProcess::NotRunning) {
        terminateProcessTree(proc);
        proc->waitForFinished(timeoutMs);
    }
}

} // namespace ProcessReaper
