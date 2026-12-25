#include "LuaSession.h"

#include "LuaSyntaxChecker.h"

#include <KLocalizedString>
#include <QElapsedTimer>
#include <QSet>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

#include "lua.hpp"

namespace {

constexpr qsizetype kMaxOutputBytes = 4 * 1024 * 1024;
constexpr int kTimeoutMs = 30000;
constexpr int kHookInstructionCount = 4096;
constexpr int kMaxTableDepth = 6;
constexpr int kMaxTableEntries = 100;
constexpr int kMaxReturnValues = 100;

constexpr const char *kBackingGlobalsKey = "SMAX_BACKING_GLOBALS";
constexpr const char *kCellEnvKey = "SMAX_CELL_ENV";
constexpr const char *kFunctionSourcesKey = "SMAX_FUNCTION_SOURCES";
constexpr int kMaxChunkSources = 128;

bool isLuaIdentifierStart(QChar ch)
{
    return ch == QLatin1Char('_')
        || (ch >= QLatin1Char('a') && ch <= QLatin1Char('z'))
        || (ch >= QLatin1Char('A') && ch <= QLatin1Char('Z'))
        || ch.unicode() >= 0x80;
}

bool isLuaIdentifierPart(QChar ch)
{
    return isLuaIdentifierStart(ch)
        || (ch >= QLatin1Char('0') && ch <= QLatin1Char('9'));
}

int longBracketEnd(const QString &text, int pos)
{
    if (pos < 0 || pos >= text.size() || text.at(pos) != QLatin1Char('[')) {
        return -1;
    }
    int i = pos + 1;
    while (i < text.size() && text.at(i) == QLatin1Char('=')) {
        ++i;
    }
    if (i >= text.size() || text.at(i) != QLatin1Char('[')) {
        return -1;
    }
    const int level = i - pos - 1;
    const QString closing = QLatin1Char(']') + QString(level, QLatin1Char('=')) + QLatin1Char(']');
    const qsizetype end = text.indexOf(closing, i + 1);
    return end < 0 ? static_cast<int>(text.size()) : static_cast<int>(end) + closing.size();
}

// Find the source expression of the first Lua function in a source window.
// Named declarations (`function f(x) ... end`) are normalized to the
// equivalent anonymous expression (`function(x) ... end`).
QString extractLuaFunctionExpression(const QString &source, int firstLine, int lastLine)
{
    if (firstLine < 1 || lastLine < firstLine) {
        return {};
    }
    const QStringList lines = source.split(QLatin1Char('\n'));
    if (lastLine > lines.size()) {
        return {};
    }
    int startOffset = 0;
    for (int i = 0; i < firstLine - 1; ++i) {
        startOffset += lines.at(i).size() + 1;
    }
    int endOffset = startOffset;
    for (int i = firstLine - 1; i < lastLine; ++i) {
        endOffset += lines.at(i).size();
        if (i + 1 < lastLine) {
            endOffset += 1;
        }
    }
    if (startOffset < 0 || endOffset > source.size() || endOffset <= startOffset) {
        return {};
    }
    const QString window = source.mid(startOffset, endOffset - startOffset);

    int functionStart = -1;
    int functionEnd = -1;
    int openParen = -1;
    bool named = false;
    int depth = 0;
    bool sawFunction = false;
    bool firstClosed = false;
    int functionTokenCount = 0;

    const auto skipShortString = [&window](int pos, QChar quote) {
        ++pos;
        while (pos < window.size()) {
            if (window.at(pos) == QLatin1Char('\\')) {
                pos += 2;
                continue;
            }
            if (window.at(pos) == quote) {
                return pos + 1;
            }
            ++pos;
        }
        return pos;
    };

    const auto skipSpaceAndComments = [&window](int pos) {
        while (pos < window.size()) {
            if (window.at(pos).isSpace()) {
                ++pos;
                continue;
            }
            if (window.at(pos) == QLatin1Char('-') && pos + 1 < window.size()
                && window.at(pos + 1) == QLatin1Char('-')) {
                int commentEnd = pos + 2;
                if (commentEnd < window.size() && window.at(commentEnd) == QLatin1Char('[')) {
                    const int longEnd = longBracketEnd(window, commentEnd);
                    if (longEnd > commentEnd) {
                        pos = longEnd;
                        continue;
                    }
                }
                while (commentEnd < window.size() && window.at(commentEnd) != QLatin1Char('\n')) {
                    ++commentEnd;
                }
                pos = commentEnd;
                continue;
            }
            break;
        }
        return pos;
    };

    int i = 0;
    while (i < window.size()) {
        const QChar ch = window.at(i);
        if (ch.isSpace()) {
            ++i;
            continue;
        }
        if (ch == QLatin1Char('-') && i + 1 < window.size()
            && window.at(i + 1) == QLatin1Char('-')) {
            int commentEnd = i + 2;
            if (commentEnd < window.size() && window.at(commentEnd) == QLatin1Char('[')) {
                const int longEnd = longBracketEnd(window, commentEnd);
                if (longEnd > commentEnd) {
                    i = longEnd;
                    continue;
                }
            }
            while (commentEnd < window.size() && window.at(commentEnd) != QLatin1Char('\n')) {
                ++commentEnd;
            }
            i = commentEnd;
            continue;
        }
        if (ch == QLatin1Char('[')) {
            const int longEnd = longBracketEnd(window, i);
            if (longEnd > i) {
                i = longEnd;
                continue;
            }
        }
        if (ch == QLatin1Char('"') || ch == QLatin1Char('\'')) {
            i = skipShortString(i, ch);
            continue;
        }
        if (isLuaIdentifierStart(ch)) {
            const int tokenStart = i;
            ++i;
            while (i < window.size() && isLuaIdentifierPart(window.at(i))) {
                ++i;
            }
            const QString token = window.mid(tokenStart, i - tokenStart);
            if (token == QStringLiteral("function")) {
                ++functionTokenCount;
                if (functionTokenCount > 1) {
                    // Line bounds alone cannot distinguish multiple functions on
                    // one line or a returned nested function; refuse rather than
                    // publish the wrong body.
                    return {};
                }
                sawFunction = true;
                functionStart = tokenStart;
                depth = 1;
                int k = skipSpaceAndComments(i);
                if (k < window.size() && isLuaIdentifierStart(window.at(k))) {
                    bool qualified = true;
                    while (true) {
                        while (k < window.size() && isLuaIdentifierPart(window.at(k))) {
                            ++k;
                        }
                        k = skipSpaceAndComments(k);
                        if (k < window.size() && window.at(k) == QLatin1Char('.')) {
                            ++k;
                            k = skipSpaceAndComments(k);
                            if (k >= window.size() || !isLuaIdentifierStart(window.at(k))) {
                                qualified = false;
                                break;
                            }
                            continue;
                        }
                        if (k < window.size() && window.at(k) == QLatin1Char(':')) {
                            // Method declarations need an implicit self parameter.
                            qualified = false;
                        }
                        break;
                    }
                    if (qualified && k < window.size() && window.at(k) == QLatin1Char('(')) {
                        named = true;
                        openParen = k;
                    }
                }
            } else if (!firstClosed && sawFunction
                       && (token == QStringLiteral("if")
                           || token == QStringLiteral("do")
                           || token == QStringLiteral("repeat"))) {
                ++depth;
            } else if (!firstClosed && sawFunction
                       && (token == QStringLiteral("end")
                           || token == QStringLiteral("until"))) {
                --depth;
                if (depth == 0) {
                    functionEnd = i;
                    firstClosed = true;
                }
            }
            continue;
        }
        ++i;
    }

    if (functionTokenCount != 1 || functionStart < 0 || functionEnd <= functionStart) {
        return {};
    }
    QString expression;
    if (named && openParen >= functionStart && openParen < functionEnd) {
        expression = QStringLiteral("function")
            + window.mid(openParen, functionEnd - openParen);
    } else {
        expression = window.mid(functionStart, functionEnd - functionStart);
    }
    return expression.trimmed();
}

QString quoteLuaString(const QString &value)
{
    QString escaped;
    escaped.reserve(value.size() + 2);
    escaped += QLatin1Char('"');
    for (const QChar ch : value) {
        switch (ch.unicode()) {
        case u'\\': escaped += QStringLiteral("\\\\"); break;
        case u'"': escaped += QStringLiteral("\\\""); break;
        case u'\n': escaped += QStringLiteral("\\n"); break;
        case u'\r': escaped += QStringLiteral("\\r"); break;
        case u'\t': escaped += QStringLiteral("\\t"); break;
        default:
            if (ch.unicode() < 0x20) {
                escaped += QStringLiteral("\\%1").arg(static_cast<int>(ch.unicode()), 3, 10, QLatin1Char('0'));
            } else {
                escaped += ch;
            }
        }
    }
    escaped += QLatin1Char('"');
    return escaped;
}

} // namespace

