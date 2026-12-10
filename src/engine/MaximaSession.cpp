#include "MaximaSession.h"
#include "MaximaReference.h"
#include "math/MaximaSymbolFormatter.h"

#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QStandardPaths>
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

    m_timeoutTimer.setSingleShot(true);
    m_timeoutTimer.setInterval(30000);
    connect(&m_timeoutTimer, &QTimer::timeout, this, &MaximaSession::handleTimeout);
}

MaximaSession::~MaximaSession()
{
    stop();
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
    if (isRunning()) {
        return true;
    }
    if (m_executable.trimmed().isEmpty()) {
        setStatusText(QStringLiteral("Maxima not found"));
        Q_EMIT sessionError(QStringLiteral("Maxima executable not found. Configure its path in Settings."));
        return false;
    }

    if (m_process) {
        m_process->deleteLater();
        m_process = nullptr;
    }

    m_process = new QProcess(this);
    m_process->setProcessChannelMode(QProcess::SeparateChannels);

    connect(m_process, &QProcess::readyReadStandardOutput, this, &MaximaSession::handleReadyReadStdout);
    connect(m_process, &QProcess::readyReadStandardError, this, &MaximaSession::handleReadyReadStderr);
    connect(m_process, &QProcess::finished, this, &MaximaSession::handleProcessFinished);
    connect(m_process, &QProcess::errorOccurred, this, &MaximaSession::handleProcessError);

    m_stdoutBuffer.clear();
    m_stderrBuffer.clear();
    m_executionCounter = 0;

    m_process->start(m_executable, {QStringLiteral("--very-quiet")});
    if (!m_process->waitForStarted(4000)) {
        setStatusText(QStringLiteral("Failed to start Maxima"));
        Q_EMIT sessionError(QStringLiteral("Failed to launch Maxima at %1: %2")
                                .arg(m_executable, m_process->errorString()));
        return false;
    }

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
    return true;
}

void MaximaSession::stop()
{
    m_timeoutTimer.stop();
    const bool wasBusy = isBusy();
    m_queue.clear();
    m_hasCurrent = false;

    if (m_process) {
        disconnect(m_process, nullptr, this, nullptr);
        if (m_process->state() == QProcess::Running) {
            m_process->write("quit()$\n");
            if (!m_process->waitForFinished(800)) {
                m_process->kill();
                m_process->waitForFinished(1000);
            }
        }
        m_process->deleteLater();
        m_process = nullptr;
    }
    m_stdoutBuffer.clear();
    m_stderrBuffer.clear();
    setStatusText(QStringLiteral("Stopped"));
    Q_EMIT runningChanged();
    if (wasBusy) {
        Q_EMIT busyChanged();
    }
}

void MaximaSession::restart()
{
    stop();
    start();
}

