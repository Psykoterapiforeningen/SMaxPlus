#include "MaximaSession.h"

#include <KLocalizedString>

#include <utility>
#include "MaximaReference.h"
#include "math/MaximaSymbolFormatter.h"

#include <KLocalizedString>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QStringDecoder>
#include <QVariantMap>

#ifdef Q_OS_UNIX
#include <csignal>
#endif

namespace {

bool isCommentOrWhitespaceOnly(const QString &fragment)
{
    int commentDepth = 0;
    const int n = fragment.size();
    for (int i = 0; i < n; ++i) {
        const QChar ch = fragment.at(i);
        const QChar next = (i + 1 < n) ? fragment.at(i + 1) : QChar();
        if (commentDepth > 0) {
            if (ch == QLatin1Char('/') && next == QLatin1Char('*')) {
                ++commentDepth;
                ++i;
            } else if (ch == QLatin1Char('*') && next == QLatin1Char('/')) {
                --commentDepth;
                ++i;
            }
            continue;
        }
        if (ch == QLatin1Char('/') && next == QLatin1Char('*')) {
            commentDepth = 1;
            ++i;
            continue;
        }
        if (!ch.isSpace()) {
            return false;
        }
    }
    return commentDepth == 0;
}

bool hasTopLevelComma(const QString &stmt)
{
    int depth = 0;
    int commentDepth = 0;
    bool inString = false;
    const int n = stmt.size();
    for (int i = 0; i < n; ++i) {
        const QChar ch = stmt.at(i);
        const QChar next = (i + 1 < n) ? stmt.at(i + 1) : QChar();
        if (commentDepth > 0) {
            if (ch == QLatin1Char('/') && next == QLatin1Char('*')) {
                ++commentDepth;
                ++i;
            } else if (ch == QLatin1Char('*') && next == QLatin1Char('/')) {
                --commentDepth;
                ++i;
            }
            continue;
        }
        if (inString) {
            if (ch == QLatin1Char('\\') && i + 1 < n) {
                ++i;
            } else if (ch == QLatin1Char('"')) {
                inString = false;
            }
            continue;
        }
        if (ch == QLatin1Char('/') && next == QLatin1Char('*')) {
            commentDepth = 1;
            ++i;
            continue;
        }
        if (ch == QLatin1Char('"')) {
            inString = true;
            continue;
        }
        if (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{')) {
            ++depth;
        } else if (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}')) {
            depth = qMax(0, depth - 1);
        } else if (depth == 0 && ch == QLatin1Char(',')) {
            return true;
        }
    }
    return false;
}

} // namespace

MaximaSession::MaximaSession(QObject *parent)
    : QObject(parent)
{
    m_executable = QStandardPaths::findExecutable(QStringLiteral("maxima"));
    if (m_tempDir.isValid()) {
        m_plotFilePath = m_tempDir.filePath(QStringLiteral("maxima_plot.gp"));
    }

    m_startTimer.setSingleShot(true);
    connect(&m_startTimer, &QTimer::timeout, this, [this]() {
        failStart(i18n("Maxima did not start in time."));
    });

    m_timeoutTimer.setSingleShot(true);
    m_timeoutTimer.setInterval(30000);
    connect(&m_timeoutTimer, &QTimer::timeout, this, &MaximaSession::handleTimeout);
}

MaximaSession::~MaximaSession()
{
    disconnect(this, nullptr, nullptr, nullptr);
    stopProcess();
}

void MaximaSession::setMaximaExecutable(const QString &path)
{
    m_executable = path;
}

QString MaximaSession::maximaExecutable() const
{
    return m_executable;
}

void MaximaSession::setFormatSymbols(bool enabled)
{
    m_formatSymbols = enabled;
}

bool MaximaSession::formatSymbols() const
{
    return m_formatSymbols;
}

void MaximaSession::setTimeoutMs(int timeoutMs)
{
    m_timeoutTimer.setInterval(qMax(100, timeoutMs));
}

int MaximaSession::timeoutMs() const
{
    return m_timeoutTimer.interval();
}

bool MaximaSession::isRunning() const
{
    return m_process && m_process->state() == QProcess::Running;
}

bool MaximaSession::isBusy() const
{
    return m_hasCurrent || !m_queue.isEmpty();
}

QString MaximaSession::statusText() const
{
    return m_statusText;
}

void MaximaSession::setStatusText(const QString &text)
{
    if (m_statusText == text) {
        return;
    }
    m_statusText = text;
    Q_EMIT statusTextChanged();
}

bool MaximaSession::start()
{
    if (m_process && m_process->state() != QProcess::NotRunning) {
        return true;
    }
    if (m_executable.trimmed().isEmpty()) {
        setStatusText(QStringLiteral("Maxima not found"));
        Q_EMIT sessionError(QStringLiteral("Maxima executable not found. Configure its path in Settings."));
        return false;
    }

    retireProcess();
    m_process = new QProcess(this);
    m_process->setProcessChannelMode(QProcess::SeparateChannels);

    connect(m_process, &QProcess::readyReadStandardOutput, this, &MaximaSession::handleReadyReadStdout);
    connect(m_process, &QProcess::readyReadStandardError, this, &MaximaSession::handleReadyReadStderr);
    connect(m_process, &QProcess::started, this, &MaximaSession::handleProcessStarted);
    connect(m_process, &QProcess::finished, this, &MaximaSession::handleProcessFinished);
    connect(m_process, &QProcess::errorOccurred, this, &MaximaSession::handleProcessError);

    m_stdoutRawBuffer.clear();
    m_stderrRawBuffer.clear();
    m_stdoutScanOffset = 0;
    m_executionCounter = 0;

    setStatusText(i18n("Starting Maxima…"));
    m_startTimer.start(4000);
    m_process->start(m_executable, {QStringLiteral("--very-quiet")});
    return m_process != nullptr;
}