class LuaWorker : public QObject
{
    Q_OBJECT

public:
    explicit LuaWorker(std::atomic<bool> *interrupt)
        : m_interrupt(interrupt)
    {
    }

    ~LuaWorker() override
    {
        if (m_L) {
            lua_close(m_L);
            m_L = nullptr;
        }
    }

    LuaEvalResult evaluate(const QString &cellId, const QString &source,
                           const QHash<QString, SymbolEntry> &snapshot,
                           const QString &requestId);

    bool interruptRequested() const
    {
        return m_interrupt && m_interrupt->load(std::memory_order_acquire);
    }

    bool timedOut() const
    {
        return m_timer.isValid() && m_timer.elapsed() > kTimeoutMs;
    }

    void appendStdout(const QByteArray &data) { appendOutput(m_stdout, data); }
    void appendStderr(const QByteArray &data) { appendOutput(m_stderr, data); }

    bool isBuiltin(const QString &name) const { return m_builtinKeys.contains(name); }

    void recordGlobal(const QString &name)
    {
        if (!m_writtenGlobalSet.contains(name)) {
            m_writtenGlobalSet.insert(name);
            m_writtenGlobals.append(name);
        }
    }

    void recordExplicit(const SymbolStagedWrite &write)
    {
        m_explicit.insert(write.name, write);
    }

    bool hasExplicit(const QString &name) const { return m_explicit.contains(name); }
    std::optional<SymbolEntry> snapshotEntry(const QString &name) const
    {
        const auto it = m_snapshot.constFind(name);
        if (it == m_snapshot.cend()) {
            return std::nullopt;
        }
        return it.value();
    }

    int pushSymbolValue(lua_State *L, const QString &name)
    {
        const auto explicitIt = m_explicit.constFind(name);
        if (explicitIt != m_explicit.cend()) {
            if (explicitIt->isFunction) {
                return pushFunctionValue(L, explicitIt->value);
            }
            pushStringValue(L, explicitIt->value, explicitIt->isString);
            return 1;
        }
        const auto entry = snapshotEntry(name);
        if (!entry) {
            lua_pushnil(L);
            return 1;
        }
        if (entry->isFunction) {
            return pushFunctionValue(L, entry->value);
        }
        pushStringValue(L, entry->value, entry->isString);
        return 1;
    }

    bool ensureState();
    QString captureFunctionSource(int index);

private:
    static int pushFunctionValue(lua_State *L, const QString &source)
    {
        QByteArray code = QByteArrayLiteral("return ");
        code += source.toUtf8();
        const int status = luaL_loadbufferx(L, code.constData(), static_cast<size_t>(code.size()),
                                            "=symbol", "t");
        if (status != LUA_OK) {
            lua_pop(L, 1);
            lua_pushnil(L);
            return 1;
        }
        lua_getfield(L, LUA_REGISTRYINDEX, kCellEnvKey);
        if (!lua_setupvalue(L, -2, 1)) {
            lua_pop(L, 1);
        }
        if (lua_pcall(L, 0, 1, 0) != LUA_OK) {
            lua_pop(L, 1);
            lua_pushnil(L);
            return 1;
        }
        if (!lua_isfunction(L, -1)) {
            lua_pop(L, 1);
            lua_pushnil(L);
            return 1;
        }
        lua_getfield(L, LUA_REGISTRYINDEX, kFunctionSourcesKey);
        const int cache = lua_absindex(L, -1);
        lua_pushvalue(L, -2);
        const QByteArray utf8 = source.toUtf8();
        lua_pushlstring(L, utf8.constData(), static_cast<size_t>(utf8.size()));
        lua_rawset(L, cache);
        lua_pop(L, 1);
        return 1;
    }
    void appendOutput(QByteArray &buffer, const QByteArray &data)
    {
        if (data.isEmpty()) {
            return;
        }
        if (buffer.size() >= kMaxOutputBytes) {
            m_outputTruncated = true;
            return;
        }
        const qsizetype remaining = kMaxOutputBytes - buffer.size();
        if (data.size() > remaining) {
            buffer.append(data.constData(), remaining);
            m_outputTruncated = true;
        } else {
            buffer.append(data);
        }
    }

    static void pushStringValue(lua_State *L, const QString &value, bool isString)
    {
        if (isString) {
            const QByteArray utf8 = value.toUtf8();
            lua_pushlstring(L, utf8.constData(), static_cast<size_t>(utf8.size()));
            return;
        }
        if (value == QStringLiteral("true")) {
            lua_pushboolean(L, 1);
            return;
        }
        if (value == QStringLiteral("false")) {
            lua_pushboolean(L, 0);
            return;
        }
        bool intOk = false;
        const qlonglong integer = value.toLongLong(&intOk);
        if (intOk) {
            lua_pushinteger(L, static_cast<lua_Integer>(integer));
            return;
        }
        bool doubleOk = false;
        const double number = value.toDouble(&doubleOk);
        if (doubleOk && std::isfinite(number)) {
            lua_pushnumber(L, static_cast<lua_Number>(number));
            return;
        }
        const QByteArray utf8 = value.toUtf8();
        lua_pushlstring(L, utf8.constData(), static_cast<size_t>(utf8.size()));
    }

