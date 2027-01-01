#include "LuaLinter.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <KLocalizedString>

#include <algorithm>

namespace {

// A cell is linted as the chunk the engine would compile, so line numbers match
// the editor. The prefix never adds a line.
constexpr const char *kExpressionPrefix = "return ";

#ifdef Q_OS_WIN
bool isBatchShim(const QString &program)
{
    const QString suffix = QFileInfo(program).suffix().toLower();
    return suffix == QLatin1String("bat") || suffix == QLatin1String("cmd");
}

QString quoteCmdArgument(const QString &argument)
{
    QString out;
    out.reserve(argument.size() + 2);
    out += QLatin1Char('"');
    for (const QChar ch : argument) {
        if (ch == QLatin1Char('\r') || ch == QLatin1Char('\n') || ch == QLatin1Char('\0')) {
            continue;
        }
        if (ch == QLatin1Char('"')) {
            // In cmd.exe, a literal quote closes the quoted span; emit it
            // caret-escaped outside quotes and reopen so metacharacters stay quoted.
            out += QStringLiteral("\"^\"\"");
        } else if (ch == QLatin1Char('%')) {
            // Prevent %VAR% expansion in cmd.exe (which happens even inside quotes).
            out += QStringLiteral("\"^%\"");
        } else {
            out += ch;
        }
    }
    out += QLatin1Char('"');
    return out;
}

void startLinterProcess(QProcess &process, const QString &program, const QStringList &arguments)
{
    if (!isBatchShim(program)) {
        process.setProgram(program);
        process.setArguments(arguments);
        return;
    }
    // LuaRocks installs luacheck as a .bat/.cmd shim on Windows. CreateProcess
    // cannot launch a batch file directly, so go through cmd.exe and quote every
    // argument (temporary paths can contain spaces or '&').
    QString commandLine = QStringLiteral("/d /s /c \"") + quoteCmdArgument(program);
    for (const QString &argument : arguments) {
        commandLine += QLatin1Char(' ') + quoteCmdArgument(argument);
    }
    commandLine += QLatin1Char('"');
    process.setProgram(qEnvironmentVariable("ComSpec", QStringLiteral("cmd.exe")));
    process.setNativeArguments(commandLine);
}

void killLinterProcess(QProcess &process)
{
    const qint64 pid = process.processId();
    if (pid > 0) {
        // Killing cmd.exe alone leaves the actual Lua process behind.
        QProcess killer;
        killer.start(QStringLiteral("taskkill"),
                     {QStringLiteral("/F"), QStringLiteral("/T"), QStringLiteral("/PID"),
                      QString::number(pid)});
        killer.waitForFinished(LuaLinter::kTaskkillTimeoutMs);
    }
    process.kill();
    process.waitForFinished(LuaLinter::kKillTimeoutMs);
}
#else
void startLinterProcess(QProcess &process, const QString &program, const QStringList &arguments)
{
    process.setProgram(program);
    process.setArguments(arguments);
}

void killLinterProcess(QProcess &process)
{
    process.kill();
    process.waitForFinished(LuaLinter::kKillTimeoutMs);
}
#endif

} // namespace

QStringList LuaLinter::sandboxGlobals()
{
    // Keep in sync with the fields LuaSession registers on the cell environment.
    return {QStringLiteral("smax")};
}

QByteArray LuaLinter::configFile(const QStringList &globals, bool hideFormattingWarnings)
{
    QByteArray config = QByteArrayLiteral("std = \"lua54\"\n");
    // Always written, even when empty: an empty array reads better in a bug
    // report than a missing key.
    config += QByteArrayLiteral("globals = {");
    bool first = true;
    for (const QString &global : globals) {
        const QString name = global.trimmed();
        if (name.isEmpty()) {
            continue;
        }
        // Escape what a Lua short string cannot hold verbatim.
        QByteArray literal = name.toUtf8();
        literal.replace("\\", "\\\\");
        literal.replace("\"", "\\\"");
        literal.replace("\n", "\\n");
        literal.replace("\r", "\\r");
        literal.replace('\0', "\\000");
        if (!first) {
            config += QByteArrayLiteral(", ");
        }
        first = false;
        config += '"';
        config += literal;
        config += '"';
    }
    config += QByteArrayLiteral("}\n");
    // The whole 1xx global family is ignored: assigning a global is how a cell
    // publishes a shared symbol (111 setting, 112 mutating), and the notebook's
    // globals persist across evaluations and cells, so a read of a name that another
    // cell assigned is legitimate but invisible to a single-chunk analysis (113
    // accessing). Locals, branches, and read-only globals are still checked.
    config += QByteArrayLiteral("ignore = {");
    const QByteArray baseIgnores = QByteArrayLiteral("\"111\", \"112\", \"113\"");
    config += baseIgnores;
    if (hideFormattingWarnings) {
        // 6xx is the formatting family: only-whitespace lines, trailing
        // whitespace, whitespace in strings/comments, mixed indentation, and
        // lines longer than 120 characters. None of it affects a cell's meaning.
        config += QByteArrayLiteral(", \"611\", \"612\", \"613\", \"614\", \"621\", \"631\"");
    }
    config += QByteArrayLiteral("}\n");
    return config;
}

