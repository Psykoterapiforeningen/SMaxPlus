#pragma once

#include <QObject>
#include <QProcess>
#include <QQueue>
#include <QString>
#include <QTemporaryDir>
#include <QTimer>
#include <QVariantList>

struct MaximaEvalResult {
    QString cellId;
    int executionCount = 0;
    bool success = false;
    QString latex;
    QString linear;
    QString pretty2D;
    QString errorMessage;
    QString capturedPlotScript;
    QVariantList variables;
    QVariantList functions;
    bool symbolsRefreshed = false;
    QStringList discoveredSymbols;
};

class MaximaSession : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool running READ isRunning NOTIFY runningChanged)
    Q_PROPERTY(bool busy READ isBusy NOTIFY busyChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusTextChanged)

public:
    explicit MaximaSession(QObject *parent = nullptr);
    ~MaximaSession() override;

    void setMaximaExecutable(const QString &path);
    QString maximaExecutable() const;

    void setFormatSymbols(bool enabled);
    bool formatSymbols() const;

    void setTimeoutMs(int timeoutMs);
    int timeoutMs() const;

    bool isRunning() const;
    bool isBusy() const;
    QString statusText() const;

    bool start();
    void stop();
    void restart();
    void interrupt();

    void evaluate(const QString &cellId,
                  const QString &expression,
                  bool preferFloat = false,
                  int precision = 16);

    static QString normalizeExpression(const QString &expr);
    static QString escapeForMaximaString(const QString &str);
    static QString formatInteractivePromptError(const QString &question);

Q_SIGNALS:
    void runningChanged();
    void busyChanged();
    void statusTextChanged();
    void evaluationStarted(const QString &cellId);
    void evaluationFinished(const MaximaEvalResult &result);
    void sessionError(const QString &message);

private:
    struct PendingRequest {
        QString cellId;
        QString expression;
        bool preferFloat = false;
        int precision = 16;
        int tokenId = 0;
        int execCount = 0;
        bool querySymbols = false;
    };

    void processNext();
    void handleReadyReadStdout();
    void handleReadyReadStderr();
    void handleProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void handleProcessError(QProcess::ProcessError error);
    void handleTimeout();
    void completeCurrentRequest(const QString &rawBlock);
    QList<MaximaEvalResult> takePendingFailures(const QString &currentError, const QString &queuedError);
    void abortAndRestart(const QString &currentError,
                         const QString &queuedError,
                         const QString &restartedStatus);
    void setStatusText(const QString &text);

    QString m_executable;
    bool m_formatSymbols = true;
    QProcess *m_process = nullptr;
    QTemporaryDir m_tempDir;
    QQueue<PendingRequest> m_queue;
    PendingRequest m_current;
    bool m_hasCurrent = false;
    int m_nextTokenId = 1;
    int m_executionCounter = 0;
    QString m_stdoutBuffer;
    QString m_stderrBuffer;
    QString m_statusText = QStringLiteral("Idle");
    QString m_plotFilePath;
    QTimer m_timeoutTimer;
};