    void installOverrides();
    void collectBuiltinKeys();
    QVector<SymbolStagedWrite> collectStagedSymbols();
    QString formatValue(int index, int depth, QSet<const void *> &visited, bool nested);
    QString buildOutput(const QStringList &returnValues, bool truncated) const;

    std::atomic<bool> *m_interrupt = nullptr;
    lua_State *m_L = nullptr;
    QHash<QString, SymbolEntry> m_snapshot;
    QSet<QString> m_builtinKeys;
    QStringList m_writtenGlobals;
    QSet<QString> m_writtenGlobalSet;
    QHash<QString, SymbolStagedWrite> m_explicit;
    QHash<QString, QString> m_chunkSources;
    QQueue<QString> m_chunkOrder;
    int m_chunkCounter = 0;
    QByteArray m_stdout;
    QByteArray m_stderr;
    bool m_outputTruncated = false;
    QElapsedTimer m_timer;
};

namespace {

LuaWorker *workerFor(lua_State *L)
{
    return *static_cast<LuaWorker **>(lua_getextraspace(L));
}

void setTableFunction(lua_State *L, int tableIndex, const char *name, lua_CFunction fn)
{
    const int abs = lua_absindex(L, tableIndex);
    lua_pushcfunction(L, fn);
    lua_setfield(L, abs, name);
}

int l_print(lua_State *L)
{
    LuaWorker *worker = workerFor(L);
    const int count = lua_gettop(L);
    for (int i = 1; i <= count; ++i) {
        size_t len = 0;
        const char *text = luaL_tolstring(L, i, &len);
        if (worker && text) {
            worker->appendStdout(QByteArray(text, static_cast<int>(len)));
        }
        lua_pop(L, 1);
        if (i < count && worker) {
            worker->appendStdout(QByteArrayLiteral("\t"));
        }
    }
    if (worker) {
        worker->appendStdout(QByteArrayLiteral("\n"));
    }
    return 0;
}

int l_io_write(lua_State *L)
{
    LuaWorker *worker = workerFor(L);
    const int count = lua_gettop(L);
    for (int i = 1; i <= count; ++i) {
        size_t len = 0;
        const char *text = luaL_tolstring(L, i, &len);
        if (worker && text) {
            worker->appendStdout(QByteArray(text, static_cast<int>(len)));
        }
        lua_pop(L, 1);
    }
    return 0;
}

int l_io_file_write(lua_State *L)
{
    LuaWorker *worker = workerFor(L);
    const int stream = static_cast<int>(lua_tointeger(L, lua_upvalueindex(1)));
    // Called as io.stdout:write(...) the stream table is argument 1; as
    // io.stdout.write(...) it is not. Accept both forms.
    const bool methodCall = lua_istable(L, 1) || lua_isuserdata(L, 1);
    const int first = methodCall ? 2 : 1;
    const int count = lua_gettop(L);
    for (int i = first; i <= count; ++i) {
        size_t len = 0;
        const char *text = luaL_tolstring(L, i, &len);
        if (worker && text) {
            if (stream == 2) {
                worker->appendStderr(QByteArray(text, static_cast<int>(len)));
            } else {
                worker->appendStdout(QByteArray(text, static_cast<int>(len)));
            }
        }
        lua_pop(L, 1);
    }
    if (methodCall) {
        // Match Lua's file:write() contract so writes can be chained.
        lua_pushvalue(L, 1);
        return 1;
    }
    return 0;
}

int l_io_file_flush(lua_State *L)
{
    lua_pushboolean(L, 1);
    return 1;
}

int l_io_read_stub(lua_State *L)
{
    return luaL_error(L, "io.read() is not supported in non-interactive SMaxPlus Lua cells");
}

int l_io_stdin_read_stub(lua_State *L)
{
    return luaL_error(L, "io.stdin:read() is not supported in non-interactive SMaxPlus Lua cells");
}

int l_io_stdin_lines_stub(lua_State *L)
{
    return luaL_error(L, "io.stdin:lines() is not supported in non-interactive SMaxPlus Lua cells");
}

int l_io_lines_stub(lua_State *L)
{
    return luaL_error(L, "io.lines() is not supported in non-interactive SMaxPlus Lua cells");
}

int l_os_exit_stub(lua_State *L)
{
    return luaL_error(L, "os.exit() is disabled in SMaxPlus Lua cells");
}

int l_load(lua_State *L)
{
    if (!lua_isnoneornil(L, 3)) {
        const char *mode = luaL_checkstring(L, 3);
        if (std::strcmp(mode, "t") != 0) {
            lua_pushnil(L);
            lua_pushliteral(L, "only text mode ('t') is allowed in load()");
            return 2;
        }
    }
    const bool hasEnv = !lua_isnone(L, 4);
    lua_settop(L, 4); // 1=chunk, 2=chunkname, 3=mode, 4=env
    lua_pushliteral(L, "t");
    lua_replace(L, 3);
    if (!hasEnv) {
        lua_getfield(L, LUA_REGISTRYINDEX, kCellEnvKey);
        lua_replace(L, 4);
    }
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1); // 1=orig_load, 2=chunk, 3=chunkname, 4="t", 5=env
    lua_call(L, 4, LUA_MULTRET);
    return lua_gettop(L);
}

int l_smax_get(lua_State *L)
{
    LuaWorker *worker = workerFor(L);
    size_t len = 0;
    const char *name = luaL_checklstring(L, 1, &len);
    if (!worker) {
        lua_pushnil(L);
        return 1;
    }
    {
        return worker->pushSymbolValue(L, QString::fromUtf8(name, static_cast<int>(len)));
    }
}

int l_smax_set(lua_State *L)
{
    LuaWorker *worker = workerFor(L);
    size_t len = 0;
    const char *name = luaL_checklstring(L, 1, &len);
    const char *errorMessage = nullptr;
    bool invalidName = false;
    {
        const QString symbol = QString::fromUtf8(name, static_cast<int>(len));
        if (!SymbolRegistry::isValidIdentifier(symbol)) {
            invalidName = true;
        } else {
            SymbolStagedWrite write;
            write.name = symbol;
            switch (lua_type(L, 2)) {
            case LUA_TNUMBER:
                if (lua_isinteger(L, 2)) {
                    write.value = QString::number(static_cast<qlonglong>(lua_tointeger(L, 2)));
                } else {
                    const double number = static_cast<double>(lua_tonumber(L, 2));
                    if (!std::isfinite(number)) {
                        errorMessage = "smax.set only accepts finite numbers";
                        break;
                    }
                    write.value = QString::number(number, 'g', 15);
                }
                write.isString = false;
                break;
            case LUA_TBOOLEAN:
                write.value = lua_toboolean(L, 2) ? QStringLiteral("true") : QStringLiteral("false");
                write.isString = false;
                break;
            case LUA_TSTRING: {
                size_t valueLen = 0;
                const char *value = lua_tolstring(L, 2, &valueLen);
                write.value = QString::fromUtf8(value, static_cast<int>(valueLen));
                write.isString = true;
                break;
            }
            case LUA_TFUNCTION: {
                const QString source = worker ? worker->captureFunctionSource(2) : QString();
                if (source.isEmpty()) {
                    errorMessage = "smax.set: could not serialize this function";
                    break;
                }
                write.value = source;
                write.isFunction = true;
                break;
            }
            default:
                errorMessage = "smax.set only accepts numbers, booleans, strings, or functions";
                break;
            }

            if (!errorMessage && worker) {
                worker->recordExplicit(write);
            }
        }
    }
    if (invalidName) {
        return luaL_error(L, "smax.set: invalid symbol name '%s'", name);
    }
    if (errorMessage) {
        return luaL_error(L, "%s", errorMessage);
    }
    return 0;
}

