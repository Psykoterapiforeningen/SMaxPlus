#include "engine/LuaSession.h"

#include <QSignalSpy>
#include <QStandardPaths>
#include <QtTest>

namespace {

LuaEvalResult evaluateSync(LuaSession &session,
                           const QString &source,
                           const QHash<QString, SymbolEntry> &snapshot = {},
                           int timeoutMs = 10000)
{
    QSignalSpy spy(&session, &LuaSession::evaluationFinished);
    session.evaluate(QStringLiteral("cell"), source, snapshot, QStringLiteral("req"));
    if (spy.isEmpty()) {
        spy.wait(timeoutMs);
    }
    if (spy.isEmpty()) {
        return {};
    }
    return spy.last().at(0).value<LuaEvalResult>();
}

bool stagedContains(const QVector<SymbolStagedWrite> &staged, const QString &name)
{
    for (const SymbolStagedWrite &write : staged) {
        if (write.name == name) {
            return true;
        }
    }
    return false;
}

const SymbolStagedWrite *findStaged(const QVector<SymbolStagedWrite> &staged, const QString &name)
{
    for (const SymbolStagedWrite &write : staged) {
        if (write.name == name) {
            return &write;
        }
    }
    return nullptr;
}

} // namespace

class TestLuaSession : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
    }

    void testLazyStart()
    {
        LuaSession session;
        QVERIFY(!session.isRunning());
        QVERIFY(!session.isBusy());
        QCOMPARE(session.statusText(), QStringLiteral("Lua not started"));

        const LuaEvalResult empty = evaluateSync(session, QStringLiteral("   \n"));
        QVERIFY(empty.success);
        QVERIFY(!empty.hasValue);
        QVERIFY(empty.output.isEmpty());
        QVERIFY(!session.isRunning());

        const LuaEvalResult result = evaluateSync(session, QStringLiteral("2 + 3"));
        QVERIFY2(result.success, qPrintable(result.errorMessage));
        QCOMPARE(result.output, QStringLiteral("5"));
        QVERIFY(result.hasValue);
        QCOMPARE(result.executionCount, 1);
        QVERIFY(session.isRunning());
        QVERIFY(!session.isBusy());
        QCOMPARE(session.statusText(), QStringLiteral("Lua ready"));

        const LuaEvalResult second = evaluateSync(session, QStringLiteral("1 + 1"));
        QVERIFY(second.success);
        QCOMPARE(second.output, QStringLiteral("2"));
        QCOMPARE(second.executionCount, 2);
    }

    void testPlainTextFormatting()
    {
        LuaSession session;

        auto check = [&session](const QString &source, const QString &expected) {
            const LuaEvalResult result = evaluateSync(session, source);
            QVERIFY2(result.success, qPrintable(result.errorMessage));
            QCOMPARE(result.output, expected);
        };

        check(QStringLiteral("2 + 3"), QStringLiteral("5"));
        check(QStringLiteral("3.5"), QStringLiteral("3.5"));
        check(QStringLiteral("\"hello\""), QStringLiteral("hello"));
        check(QStringLiteral("true"), QStringLiteral("true"));
        check(QStringLiteral("false"), QStringLiteral("false"));
        check(QStringLiteral("return nil"), QStringLiteral("nil"));
        check(QStringLiteral("return 1, 2, \"x\""), QStringLiteral("1\t2\tx"));
        check(QStringLiteral("return {1, 2, 3}"), QStringLiteral("{1, 2, 3}"));
        check(QStringLiteral("return {b = 2, a = 1}"), QStringLiteral("{a = 1, b = 2}"));
        check(QStringLiteral("return {a = {1, 2}, b = \"hi\"}"),
              QStringLiteral("{a = {1, 2}, b = \"hi\"}"));
        check(QStringLiteral("return {}"), QStringLiteral("{}"));

        const LuaEvalResult cyclic = evaluateSync(
            session, QStringLiteral("local t = {}; t.self = t; return t"));
        QVERIFY2(cyclic.success, qPrintable(cyclic.errorMessage));
        QVERIFY(cyclic.output.contains(QStringLiteral("<cycle>")));

        const LuaEvalResult function = evaluateSync(
            session, QStringLiteral("return function() end"));
        QVERIFY(function.success);
        QVERIFY(function.output.contains(QStringLiteral("function")));
    }

    void testOutputCapture()
    {
        LuaSession session;

        LuaEvalResult result = evaluateSync(session, QStringLiteral("print(\"a\", 1, true)"));
        QVERIFY2(result.success, qPrintable(result.errorMessage));
        QCOMPARE(result.output, QStringLiteral("a\t1\ttrue\n"));
        QVERIFY(result.hasValue);

        result = evaluateSync(session, QStringLiteral("io.write(\"x\"); io.write(\"y\")"));
        QVERIFY(result.success);
        QCOMPARE(result.output, QStringLiteral("xy"));

        result = evaluateSync(session, QStringLiteral("do io.stdout:write(\"out\") end"));
        QVERIFY(result.success);
        QCOMPARE(result.output, QStringLiteral("out"));

        result = evaluateSync(session, QStringLiteral("do io.stderr:write(\"err\") end"));
        QVERIFY(result.success);
        QCOMPARE(result.output, QStringLiteral("err"));

        result = evaluateSync(session, QStringLiteral("print(\"a\"); return 5"));
        QVERIFY(result.success);
        QCOMPARE(result.output, QStringLiteral("a\n5"));
    }

    void testExpressionFirstEvaluation()
    {
        LuaSession session;

        LuaEvalResult result = evaluateSync(session, QStringLiteral("a = 10"));
        QVERIFY(result.success);
        QVERIFY(!result.hasValue);
        QVERIFY(result.output.isEmpty());
        QVERIFY(stagedContains(result.stagedSymbols, QStringLiteral("a")));

        result = evaluateSync(session, QStringLiteral("return nil"));
        QVERIFY(result.success);
        QVERIFY(result.hasValue);
        QCOMPARE(result.output, QStringLiteral("nil"));

        result = evaluateSync(session, QStringLiteral("a = 10; return a"));
        QVERIFY(result.success);
        QCOMPARE(result.output, QStringLiteral("10"));
    }

    void testErrorLineNumbers()
    {
        LuaSession session;

        LuaEvalResult result = evaluateSync(
            session, QStringLiteral("local x = 1\nlocal y = 2\nlocal = 3\n"));
        QVERIFY(!result.success);
        QVERIFY2(result.errorMessage.contains(QStringLiteral("line 3:")),
                 qPrintable(result.errorMessage));

        result = evaluateSync(
            session, QStringLiteral("local x = 1\nlocal y = 2\nerror(\"boom\")\n"));
        QVERIFY(!result.success);
        QVERIFY2(result.errorMessage.contains(QStringLiteral("line 3:")),
                 qPrintable(result.errorMessage));
        QVERIFY(result.errorMessage.contains(QStringLiteral("boom")));
    }

    void testSandbox()
    {
        LuaSession session;

        LuaEvalResult result = evaluateSync(session, QStringLiteral("return debug == nil"));
        QVERIFY2(result.success, qPrintable(result.errorMessage));
        QCOMPARE(result.output, QStringLiteral("true"));

        result = evaluateSync(session, QStringLiteral("return pcall(require, \"debug\")"));
        QVERIFY2(result.success, qPrintable(result.errorMessage));
        QVERIFY2(result.output.startsWith(QStringLiteral("false")), qPrintable(result.output));

        result = evaluateSync(session, QStringLiteral("os.exit()"));
        QVERIFY(!result.success);
        QVERIFY2(result.errorMessage.contains(QStringLiteral("disabled")),
                 qPrintable(result.errorMessage));

        result = evaluateSync(session, QStringLiteral("io.read()"));
        QVERIFY(!result.success);
        QVERIFY2(result.errorMessage.contains(QStringLiteral("not supported")),
                 qPrintable(result.errorMessage));

        result = evaluateSync(session, QStringLiteral("io.stdin:read()"));
        QVERIFY(!result.success);
        QVERIFY2(result.errorMessage.contains(QStringLiteral("not supported")),
                 qPrintable(result.errorMessage));

        result = evaluateSync(session, QStringLiteral("io.lines()"));
        QVERIFY(!result.success);
        QVERIFY2(result.errorMessage.contains(QStringLiteral("not supported")),
                 qPrintable(result.errorMessage));

        // The session remains usable after sandbox errors.
        result = evaluateSync(session, QStringLiteral("1 + 1"));
        QVERIFY(result.success);
        QCOMPARE(result.output, QStringLiteral("2"));
    }

    void testSmaxGetSetAndOrigin()
    {
        LuaSession session;
        QHash<QString, SymbolEntry> snapshot;
        SymbolEntry maxima;
        maxima.name = QStringLiteral("m");
        maxima.value = QStringLiteral("7");
        maxima.origin = SymbolOrigin::Maxima;
        maxima.ownerCellId = QStringLiteral("math-cell");
        snapshot.insert(maxima.name, maxima);

        SymbolEntry stringValue;
        stringValue.name = QStringLiteral("s");
        stringValue.value = QStringLiteral("hi");
        stringValue.origin = SymbolOrigin::Lua;
        stringValue.ownerCellId = QStringLiteral("lua-cell");
        stringValue.isString = true;
        snapshot.insert(stringValue.name, stringValue);

        SymbolEntry booleanValue;
        booleanValue.name = QStringLiteral("b");
        booleanValue.value = QStringLiteral("true");
        booleanValue.origin = SymbolOrigin::Lua;
        snapshot.insert(booleanValue.name, booleanValue);

        SymbolEntry negativeValue;
        negativeValue.name = QStringLiteral("n");
        negativeValue.value = QStringLiteral("-3");
        negativeValue.origin = SymbolOrigin::Lua;
        snapshot.insert(negativeValue.name, negativeValue);

        SymbolEntry functionValue;
        functionValue.name = QStringLiteral("fn");
        functionValue.value = QStringLiteral("function(x) return x * 2 end");
        functionValue.origin = SymbolOrigin::Lua;
        functionValue.ownerCellId = QStringLiteral("lua-cell");
        functionValue.isFunction = true;
        snapshot.insert(functionValue.name, functionValue);

        auto check = [&session, &snapshot](const QString &source, const QString &expected) {
            const LuaEvalResult result = evaluateSync(session, source, snapshot);
            QVERIFY2(result.success, qPrintable(result.errorMessage));
            QCOMPARE(result.output, expected);
        };

        check(QStringLiteral("return smax.get(\"m\")"), QStringLiteral("7"));
        check(QStringLiteral("return smax.get(\"s\")"), QStringLiteral("hi"));
        check(QStringLiteral("return smax.get(\"b\")"), QStringLiteral("true"));
        check(QStringLiteral("return smax.get(\"n\")"), QStringLiteral("-3"));
        check(QStringLiteral("return smax.get(\"missing\")"), QStringLiteral("nil"));
        check(QStringLiteral("smax.set(\"x\", 42); return smax.get(\"x\")"), QStringLiteral("42"));
        check(QStringLiteral("smax.set(\"x\", \"text\"); return smax.get(\"x\")"), QStringLiteral("text"));
        check(QStringLiteral("smax.set(\"x\", true); return smax.get(\"x\")"), QStringLiteral("true"));
        check(QStringLiteral("return smax.origin(\"m\")"), QStringLiteral("maxima"));
        check(QStringLiteral("smax.set(\"q\", 1); return smax.origin(\"q\")"), QStringLiteral("lua"));
        check(QStringLiteral("return smax.origin(\"missing\")"), QStringLiteral("nil"));
        check(QStringLiteral("return smax.get(\"fn\")(4)"), QStringLiteral("8"));
        check(QStringLiteral("return smax.origin(\"fn\")"), QStringLiteral("lua"));
        check(QStringLiteral("smax.set(\"tmpfn\", function(x) return x - 1 end); return smax.get(\"tmpfn\")(5)"),
              QStringLiteral("4"));
        check(QStringLiteral("smax.set(\"tmpfn\", function(x) return x - 1 end); return smax.origin(\"tmpfn\")"),
              QStringLiteral("lua"));

        // Functions reconstructed by smax.get remain serializable when aliased or re-set.
        LuaEvalResult aliasEval = evaluateSync(session, QStringLiteral("alias = smax.get(\"fn\")"), snapshot);
        QVERIFY2(aliasEval.success, qPrintable(aliasEval.errorMessage));
        const SymbolStagedWrite *aliasWrite = findStaged(aliasEval.stagedSymbols, QStringLiteral("alias"));
        QVERIFY(aliasWrite);
        QCOMPARE(aliasWrite->value, QStringLiteral("function(x) return x * 2 end"));
        QVERIFY(aliasWrite->isFunction);

        LuaEvalResult alias2Eval =
            evaluateSync(session, QStringLiteral("smax.set(\"alias2\", smax.get(\"fn\"))"), snapshot);
        QVERIFY2(alias2Eval.success, qPrintable(alias2Eval.errorMessage));
        const SymbolStagedWrite *alias2Write = findStaged(alias2Eval.stagedSymbols, QStringLiteral("alias2"));
        QVERIFY(alias2Write);
        QCOMPARE(alias2Write->value, QStringLiteral("function(x) return x * 2 end"));
        QVERIFY(alias2Write->isFunction);

        LuaEvalResult result = evaluateSync(
            session, QStringLiteral("smax.set(\"bad name\", 1)"), snapshot);
        QVERIFY(!result.success);

        result = evaluateSync(session, QStringLiteral("smax.set(\"t\", {})"), snapshot);
        QVERIFY(!result.success);
        QVERIFY2(result.errorMessage.contains(QStringLiteral("only accepts")),
                 qPrintable(result.errorMessage));

        result = evaluateSync(session, QStringLiteral("smax.set(\"x\", 42)"), snapshot);
        QVERIFY(result.success);
        const SymbolStagedWrite *staged = findStaged(result.stagedSymbols, QStringLiteral("x"));
        QVERIFY(staged);
        QCOMPARE(staged->value, QStringLiteral("42"));
        QVERIFY(!staged->isString);

        result = evaluateSync(session, QStringLiteral("smax.set(\"x\", \"text\")"), snapshot);
        QVERIFY(result.success);
        staged = findStaged(result.stagedSymbols, QStringLiteral("x"));
        QVERIFY(staged);
        QCOMPARE(staged->value, QStringLiteral("text"));
        QVERIFY(staged->isString);
    }

    void testBareGlobalStaging()
    {
        LuaSession session;

        LuaEvalResult result = evaluateSync(session, QStringLiteral("a = 42"));
        QVERIFY(result.success);
        const SymbolStagedWrite *staged = findStaged(result.stagedSymbols, QStringLiteral("a"));
        QVERIFY(staged);
        QCOMPARE(staged->value, QStringLiteral("42"));
        QVERIFY(!staged->isString);

        // Re-evaluating the same assignment still stages the symbol.
        result = evaluateSync(session, QStringLiteral("a = 42"));
        QVERIFY(result.success);
        QVERIFY(stagedContains(result.stagedSymbols, QStringLiteral("a")));

        result = evaluateSync(session, QStringLiteral("local b = 99"));
        QVERIFY(result.success);
        QVERIFY(result.stagedSymbols.isEmpty());

        result = evaluateSync(session, QStringLiteral("function f(x) return x + 1 end"));
        QVERIFY(result.success);
        staged = findStaged(result.stagedSymbols, QStringLiteral("f"));
        QVERIFY(staged);
        QCOMPARE(staged->value, QStringLiteral("function(x) return x + 1 end"));
        QVERIFY(staged->isFunction);
        QVERIFY(!staged->isString);

        // Both function definition forms produce the same canonical function expression.
        result = evaluateSync(session, QStringLiteral("f2 = function(x) return x + 1 end"));
        QVERIFY(result.success);
        staged = findStaged(result.stagedSymbols, QStringLiteral("f2"));
        QVERIFY(staged);
        QCOMPARE(staged->value, QStringLiteral("function(x) return x + 1 end"));
        QVERIFY(staged->isFunction);

        result = evaluateSync(session, QStringLiteral("g = f"));
        QVERIFY(result.success);
        staged = findStaged(result.stagedSymbols, QStringLiteral("g"));
        QVERIFY(staged);
        QCOMPARE(staged->value, QStringLiteral("function(x) return x + 1 end"));
        QVERIFY(staged->isFunction);

        result = evaluateSync(
            session,
            QStringLiteral("function classify(x)\n"
                           "  if x > 0 then return 1 end\n"
                           "  if x < 0 then return -1 end\n"
                           "  return 0\n"
                           "end"));
        QVERIFY(result.success);
        staged = findStaged(result.stagedSymbols, QStringLiteral("classify"));
        QVERIFY(staged);
        QCOMPARE(staged->value,
                 QStringLiteral("function(x)\n"
                                "  if x > 0 then return 1 end\n"
                                "  if x < 0 then return -1 end\n"
                                "  return 0\n"
                                "end"));
        QVERIFY(staged->isFunction);

        result = evaluateSync(session, QStringLiteral("local function hidden(x) return x end"));
        QVERIFY(result.success);
        QVERIFY(result.stagedSymbols.isEmpty());

        result = evaluateSync(session, QStringLiteral("t = {1, 2}"));
        QVERIFY(result.success);
        QVERIFY(result.stagedSymbols.isEmpty());

        result = evaluateSync(
            session, QStringLiteral("smax.set(\"h\", function(x) return x * 3 end)"));
        QVERIFY(result.success);
        staged = findStaged(result.stagedSymbols, QStringLiteral("h"));
        QVERIFY(staged);
        QCOMPARE(staged->value, QStringLiteral("function(x) return x * 3 end"));
        QVERIFY(staged->isFunction);

        result = evaluateSync(session, QStringLiteral("s = \"hi\""));
        QVERIFY(result.success);
        staged = findStaged(result.stagedSymbols, QStringLiteral("s"));
        QVERIFY(staged);
        QCOMPARE(staged->value, QStringLiteral("hi"));
        QVERIFY(staged->isString);

        result = evaluateSync(session, QStringLiteral("flag = false"));
        QVERIFY(result.success);
        staged = findStaged(result.stagedSymbols, QStringLiteral("flag"));
        QVERIFY(staged);
        QCOMPARE(staged->value, QStringLiteral("false"));

        // A runtime error discards all staged symbols.
        result = evaluateSync(session, QStringLiteral("c = 1; error(\"nope\")"));
        QVERIFY(!result.success);
        QVERIFY(result.stagedSymbols.isEmpty());
    }

    void testFunctionCaptureGuards()
    {
        LuaSession session;

        // Multiple functions sharing a line cannot be disambiguated by line
        // bounds, so neither is published with a wrong body.
        LuaEvalResult result = evaluateSync(
            session,
            QStringLiteral("f = function(x) return x + 1 end; g = function(x) return x * 2 end"));
        QVERIFY2(result.success, qPrintable(result.errorMessage));
        QVERIFY(result.stagedSymbols.isEmpty());

        result = evaluateSync(
            session,
            QStringLiteral("function make() return function(x) return x * 2 end end"));
        QVERIFY2(result.success, qPrintable(result.errorMessage));
        QVERIFY(result.stagedSymbols.isEmpty());
        result = evaluateSync(session, QStringLiteral("made = make()"));
        QVERIFY2(result.success, qPrintable(result.errorMessage));
        QVERIFY(result.stagedSymbols.isEmpty());

        // Closures capturing locals cannot be reconstructed standalone.
        result = evaluateSync(
            session,
            QStringLiteral("local k = 10; function addK(x) return x + k end"));
        QVERIFY2(result.success, qPrintable(result.errorMessage));
        QVERIFY(result.stagedSymbols.isEmpty());

        // Reconstructed functions use the cell environment proxy so global
        // writes inside them are staged.
        result = evaluateSync(session, QStringLiteral("function setX(v) x = v end"));
        QVERIFY2(result.success, qPrintable(result.errorMessage));
        const SymbolStagedWrite *staged = findStaged(result.stagedSymbols, QStringLiteral("setX"));
        QVERIFY(staged);
        QVERIFY(staged->isFunction);
        SymbolEntry setXEntry;
        setXEntry.name = QStringLiteral("setX");
        setXEntry.value = staged->value;
        setXEntry.origin = SymbolOrigin::Lua;
        setXEntry.ownerCellId = QStringLiteral("cell");
        setXEntry.isFunction = true;
        QHash<QString, SymbolEntry> snapshot;
        snapshot.insert(setXEntry.name, setXEntry);
        result = evaluateSync(session, QStringLiteral("smax.get(\"setX\")(42)"), snapshot);
        QVERIFY2(result.success, qPrintable(result.errorMessage));
        staged = findStaged(result.stagedSymbols, QStringLiteral("x"));
        QVERIFY(staged);
        QCOMPARE(staged->value, QStringLiteral("42"));

        // Dotted/method declarations and comments before the parameter list normalize.
        result = evaluateSync(
            session, QStringLiteral("M = {}\nfunction M.f(x) return x + 1 end"));
        QVERIFY2(result.success, qPrintable(result.errorMessage));
        QVERIFY(result.stagedSymbols.isEmpty());
        result = evaluateSync(session, QStringLiteral("exported = M.f"));
        QVERIFY2(result.success, qPrintable(result.errorMessage));
        staged = findStaged(result.stagedSymbols, QStringLiteral("exported"));
        QVERIFY(staged);
        QCOMPARE(staged->value, QStringLiteral("function(x) return x + 1 end"));
        QVERIFY(staged->isFunction);

        result = evaluateSync(
            session,
            QStringLiteral("function commented -- comment before params\n"
                           "(x) return x + 2 end"));
        QVERIFY2(result.success, qPrintable(result.errorMessage));
        staged = findStaged(result.stagedSymbols, QStringLiteral("commented"));
        QVERIFY(staged);
        QCOMPARE(staged->value, QStringLiteral("function(x) return x + 2 end"));
        QVERIFY(staged->isFunction);
    }

    void testChunkSourceCacheEvictsOldestOnly()
    {
        LuaSession session;
        QVERIFY(evaluateSync(session, QStringLiteral("dummy = 1")).success);
        QVERIFY(evaluateSync(
            session, QStringLiteral("t = { f = function(x) return x + 7 end }")).success);
        for (int i = 0; i < 126; ++i) {
            const LuaEvalResult filler = evaluateSync(session, QStringLiteral("local n = 1"));
            QVERIFY2(filler.success, qPrintable(filler.errorMessage));
        }
        const LuaEvalResult exported = evaluateSync(session, QStringLiteral("exported = t.f"));
        QVERIFY2(exported.success, qPrintable(exported.errorMessage));
        const SymbolStagedWrite *staged = findStaged(exported.stagedSymbols, QStringLiteral("exported"));
        QVERIFY(staged);
        QCOMPARE(staged->value, QStringLiteral("function(x) return x + 7 end"));
        QVERIFY(staged->isFunction);
    }

    void testReturnValueMetadata()
    {
        LuaSession session;

        LuaEvalResult result = evaluateSync(session, QStringLiteral("2 + 3"));
        QVERIFY(result.success);
        QVERIFY(result.hasReturnValue);
        QCOMPARE(result.returnValue, QStringLiteral("5"));
        QVERIFY(!result.returnIsString);

        result = evaluateSync(session, QStringLiteral("\"hi\""));
        QVERIFY(result.success);
        QVERIFY(result.hasReturnValue);
        QCOMPARE(result.returnValue, QStringLiteral("hi"));
        QVERIFY(result.returnIsString);

        result = evaluateSync(session, QStringLiteral("true"));
        QVERIFY(result.success);
        QVERIFY(result.hasReturnValue);
        QCOMPARE(result.returnValue, QStringLiteral("true"));

        result = evaluateSync(session, QStringLiteral("print(\"x\"); return 4"));
        QVERIFY(result.success);
        QCOMPARE(result.output, QStringLiteral("x\n4"));
        QVERIFY(result.hasReturnValue);
        QCOMPARE(result.returnValue, QStringLiteral("4"));

        result = evaluateSync(session, QStringLiteral("return nil"));
        QVERIFY(result.success);
        QVERIFY(!result.hasReturnValue);

        result = evaluateSync(session, QStringLiteral("return {1, 2}"));
        QVERIFY(result.success);
        QVERIFY(!result.hasReturnValue);

        result = evaluateSync(session, QStringLiteral("return 0/0"));
        QVERIFY(result.success);
        QVERIFY(!result.hasReturnValue);
        result = evaluateSync(session, QStringLiteral("return -1/0"));
        QVERIFY(result.success);
        QVERIFY(!result.hasReturnValue);

        // Placeholder calls do not increment the Lua cell execution counter.
        LuaSession callSession;
        QSignalSpy callSpy(&callSession, &LuaSession::evaluationFinished);
        callSession.evaluate(QStringLiteral("luaph:test"), QStringLiteral("2 + 2"),
                             {}, QStringLiteral("luaph"), false);
        QTRY_COMPARE_WITH_TIMEOUT(callSpy.count(), 1, 5000);
        const LuaEvalResult callResult = callSpy.first().at(0).value<LuaEvalResult>();
        QVERIFY(callResult.success);
        QCOMPARE(callResult.returnValue, QStringLiteral("4"));
        QCOMPARE(callResult.executionCount, 0);
    }

    void testFormatLuaErrorAndNumberExport()
    {
        QCOMPARE(LuaSession::formatLuaError(QStringLiteral("cell:3: attempt to index a nil value")),
                 QStringLiteral("line 3: attempt to index a nil value"));
        QCOMPARE(LuaSession::formatLuaError(QStringLiteral("[string \"cell\"]:12: boom")),
                 QStringLiteral("line 12: boom"));
        const QString multiline = LuaSession::formatLuaError(
            QStringLiteral("cell:2: bad\nstack traceback:\n\t[C]: in function 'error'"));
        QVERIFY(multiline.startsWith(QStringLiteral("line 2: bad\nstack traceback:")));
        QCOMPARE(LuaSession::formatLuaError(QStringLiteral("plain error")),
                 QStringLiteral("plain error"));
        QVERIFY(LuaSession::isExportableNumber(3.5));
        QVERIFY(LuaSession::isExportableNumber(-1e9));
        QVERIFY(!LuaSession::isExportableNumber(qQNaN()));
        QVERIFY(!LuaSession::isExportableNumber(qInf()));
    }

    void testCancelQueuedEvaluation()
    {
        LuaSession session;
        QSignalSpy spy(&session, &LuaSession::evaluationFinished);
        session.evaluate(QStringLiteral("cell-1"), QStringLiteral("while true do end"), {},
                         QStringLiteral("req-1"));
        QTRY_VERIFY_WITH_TIMEOUT(session.isBusy(), 5000);
        session.evaluate(QStringLiteral("cell-2"), QStringLiteral("2 + 2"), {},
                         QStringLiteral("req-2"));
        session.cancelQueued(QStringLiteral("cell-2"));
        session.interrupt();
        if (spy.isEmpty()) {
            spy.wait(5000);
        }
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.first().at(0).value<LuaEvalResult>().cellId, QStringLiteral("cell-1"));
        QVERIFY(spy.first().at(0).value<LuaEvalResult>().interrupted);

        const LuaEvalResult next = evaluateSync(session, QStringLiteral("3 + 4"));
        QVERIFY2(next.success, qPrintable(next.errorMessage));
        QCOMPARE(next.output, QStringLiteral("7"));
    }

    void testRestartResetsExecutionCount()
    {
        LuaSession session;
        QVERIFY(evaluateSync(session, QStringLiteral("1")).success);
        QCOMPARE(evaluateSync(session, QStringLiteral("2")).executionCount, 2);
        QVERIFY(session.isRunning());

        session.restart();
        QVERIFY(!session.isRunning());
        QVERIFY(!session.isBusy());
        QCOMPARE(session.statusText(), QStringLiteral("Lua not started"));

        const LuaEvalResult afterRestart = evaluateSync(session, QStringLiteral("3"));
        QVERIFY(afterRestart.success);
        QCOMPARE(afterRestart.executionCount, 1);
    }

    void testInterruptDrainsQueuedEvaluations()
    {
        LuaSession session;
        QSignalSpy spy(&session, &LuaSession::evaluationFinished);
        session.evaluate(QStringLiteral("cell-1"), QStringLiteral("while true do end"), {},
                         QStringLiteral("req-1"));
        QTRY_VERIFY_WITH_TIMEOUT(session.isBusy(), 5000);
        session.evaluate(QStringLiteral("cell-2"), QStringLiteral("2 + 2"), {},
                         QStringLiteral("req-2"));

        session.interrupt();
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 2, 5000);
        QHash<QString, LuaEvalResult> results;
        for (const QList<QVariant> &args : std::as_const(spy)) {
            const LuaEvalResult result = args.at(0).value<LuaEvalResult>();
            results.insert(result.requestId, result);
        }
        QVERIFY(results.contains(QStringLiteral("req-1")));
        QVERIFY(results.contains(QStringLiteral("req-2")));
        for (const LuaEvalResult &result : std::as_const(results)) {
            QVERIFY(!result.success);
            QVERIFY(result.interrupted);
            QCOMPARE(result.errorMessage, QStringLiteral("Interrupted."));
        }
        QVERIFY(!session.isBusy());

        const LuaEvalResult next = evaluateSync(session, QStringLiteral("3 + 4"));
        QVERIFY2(next.success, qPrintable(next.errorMessage));
        QCOMPARE(next.output, QStringLiteral("7"));
    }

    void testReentrantEnqueueFromFinished()
    {
        LuaSession session;
        QStringList order;
        bool firstFinished = false;
        int finishedCount = 0;
        QObject::connect(&session, &LuaSession::evaluationFinished, &session,
                         [&](const LuaEvalResult &result) {
                             order.append(result.cellId);
                             ++finishedCount;
                             if (!firstFinished) {
                                 firstFinished = true;
                                 session.evaluate(QStringLiteral("cell-2"), QStringLiteral("2 + 2"),
                                                  {}, QStringLiteral("req-2"));
                                 session.evaluate(QStringLiteral("cell-3"), QStringLiteral("3 + 3"),
                                                  {}, QStringLiteral("req-3"));
                                 QVERIFY(session.isBusy());
                             }
                         });

        session.evaluate(QStringLiteral("cell-1"), QStringLiteral("1 + 1"), {},
                         QStringLiteral("req-1"));
        QTRY_COMPARE_WITH_TIMEOUT(order.size(), 3, 10000);
        QCOMPARE(order, QStringList({QStringLiteral("cell-1"), QStringLiteral("cell-2"),
                                     QStringLiteral("cell-3")}));
        QCOMPARE(finishedCount, 3);
        QVERIFY(!session.isBusy());
    }

    void testSequenceTableFormattingIsCapped()
    {
        LuaSession session;
        const LuaEvalResult result = evaluateSync(
            session,
            QStringLiteral("local t = {}; for i = 1, 500 do t[i] = i end; return t"));
        QVERIFY2(result.success, qPrintable(result.errorMessage));
        QVERIFY2(result.output.endsWith(QStringLiteral("...}")), qPrintable(result.output.right(40)));
        QVERIFY(result.output.size() < 2000);
        QVERIFY(result.output.startsWith(QStringLiteral("{1, 2, 3")));
    }

    void testStdoutWriteChainingAndFlush()
    {
        LuaSession session;
        const LuaEvalResult result = evaluateSync(
            session, QStringLiteral("do io.stdout:write(\"a\"):write(\"b\"):flush() end"));
        QVERIFY2(result.success, qPrintable(result.errorMessage));
        QCOMPARE(result.output, QStringLiteral("ab"));

        const LuaEvalResult stderrResult = evaluateSync(
            session, QStringLiteral("do io.stderr:write(\"e\"):flush() end"));
        QVERIFY2(stderrResult.success, qPrintable(stderrResult.errorMessage));
        QCOMPARE(stderrResult.output, QStringLiteral("e"));
    }

    void testInterruptAndReuse()
    {
        LuaSession session;
        QSignalSpy spy(&session, &LuaSession::evaluationFinished);
        session.evaluate(QStringLiteral("cell"), QStringLiteral("while true do end"),
                         {}, QStringLiteral("interrupt-req"));
        QTRY_VERIFY_WITH_TIMEOUT(session.isBusy(), 5000);

        session.interrupt();
        if (spy.isEmpty()) {
            spy.wait(5000);
        }
        QCOMPARE(spy.count(), 1);
        const LuaEvalResult result = spy.last().at(0).value<LuaEvalResult>();
        QVERIFY(!result.success);
        QVERIFY(result.interrupted);
        QVERIFY(!session.isBusy());

        const LuaEvalResult reused = evaluateSync(session, QStringLiteral("1 + 1"));
        QVERIFY2(reused.success, qPrintable(reused.errorMessage));
        QCOMPARE(reused.output, QStringLiteral("2"));
        QVERIFY(session.isRunning());
    }

    void testSandboxAllowlistAndEscapes()
    {
        LuaSession session;

        // Disallowed globals/libraries must be nil.
        const LuaEvalResult omitted = evaluateSync(
            session,
            QStringLiteral("return package == nil, require == nil, dofile == nil, "
                           "loadfile == nil, debug == nil"));
        QVERIFY2(omitted.success, qPrintable(omitted.errorMessage));
        QCOMPARE(omitted.output, QStringLiteral("true\ttrue\ttrue\ttrue\ttrue"));

        // os exposes only the safe pure subset (plus exit stub).
        const LuaEvalResult osCheck = evaluateSync(
            session,
            QStringLiteral("return os.execute == nil, os.getenv == nil, os.remove == nil, "
                           "os.rename == nil, os.setlocale == nil, os.tmpname == nil, "
                           "type(os.clock), type(os.time), type(os.date), type(os.difftime)"));
        QVERIFY2(osCheck.success, qPrintable(osCheck.errorMessage));
        QCOMPARE(osCheck.output,
                 QStringLiteral("true\ttrue\ttrue\ttrue\ttrue\ttrue\tfunction\tfunction\tfunction\tfunction"));

        // io exposes only captured stdout/stderr streams; no file I/O.
        const LuaEvalResult ioCheck = evaluateSync(
            session,
            QStringLiteral("return io.open == nil, io.popen == nil, io.tmpfile == nil, "
                           "io.input == nil, io.output == nil, io.close == nil, io.type == nil"));
        QVERIFY2(ioCheck.success, qPrintable(ioCheck.errorMessage));
        QCOMPARE(ioCheck.output, QStringLiteral("true\ttrue\ttrue\ttrue\ttrue\ttrue\ttrue"));

        const LuaEvalResult ioLinesPath =
            evaluateSync(session, QStringLiteral("io.lines(\"/etc/passwd\")"));
        QVERIFY(!ioLinesPath.success);
        QVERIFY2(ioLinesPath.errorMessage.contains(QStringLiteral("not supported")),
                 qPrintable(ioLinesPath.errorMessage));

        // _ENV and _G point to the proxy with a protected metatable.
        const LuaEvalResult envCheck = evaluateSync(
            session,
            QStringLiteral("return _G == _ENV, getmetatable(_ENV), getmetatable(_G)"));
        QVERIFY2(envCheck.success, qPrintable(envCheck.errorMessage));
        QCOMPARE(envCheck.output, QStringLiteral("true\tprotected\tprotected"));

        const LuaEvalResult mutateMt =
            evaluateSync(session, QStringLiteral("setmetatable(_ENV, {})"));
        QVERIFY(!mutateMt.success);
        QVERIFY2(mutateMt.errorMessage.contains(QStringLiteral("protected")),
                 qPrintable(mutateMt.errorMessage));

        // Writing through _G still stages the global through the proxy.
        const LuaEvalResult viaG = evaluateSync(session, QStringLiteral("_G.viaGVal = 99"));
        QVERIFY2(viaG.success, qPrintable(viaG.errorMessage));
        const SymbolStagedWrite *staged = findStaged(viaG.stagedSymbols, QStringLiteral("viaGVal"));
        QVERIFY(staged);
        QCOMPARE(staged->value, QStringLiteral("99"));
    }

    void testBytecodeRejected()
    {
        LuaSession session;

        // Direct bytecode prefix passed as cell source must be rejected.
        const QString rawBytecode = QString::fromLatin1("\x1bLua\x54\x00");
        const LuaEvalResult direct = evaluateSync(session, rawBytecode);
        QVERIFY(!direct.success);

        // load() must reject binary mode and binary chunks.
        const LuaEvalResult modeB =
            evaluateSync(session, QStringLiteral("local f, err = load('return 1', 'x', 'b'); return f == nil, err ~= nil"));
        QVERIFY2(modeB.success, qPrintable(modeB.errorMessage));
        QCOMPARE(modeB.output, QStringLiteral("true\ttrue"));

        const LuaEvalResult modeBT =
            evaluateSync(session, QStringLiteral("local f, err = load('return 1', 'x', 'bt'); return f == nil, err ~= nil"));
        QVERIFY2(modeBT.success, qPrintable(modeBT.errorMessage));
        QCOMPARE(modeBT.output, QStringLiteral("true\ttrue"));

        const LuaEvalResult dumpLoad = evaluateSync(
            session,
            QStringLiteral("local f, err = load(string.dump(function() return 1 end)); return f == nil, err ~= nil"));
        QVERIFY2(dumpLoad.success, qPrintable(dumpLoad.errorMessage));
        QCOMPARE(dumpLoad.output, QStringLiteral("true\ttrue"));

        // Text mode still works and defaults its environment to the cell proxy.
        const LuaEvalResult textLoad = evaluateSync(
            session,
            QStringLiteral("local f = assert(load('loadedGlobal = 7; return loadedGlobal', 't', 't')); return f()"));
        QVERIFY2(textLoad.success, qPrintable(textLoad.errorMessage));
        QCOMPARE(textLoad.output, QStringLiteral("7"));
        const SymbolStagedWrite *staged = findStaged(textLoad.stagedSymbols, QStringLiteral("loadedGlobal"));
        QVERIFY(staged);
        QCOMPARE(staged->value, QStringLiteral("7"));
    }

    void testToStringMetamethodNotInvokedWhenFormatting()
    {
        LuaSession session;

        // Throwing __tostring must not crash or fail the evaluation.
        const LuaEvalResult throwing = evaluateSync(
            session,
            QStringLiteral("return setmetatable({a = 1}, {__tostring = function() error('boom') end})"));
        QVERIFY2(throwing.success, qPrintable(throwing.errorMessage));
        QCOMPARE(throwing.output, QStringLiteral("{a = 1}"));

        // Infinite-looping __tostring must not hang formatting.
        const LuaEvalResult looping = evaluateSync(
            session,
            QStringLiteral("return setmetatable({b = 2}, {__tostring = function() while true do end end})"));
        QVERIFY2(looping.success, qPrintable(looping.errorMessage));
        QCOMPARE(looping.output, QStringLiteral("{b = 2}"));

        // Table key with throwing __tostring must also format safely.
        const LuaEvalResult badKey = evaluateSync(
            session,
            QStringLiteral("local k = setmetatable({}, {__tostring = function() error('key boom') end}); return {[k] = 5}"));
        QVERIFY2(badKey.success, qPrintable(badKey.errorMessage));
        QVERIFY2(badKey.output.contains(QStringLiteral("table:")), qPrintable(badKey.output));
        QVERIFY(badKey.output.contains(QStringLiteral("= 5")));
    }

    void testReturnValuesAreCapped()
    {
        LuaSession session;
        const LuaEvalResult result = evaluateSync(
            session,
            QStringLiteral("local t = {}; for i = 1, 250 do t[i] = i end; return table.unpack(t)"));
        QVERIFY2(result.success, qPrintable(result.errorMessage));
        QVERIFY2(result.output.endsWith(QStringLiteral("\t...")), qPrintable(result.output.right(30)));
        QVERIFY(result.output.startsWith(QStringLiteral("1\t2\t3\t")));
    }

    void testInterruptBreaksOutOfPcallLoop()
    {
        LuaSession session;
        QSignalSpy spy(&session, &LuaSession::evaluationFinished);
        session.evaluate(QStringLiteral("cell-pcall"),
                         QStringLiteral("while true do pcall(function() while true do end end) end"),
                         {}, QStringLiteral("pcall-int"));
        QTRY_VERIFY_WITH_TIMEOUT(session.isBusy(), 5000);
        session.interrupt();
        if (spy.isEmpty()) {
            spy.wait(5000);
        }
        QCOMPARE(spy.count(), 1);
        const LuaEvalResult result = spy.last().at(0).value<LuaEvalResult>();
        QVERIFY(!result.success);
        QVERIFY(result.interrupted);
    }
};

QTEST_MAIN(TestLuaSession)
#include "tst_luasession.moc"
