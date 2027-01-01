#include "app/StartupLog.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>

namespace StartupLog {

const char *messageLevel(QtMsgType type)
{
    switch (type) {
    case QtDebugMsg:
        return "DEBUG";
    case QtInfoMsg:
        return "INFO";
    case QtWarningMsg:
        return "WARNING";
    case QtCriticalMsg:
        return "CRITICAL";
    case QtFatalMsg:
        return "FATAL";
    }
    return "INFO";
}

QByteArray formatLine(QtMsgType type, const QString &message,
                      const QDateTime &timestampUtc, qint64 pid)
{
    QByteArray line = timestampUtc.toUTC().toString(Qt::ISODateWithMs).toUtf8();
    line.append(" [");
    line.append(QByteArray::number(pid));
    line.append("] ");
    line.append(messageLevel(type));
    line.append(": ");
    line.append(message.toUtf8());
    line.append('\n');
    return line;
}

bool rotateIfNeeded(const QString &filePath, qint64 maxBytes)
{
    const QFileInfo info(filePath);
    if (!info.exists() || info.size() <= maxBytes) {
        return true;
    }
    const QString backupPath = filePath + QStringLiteral(".1");
    QFile::remove(backupPath);
    return QFile::rename(filePath, backupPath);
}

QString initialize(const QString &baseDirectory)
{
    if (baseDirectory.isEmpty()) {
        return {};
    }
    const QString logDir = QDir(baseDirectory).filePath(QStringLiteral("logs"));
    if (!QDir().mkpath(logDir)) {
        return {};
    }
    QFile::setPermissions(logDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                      | QFileDevice::ExeOwner);

    const QString logPath = QDir(logDir).filePath(QStringLiteral("smaxplus.log"));
    rotateIfNeeded(logPath);

    QFile logFile(logPath);
    if (!logFile.open(QIODevice::WriteOnly | QIODevice::Append)) {
        return {};
    }
    logFile.close();
    QFile::setPermissions(logPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return logPath;
}

QString initialize()
{
    const QString appData = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QString logPath = initialize(appData);
    if (!logPath.isEmpty()) {
        return logPath;
    }
    const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (runtime == appData) {
        return {};
    }
    return initialize(runtime);
}

} // namespace StartupLog