void MaximaSession::handleProcessStarted()
{
    m_startTimer.stop();
    // Configure initial Maxima display, plot capture, and non-blocking interactive prompt handler.
    // Overriding Lisp `retrieve` converts asksign/askinteger/askequal prompts into a clean error
    // caught by errcatch(), avoiding 30s timeouts and preserving all user variables/functions.
    const QString initCmd = QStringLiteral(
        "linel: 96$\n"
        "display2d: false$\n"
        "file_output_append: false$\n"
        "set_plot_option([plot_format, gnuplot])$\n"
        "set_plot_option([run_viewer, false])$\n"
        "set_plot_option([gnuplot_out_file, \"%1\"])$\n"
        "set_plot_option([nticks, 200])$\n"
        "set_plot_option([adapt_depth, 8])$\n"
        "set_plot_option([grid, 50, 50])$\n"
        ":lisp (progn (defun retrieve (msg flag &aux (print? nil)) "
        "(declare (ignore flag print?)) "
        "(let* (($display2d nil) "
        "(s (with-output-to-string (*standard-output*) "
        "(if (and (consp msg) (consp (car msg)) (eq (caar msg) (quote mtext))) "
        "(displa msg) (princ msg))))) "
        "(merror \"@@SMAX_PROMPT@@~a\" (string-trim (list #\\Space #\\Newline #\\Return #\\Tab) s)))) "
        "(values))\n")
                                .arg(escapeForMaximaString(m_plotFilePath));
    m_process->write(initCmd.toUtf8());

    setStatusText(QStringLiteral("Ready"));
    Q_EMIT runningChanged();
    processNext();
}

void MaximaSession::retireProcess()
{
    m_startTimer.stop();
    if (!m_process) {
        return;
    }
    auto *process = std::exchange(m_process, nullptr);
    disconnect(process, nullptr, this, nullptr);
    if (process->state() == QProcess::NotRunning) {
        process->deleteLater();
        return;
    }

    // Allow the operating system to finish reaping the child without blocking
    // either a tab close or a restart.
    process->setParent(QCoreApplication::instance());
    connect(process, &QProcess::finished, process, &QObject::deleteLater);
    connect(process, &QProcess::errorOccurred, process, [process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            process->deleteLater();
        }
    });
    if (process->state() == QProcess::Starting) {
        connect(process, &QProcess::started, process, &QProcess::kill);
    } else {
        process->kill();
    }
}

void MaximaSession::stop()
{
    const auto pending = takePendingRequests();
    stopProcess();
    failRequests(pending, i18n("Evaluation cancelled (Maxima was stopped)."));
}

void MaximaSession::stopProcess()
{
    m_timeoutTimer.stop();
    const bool wasBusy = isBusy();
    m_queue.clear();
    m_hasCurrent = false;

    retireProcess();
    m_stdoutRawBuffer.clear();
    m_stderrRawBuffer.clear();
    m_stdoutScanOffset = 0;
    setStatusText(QStringLiteral("Stopped"));
    Q_EMIT runningChanged();
    Q_EMIT busyChanged();
}

QQueue<MaximaSession::PendingRequest> MaximaSession::takePendingRequests()
{
    auto pending = std::exchange(m_queue, {});
    if (m_hasCurrent) {
        pending.prepend(m_current);
        m_hasCurrent = false;
    }
    return pending;
}

void MaximaSession::failRequests(const QQueue<PendingRequest> &requests, const QString &reason)
{
    for (const PendingRequest &request : requests) {
        MaximaEvalResult result;
        result.cellId = request.cellId;
        result.requestId = request.requestId;
        result.executionCount = request.execCount;
        result.errorMessage = reason;
        Q_EMIT evaluationFinished(result);
    }
}

void MaximaSession::restart()
{
    const auto pending = takePendingRequests();
    stopProcess();
    start();
    failRequests(pending, i18n("Evaluation cancelled (Maxima was restarted)."));
}

QList<MaximaEvalResult> MaximaSession::takePendingFailures(const QString &currentError,
                                                           const QString &queuedError)
{
    QList<MaximaEvalResult> failed;
    if (m_hasCurrent) {
        MaximaEvalResult res;
        res.cellId = m_current.cellId;
        res.requestId = m_current.requestId;
        res.executionCount = m_current.execCount;
        res.success = false;
        res.errorMessage = currentError;
        failed.append(std::move(res));
        m_hasCurrent = false;
    }
    while (!m_queue.isEmpty()) {
        const PendingRequest req = m_queue.dequeue();
        MaximaEvalResult res;
        res.cellId = req.cellId;
        res.requestId = req.requestId;
        res.executionCount = 0;
        res.success = false;
        res.errorMessage = queuedError;
        failed.append(std::move(res));
    }
    return failed;
}

void MaximaSession::abortAndRestart(const QString &currentError,
                                    const QString &queuedError,
                                    const QString &restartedStatus)
{
    m_timeoutTimer.stop();
    const bool running = isRunning();
    const bool wasBusy = isBusy();
    if (!running && !wasBusy) {
        return;
    }

#ifdef Q_OS_UNIX
    if (running) {
        const qint64 pid = m_process->processId();
        if (pid > 0) {
            ::kill(static_cast<pid_t>(pid), SIGINT);
        }
    }
#endif

    const QList<MaximaEvalResult> failed = takePendingFailures(currentError, queuedError);

    if (running) {
        // Restart cleanly after SIGINT so Maxima's prompt state cannot desynchronize
        restart();
        if (m_process && m_process->state() != QProcess::NotRunning) {
            setStatusText(restartedStatus);
        }
    }

    if (wasBusy) {
        Q_EMIT busyChanged();
    }
    for (const MaximaEvalResult &res : failed) {
        Q_EMIT evaluationFinished(res);
    }
}