QStringList LuaLinter::arguments(const QString &configPath)
{
    // "--codes": without it the plain formatter drops the code, so the card would
    // show "unused variable 'x'" instead of "(W211) unused variable 'x'".
    // "--no-default-config" keeps ~/.luacheckrc (which luacheck executes as Lua)
    // out of the run; without a generated config --no-config disables configs
    // entirely.
    QStringList args{QStringLiteral("--no-color"), QStringLiteral("--formatter"), QStringLiteral("plain"),
                     QStringLiteral("--codes"), QStringLiteral("--no-default-config")};
    if (!configPath.isEmpty()) {
        args << QStringLiteral("--config") << configPath;
    } else {
        args << QStringLiteral("--no-config");
    }
    // "-" makes luacheck read the cell from stdin.
    args << QStringLiteral("-");
    return args;
}

QVector<LuaDiagnostic> LuaLinter::parseOutput(const QString &output)
{
    static const QRegularExpression lineRe(QStringLiteral(R"(^(.*):(\d+):(\d+):\s*(.*)$)"));

    QVector<LuaDiagnostic> diagnostics;
    // The plain formatter writes one finding per line; a trailing summary line
    // has to fall through the pattern.
    const QStringList lines = output.split(u'\n');
    for (const QString &rawLine : lines) {
        const QString line = rawLine.trimmed();
        if (line.isEmpty()) {
            continue;
        }
        const QRegularExpressionMatch match = lineRe.match(line);
        if (!match.hasMatch()) {
            continue;
        }
        bool lineOk = false;
        bool columnOk = false;
        const int parsedLine = match.captured(2).toInt(&lineOk);
        const int parsedColumn = match.captured(3).toInt(&columnOk);
        if (!lineOk || !columnOk || parsedLine < 1) {
            continue;
        }
        LuaDiagnostic diagnostic;
        diagnostic.line = parsedLine;
        diagnostic.column = parsedColumn;
        diagnostic.message = match.captured(4).trimmed();
        if (diagnostic.message.isEmpty()) {
            diagnostic.message = i18n("Lua warning.");
        }
        diagnostics.append(diagnostic);
    }
    return diagnostics;
}

LuaLinter::Result LuaLinter::run(const QString &luacheckPath, const QString &source, bool expressionCell,
                                 bool hideFormattingWarnings)
{
    Result result;

    const QString program = luacheckPath.trimmed();
    if (program.isEmpty()) {
        return result;
    }

    QString text = source;
    text.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    if (expressionCell) {
        text.prepend(QLatin1String(kExpressionPrefix));
    }
    const QByteArray input = text.toUtf8();
    if (input.size() > kMaxLintBytes) {
        qWarning() << "Skipping luacheck for a cell of" << input.size() << "bytes";
        return result;
    }

    QTemporaryDir configDir(QDir::tempPath() + QStringLiteral("/smaxplus-luacheck-XXXXXX"));
    if (!configDir.isValid()) {
        qWarning() << "luacheck skipped: no temporary directory for the config file";
        return result;
    }
    const QString configPath = configDir.filePath(QStringLiteral("luacheckrc"));
    {
        QFile config(configPath);
        const QByteArray contents = configFile(sandboxGlobals(), hideFormattingWarnings);
        if (!config.open(QIODevice::WriteOnly | QIODevice::Truncate)
            || config.write(contents) != contents.size() || !config.flush()) {
            qWarning() << "luacheck skipped: cannot write the config file" << configPath;
            return result;
        }
    }

    QProcess process;
    startLinterProcess(process, program, arguments(configPath));
    process.start();
    if (!process.waitForStarted(kStartTimeoutMs)) {
        qWarning() << "luacheck did not start:" << process.errorString();
        return result;
    }
    if (process.write(input) != input.size()) {
        qWarning() << "luacheck skipped: could not send the cell on stdin";
        killLinterProcess(process);
        return result;
    }
    process.closeWriteChannel();
    if (!process.waitForFinished(kTimeoutMs)) {
        qWarning() << "luacheck timed out after" << kTimeoutMs << "ms";
        killLinterProcess(process);
        return result;
    }
    if (process.exitStatus() != QProcess::NormalExit) {
        qWarning() << "luacheck crashed while linting a cell";
        return result;
    }

    const int exitCode = process.exitCode();
    // 0: nothing to report, 1: warnings or errors in the cell. Anything else is
    // the tool or the environment failing (2 syntax, 3 unreadable file, 4 bad
    // command line or config) and must never become a diagnostic in the cell.
    if (exitCode != 0 && exitCode != 1) {
        qWarning() << "luacheck exited with" << exitCode << ":"
                   << QString::fromUtf8(process.readAllStandardError()).trimmed();
        return result;
    }

    result.ran = true;
    if (exitCode == 1) {
        result.diagnostics = parseOutput(QString::fromUtf8(process.readAllStandardOutput()));
        if (expressionCell) {
            for (LuaDiagnostic &diagnostic : result.diagnostics) {
                if (diagnostic.line == 1 && diagnostic.column > 0) {
                    diagnostic.column = std::max(1, diagnostic.column - 7);
                }
            }
        }
    }
    return result;
}
