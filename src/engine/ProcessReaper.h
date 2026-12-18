#pragma once

#include <QProcess>
#include <QTimer>

namespace ProcessReaper {

inline void detach(QProcess *proc)
{
    proc->disconnect();
    for (QTimer *t : proc->findChildren<QTimer *>()) {
        t->stop();
        t->disconnect();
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
    proc->kill();
    if (proc->state() == QProcess::NotRunning) proc->deleteLater();
}

inline void reapSync(QProcess *proc, int timeoutMs = 500)
{
    if (!proc) return;
    detach(proc);
    if (proc->state() != QProcess::NotRunning) {
        proc->kill();
        proc->waitForFinished(timeoutMs);
    }
}

} // namespace ProcessReaper
