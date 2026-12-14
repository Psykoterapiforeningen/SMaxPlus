#pragma once

#include "app/SymbolRegistry.h"

#include <QByteArray>
#include <QHash>
#include <QMetaType>
#include <QObject>
#include <QQueue>
#include <QString>

#include <atomic>

class QThread;

struct LuaEvalResult {
    QString cellId;
    QString requestId;
    bool success = false;
    bool hasValue = false;     // True if cell printed output or returned a value
    bool interrupted = false;
    int executionCount = 0;
    QString output;            // Combined plain-text stdout/print + formatted return value(s)
    QString returnValue;       // Formatted single scalar return value (for placeholder calls)
    bool returnIsString = false;
    bool hasReturnValue = false;
    QString errorMessage;      // "line N: ..." formatted error message
    QVector<SymbolStagedWrite> stagedSymbols; // Symbols to commit to SymbolRegistry on success
};

Q_DECLARE_METATYPE(LuaEvalResult)

class LuaWorker;

// Per-notebook Lua 5.4 runtime. The worker thread and lua_State are created
// lazily on the first non-empty evaluation so an idle notebook pays nothing.
class LuaSession : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool running READ isRunning NOTIFY runningChanged)
    Q_PROPERTY(bool busy READ isBusy NOTIFY busyChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusTextChanged)

public:
    explicit LuaSession(QObject *parent = nullptr);
    ~LuaSession() override;

    bool isRunning() const;
    bool isBusy() const;
    QString statusText() const;

    void evaluate(const QString &cellId, const QString &source,
                  const QHash<QString, SymbolEntry> &registrySnapshot,
                  const QString &requestId = {}, bool countExecution = true);
    void cancelQueued(const QString &cellId);
    void interrupt();
    void stop();
    void restart();

    static QString formatLuaError(const QString &rawError);
    static bool isExportableNumber(double n);

Q_SIGNALS:
    void runningChanged();
    void busyChanged();
    void statusTextChanged();
    void evaluationFinished(const LuaEvalResult &result);

private:
    friend class LuaWorker;

    struct PendingEval {
        QString cellId;
        QString source;
        QString requestId;
        QHash<QString, SymbolEntry> snapshot;
        bool countExecution = true;
    };

    void startWorker();
    void stopWorker();
    void dispatchNext();
    void handleWorkerResult(const LuaEvalResult &result, quint64 generation,
                            bool countExecution);
    void setStatusText(const QString &text);

    QThread *m_thread = nullptr;
    LuaWorker *m_worker = nullptr;
    QQueue<PendingEval> m_queue;
    std::atomic<bool> m_interruptRequested{false};
    bool m_running = false;
    bool m_busy = false;
    bool m_inFlight = false;
    quint64 m_workerGeneration = 0;
    int m_executionCount = 0;
    QString m_statusText = QStringLiteral("Lua not started");
};
