#pragma once

#include <QMetaType>
#include <QString>
#include <QVector>

// One syntax problem reported by the embedded Lua parser.
//
// The parser reports a line and a message but never a column, so the type has
// no column field: a column can only come from a real analyzer (see
// docs/developer/LUA_EDITOR_ASSISTANCE.md, option B-F).
struct LuaDiagnostic {
    int line = 1;
    QString message;

    bool operator==(const LuaDiagnostic &other) const = default;
};

Q_DECLARE_METATYPE(LuaDiagnostic)
Q_DECLARE_METATYPE(QVector<LuaDiagnostic>)

// Syntax check for a Lua cell using a private lua_State.
//
// Nothing is executed: the checker only compiles the chunk. It opens no
// libraries and never touches globals, the symbol registry, or the sandbox, so
// it cannot interfere with LuaSession's worker state and is safe to call from
// any thread. This is option A of the Lua editor assistance survey.
class LuaSyntaxChecker
{
public:
    // Above this size a cell is not checked. Pathological input (for example
    // hundreds of thousands of nested parentheses) can exhaust the C parser
    // stack, and a diagnostic is never worth a crash.
    static constexpr int kMaxCheckBytes = 512 * 1024;

    // Returns the diagnostics for a cell source, or an empty vector when the
    // source is syntactically valid as an expression or as a statement.
    static QVector<LuaDiagnostic> check(const QString &source);

    // Splits "cell:12: message" - or the "[string \"...\"]:12: message" form Lua
    // emits for anonymous chunks - into its line and message. Shared with
    // LuaSession::formatLuaError so inline diagnostics and runtime errors agree
    // on both line numbers and wording.
    static bool parseLocation(const QString &rawError, int *line, QString *message);
};
