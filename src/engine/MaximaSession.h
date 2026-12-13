#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QHash>
#include <QObject>
#include <QProcess>
#include <QQueue>
#include <QString>
#include <QStringView>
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
    QString requestId;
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
                  int precision = 16,
                  const QString &requestId = {},
                  bool internal = false);
    void cancelQueuedCellEvaluations(const QString &cellId);

    static constexpr qsizetype kMaxStdoutBytes = 16 * 1024 * 1024;
    static constexpr qsizetype kMaxStderrBytes = 1 * 1024 * 1024;

    static QString normalizeExpression(const QString &expr);
    static QStringList extractAssignedVariableNames(const QString &input);
    static QString escapeForMaximaString(const QString &str);
    static QString formatInteractivePromptError(const QString &question);
    static QString generateRequestToken();
    static QString buildEvalCommand(const QString &expression,
                                    const QString &token,
                                    const QString &plotFilePath,
                                    bool preferFloat,
                                    int precision,
                                    bool querySymbols,
                                    bool preserveLastResult = false);
    static QString buildBatchEvalExpression(const QStringList &expressions,
                                            const QString &separator);
    static bool parseBatchEvalResult(const QString &linearOutput,
                                     const QStringList &expressions,
                                     const QString &separator,
                                     QHash<QString, QString> *valuesOut,
                                     QString *errorOut = nullptr);
    static qsizetype findLineAnchoredMarker(QByteArrayView data,
                                            QByteArrayView marker,
                                            qsizetype from = 0,
                                            qsizetype *lineEndOut = nullptr);
    static qsizetype findLineAnchoredMarker(QStringView text,
                                            QStringView marker,
                                            qsizetype from = 0,
                                            qsizetype *contentStartOut = nullptr);
    static QString selectErrorMessage(const QString &preErr,
                                      const QString &postErr,
                                      const QString &stderrText = {});
    static MaximaEvalResult parseEvalBlock(const QString &rawBlock,
                                           const QString &stderrText,
                                           const QString &token,
                                           const QString &cellId,
                                           int execCount,
                                           bool formatSymbols);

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
        QString requestId;
        bool preferFloat = false;
        int precision = 16;
        QString token;
        int execCount = 0;
        bool querySymbols = false;
        bool internal = false;
    };

    void processNext();
    void handleProcessStarted();
    void retireProcess();
    void failStart(const QString &message);
    void failPendingRequests(const QString &message);
    void stopProcess();
    QQueue<PendingRequest> takePendingRequests();
    void failRequests(const QQueue<PendingRequest> &requests, const QString &reason);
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
    int m_executionCounter = 0;
    QByteArray m_stdoutRawBuffer;
    QByteArray m_stderrRawBuffer;
    qsizetype m_stdoutScanOffset = 0;
    QString m_statusText = QStringLiteral("Idle");
    QString m_plotFilePath;
    QTimer m_timeoutTimer;
    QTimer m_startTimer;
};