void MaximaSession::handleTimeout()
{
    if (!m_hasCurrent) {
        return;
    }
    abortAndRestart(QStringLiteral("Evaluation timed out."),
                    QStringLiteral("Evaluation cancelled (previous evaluation timed out)."),
                    QStringLiteral("Timed out & restarted"));
}

void MaximaSession::interrupt()
{
    abortAndRestart(QStringLiteral("Evaluation interrupted."),
                    QStringLiteral("Evaluation cancelled (Maxima was interrupted)."),
                    QStringLiteral("Interrupted & restarted"));
}

void MaximaSession::cancelQueuedCellEvaluations(const QString &cellId)
{
    const auto removed = m_queue.removeIf([&cellId](const PendingRequest &request) {
        return request.cellId == cellId;
    });
    if (removed > 0) {
        Q_EMIT busyChanged();
    }
}

QString MaximaSession::normalizeExpression(const QString &expr)
{
    const QString trimmed = expr.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }

    // Split top-level statements separated by ';' or '$' outside quotes/parens/brackets/braces/comments
    QStringList statements;
    QString current;
    int depth = 0;
    int commentDepth = 0;
    bool inString = false;
    for (int i = 0; i < trimmed.size(); ++i) {
        const QChar ch = trimmed.at(i);
        const QChar next = (i + 1 < trimmed.size()) ? trimmed.at(i + 1) : QChar();

        if (commentDepth > 0) {
            current.append(ch);
            if (ch == QLatin1Char('/') && next == QLatin1Char('*')) {
                current.append(next);
                ++i;
                ++commentDepth;
            } else if (ch == QLatin1Char('*') && next == QLatin1Char('/')) {
                current.append(next);
                ++i;
                --commentDepth;
            }
            continue;
        }
        if (inString) {
            current.append(ch);
            if (ch == QLatin1Char('\\') && i + 1 < trimmed.size()) {
                current.append(next);
                ++i;
            } else if (ch == QLatin1Char('"')) {
                inString = false;
            }
            continue;
        }

        if (ch == QLatin1Char('/') && next == QLatin1Char('*')) {
            current.append(ch);
            current.append(next);
            ++i;
            commentDepth = 1;
            continue;
        }
        if (ch == QLatin1Char('"')) {
            inString = true;
            current.append(ch);
            continue;
        }
        if (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{')) {
            ++depth;
            current.append(ch);
            continue;
        }
        if (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}')) {
            depth = qMax(0, depth - 1);
            current.append(ch);
            continue;
        }
        if (depth == 0 && (ch == QLatin1Char(';') || ch == QLatin1Char('$'))) {
            const QString piece = current.trimmed();
            if (!piece.isEmpty() && !isCommentOrWhitespaceOnly(piece)) {
                statements.append(piece);
            }
            current.clear();
            continue;
        }
        current.append(ch);
    }
    const QString lastPiece = current.trimmed();
    if (!lastPiece.isEmpty() && !isCommentOrWhitespaceOnly(lastPiece)) {
        statements.append(lastPiece);
    }

    if (statements.isEmpty()) {
        return {};
    }
    if (statements.size() == 1) {
        return statements.first();
    }

    for (QString &stmt : statements) {
        if (hasTopLevelComma(stmt)) {
            stmt = QStringLiteral("ev(") + stmt + QStringLiteral(")");
        }
    }
    return QStringLiteral("(") + statements.join(QStringLiteral(", ")) + QStringLiteral(")");
}

QStringList MaximaSession::extractAssignedVariableNames(const QString &input)
{
    QStringList names;
    QSet<QString> seen;
    int depth = 0;
    int commentDepth = 0;
    bool inString = false;
    for (int i = 0; i < input.size(); ++i) {
        const QChar ch = input.at(i);
        const QChar next = (i + 1 < input.size()) ? input.at(i + 1) : QChar();

        if (commentDepth > 0) {
            if (ch == QLatin1Char('/') && next == QLatin1Char('*')) {
                ++i;
                ++commentDepth;
            } else if (ch == QLatin1Char('*') && next == QLatin1Char('/')) {
                ++i;
                --commentDepth;
            }
            continue;
        }
        if (inString) {
            if (ch == QLatin1Char('\\') && i + 1 < input.size()) {
                ++i;
            } else if (ch == QLatin1Char('"')) {
                inString = false;
            }
            continue;
        }

        if (ch == QLatin1Char('/') && next == QLatin1Char('*')) {
            ++i;
            commentDepth = 1;
            continue;
        }
        if (ch == QLatin1Char('"')) {
            inString = true;
            continue;
        }
        if (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{')) {
            ++depth;
            continue;
        }
        if (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}')) {
            depth = qMax(0, depth - 1);
            continue;
        }
        if (depth != 0 || ch != QLatin1Char(':')) {
            continue;
        }
        if (next == QLatin1Char('=')) {
            ++i; // function definition: f(x) := ...
            continue;
        }

        int end = i - 1;
        while (end >= 0 && input.at(end).isSpace()) {
            --end;
        }
        int start = end;
        while (start >= 0) {
            const QChar c = input.at(start);
            if (!(c.isLetterOrNumber() || c == QLatin1Char('_'))) {
                break;
            }
            --start;
        }
        if (end <= start) {
            continue;
        }
        const QString name = input.mid(start + 1, end - start);
        const QChar first = name.at(0);
        if (!(first.isLetter() || first == QLatin1Char('_')) || seen.contains(name)) {
            continue;
        }
        seen.insert(name);
        names.append(name);
    }
    return names;
}

