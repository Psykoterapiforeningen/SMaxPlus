#include "MaximaSession.h"
#include "MaximaReference.h"
#include "math/MaximaSymbolFormatter.h"

#include <KLocalizedString>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QVariantMap>

#ifdef Q_OS_UNIX
#include <csignal>
#endif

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
    connect(&m_timeoutTimer, &QTimer::timeout, this, [this]() {
        if (!m_hasCurrent) {
            return;
        }
        interrupt();
    });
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

    m_stdoutBuffer.clear();
    m_stderrBuffer.clear();
    m_executionCounter = 0;

    setStatusText(i18n("Starting Maxima…"));
    m_startTimer.start(4000);
    m_process->start(m_executable, {QStringLiteral("--very-quiet")});
    return m_process != nullptr;
}

void MaximaSession::handleProcessStarted()
{
    m_startTimer.stop();
    // Configure initial Maxima display & plot capture defaults
    const QString initCmd = QStringLiteral(
        "linel: 96$\n"
        "display2d: false$\n"
        "file_output_append: false$\n"
        "set_plot_option([plot_format, gnuplot])$\n"
        "set_plot_option([run_viewer, false])$\n"
        "set_plot_option([gnuplot_out_file, \"%1\"])$\n")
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
    m_timeoutTimer.stop();
    const bool wasBusy = isBusy();
    m_queue.clear();
    m_hasCurrent = false;

    retireProcess();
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

void MaximaSession::interrupt()
{
    m_timeoutTimer.stop();
    if (!isRunning()) {
        if (m_process && isBusy()) {
            restart();
        }
        return;
    }
#ifdef Q_OS_UNIX
    const qint64 pid = m_process->processId();
    if (pid > 0) {
        ::kill(static_cast<pid_t>(pid), SIGINT);
    }
#endif
    if (m_hasCurrent) {
        MaximaEvalResult res;
        res.cellId = m_current.cellId;
        res.executionCount = m_current.execCount;
        res.success = false;
        res.errorMessage = QStringLiteral("Evaluation interrupted.");
        m_hasCurrent = false;
        m_queue.clear();
        Q_EMIT evaluationFinished(res);
        Q_EMIT busyChanged();
    }
    // Restart cleanly after SIGINT so Maxima's prompt state cannot desynchronize
    restart();
    setStatusText(QStringLiteral("Interrupted & restarted"));
}

QString MaximaSession::normalizeExpression(const QString &expr)
{
    QString trimmed = expr.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }

    // Remove trailing terminators
    while (trimmed.endsWith(QLatin1Char(';')) || trimmed.endsWith(QLatin1Char('$'))) {
        trimmed.chop(1);
        trimmed = trimmed.trimmed();
    }
    if (trimmed.isEmpty()) {
        return {};
    }

    // Split top-level statements separated by ';' or '$' outside quotes/parens/brackets/comments
    QStringList statements;
    QString current;
    int depth = 0;
    bool inString = false;
    bool inComment = false;
    for (int i = 0; i < trimmed.size(); ++i) {
        const QChar ch = trimmed.at(i);
        const QChar next = (i + 1 < trimmed.size()) ? trimmed.at(i + 1) : QChar();

        if (inComment) {
            current.append(ch);
            if (ch == QLatin1Char('*') && next == QLatin1Char('/')) {
                current.append(next);
                ++i;
                inComment = false;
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
            inComment = true;
            continue;
        }
        if (ch == QLatin1Char('"')) {
            inString = true;
            current.append(ch);
            continue;
        }
        if (ch == QLatin1Char('(') || ch == QLatin1Char('[')) {
            ++depth;
            current.append(ch);
            continue;
        }
        if (ch == QLatin1Char(')') || ch == QLatin1Char(']')) {
            depth = qMax(0, depth - 1);
            current.append(ch);
            continue;
        }
        if (depth == 0 && (ch == QLatin1Char(';') || ch == QLatin1Char('$'))) {
            const QString piece = current.trimmed();
            if (!piece.isEmpty()) {
                statements.append(piece);
            }
            current.clear();
            continue;
        }
        current.append(ch);
    }
    const QString lastPiece = current.trimmed();
    if (!lastPiece.isEmpty()) {
        statements.append(lastPiece);
    }

    if (statements.size() <= 1) {
        return statements.isEmpty() ? QString() : statements.first();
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
        } else if (ch == QLatin1Char('\n')) {
            out.append(QLatin1Char(' '));
        } else if (ch == QLatin1Char('\r')) {
            continue;
        } else {
            out.append(ch);
        }
    }
    return out;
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
    if (m_hasCurrent || m_queue.isEmpty() || !isRunning()) {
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
        if (!postErr.isEmpty()) {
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
    retireProcess();
    setStatusText(exitStatus == QProcess::CrashExit ? QStringLiteral("Maxima crashed") : QStringLiteral("Stopped"));
    Q_EMIT runningChanged();
    failPendingRequests(QStringLiteral("Maxima process exited unexpectedly (code %1).").arg(exitCode));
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
    auto pending = std::exchange(m_queue, {});
    if (std::exchange(m_hasCurrent, false)) {
        pending.prepend(m_current);
    }
    Q_EMIT busyChanged();
    for (const auto &request : pending) {
        MaximaEvalResult result;
        result.cellId = request.cellId;
        result.executionCount = request.execCount;
        result.errorMessage = message;
        Q_EMIT evaluationFinished(result);
    }
}