int l_smax_origin(lua_State *L)
{
    LuaWorker *worker = workerFor(L);
    size_t len = 0;
    const char *name = luaL_checklstring(L, 1, &len);
    char originBuf[64] = {};
    bool hasOrigin = false;
    {
        const QString symbol = QString::fromUtf8(name, static_cast<int>(len));
        if (worker && worker->hasExplicit(symbol)) {
            std::strncpy(originBuf, "lua", sizeof(originBuf) - 1);
            hasOrigin = true;
        } else if (worker) {
            const auto entry = worker->snapshotEntry(symbol);
            if (entry) {
                const QByteArray originUtf8 = SymbolRegistry::originToString(entry->origin).toUtf8();
                std::strncpy(originBuf, originUtf8.constData(), sizeof(originBuf) - 1);
                hasOrigin = true;
            }
        }
    }
    if (hasOrigin) {
        lua_pushstring(L, originBuf);
    } else {
        lua_pushnil(L);
    }
    return 1;
}

int l_env_newindex(lua_State *L)
{
    LuaWorker *worker = workerFor(L);
    if (worker && lua_type(L, 2) == LUA_TSTRING) {
        size_t len = 0;
        const char *key = lua_tolstring(L, 2, &len);
        const QString name = QString::fromUtf8(key, static_cast<int>(len));
        if (SymbolRegistry::isValidIdentifier(name) && !worker->isBuiltin(name)) {
            worker->recordGlobal(name);
        }
    }
    lua_getfield(L, LUA_REGISTRYINDEX, kBackingGlobalsKey);
    lua_pushvalue(L, 2);
    lua_pushvalue(L, 3);
    lua_rawset(L, -3);
    lua_pop(L, 1);
    return 0;
}

int l_env_next(lua_State *L)
{
    return lua_next(L, 1);
}

int l_env_pairs(lua_State *L)
{
    lua_pushcfunction(L, l_env_next);
    lua_getfield(L, LUA_REGISTRYINDEX, kBackingGlobalsKey);
    lua_pushnil(L);
    return 3;
}

void luaInterruptHook(lua_State *L, lua_Debug *)
{
    LuaWorker *worker = workerFor(L);
    if (!worker) {
        return;
    }
    if (worker->interruptRequested()) {
        lua_sethook(L, luaInterruptHook, LUA_MASKCOUNT, 1);
        luaL_error(L, "__SMAX_INTERRUPTED__");
    }
    if (worker->timedOut()) {
        lua_sethook(L, luaInterruptHook, LUA_MASKCOUNT, 1);
        luaL_error(L, "__SMAX_TIMEOUT__");
    }
}

QString rawFormatAtom(lua_State *L, int index)
{
    const int abs = lua_absindex(L, index);
    switch (lua_type(L, abs)) {
    case LUA_TNIL:
        return QStringLiteral("nil");
    case LUA_TBOOLEAN:
        return lua_toboolean(L, abs) ? QStringLiteral("true") : QStringLiteral("false");
    case LUA_TNUMBER:
        if (lua_isinteger(L, abs)) {
            return QString::number(static_cast<qlonglong>(lua_tointeger(L, abs)));
        } else {
            const double number = static_cast<double>(lua_tonumber(L, abs));
            if (std::isnan(number)) {
                return QStringLiteral("nan");
            }
            if (std::isinf(number)) {
                return number < 0 ? QStringLiteral("-inf") : QStringLiteral("inf");
            }
            return QString::number(number, 'g', 15);
        }
    case LUA_TSTRING: {
        size_t len = 0;
        const char *text = lua_tolstring(L, abs, &len);
        return QString::fromUtf8(text, static_cast<int>(len));
    }
    default: {
        const char *typeName = lua_typename(L, lua_type(L, abs));
        const void *ptr = lua_topointer(L, abs);
        if (ptr) {
            return QStringLiteral("%1: %2")
                .arg(QString::fromLatin1(typeName),
                     QString::number(reinterpret_cast<quintptr>(ptr), 16));
        }
        return QString::fromLatin1(typeName);
    }
    }
}

} // namespace