QString MaximaSession::escapeForMaximaString(const QString &str)
{
    QString out;
    out.reserve(str.size() + 16);
    for (const QChar ch : str) {
        if (ch == QLatin1Char('\\')) {
            out.append(QStringLiteral("\\\\"));
        } else if (ch == QLatin1Char('"')) {
            out.append(QStringLiteral("\\\""));
        } else if (ch == QLatin1Char('\r')) {
            continue;
        } else {
            out.append(ch);
        }
    }
    return out;
}

QString MaximaSession::formatInteractivePromptError(const QString &question)
{
    const QString trimmed = question.trimmed();
    QString guidance;
    if (trimmed.contains(QStringLiteral("an integer"), Qt::CaseInsensitive)) {
        guidance = QStringLiteral("Try adding declare(..., integer) before this expression.");
    } else if (trimmed.contains(QStringLiteral("equal to"), Qt::CaseInsensitive)) {
        guidance = QStringLiteral("Try adding assume(notequal(...)) or assume(equal(...)) before this expression.");
    } else {
        guidance = QStringLiteral("Try adding assume(...) (for example, assume(x > 0)) before this expression.");
    }
    return QStringLiteral("Maxima needs an assumption to continue: %1\n%2").arg(trimmed, guidance);
}

void MaximaSession::evaluate(const QString &cellId,
                             const QString &expression,
                             bool preferFloat,
                             int precision,
                             const QString &requestId,
                             bool internal)
{
    const QString normalized = normalizeExpression(expression);
    if (normalized.isEmpty()) {
        MaximaEvalResult emptyRes;
        emptyRes.cellId = cellId;
        emptyRes.requestId = requestId;
        emptyRes.success = true;
        Q_EMIT evaluationFinished(emptyRes);
        return;
    }

    if (!isRunning() && !start()) {
        MaximaEvalResult errRes;
        errRes.cellId = cellId;
        errRes.requestId = requestId;
        errRes.success = false;
        errRes.errorMessage = QStringLiteral("Maxima is not running. Check the Maxima path in Settings.");
        Q_EMIT evaluationFinished(errRes);
        return;
    }

    PendingRequest req;
    req.cellId = cellId;
    req.requestId = requestId;
    req.expression = normalized;
    req.preferFloat = preferFloat;
    req.precision = qBound(4, precision, 64);
    req.token = generateRequestToken();
    req.internal = internal;
    req.execCount = internal ? 0 : ++m_executionCounter;
    static const QRegularExpression loadOrKillRe(QStringLiteral("\\b(load|batch|batchload|kill)\\s*\\("),
                                                 QRegularExpression::CaseInsensitiveOption);
    req.querySymbols = !internal && loadOrKillRe.match(normalized).hasMatch();

    m_queue.enqueue(req);
    Q_EMIT busyChanged();
    if (!m_hasCurrent) {
        processNext();
    }
}

QString MaximaSession::generateRequestToken()
{
    const quint64 nonce = QRandomGenerator::global()->generate64();
    return QStringLiteral("%1").arg(nonce, 16, 16, QLatin1Char('0'));
}

QString MaximaSession::buildEvalCommand(const QString &expression,
                                        const QString &token,
                                        const QString &plotFilePath,
                                        bool preferFloat,
                                        int precision,
                                        bool querySymbols,
                                        bool preserveLastResult)
{
    const QString escapedExpr = escapeForMaximaString(expression);
    const QString escapedPlotPath = escapeForMaximaString(plotFilePath);
    const QString floatFlag = preferFloat ? QStringLiteral("true") : QStringLiteral("false");

    if (preserveLastResult) {
        return QStringLiteral(
                   "block([__smax_prev: %, __smax_p, __smax_r, "
                   "linel: 100000, display2d: false, "
                   "fpprec: %1, numer: %2], "
                   "print(\"@@SMAX_BEGIN_%3@@\"), "
                   "__smax_p : errcatch(eval_string(\"%4\")), "
                   "if __smax_p = [] then ("
                   "  print(\"@@SMAX_ERR_%3@@\"), "
                   "  print(errormsg()), "
                   "  print(\"@@SMAX_END_%3@@\"), "
                   "  __smax_prev"
                   ") else ("
                   "  __smax_r : first(__smax_p), "
                   "  print(\"@@SMAX_TEX_%3@@\"), "
                   "  print(\"@@SMAX_LIN_%3@@\"), "
                   "  print(string(__smax_r)), "
                   "  print(\"@@SMAX_2D_%3@@\"), "
                   "  print(\"@@SMAX_VARS_%3@@\"), "
                   "  print(\"@@SMAX_FUNCS_%3@@\"), "
                   "  print(\"@@SMAX_END_%3@@\"), "
                   "  __smax_prev"
                   "))$\n")
            .arg(QString::number(precision),
                 floatFlag,
                 token,
                 escapedExpr);
    }

    const QString symsSnippet = querySymbols
                                    ? QStringLiteral(
                                          "  print(\"@@SMAX_SYMS_%1@@\"), "
                                          "  linel: 10000, "
                                          "  errcatch(print(apropos(\"\"))), "
                                          "  linel: 96, ")
                                          .arg(token)
                                    : QString();

    // Self-contained Maxima evaluation block resilient even after kill(all).
    // Returns __smax_r so Maxima updates '%' for subsequent cells.
    // Single-pass multi-arg .arg() avoids rescanning placeholders (e.g. %6) in user input.
    return QStringLiteral(
               "block([__smax_p, __smax_r, __smax_v, __smax_f], "
               "linel: 96, display2d: false, "
               "fpprec: %1, numer: %2, "
               "set_plot_option([plot_format, gnuplot]), "
               "set_plot_option([run_viewer, false]), "
               "set_plot_option([gnuplot_out_file, \"%3\"]), "
               "print(\"@@SMAX_BEGIN_%4@@\"), "
               "__smax_p : errcatch(eval_string(\"%5\")), "
               "if __smax_p = [] then ("
               "  print(\"@@SMAX_ERR_%4@@\"), "
               "  print(errormsg()), "
               "  print(\"@@SMAX_END_%4@@\"), "
               "  false"
               ") else ("
               "  __smax_r : first(__smax_p), "
               "  print(\"@@SMAX_TEX_%4@@\"), "
               "  print(tex1(__smax_r)), "
               "  print(\"@@SMAX_LIN_%4@@\"), "
               "  print(string(__smax_r)), "
               "  print(\"@@SMAX_2D_%4@@\"), "
               "  display2d: true, "
               "  disp(__smax_r), "
               "  display2d: false, "
               "  print(\"@@SMAX_VARS_%4@@\"), "
               "  for __smax_v in values do ("
               "    if not ssearch(\"__smax_\", string(__smax_v)) = 1 then "
               "      errcatch(print(concat(\"@@SMAX_REC_%4@@\", string(__smax_v), \"@@SMAX_EQ_%4@@\", string(ev(__smax_v)))))"
               "  ), "
               "  print(\"@@SMAX_FUNCS_%4@@\"), "
               "  for __smax_f in functions do ("
               "    if not ssearch(\"__smax_\", string(__smax_f)) = 1 then "
               "      errcatch(print(concat(\"@@SMAX_REC_%4@@\", string(__smax_f), \"@@SMAX_EQ_%4@@\", string(apply(fundef, [op(__smax_f)])))))"
               "  ), "
               "%6"
               "  print(\"@@SMAX_END_%4@@\"), "
               "  __smax_r"
               "))$\n")
        .arg(QString::number(precision),
             floatFlag,
             escapedPlotPath,
             token,
             escapedExpr,
             symsSnippet);
}