QList<MaximaEvalResult> MaximaSession::takePendingFailures(const QString &currentError,
                                                           const QString &queuedError)
{
    QList<MaximaEvalResult> failed;
    if (m_hasCurrent) {
        MaximaEvalResult res;
        res.cellId = m_current.cellId;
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
        if (isRunning()) {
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
                             int precision)
{
    const QString normalized = normalizeExpression(expression);
    if (normalized.isEmpty()) {
        MaximaEvalResult emptyRes;
        emptyRes.cellId = cellId;
        emptyRes.success = true;
        Q_EMIT evaluationFinished(emptyRes);
        return;
    }

    if (!isRunning() && !start()) {
        MaximaEvalResult errRes;
        errRes.cellId = cellId;
        errRes.success = false;
        errRes.errorMessage = QStringLiteral("Maxima is not running. Check the Maxima path in Settings.");
        Q_EMIT evaluationFinished(errRes);
        return;
    }

    PendingRequest req;
    req.cellId = cellId;
    req.expression = normalized;
    req.preferFloat = preferFloat;
    req.precision = qBound(4, precision, 64);
    req.tokenId = m_nextTokenId++;
    req.execCount = ++m_executionCounter;
    static const QRegularExpression loadOrKillRe(QStringLiteral("\\b(load|batch|batchload|kill)\\s*\\("),
                                                 QRegularExpression::CaseInsensitiveOption);
    req.querySymbols = loadOrKillRe.match(normalized).hasMatch();

    m_queue.enqueue(req);
    Q_EMIT busyChanged();
    if (!m_hasCurrent) {
        processNext();
    }
}

void MaximaSession::processNext()
{
    if (m_hasCurrent || m_queue.isEmpty()) {
        return;
    }
    if (!isRunning() && !start()) {
        const QString err = QStringLiteral("Maxima is not running. Check the Maxima path in Settings.");
        const QList<MaximaEvalResult> failed = takePendingFailures(err, err);
        Q_EMIT busyChanged();
        for (const MaximaEvalResult &res : failed) {
            Q_EMIT evaluationFinished(res);
        }
        return;
    }

    m_current = m_queue.dequeue();
    m_hasCurrent = true;
    m_stdoutBuffer.clear();
    m_stderrBuffer.clear();

    if (!m_plotFilePath.isEmpty()) {
        QFile::remove(m_plotFilePath);
    }

    setStatusText(QStringLiteral("Evaluating [%1]...").arg(m_current.execCount));
    Q_EMIT evaluationStarted(m_current.cellId);
    Q_EMIT busyChanged();

    const QString tok = QString::number(m_current.tokenId);
    const QString escapedExpr = escapeForMaximaString(m_current.expression);
    const QString escapedPlotPath = escapeForMaximaString(m_plotFilePath);
    const QString floatFlag = m_current.preferFloat ? QStringLiteral("true") : QStringLiteral("false");

    const QString symsSnippet = m_current.querySymbols
                                    ? QStringLiteral(
                                          "  print(\"@@SMAX_SYMS_%1@@\"), "
                                          "  linel: 10000, "
                                          "  errcatch(print(apropos(\"\"))), "
                                          "  linel: 96, ")
                                          .arg(tok)
                                    : QString();

    // Self-contained Maxima evaluation block resilient even after kill(all).
    // Returns __smax_r so Maxima updates '%' for subsequent cells.
    const QString cmd = QStringLiteral(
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
        "      print(concat(string(__smax_v), \"@@EQ@@\", string(ev(__smax_v))))"
        "  ), "
        "  print(\"@@SMAX_FUNCS_%4@@\"), "
        "  for __smax_f in functions do ("
        "    if not ssearch(\"__smax_\", string(__smax_f)) = 1 then "
        "      errcatch(print(concat(string(__smax_f), \"@@EQ@@\", string(apply(fundef, [op(__smax_f)])))))"
        "  ), "
        "%6"
        "  print(\"@@SMAX_END_%4@@\"), "
        "  __smax_r"
        "))$\n")
                            .arg(m_current.precision)
                            .arg(floatFlag)
                            .arg(escapedPlotPath)
                            .arg(tok)
                            .arg(escapedExpr)
                            .arg(symsSnippet);

    m_process->write(cmd.toUtf8());
    m_timeoutTimer.start();
}

void MaximaSession::handleReadyReadStdout()
{
    if (!m_process) {
        return;
    }
    m_stdoutBuffer.append(QString::fromUtf8(m_process->readAllStandardOutput()));
    if (!m_hasCurrent) {
        return;
    }

    const QString endMarker = QStringLiteral("@@SMAX_END_%1@@").arg(m_current.tokenId);
    const int endPos = m_stdoutBuffer.indexOf(endMarker);
    if (endPos != -1) {
        m_timeoutTimer.stop();
        const QString block = m_stdoutBuffer.left(endPos + endMarker.size());
        m_stdoutBuffer.remove(0, endPos + endMarker.size());
        completeCurrentRequest(block);
    }
}

void MaximaSession::handleReadyReadStderr()
{
    if (!m_process) {
        return;
    }
    m_stderrBuffer.append(QString::fromUtf8(m_process->readAllStandardError()));
}

void MaximaSession::completeCurrentRequest(const QString &rawBlock)
{
    const PendingRequest req = m_current;
    m_hasCurrent = false;

    const QString tok = QString::number(req.tokenId);
    const QString beginMarker = QStringLiteral("@@SMAX_BEGIN_%1@@").arg(tok);
    const QString errMarker = QStringLiteral("@@SMAX_ERR_%1@@").arg(tok);
    const QString texMarker = QStringLiteral("@@SMAX_TEX_%1@@").arg(tok);
    const QString linMarker = QStringLiteral("@@SMAX_LIN_%1@@").arg(tok);
    const QString d2dMarker = QStringLiteral("@@SMAX_2D_%1@@").arg(tok);
    const QString varsMarker = QStringLiteral("@@SMAX_VARS_%1@@").arg(tok);
    const QString funcsMarker = QStringLiteral("@@SMAX_FUNCS_%1@@").arg(tok);
    const QString symsMarker = QStringLiteral("@@SMAX_SYMS_%1@@").arg(tok);
    const QString endMarker = QStringLiteral("@@SMAX_END_%1@@").arg(tok);

    auto sliceBetween = [&](const QString &startTag, const QString &endTag) -> QString {
        const int s = rawBlock.indexOf(startTag);
        if (s == -1) return {};
        int from = s + startTag.size();
        // Skip trailing space/newline after Maxima's print() marker
        while (from < rawBlock.size() && (rawBlock.at(from) == QLatin1Char(' ') || rawBlock.at(from) == QLatin1Char('\r'))) {
            ++from;
        }
        if (from < rawBlock.size() && rawBlock.at(from) == QLatin1Char('\n')) {
            ++from;
        }
        const int e = rawBlock.indexOf(endTag, from);
        if (e == -1) return {};
        return rawBlock.mid(from, e - from);
    };

    MaximaEvalResult res;
    res.cellId = req.cellId;
    res.executionCount = req.execCount;

    if (rawBlock.contains(errMarker)) {
        res.success = false;
        // Maxima prints the actual diagnostic either between BEGIN and ERR or after ERR
        QString preErr = sliceBetween(beginMarker, errMarker).trimmed();
        QString postErr = sliceBetween(errMarker, endMarker).trimmed();
        if (postErr.endsWith(QStringLiteral("done"))) {
            postErr.chop(4);
            postErr = postErr.trimmed();
        }
        const QString rawErr = !postErr.isEmpty() ? postErr : preErr;
        static const QString promptTag = QStringLiteral("@@SMAX_PROMPT@@");
        const int promptIdx = rawErr.indexOf(promptTag);
        if (promptIdx != -1) {
            QString question = rawErr.mid(promptIdx + promptTag.size()).trimmed();
            const int errSuffix = question.indexOf(QStringLiteral("\n -- an error"));
            if (errSuffix != -1) {
                question = question.left(errSuffix).trimmed();
            }
            res.errorMessage = formatInteractivePromptError(question);
        } else if (!postErr.isEmpty()) {
            res.errorMessage = postErr;
        } else if (!preErr.isEmpty()) {
            res.errorMessage = preErr;
        } else if (!m_stderrBuffer.trimmed().isEmpty()) {
            res.errorMessage = m_stderrBuffer.trimmed();
        } else {
            res.errorMessage = QStringLiteral("Maxima evaluation error.");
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
        res.pretty2D = m_formatSymbols ? MaximaSymbolFormatter::format2DText(joined2D) : joined2D;

        // Parse variables
        const QString varsSection = sliceBetween(varsMarker, funcsMarker);
        for (const QString &line : varsSection.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
            const int sep = line.indexOf(QStringLiteral("@@EQ@@"));
            if (sep > 0) {
                QVariantMap entry;
                entry.insert(QStringLiteral("name"), line.left(sep).trimmed());
                entry.insert(QStringLiteral("value"), line.mid(sep + 6).trimmed());
                res.variables.append(entry);
            }
        }

        // Parse functions
        const bool hasSyms = rawBlock.contains(symsMarker);
        const QString funcsSection = sliceBetween(funcsMarker, hasSyms ? symsMarker : endMarker);
        for (const QString &line : funcsSection.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
            const int sep = line.indexOf(QStringLiteral("@@EQ@@"));
            if (sep > 0) {
                QVariantMap entry;
                entry.insert(QStringLiteral("name"), line.left(sep).trimmed());
                entry.insert(QStringLiteral("definition"), line.mid(sep + 6).trimmed());
                res.functions.append(entry);
            }
        }

        if (hasSyms) {
            const QString symsSection = sliceBetween(symsMarker, endMarker);
            res.symbolsRefreshed = true;
            res.discoveredSymbols = MaximaReference::parseAproposOutput(symsSection);
        }

        // Check if Maxima wrote a gnuplot script during plot2d/plot3d
        if (!m_plotFilePath.isEmpty() && QFile::exists(m_plotFilePath)) {
            QFile pf(m_plotFilePath);
            if (pf.open(QIODevice::ReadOnly | QIODevice::Text)) {
                const QString gpContent = QString::fromUtf8(pf.readAll()).trimmed();
                if (!gpContent.isEmpty()) {
                    res.capturedPlotScript = gpContent;
                }
            }
            QFile::remove(m_plotFilePath);
        }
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
        setStatusText(QStringLiteral("Failed to start Maxima"));
        Q_EMIT sessionError(QStringLiteral("Could not start Maxima executable: %1").arg(m_executable));
    }
}
