#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

#include "LuaSyntaxChecker.h"

// Runs luacheck over a Lua cell and returns its findings.
//
// Option B of docs/developer/LUA_EDITOR_ASSISTANCE.md. The cell source travels
// over stdin and a generated luacheckrc is passed with --config, so no cell file
// is written and the user's own .luacheckrc is never read. Every failure (no
// binary, no temporary directory, a hung process, an unexpected exit code)
// reports nothing at all: a linter problem must never look like a problem in the
// cell being edited.
class LuaLinter
{
public:
    // A cell above this size is not linted, for the same reason the syntax check
    // skips it.
    static constexpr int kMaxLintBytes = 512 * 1024;
    // luacheck is one pass over one file; anything slower than this is a hang.
    static constexpr int kTimeoutMs = 20000;
    static constexpr int kStartTimeoutMs = 5000;
    static constexpr int kTaskkillTimeoutMs = 2000;
    static constexpr int kKillTimeoutMs = 1000;

    struct Result {
        // False when luacheck produced no usable answer. Callers must keep the
        // diagnostics they already have instead of reporting "no warnings".
        bool ran = false;
        QVector<LuaDiagnostic> diagnostics;
    };

    // Globals the SMaxPlus sandbox injects into a cell. Without them every
    // smax.set(...) call in a cell is an undefined-variable warning.
    static QStringList sandboxGlobals();

    // Content of the generated luacheckrc. "std" stays "lua54" rather than a
    // custom table so that the whole Lua 5.4 standard library stays known.
    // "hideFormattingWarnings" ignores the 6xx whitespace, indentation, and line
    // length family, which does not matter in a notebook cell.
    static QByteArray configFile(const QStringList &globals, bool hideFormattingWarnings = true);

    // "--no-color --formatter plain --codes --no-default-config --config <configPath> -"
    // (or --no-config instead of --config when configPath is empty).
    //
    // The stdin marker must stay last: luacheck's --globals option swallows every
    // following non-option argument, including a file name, which is why the
    // globals travel in the config file instead.
    static QStringList arguments(const QString &configPath);

    // Parses the plain formatter output, for example
    //     stdin:3:5: (W211) unused variable 'x'
    //
    // The pattern is anchored at the end so a Windows drive letter stays part of
    // the file name, and the trailing "Total: N warnings ..." summary - which has
    // only one number - never matches.
    static QVector<LuaDiagnostic> parseOutput(const QString &output);

    // Lints one cell. expressionCell wraps the source as "return <source>", the
    // shape LuaWorker::evaluate() compiles, so that an expression cell is not
    // reported as a syntax error.
    static Result run(const QString &luacheckPath, const QString &source, bool expressionCell = false,
                      bool hideFormattingWarnings = true);
};