QString MaximaSession::buildBatchEvalExpression(const QStringList &expressions,
                                                const QString &separator)
{
    const QString escapedSep = escapeForMaximaString(separator);
    QString expr = QStringLiteral("block([__smax_acc: \"\", __smax_e]");
    for (const QString &item : expressions) {
        const QString escapedItem = escapeForMaximaString(item);
        expr += QStringLiteral(
                    ", __smax_e: errcatch(eval_string(\"%1\"))"
                    ", __smax_acc: concat(__smax_acc, \"%2\", "
                    "if __smax_e = [] then concat(\"ERR:\", if listp(error) and length(error) > 0 then string(first(error)) else \"Evaluation failed\") "
                    "else concat(\"OK:\", string(first(__smax_e))))")
                    .arg(escapedItem, escapedSep);
    }
    expr += QStringLiteral(", __smax_acc)");
    return expr;
}

bool MaximaSession::parseBatchEvalResult(const QString &linearOutput,
                                         const QStringList &expressions,
                                         const QString &separator,
                                         QHash<QString, QString> *valuesOut,
                                         QString *errorOut)
{
    if (!valuesOut || separator.isEmpty()) {
        return false;
    }
    valuesOut->clear();
    if (errorOut) errorOut->clear();

    QString decoded = linearOutput.trimmed();
    if (decoded.size() >= 2 && decoded.front() == QLatin1Char('"') && decoded.back() == QLatin1Char('"')) {
        QString unescaped;
        unescaped.reserve(decoded.size() - 2);
        for (qsizetype i = 1; i + 1 < decoded.size(); ++i) {
            const QChar ch = decoded.at(i);
            if (ch == QLatin1Char('\\') && i + 2 < decoded.size()) {
                const QChar next = decoded.at(++i);
                if (next == QLatin1Char('n')) {
                    unescaped.append(QLatin1Char('\n'));
                } else if (next == QLatin1Char('t')) {
                    unescaped.append(QLatin1Char('\t'));
                } else {
                    unescaped.append(next);
                }
            } else {
                unescaped.append(ch);
            }
        }
        decoded = unescaped;
    }

    if (!decoded.startsWith(separator)) {
        if (errorOut) {
            *errorOut = i18n("Could not read Maxima values for plot placeholders.");
        }
        return false;
    }

    const QStringList parts = decoded.mid(separator.size()).split(separator);
    if (parts.size() != expressions.size()) {
        if (errorOut) {
            *errorOut = i18n("Could not read Maxima values for plot placeholders.");
        }
        return false;
    }

    QHash<QString, QString> values;
    for (int i = 0; i < expressions.size(); ++i) {
        const QString &part = parts.at(i);
        if (part.startsWith(QStringLiteral("OK:"))) {
            values.insert(expressions.at(i), part.mid(3).trimmed());
        } else if (part.startsWith(QStringLiteral("ERR:"))) {
            QString msg = part.mid(4).trimmed();
            if (msg.size() >= 2 && msg.front() == QLatin1Char('"') && msg.back() == QLatin1Char('"')) {
                msg = msg.mid(1, msg.size() - 2);
            }
            if (errorOut) {
                *errorOut = i18n("Could not evaluate Maxima expression '%1': %2", expressions.at(i), msg);
            }
            return false;
        } else {
            if (errorOut) {
                *errorOut = i18n("Could not evaluate Maxima expression '%1'.", expressions.at(i));
            }
            return false;
        }
    }
    *valuesOut = std::move(values);
    return true;
}

