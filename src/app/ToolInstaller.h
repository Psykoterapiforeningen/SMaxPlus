#pragma once

#include <QObject>
#include <QStringList>

class AppSettings;

class ToolInstaller : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool supported READ supported CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)

public:
    struct Backend {
        QString program;
        QStringList prefix;
        bool winget = false;

        QStringList arguments(bool maxima, bool gnuplot) const;
    };

    static Backend linuxBackend(const QString &binDir);
    static Backend wingetBackend(const QString &program);
    static Backend systemBackend();
    explicit ToolInstaller(AppSettings &settings, Backend backend = systemBackend(), QObject *parent = nullptr);

    bool supported() const { return !m_backend.program.isEmpty(); }
    bool busy() const { return m_busy; }
    QString error() const { return m_error; }

    Q_INVOKABLE void installMissing();

Q_SIGNALS:
    void stateChanged();

private:
    void start(bool maxima, bool gnuplot);
    void finish(const QString &error);

    AppSettings &m_settings;
    const Backend m_backend;
    bool m_busy = false;
    QString m_error;
};
