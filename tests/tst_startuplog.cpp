#include "app/StartupLog.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

class TestStartupLog : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testMessageLevel()
    {
        QCOMPARE(QByteArray(StartupLog::messageLevel(QtDebugMsg)), QByteArray("DEBUG"));
        QCOMPARE(QByteArray(StartupLog::messageLevel(QtInfoMsg)), QByteArray("INFO"));
        QCOMPARE(QByteArray(StartupLog::messageLevel(QtWarningMsg)), QByteArray("WARNING"));
        QCOMPARE(QByteArray(StartupLog::messageLevel(QtCriticalMsg)), QByteArray("CRITICAL"));
        QCOMPARE(QByteArray(StartupLog::messageLevel(QtFatalMsg)), QByteArray("FATAL"));
    }

    void testFormatLine()
    {
        const QDateTime timestamp = QDateTime::fromString(
            QStringLiteral("2026-12-17T10:54:31.123Z"), Qt::ISODateWithMs);
        const QByteArray line = StartupLog::formatLine(
            QtWarningMsg, QStringLiteral("héllo"), timestamp, 4242);
        QCOMPARE(line, QByteArray("2026-12-17T10:54:31.123Z [4242] WARNING: héllo\n"));
    }

    void testInitializeCreatesPrivateLogFile()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString logPath = StartupLog::initialize(temp.path());
        const QString logDir = QDir(temp.path()).filePath(QStringLiteral("logs"));
        QCOMPARE(logPath, QDir(logDir).filePath(QStringLiteral("smaxplus.log")));
        QVERIFY(QFileInfo::exists(logPath));
#ifndef Q_OS_WIN
        const QFileDevice::Permissions groupOrOther =
            QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup
            | QFileDevice::ReadOther | QFileDevice::WriteOther | QFileDevice::ExeOther;
        const QFileDevice::Permissions dirPerms = QFile::permissions(logDir);
        QVERIFY((dirPerms & groupOrOther) == QFileDevice::Permissions());
        QVERIFY(dirPerms.testFlag(QFileDevice::ReadOwner));
        QVERIFY(dirPerms.testFlag(QFileDevice::WriteOwner));
        QVERIFY(dirPerms.testFlag(QFileDevice::ExeOwner));

        const QFileDevice::Permissions filePerms = QFile::permissions(logPath);
        QVERIFY((filePerms & groupOrOther) == QFileDevice::Permissions());
        QVERIFY(filePerms.testFlag(QFileDevice::ReadOwner));
        QVERIFY(filePerms.testFlag(QFileDevice::WriteOwner));
        QVERIFY(!filePerms.testFlag(QFileDevice::ExeOwner));
#endif
    }

    void testInitializeRejectsUnusableBase()
    {
        QCOMPARE(StartupLog::initialize(QString()), QString());
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString blockerPath = QDir(temp.path()).filePath(QStringLiteral("blocked"));
        QFile blocker(blockerPath);
        QVERIFY(blocker.open(QIODevice::WriteOnly));
        blocker.close();
        QCOMPARE(StartupLog::initialize(blockerPath), QString());
    }

    void testRotateIfNeeded()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString logPath = QDir(temp.path()).filePath(QStringLiteral("smaxplus.log"));
        const QString backupPath = logPath + QStringLiteral(".1");

        {
            QFile file(logPath);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("small");
        }
        QVERIFY(StartupLog::rotateIfNeeded(logPath, 10));
        QVERIFY(QFileInfo::exists(logPath));
        QVERIFY(!QFileInfo::exists(backupPath));

        {
            QFile file(logPath);
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            file.write("0123456789A");
        }
        QVERIFY(StartupLog::rotateIfNeeded(logPath, 10));
        QVERIFY(!QFileInfo::exists(logPath));
        QVERIFY(QFileInfo::exists(backupPath));
        {
            QFile backup(backupPath);
            QVERIFY(backup.open(QIODevice::ReadOnly));
            QCOMPARE(backup.readAll(), QByteArray("0123456789A"));
        }
    }
};

QTEST_MAIN(TestStartupLog)
#include "tst_startuplog.moc"