bool LuaWorker::ensureState()
{
    if (m_L) {
        return true;
    }
    m_L = luaL_newstate();
    if (!m_L) {
        return false;
    }
    *static_cast<LuaWorker **>(lua_getextraspace(m_L)) = this;

    // Build an allowlist sandbox: omit package, require, io, os, debug, dofile,
    // loadfile, and anything else outside the safe pure subsets installed below.
    lua_newtable(m_L); // backing at 1

    // Open base into the initial global table, then copy only safe functions.
    luaL_requiref(m_L, LUA_GNAME, luaopen_base, 1);
    lua_pop(m_L, 1);
    lua_pushglobaltable(m_L); // original globals at 2
    static const char *const kAllowedBase[] = {
        "assert", "error", "ipairs", "next", "pairs", "pcall", "select",
        "tonumber", "tostring", "type", "xpcall", "_VERSION",
        "getmetatable", "setmetatable", "rawequal", "rawget", "rawlen", "rawset",
    };
    for (const char *name : kAllowedBase) {
        lua_getfield(m_L, 2, name);
        if (!lua_isnil(m_L, -1)) {
            lua_setfield(m_L, 1, name);
        } else {
            lua_pop(m_L, 1);
        }
    }
    // Wrap load() so only text chunks ("t") are accepted and the default
    // environment is the cell proxy environment.
    lua_getfield(m_L, 2, "load");
    if (lua_isfunction(m_L, -1)) {
        lua_pushcclosure(m_L, l_load, 1);
        lua_setfield(m_L, 1, "load");
    } else {
        lua_pop(m_L, 1);
    }
    lua_pop(m_L, 1); // original globals

    // Safe pure standard libraries (not registered in package.loaded or global).
    const struct {
        const char *name;
        lua_CFunction openf;
    } kSafeLibs[] = {
        {LUA_COLIBNAME, luaopen_coroutine},
        {LUA_TABLIBNAME, luaopen_table},
        {LUA_STRLIBNAME, luaopen_string},
        {LUA_UTF8LIBNAME, luaopen_utf8},
        {LUA_MATHLIBNAME, luaopen_math},
    };
    for (const auto &lib : kSafeLibs) {
        lua_pushcfunction(m_L, lib.openf);
        lua_pushstring(m_L, lib.name);
        lua_call(m_L, 1, 1);
        lua_setfield(m_L, 1, lib.name);
    }

    // Safe pure subset of os (no execute/getenv/remove/rename/setlocale/tmpname).
    lua_pushcfunction(m_L, luaopen_os);
    lua_pushliteral(m_L, LUA_OSLIBNAME);
    lua_call(m_L, 1, 1); // raw os at 2
    lua_newtable(m_L); // safe os at 3
    static const char *const kAllowedOs[] = {
        "clock", "date", "difftime", "time",
    };
    for (const char *name : kAllowedOs) {
        lua_getfield(m_L, 2, name);
        if (!lua_isnil(m_L, -1)) {
            lua_setfield(m_L, 3, name);
        } else {
            lua_pop(m_L, 1);
        }
    }
    setTableFunction(m_L, 3, "exit", l_os_exit_stub);
    lua_setfield(m_L, 1, LUA_OSLIBNAME);
    lua_pop(m_L, 1); // raw os

    // Weak-key cache from Lua function values to their captured source text.
    lua_newtable(m_L);
    lua_newtable(m_L);
    lua_pushliteral(m_L, "k");
    lua_setfield(m_L, -2, "__mode");
    lua_setmetatable(m_L, -2);
    lua_setfield(m_L, LUA_REGISTRYINDEX, kFunctionSourcesKey);

    // The persistent cell environment proxy: reads fall through to backing,
    // writes go to backing and are recorded for symbol staging. Protect its
    // metatable so user code cannot inspect or mutate the backing table.
    lua_newtable(m_L); // proxy at 2
    lua_newtable(m_L); // metatable at 3
    lua_pushvalue(m_L, 1);
    lua_setfield(m_L, 3, "__index");
    lua_pushcfunction(m_L, l_env_newindex);
    lua_setfield(m_L, 3, "__newindex");
    lua_pushcfunction(m_L, l_env_pairs);
    lua_setfield(m_L, 3, "__pairs");
    lua_pushliteral(m_L, "protected");
    lua_setfield(m_L, 3, "__metatable");
    lua_setmetatable(m_L, 2);

    // Point both _G and LUA_RIDX_GLOBALS at the proxy environment.
    lua_pushvalue(m_L, 2);
    lua_setfield(m_L, 1, "_G");
    lua_pushvalue(m_L, 2);
    lua_rawseti(m_L, LUA_REGISTRYINDEX, LUA_RIDX_GLOBALS);
    lua_setfield(m_L, LUA_REGISTRYINDEX, kCellEnvKey);

    lua_pushvalue(m_L, 1);
    lua_setfield(m_L, LUA_REGISTRYINDEX, kBackingGlobalsKey);

    installOverrides();
    collectBuiltinKeys();
    lua_pop(m_L, 1); // backing
    return true;
}

QString LuaWorker::captureFunctionSource(int index)
{
    if (!m_L || !lua_checkstack(m_L, 6)) {
        return {};
    }
    const int abs = lua_absindex(m_L, index);
    lua_getfield(m_L, LUA_REGISTRYINDEX, kFunctionSourcesKey);
    const int cache = lua_absindex(m_L, -1);

    lua_pushvalue(m_L, abs);
    lua_rawget(m_L, cache);
    QString cached;
    if (lua_type(m_L, -1) == LUA_TSTRING) {
        size_t len = 0;
        const char *text = lua_tolstring(m_L, -1, &len);
        cached = QString::fromUtf8(text, static_cast<int>(len));
    }
    lua_pop(m_L, 1);
    if (!cached.isEmpty()) {
        lua_pop(m_L, 1);
        return cached;
    }

    lua_pushvalue(m_L, abs);
    lua_Debug ar;
    std::memset(&ar, 0, sizeof(ar));
    const bool gotInfo = lua_getinfo(m_L, ">Su", &ar) != 0;
    if (!gotInfo || !ar.what || qstrcmp(ar.what, "Lua") != 0
        || ar.linedefined <= 0 || ar.lastlinedefined < ar.linedefined) {
        lua_pop(m_L, 1);
        return {};
    }
    for (int i = 1; i <= ar.nups; ++i) {
        const char *upName = lua_getupvalue(m_L, abs, i);
        if (!upName) {
            continue;
        }
        const QString upValueName = QString::fromUtf8(upName);
        lua_pop(m_L, 1);
        if (upValueName != QStringLiteral("_ENV")) {
            // Reject closures capturing locals; their reconstructed source
            // would silently resolve those names as globals instead.
            lua_pop(m_L, 1);
            return {};
        }
    }

    const QString chunkName = QString::fromUtf8(ar.source ? ar.source : "");
    QString chunkSource = m_chunkSources.value(chunkName);
    if (chunkSource.isEmpty() && chunkName.startsWith(QLatin1Char('='))) {
        chunkSource = m_chunkSources.value(chunkName.mid(1));
    }
    if (chunkSource.isEmpty()) {
        lua_pop(m_L, 1);
        return {};
    }

    const QString expression =
        extractLuaFunctionExpression(chunkSource, ar.linedefined, ar.lastlinedefined);
    if (expression.isEmpty()) {
        lua_pop(m_L, 1);
        return {};
    }

    QByteArray code = QByteArrayLiteral("return ");
    code += expression.toUtf8();
    if (luaL_loadbufferx(m_L, code.constData(), static_cast<size_t>(code.size()),
                         "=symbol", "t") != LUA_OK) {
        lua_pop(m_L, 1);
        lua_pop(m_L, 1);
        return {};
    }
    lua_pop(m_L, 1);

    lua_pushvalue(m_L, abs);
    const QByteArray utf8 = expression.toUtf8();
    lua_pushlstring(m_L, utf8.constData(), static_cast<size_t>(utf8.size()));
    lua_rawset(m_L, cache);
    lua_pop(m_L, 1);
    return expression;
}

void LuaWorker::installOverrides()
{
    setTableFunction(m_L, 1, "print", l_print);

    // Safe pure subset of io: only stdout/stderr write/flush capture; no file I/O.
    lua_newtable(m_L);
    const int ioIndex = lua_absindex(m_L, -1);
    setTableFunction(m_L, ioIndex, "write", l_io_write);
    setTableFunction(m_L, ioIndex, "read", l_io_read_stub);
    setTableFunction(m_L, ioIndex, "lines", l_io_lines_stub);

    lua_newtable(m_L);
    lua_pushinteger(m_L, 1);
    lua_pushcclosure(m_L, l_io_file_write, 1);
    lua_setfield(m_L, -2, "write");
    setTableFunction(m_L, -1, "flush", l_io_file_flush);
    lua_setfield(m_L, ioIndex, "stdout");

    lua_newtable(m_L);
    lua_pushinteger(m_L, 2);
    lua_pushcclosure(m_L, l_io_file_write, 1);
    lua_setfield(m_L, -2, "write");
    setTableFunction(m_L, -1, "flush", l_io_file_flush);
    lua_setfield(m_L, ioIndex, "stderr");

    lua_newtable(m_L);
    setTableFunction(m_L, -1, "read", l_io_stdin_read_stub);
    setTableFunction(m_L, -1, "lines", l_io_stdin_lines_stub);
    lua_setfield(m_L, ioIndex, "stdin");

    lua_setfield(m_L, 1, "io");

    lua_newtable(m_L);
    setTableFunction(m_L, -1, "get", l_smax_get);
    setTableFunction(m_L, -1, "set", l_smax_set);
    setTableFunction(m_L, -1, "origin", l_smax_origin);
    lua_setfield(m_L, 1, "smax");
}