qsizetype MaximaSession::findLineAnchoredMarker(QByteArrayView data,
                                                QByteArrayView marker,
                                                qsizetype from,
                                                qsizetype *lineEndOut)
{
    if (marker.isEmpty()) {
        return -1;
    }
    qsizetype pos = qMax<qsizetype>(0, from);
    while (pos <= data.size() - marker.size()) {
        const qsizetype found = data.indexOf(marker, pos);
        if (found == -1) {
            return -1;
        }
        const bool atLineStart = (found == 0 || data.at(found - 1) == '\n');
        if (atLineStart) {
            qsizetype end = found + marker.size();
            while (end < data.size() && (data.at(end) == ' ' || data.at(end) == '\r')) {
                ++end;
            }
            if (end < data.size() && data.at(end) == '\n') {
                if (lineEndOut) {
                    *lineEndOut = end + 1;
                }
                return found;
            }
        }
        pos = found + 1;
    }
    return -1;
}

qsizetype MaximaSession::findLineAnchoredMarker(QStringView text,
                                                QStringView marker,
                                                qsizetype from,
                                                qsizetype *contentStartOut)
{
    if (marker.isEmpty()) {
        return -1;
    }
    qsizetype pos = qMax<qsizetype>(0, from);
    while (pos <= text.size() - marker.size()) {
        const qsizetype found = text.indexOf(marker, pos);
        if (found == -1) {
            return -1;
        }
        const bool atLineStart = (found == 0 || text.at(found - 1) == QLatin1Char('\n'));
        if (atLineStart) {
            qsizetype end = found + marker.size();
            while (end < text.size() && (text.at(end) == QLatin1Char(' ') || text.at(end) == QLatin1Char('\r'))) {
                ++end;
            }
            if (end == text.size() || text.at(end) == QLatin1Char('\n')) {
                if (contentStartOut) {
                    *contentStartOut = (end < text.size()) ? (end + 1) : end;
                }
                return found;
            }
        }
        pos = found + 1;
    }
    return -1;
}

QString MaximaSession::selectErrorMessage(const QString &rawPreErr,
                                          const QString &rawPostErr,
                                          const QString &rawStderr)
{
    QString preErr = rawPreErr;
    preErr.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    preErr = preErr.trimmed();

    QString postErr = rawPostErr;
    postErr.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    postErr = postErr.trimmed();
    if (postErr == QStringLiteral("done")) {
        postErr.clear();
    } else if (postErr.endsWith(QStringLiteral("\ndone"))
               || postErr.endsWith(QStringLiteral(" done"))) {
        postErr.chop(5);
        postErr = postErr.trimmed();
    }

    QString stderrText = rawStderr;
    stderrText.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    stderrText = stderrText.trimmed();

    const bool postIsGeneric =
        postErr.startsWith(QStringLiteral("An error was caught by errcatch"), Qt::CaseInsensitive);

    if (!preErr.isEmpty()) {
        if (postErr.isEmpty() || postIsGeneric || preErr.contains(postErr)) {
            return preErr;
        }
        if (postErr.contains(preErr)) {
            return postErr;
        }
        return preErr + QStringLiteral("\n") + postErr;
    }
    if (!postErr.isEmpty()) {
        if (postIsGeneric && !stderrText.isEmpty()) {
            return stderrText;
        }
        return postErr;
    }
    if (!stderrText.isEmpty()) {
        return stderrText;
    }
    return QStringLiteral("Maxima evaluation error.");
}

namespace {

QVariantList parseKeyValueRecords(const QString &section,
                                  const QString &recMarker,
                                  const QString &eqMarker,
                                  const QString &valueKey)
{
    QVariantList result;
    QString normalized = section;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.remove(QLatin1Char('\r'));

    qsizetype pos = 0;
    while (pos < normalized.size()) {
        const qsizetype recPos = normalized.indexOf(recMarker, pos);
        if (recPos == -1) {
            break;
        }
        if (recPos > 0 && normalized.at(recPos - 1) != QLatin1Char('\n')) {
            pos = recPos + 1;
            continue;
        }
        const qsizetype recordStart = recPos + recMarker.size();
        qsizetype nextRec = -1;
        qsizetype search = recordStart;
        while (search < normalized.size()) {
            const qsizetype cand = normalized.indexOf(recMarker, search);
            if (cand == -1) {
                break;
            }
            if (cand > 0 && normalized.at(cand - 1) == QLatin1Char('\n')) {
                nextRec = cand;
                break;
            }
            search = cand + 1;
        }
        const QString record = (nextRec == -1)
                                   ? normalized.mid(recordStart)
                                   : normalized.mid(recordStart, nextRec - recordStart);
        const qsizetype sep = record.indexOf(eqMarker);
        if (sep > 0) {
            QVariantMap entry;
            entry.insert(QStringLiteral("name"), record.left(sep).trimmed());
            entry.insert(valueKey, record.mid(sep + eqMarker.size()).trimmed());
            result.append(entry);
        }
        if (nextRec == -1) {
            break;
        }
        pos = nextRec;
    }
    return result;
}

} // namespace

