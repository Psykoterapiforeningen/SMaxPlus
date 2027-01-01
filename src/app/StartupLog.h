#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QtGlobal>

namespace StartupLog {

inline constexpr qint64 DefaultMaxFileBytes = 1024 * 1024;

const char *messageLevel(QtMsgType type);

QByteArray formatLine(QtMsgType type, const QString &message,
                      const QDateTime &timestampUtc, qint64 pid);

bool rotateIfNeeded(const QString &filePath, qint64 maxBytes = DefaultMaxFileBytes);

// Creates the per-user log directory below baseDirectory, restricts its
// permissions, rotates an oversized log, and ensures the log file is writable.
// Returns an empty string when the path cannot be prepared.
QString initialize(const QString &baseDirectory);

// Resolves the normal per-user application data directory, falling back to the
// runtime directory when application data is unavailable.
QString initialize();

} // namespace StartupLog
