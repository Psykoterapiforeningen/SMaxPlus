#include "LuaSyntaxChecker.h"

#include <KLocalizedString>
#include <QDebug>
#include <QRegularExpression>

#include <memory>

#include "lua.hpp"

namespace {

// The same chunk name LuaWorker::evaluate() compiles its cells with, so a
// diagnostic carries the identical "cell:<line>: <message>" prefix and line
// number that a failed evaluation would report.
constexpr const char *kChunkName = "=cell";

struct LuaStateCloser {
    void operator()(lua_State *state) const
    {
        if (state) {
            lua_close(state);
        }
    }
};

} // namespace

LuaSyntaxChecker::Result LuaSyntaxChecker::analyze(const QString &source)
{
    QString normalized = source;
    normalized.replace(QLatin1String("\r\n"), QLatin1String("\n"));

    const QByteArray utf8 = normalized.toUtf8();
    if (utf8.size() > kMaxCheckBytes) {
        qWarning() << "Skipping Lua syntax check for a cell of" << utf8.size() << "bytes";
        return {};
    }

    // No libraries have to be opened to compile a chunk.
    const std::unique_ptr<lua_State, LuaStateCloser> state(luaL_newstate());
    if (!state) {
        // A missing state is not the cell's fault: report nothing rather than a
        // false syntax error.
        return {};
    }
    lua_State *L = state.get();

    // The same two attempts in the same order as LuaWorker::evaluate(): an
    // expression cell such as "2 + 2" only parses wrapped in "return", a
    // statement cell only as written.
    QByteArray wrapped = QByteArrayLiteral("return ");
    wrapped += utf8;
    int status = luaL_loadbufferx(L, wrapped.constData(), static_cast<size_t>(wrapped.size()),
                                  kChunkName, "t");
    if (status == LUA_OK) {
        return Result{QVector<LuaDiagnostic>{}, true};
    }
    lua_pop(L, 1);

    status = luaL_loadbufferx(L, utf8.constData(), static_cast<size_t>(utf8.size()), kChunkName,
                              "t");
    if (status == LUA_OK) {
        return Result{QVector<LuaDiagnostic>{}, false};
    }

    // Only the raw attempt's error is reported, matching evaluate()'s precedence.
    const char *raw = lua_tostring(L, -1);
    const QString rawError = raw ? QString::fromUtf8(raw) : QString();
    lua_pop(L, 1);

    LuaDiagnostic diagnostic;
    if (!parseLocation(rawError, &diagnostic.line, &diagnostic.message)) {
        const QString trimmed = rawError.trimmed();
        diagnostic.line = 1;
        diagnostic.message = trimmed.isEmpty() ? i18n("Lua syntax error.") : trimmed;
    }
    return Result{{diagnostic}, false};
}

QVector<LuaDiagnostic> LuaSyntaxChecker::check(const QString &source)
{
    return analyze(source).diagnostics;
}

bool LuaSyntaxChecker::parseLocation(const QString &rawError, int *line, QString *message)
{
    static const QRegularExpression locationRe(
        QStringLiteral(R"(^(?:\[string "[^"]*"\]|[^\s:]+):(\d+):\s*(.*)$)"));

    const QRegularExpressionMatch match = locationRe.match(rawError.trimmed());
    if (!match.hasMatch()) {
        return false;
    }
    bool converted = false;
    const int parsedLine = match.captured(1).toInt(&converted);
    if (!converted) {
        return false;
    }
    if (line) {
        *line = parsedLine;
    }
    if (message) {
        *message = match.captured(2);
    }
    return true;
}