MaximaEvalResult MaximaSession::parseEvalBlock(const QString &rawBlock,
                                               const QString &stderrText,
                                               const QString &token,
                                               const QString &cellId,
                                               int execCount,
                                               bool formatSymbols)
{
    const QString beginMarker = QStringLiteral("@@SMAX_BEGIN_%1@@").arg(token);
    const QString errMarker = QStringLiteral("@@SMAX_ERR_%1@@").arg(token);
    const QString texMarker = QStringLiteral("@@SMAX_TEX_%1@@").arg(token);
    const QString linMarker = QStringLiteral("@@SMAX_LIN_%1@@").arg(token);
    const QString d2dMarker = QStringLiteral("@@SMAX_2D_%1@@").arg(token);
    const QString varsMarker = QStringLiteral("@@SMAX_VARS_%1@@").arg(token);
    const QString funcsMarker = QStringLiteral("@@SMAX_FUNCS_%1@@").arg(token);
    const QString symsMarker = QStringLiteral("@@SMAX_SYMS_%1@@").arg(token);
    const QString endMarker = QStringLiteral("@@SMAX_END_%1@@").arg(token);
    const QString recMarker = QStringLiteral("@@SMAX_REC_%1@@").arg(token);
    const QString eqMarker = QStringLiteral("@@SMAX_EQ_%1@@").arg(token);

    auto sliceBetween = [&](const QString &startTag, const QString &endTag) -> QString {
        qsizetype contentStart = 0;
        if (findLineAnchoredMarker(rawBlock, startTag, 0, &contentStart) == -1) {
            return {};
        }
        const qsizetype e = findLineAnchoredMarker(rawBlock, endTag, contentStart);
        if (e == -1) {
            return {};
        }
        return rawBlock.mid(contentStart, e - contentStart);
    };

    MaximaEvalResult res;
    res.cellId = cellId;
    res.executionCount = execCount;

    if (findLineAnchoredMarker(rawBlock, errMarker) != -1) {
        res.success = false;
        const QString preErr = sliceBetween(beginMarker, errMarker);
        const QString postErr = sliceBetween(errMarker, endMarker);
        res.errorMessage = selectErrorMessage(preErr, postErr, stderrText);
        static const QString promptTag = QStringLiteral("@@SMAX_PROMPT@@");
        const int promptIdx = res.errorMessage.indexOf(promptTag);
        if (promptIdx != -1) {
            QString question = res.errorMessage.mid(promptIdx + promptTag.size()).trimmed();
            const int errSuffix = question.indexOf(QStringLiteral("\n -- an error"));
            if (errSuffix != -1) {
                question = question.left(errSuffix).trimmed();
            }
            res.errorMessage = formatInteractivePromptError(question);
        }
    } else {
        res.success = true;
        res.latex = sliceBetween(texMarker, linMarker).trimmed();
        res.linear = sliceBetween(linMarker, d2dMarker).trimmed();

        // Trim blank outer lines and strip common leading indentation from Maxima 2D pretty-print
        QString raw2d = sliceBetween(d2dMarker, varsMarker);
        raw2d.replace(QLatin1Char('\r'), QString());
        QStringList lines = raw2d.split(QLatin1Char('\n'));
        while (!lines.isEmpty() && lines.first().trimmed().isEmpty()) {
            lines.removeFirst();
        }
        while (!lines.isEmpty() && lines.last().trimmed().isEmpty()) {
            lines.removeLast();
        }
        int minIndent = 10000;
        for (const QString &line : lines) {
            if (line.trimmed().isEmpty()) continue;
            int spaces = 0;
            while (spaces < line.size() && line.at(spaces) == QLatin1Char(' ')) {
                ++spaces;
            }
            minIndent = qMin(minIndent, spaces);
        }
        if (minIndent > 0 && minIndent < 10000) {
            for (QString &line : lines) {
                if (line.size() >= minIndent) {
                    line.remove(0, minIndent);
                }
            }
        }
        const QString joined2D = lines.join(QLatin1Char('\n'));
        res.pretty2D = formatSymbols ? MaximaSymbolFormatter::format2DText(joined2D) : joined2D;

        // Parse variables (supporting multi-line values via framed records)
        const QString varsSection = sliceBetween(varsMarker, funcsMarker);
        res.variables = parseKeyValueRecords(varsSection, recMarker, eqMarker, QStringLiteral("value"));

        // Parse functions (supporting multi-line definitions via framed records)
        const bool hasSyms = (findLineAnchoredMarker(rawBlock, symsMarker) != -1);
        const QString funcsSection = sliceBetween(funcsMarker, hasSyms ? symsMarker : endMarker);
        res.functions = parseKeyValueRecords(funcsSection, recMarker, eqMarker, QStringLiteral("definition"));

        if (hasSyms) {
            const QString symsSection = sliceBetween(symsMarker, endMarker);
            res.symbolsRefreshed = true;
            res.discoveredSymbols = MaximaReference::parseAproposOutput(symsSection);
        }
    }

    return res;
}

void MaximaSession::processNext()
{
    if (m_hasCurrent || m_queue.isEmpty()) {
        return;
    }
    if (!isRunning()) {
        if (!start()) {
            const QString err = QStringLiteral("Maxima is not running. Check the Maxima path in Settings.");
            const QList<MaximaEvalResult> failed = takePendingFailures(err, err);
            Q_EMIT busyChanged();
            for (const MaximaEvalResult &res : failed) {
                Q_EMIT evaluationFinished(res);
            }
        }
        return;
    }

    m_current = m_queue.dequeue();
    m_hasCurrent = true;
    m_stdoutRawBuffer.clear();
    m_stderrRawBuffer.clear();
    m_stdoutScanOffset = 0;

    if (!m_plotFilePath.isEmpty()) {
        QFile::remove(m_plotFilePath);
    }

    setStatusText(m_current.internal
                      ? i18n("Resolving plot expressions...")
                      : QStringLiteral("Evaluating [%1]...").arg(m_current.execCount));
    Q_EMIT evaluationStarted(m_current.cellId);
    Q_EMIT busyChanged();

    const QString cmd = buildEvalCommand(m_current.expression,
                                         m_current.token,
                                         m_plotFilePath,
                                         m_current.preferFloat,
                                         m_current.precision,
                                         m_current.querySymbols,
                                         m_current.internal);

    m_process->write(cmd.toUtf8());
    m_timeoutTimer.start();
}