void LuaWorker::collectBuiltinKeys()
{
    m_builtinKeys.clear();
    lua_pushvalue(m_L, 1);
    lua_pushnil(m_L);
    while (lua_next(m_L, -2) != 0) {
        if (lua_type(m_L, -2) == LUA_TSTRING) {
            size_t len = 0;
            const char *key = lua_tolstring(m_L, -2, &len);
            m_builtinKeys.insert(QString::fromUtf8(key, static_cast<int>(len)));
        }
        lua_pop(m_L, 1);
    }
    lua_pop(m_L, 1);
    m_builtinKeys.insert(QStringLiteral("smax"));
}

QString LuaWorker::formatValue(int index, int depth, QSet<const void *> &visited, bool nested)
{
    if (!lua_checkstack(m_L, 4)) {
        return QStringLiteral("{...}");
    }
    const int abs = lua_absindex(m_L, index);
    switch (lua_type(m_L, abs)) {
    case LUA_TNIL:
    case LUA_TBOOLEAN:
    case LUA_TNUMBER:
        return rawFormatAtom(m_L, abs);
    case LUA_TSTRING: {
        const QString value = rawFormatAtom(m_L, abs);
        return nested ? quoteLuaString(value) : value;
    }
    case LUA_TTABLE:
        break;
    default:
        return rawFormatAtom(m_L, abs);
    }

    const void *pointer = lua_topointer(m_L, abs);
    if (visited.contains(pointer)) {
        return QStringLiteral("<cycle>");
    }
    if (depth >= kMaxTableDepth) {
        return QStringLiteral("{...}");
    }

    visited.insert(pointer);
    const size_t length = lua_rawlen(m_L, abs);
    int total = 0;
    bool sequence = length > 0;
    lua_pushnil(m_L);
    while (lua_next(m_L, abs) != 0) {
        ++total;
        if (!lua_isinteger(m_L, -2)
            || lua_tointeger(m_L, -2) < 1
            || static_cast<size_t>(lua_tointeger(m_L, -2)) > length) {
            sequence = false;
        }
        lua_pop(m_L, 1);
    }

    QString result;
    if (total == 0) {
        result = QStringLiteral("{}");
    } else if (sequence && total == static_cast<int>(length)) {
        QStringList parts;
        const size_t limit = std::min(length, static_cast<size_t>(kMaxTableEntries));
        parts.reserve(static_cast<int>(limit) + 1);
        for (size_t i = 1; i <= limit; ++i) {
            lua_rawgeti(m_L, abs, static_cast<lua_Integer>(i));
            parts.append(formatValue(-1, depth + 1, visited, true));
            lua_pop(m_L, 1);
        }
        if (length > limit) {
            parts.append(QStringLiteral("..."));
        }
        result = QLatin1Char('{') + parts.join(QStringLiteral(", ")) + QLatin1Char('}');
    } else {
        struct MapEntry {
            int kind = 0; // 0 numeric, 1 string, 2 other
            double number = 0.0;
            QString key;
            QString text;
        };
        QVector<MapEntry> entries;
        int count = 0;
        lua_pushnil(m_L);
        while (lua_next(m_L, abs) != 0) {
            if (count < kMaxTableEntries) {
                MapEntry entry;
                if (lua_type(m_L, -2) == LUA_TSTRING) {
                    size_t len = 0;
                    const char *key = lua_tolstring(m_L, -2, &len);
                    const QString keyString = QString::fromUtf8(key, static_cast<int>(len));
                    entry.kind = 1;
                    entry.key = SymbolRegistry::isValidIdentifier(keyString)
                        ? keyString : QStringLiteral("[%1]").arg(quoteLuaString(keyString));
                } else if (lua_isinteger(m_L, -2)) {
                    entry.kind = 0;
                    entry.number = static_cast<double>(lua_tointeger(m_L, -2));
                    entry.key = QString::number(static_cast<qlonglong>(lua_tointeger(m_L, -2)));
                } else if (lua_type(m_L, -2) == LUA_TNUMBER) {
                    entry.kind = 0;
                    entry.number = static_cast<double>(lua_tonumber(m_L, -2));
                    entry.key = QString::number(entry.number, 'g', 15);
                } else {
                    entry.kind = 2;
                    entry.key = rawFormatAtom(m_L, -2);
                }
                entry.text = formatValue(-1, depth + 1, visited, true);
                entries.append(std::move(entry));
            }
            ++count;
            lua_pop(m_L, 1);
        }

        std::sort(entries.begin(), entries.end(), [](const MapEntry &a, const MapEntry &b) {
            if (a.kind != b.kind) {
                return a.kind < b.kind;
            }
            if (a.kind == 0) {
                return a.number < b.number;
            }
            return a.key < b.key;
        });

        QStringList parts;
        parts.reserve(entries.size() + 1);
        for (const MapEntry &entry : std::as_const(entries)) {
            parts.append(entry.key + QStringLiteral(" = ") + entry.text);
        }
        if (count > kMaxTableEntries) {
            parts.append(QStringLiteral("..."));
        }
        result = QLatin1Char('{') + parts.join(QStringLiteral(", ")) + QLatin1Char('}');
    }

    visited.remove(pointer);
    return result;
}

