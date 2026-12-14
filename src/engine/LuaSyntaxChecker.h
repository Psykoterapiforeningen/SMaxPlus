#pragma once

#include <QMetaType>
#include <QString>
#include <QVector>

// One problem reported for a Lua cell.
//
// The type is shared by all three assistants described in
// docs/developer/LUA_EDITOR_ASSISTANCE.md - the in-process syntax check (P3),
// the luacheck linter (P4) and the language server (P5) - so that a card
// renders a single list:
// - line is 1-based and matches what the editor shows.
// - column is 1-based, or 0 when the producer cannot report one. The embedded
//   parser only reports lines; luacheck and the language server report columns.
// - message is ready to display. Luacheck messages keep their code, for example
//   "(W211) unused variable 'x'".
struct LuaDiagnostic {
    int line = 1;
    int column = 0;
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

    struct Result {
        QVector<LuaDiagnostic> diagnostics;
        // True when the cell only compiles as "return <source>", which is how
        // LuaWorker::evaluate() reads an expression cell. Consumers that want to
        // analyze the same chunk must wrap it the same way.
        bool expression = false;
    };

    // Checks a cell and reports which of the two evaluated shapes parsed.
    static Result analyze(const QString &source);

    // Returns the diagnostics for a cell source, or an empty vector when the
    // source is syntactically valid as an expression or as a statement.
    static QVector<LuaDiagnostic> check(const QString &source);

    // Splits "cell:12: message" - or the "[string \"...\"]:12: message" form Lua
    // emits for anonymous chunks - into its line and message. Shared with
    // LuaSession::formatLuaError so inline diagnostics and runtime errors agree
    // on both line numbers and wording.
    static bool parseLocation(const QString &rawError, int *line, QString *message);
};