void MaximaSession::handleReadyReadStdout()
{
    if (!m_process) {
        return;
    }
    const QByteArray chunk = m_process->readAllStandardOutput();
    if (chunk.isEmpty()) {
        return;
    }
    if (!m_hasCurrent) {
        return;
    }
    if (m_stdoutRawBuffer.size() + chunk.size() > kMaxStdoutBytes) {
        m_timeoutTimer.stop();
        MaximaEvalResult res;
        res.cellId = m_current.cellId;
        res.executionCount = m_current.execCount;
        res.success = false;
        res.errorMessage = QStringLiteral("Maxima output exceeded the maximum size limit (%1 MB) and was stopped.")
                               .arg(kMaxStdoutBytes / (1024 * 1024));
        m_hasCurrent = false;
        m_queue.clear();
        m_stdoutRawBuffer.clear();
        m_stderrRawBuffer.clear();
        m_stdoutScanOffset = 0;
        Q_EMIT evaluationFinished(res);
        Q_EMIT busyChanged();
        restart();
        setStatusText(QStringLiteral("Output limit exceeded; restarted"));
        return;
    }

    m_stdoutRawBuffer.append(chunk);

    const QByteArray endMarker = QByteArrayLiteral("@@SMAX_END_")
                                 + m_current.token.toLatin1()
                                 + QByteArrayLiteral("@@");
    qsizetype lineEnd = 0;
    const qsizetype endPos = findLineAnchoredMarker(m_stdoutRawBuffer, endMarker, m_stdoutScanOffset, &lineEnd);
    if (endPos != -1) {
        m_timeoutTimer.stop();
        const QByteArray rawBlockBytes = m_stdoutRawBuffer.left(lineEnd);
        m_stdoutRawBuffer.remove(0, lineEnd);
        m_stdoutScanOffset = 0;
        QStringDecoder decoder(QStringDecoder::Utf8);
        const QString block = decoder.decode(rawBlockBytes);
        completeCurrentRequest(block);
    } else {
        const qsizetype overlap = endMarker.size() + 16;
        m_stdoutScanOffset = qMax<qsizetype>(0, m_stdoutRawBuffer.size() - overlap);
    }
}

void MaximaSession::handleReadyReadStderr()
{
    if (!m_process) {
        return;
    }
    const QByteArray chunk = m_process->readAllStandardError();
    if (chunk.isEmpty() || !m_hasCurrent) {
        return;
    }
    const qsizetype remaining = kMaxStderrBytes - m_stderrRawBuffer.size();
    if (remaining > 0) {
        m_stderrRawBuffer.append(chunk.left(remaining));
    }
}

void MaximaSession::completeCurrentRequest(const QString &rawBlock)
{
    const PendingRequest req = m_current;
    m_hasCurrent = false;

    QStringDecoder errDecoder(QStringDecoder::Utf8);
    const QString stderrText = errDecoder.decode(m_stderrRawBuffer);
    m_stderrRawBuffer.clear();

    MaximaEvalResult res = parseEvalBlock(rawBlock,
                                          stderrText,
                                          req.token,
                                          req.cellId,
                                          req.execCount,
                                          m_formatSymbols);
    res.requestId = req.requestId;

    if (res.success && !m_plotFilePath.isEmpty() && QFile::exists(m_plotFilePath)) {
        QFile pf(m_plotFilePath);
        if (pf.open(QIODevice::ReadOnly | QIODevice::Text)) {
            const QString gpContent = QString::fromUtf8(pf.readAll()).trimmed();
            if (!gpContent.isEmpty()) {
                res.capturedPlotScript = gpContent;
            }
        }
        QFile::remove(m_plotFilePath);
    }

    Q_EMIT evaluationFinished(res);

    if (!m_queue.isEmpty()) {
        processNext();
    } else {
        setStatusText(QStringLiteral("Ready"));
        Q_EMIT busyChanged();
    }
}

void MaximaSession::handleProcessFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    m_timeoutTimer.stop();
    retireProcess();
    const bool wasBusy = isBusy();
    const QString currentErr = QStringLiteral("Maxima process exited unexpectedly (code %1).").arg(exitCode);
    const QString queuedErr = QStringLiteral("Evaluation cancelled (Maxima process exited unexpectedly, code %1).").arg(exitCode);
    const QList<MaximaEvalResult> failed = takePendingFailures(currentErr, queuedErr);

    setStatusText(exitStatus == QProcess::CrashExit ? QStringLiteral("Maxima crashed") : QStringLiteral("Stopped"));
    Q_EMIT runningChanged();
    if (wasBusy) {
        Q_EMIT busyChanged();
    }
    for (const MaximaEvalResult &res : failed) {
        Q_EMIT evaluationFinished(res);
    }
}

void MaximaSession::handleProcessError(QProcess::ProcessError error)
{
    if (error == QProcess::FailedToStart) {
        failStart(i18n("Could not start Maxima executable: %1", m_executable));
    }
}

void MaximaSession::failStart(const QString &message)
{
    retireProcess();
    setStatusText(i18n("Failed to start Maxima"));
    Q_EMIT sessionError(message);
    failPendingRequests(message);
}

void MaximaSession::failPendingRequests(const QString &message)
{
    const auto pending = takePendingRequests();
    Q_EMIT busyChanged();
    failRequests(pending, message);
}