QVector<SymbolStagedWrite> LuaWorker::collectStagedSymbols()
{
    if (!lua_checkstack(m_L, 4)) {
        return {};
    }
    QHash<QString, SymbolStagedWrite> staged;
    lua_getfield(m_L, LUA_REGISTRYINDEX, kBackingGlobalsKey);
    const int backing = lua_absindex(m_L, -1);
    for (const QString &name : std::as_const(m_writtenGlobals)) {
        const QByteArray utf8 = name.toUtf8();
        lua_pushlstring(m_L, utf8.constData(), static_cast<size_t>(utf8.size()));
        lua_rawget(m_L, backing);
        SymbolStagedWrite write;
        write.name = name;
        bool valid = false;
        const int valueIndex = lua_absindex(m_L, -1);
        switch (lua_type(m_L, valueIndex)) {
        case LUA_TNUMBER:
            if (lua_isinteger(m_L, valueIndex)) {
                write.value = QString::number(static_cast<qlonglong>(lua_tointeger(m_L, valueIndex)));
            } else {
                const double number = static_cast<double>(lua_tonumber(m_L, valueIndex));
                if (!std::isfinite(number)) {
                    break;
                }
                write.value = QString::number(number, 'g', 15);
            }
            valid = true;
            break;
        case LUA_TBOOLEAN:
            write.value = lua_toboolean(m_L, valueIndex) ? QStringLiteral("true") : QStringLiteral("false");
            valid = true;
            break;
        case LUA_TSTRING: {
            size_t len = 0;
            const char *text = lua_tolstring(m_L, valueIndex, &len);
            write.value = QString::fromUtf8(text, static_cast<int>(len));
            write.isString = true;
            valid = true;
            break;
        }
        case LUA_TFUNCTION: {
            const QString functionSource = captureFunctionSource(valueIndex);
            if (!functionSource.isEmpty()) {
                write.value = functionSource;
                write.isFunction = true;
                valid = true;
            }
            break;
        }
        default:
            break;
        }
        lua_pop(m_L, 1);
        if (valid) {
            staged.insert(write.name, write);
        }
    }
    lua_pop(m_L, 1);

    for (const SymbolStagedWrite &write : std::as_const(m_explicit)) {
        staged.insert(write.name, write);
    }

    QVector<SymbolStagedWrite> result;
    result.reserve(staged.size());
    for (const SymbolStagedWrite &write : std::as_const(staged)) {
        result.append(write);
    }
    std::sort(result.begin(), result.end(), [](const SymbolStagedWrite &a, const SymbolStagedWrite &b) {
        return a.name < b.name;
    });
    return result;
}

QString LuaWorker::buildOutput(const QStringList &returnValues, bool truncated) const
{
    QString output = QString::fromUtf8(m_stdout);
    const QString stderrText = QString::fromUtf8(m_stderr);
    if (!stderrText.isEmpty()) {
        if (!output.isEmpty() && !output.endsWith(QLatin1Char('\n'))) {
            output += QLatin1Char('\n');
        }
        output += stderrText;
    }
    if (truncated) {
        if (!output.isEmpty() && !output.endsWith(QLatin1Char('\n'))) {
            output += QLatin1Char('\n');
        }
        output += QStringLiteral("[output truncated]\n");
    }
    const QString returns = returnValues.join(QLatin1Char('\t'));
    if (!returns.isEmpty()) {
        if (!output.isEmpty() && !output.endsWith(QLatin1Char('\n'))) {
            output += QLatin1Char('\n');
        }
        output += returns;
    }
    return output;
}

LuaEvalResult LuaWorker::evaluate(const QString &cellId, const QString &source,
                                  const QHash<QString, SymbolEntry> &snapshot,
                                  const QString &requestId)
{
    LuaEvalResult result;
    result.cellId = cellId;
    result.requestId = requestId;

    if (!ensureState()) {
        result.errorMessage = i18n("Could not initialize the embedded Lua interpreter.");
        return result;
    }

    m_snapshot = snapshot;
    m_writtenGlobals.clear();
    m_writtenGlobalSet.clear();
    m_explicit.clear();
    m_stdout.clear();
    m_stderr.clear();
    m_outputTruncated = false;
    m_timer.start();

    const QByteArray utf8Source = source.toUtf8();
    QByteArray wrapped = QByteArrayLiteral("return ");
    wrapped += utf8Source;
    const QString wrappedChunk = QStringLiteral("=cell%1").arg(++m_chunkCounter);
    const QByteArray wrappedChunkUtf8 = wrappedChunk.toUtf8();
    int status = luaL_loadbufferx(m_L, wrapped.constData(), static_cast<size_t>(wrapped.size()),
                                  wrappedChunkUtf8.constData(), "t");
    QString loadedChunk = wrappedChunk;
    if (status != LUA_OK) {
        lua_pop(m_L, 1);
        loadedChunk = QStringLiteral("=cell%1").arg(++m_chunkCounter);
        const QByteArray loadedChunkUtf8 = loadedChunk.toUtf8();
        status = luaL_loadbufferx(m_L, utf8Source.constData(), static_cast<size_t>(utf8Source.size()),
                                  loadedChunkUtf8.constData(), "t");
    }
    if (status == LUA_OK) {
        while (m_chunkSources.size() >= kMaxChunkSources && !m_chunkOrder.isEmpty()) {
            m_chunkSources.remove(m_chunkOrder.dequeue());
        }
        m_chunkSources.insert(loadedChunk, source);
        m_chunkOrder.enqueue(loadedChunk);
    }
    if (status != LUA_OK) {
        const char *raw = lua_tostring(m_L, -1);
        result.errorMessage = LuaSession::formatLuaError(
            raw ? QString::fromUtf8(raw) : QStringLiteral("Lua syntax error."));
        lua_pop(m_L, 1);
        lua_settop(m_L, 0);
        return result;
    }

    lua_getfield(m_L, LUA_REGISTRYINDEX, kCellEnvKey);
    if (!lua_setupvalue(m_L, -2, 1)) {
        lua_pop(m_L, 1);
    }

    lua_sethook(m_L, luaInterruptHook, LUA_MASKCOUNT, kHookInstructionCount);
    status = lua_pcall(m_L, 0, LUA_MULTRET, 0);
    lua_sethook(m_L, nullptr, 0, 0);

    if (status != LUA_OK) {
        const char *raw = lua_tostring(m_L, -1);
        const QString rawError = raw ? QString::fromUtf8(raw) : QStringLiteral("Lua error.");
        if (rawError.contains(QStringLiteral("__SMAX_INTERRUPTED__"))) {
            result.interrupted = true;
            result.errorMessage = i18n("Interrupted.");
        } else if (rawError.contains(QStringLiteral("__SMAX_TIMEOUT__"))) {
            result.errorMessage = i18n("Lua evaluation timed out after 30 seconds.");
        } else {
            result.errorMessage = LuaSession::formatLuaError(rawError);
        }
        lua_settop(m_L, 0);
        return result;
    }

    const int resultCount = lua_gettop(m_L);
    const int formatLimit = std::min(resultCount, kMaxReturnValues);
    QStringList returnValues;
    returnValues.reserve(formatLimit + (resultCount > formatLimit ? 1 : 0));
    QSet<const void *> visited;
    for (int i = 1; i <= formatLimit; ++i) {
        returnValues.append(formatValue(i, 0, visited, false));
    }
    if (resultCount > formatLimit) {
        returnValues.append(QStringLiteral("..."));
    }
    if (resultCount == 1) {
        const int type = lua_type(m_L, 1);
        bool validScalar = type == LUA_TSTRING || type == LUA_TBOOLEAN;
        if (type == LUA_TNUMBER) {
            validScalar = lua_isinteger(m_L, 1)
                || std::isfinite(static_cast<double>(lua_tonumber(m_L, 1)));
        }
        if (validScalar) {
            result.hasReturnValue = true;
            result.returnValue = returnValues.first();
            result.returnIsString = (type == LUA_TSTRING);
        }
    }
    lua_settop(m_L, 0);

    result.success = true;
    result.stagedSymbols = collectStagedSymbols();
    result.output = buildOutput(returnValues, m_outputTruncated);
    result.hasValue = !result.output.isEmpty() || resultCount > 0;
    return result;
}

LuaSession::LuaSession(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<LuaEvalResult>("LuaEvalResult");
}

LuaSession::~LuaSession()
{
    stopWorker();
}

bool LuaSession::isRunning() const { return m_running; }
bool LuaSession::isBusy() const { return m_busy; }
QString LuaSession::statusText() const { return m_statusText; }

void LuaSession::setStatusText(const QString &text)
{
    if (m_statusText == text) {
        return;
    }
    m_statusText = text;
    Q_EMIT statusTextChanged();
}

void LuaSession::startWorker()
{
    if (m_thread) {
        return;
    }
    ++m_workerGeneration;
    m_inFlight = false;
    m_thread = new QThread;
    m_worker = new LuaWorker(&m_interruptRequested);
    m_worker->moveToThread(m_thread);
    m_thread->start();
    m_running = true;
    setStatusText(i18n("Lua ready"));
    Q_EMIT runningChanged();
}

void LuaSession::stopWorker()
{
    ++m_workerGeneration;
    m_inFlight = false;
    m_interruptRequested.store(true, std::memory_order_release);
    m_queue.clear();
    if (m_thread) {
        QThread *thread = m_thread;
        LuaWorker *worker = m_worker;
        m_thread = nullptr;
        m_worker = nullptr;
        thread->quit();
        if (!thread->wait(5000)) {
            thread->terminate();
            thread->wait();
            // Do not delete worker or call lua_close() after terminate(): the
            // terminated thread may leave Lua/C++ state corrupted or locked.
        } else {
            delete worker;
        }
        delete thread;
    }
    const bool wasRunning = m_running;
    const bool wasBusy = m_busy;
    m_running = false;
    m_busy = false;
    setStatusText(i18n("Lua not started"));
    if (wasRunning) {
        Q_EMIT runningChanged();
    }
    if (wasBusy) {
        Q_EMIT busyChanged();
    }
}

void LuaSession::evaluate(const QString &cellId, const QString &source,
                          const QHash<QString, SymbolEntry> &registrySnapshot,
                          const QString &requestId, bool countExecution)
{
    if (source.trimmed().isEmpty()) {
        LuaEvalResult result;
        result.cellId = cellId;
        result.requestId = requestId;
        result.success = true;
        if (countExecution) {
            result.executionCount = m_executionCount;
        }
        QMetaObject::invokeMethod(this, [this, result]() {
            Q_EMIT evaluationFinished(result);
        }, Qt::QueuedConnection);
        return;
    }

    startWorker();
    PendingEval pending;
    pending.cellId = cellId;
    pending.source = source;
    pending.requestId = requestId;
    pending.snapshot = registrySnapshot;
    pending.countExecution = countExecution;
    m_queue.enqueue(std::move(pending));

    if (!m_inFlight) {
        if (!m_busy) {
            m_busy = true;
            Q_EMIT busyChanged();
        }
        setStatusText(i18n("Lua evaluating…"));
        dispatchNext();
    } else {
        setStatusText(i18n("Lua evaluating…"));
    }
}

void LuaSession::dispatchNext()
{
    if (!m_thread || m_queue.isEmpty() || m_inFlight) {
        return;
    }
    PendingEval pending = m_queue.dequeue();
    m_inFlight = true;
    m_interruptRequested.store(false, std::memory_order_release);
    LuaWorker *worker = m_worker;
    const quint64 generation = m_workerGeneration;
    const bool countExecution = pending.countExecution;
    QMetaObject::invokeMethod(worker, [this, worker, pending = std::move(pending), generation, countExecution]() {
        const LuaEvalResult result = worker->evaluate(pending.cellId, pending.source,
                                                      pending.snapshot, pending.requestId);
        QMetaObject::invokeMethod(this, [this, result, generation, countExecution]() {
            handleWorkerResult(result, generation, countExecution);
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void LuaSession::handleWorkerResult(const LuaEvalResult &result, quint64 generation,
                                    bool countExecution)
{
    if (!m_thread || generation != m_workerGeneration) {
        return;
    }
    m_inFlight = false;
    LuaEvalResult delivered = result;
    delivered.executionCount = countExecution ? ++m_executionCount : m_executionCount;

    if (m_queue.isEmpty()) {
        m_busy = false;
        if (delivered.interrupted) {
            setStatusText(i18n("Lua interrupted"));
        } else {
            setStatusText(i18n("Lua ready"));
        }
        Q_EMIT busyChanged();
    }

    Q_EMIT evaluationFinished(delivered);

    if (!m_inFlight && !m_queue.isEmpty()) {
        dispatchNext();
    }
}

void LuaSession::cancelQueued(const QString &cellId)
{
    if (cellId.isEmpty() || m_queue.isEmpty()) {
        return;
    }
    QQueue<PendingEval> remaining;
    while (!m_queue.isEmpty()) {
        PendingEval pending = m_queue.dequeue();
        if (pending.cellId != cellId) {
            remaining.enqueue(std::move(pending));
        }
    }
    m_queue = std::move(remaining);
}

void LuaSession::interrupt()
{
    m_interruptRequested.store(true, std::memory_order_release);

    QVector<PendingEval> cancelled;
    cancelled.reserve(m_queue.size());
    while (!m_queue.isEmpty()) {
        cancelled.append(m_queue.dequeue());
    }
    for (const PendingEval &pending : std::as_const(cancelled)) {
        LuaEvalResult result;
        result.cellId = pending.cellId;
        result.requestId = pending.requestId;
        result.success = false;
        result.interrupted = true;
        result.errorMessage = i18n("Interrupted.");
        QMetaObject::invokeMethod(this, [this, result]() {
            Q_EMIT evaluationFinished(result);
        }, Qt::QueuedConnection);
    }

    if (!m_inFlight) {
        if (m_busy) {
            m_busy = false;
            Q_EMIT busyChanged();
        }
        if (m_running) {
            setStatusText(i18n("Lua interrupted"));
        }
    }
}

void LuaSession::stop()
{
    stopWorker();
}

void LuaSession::restart()
{
    stopWorker();
    m_executionCount = 0;
}

QString LuaSession::formatLuaError(const QString &rawError)
{
    QString text = rawError.trimmed();
    if (text.isEmpty()) {
        return text;
    }
    // Location parsing is shared with LuaSyntaxChecker, which reports inline
    // diagnostics: both must agree on the line number and the wording.
    QStringList lines = text.split(QLatin1Char('\n'));
    for (QString &line : lines) {
        int lineNumber = 0;
        QString message;
        if (LuaSyntaxChecker::parseLocation(line, &lineNumber, &message)) {
            line = QStringLiteral("line %1: %2").arg(lineNumber).arg(message);
        }
    }
    return lines.join(QLatin1Char('\n'));
}

bool LuaSession::isExportableNumber(double n)
{
    return std::isfinite(n);
}

#include "LuaSession.moc"
