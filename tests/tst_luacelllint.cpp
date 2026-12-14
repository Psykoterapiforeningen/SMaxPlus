#include "engine/LuaLinter.h"

#include <QFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

// Covers the luacheck layer of docs/developer/LUA_EDITOR_ASSISTANCE.md: the
// generated config, the command line, the plain-formatter parser, and the
// process contract (stdin in, exit codes out). The process tests drive a fake
// luacheck shell script so that they need no installed tool and prove that the
// cell never reaches the file system.
class TestLuaCellLint : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    // --- generated config -------------------------------------------------

    void testConfigKeepsStandardLibrary()
    {
        const QByteArray config = LuaLinter::configFile(LuaLinter::sandboxGlobals());
        // A custom std table would drop the Lua 5.4 standard library, so the
        // sandbox globals have to travel in the globals key instead.
        QVERIFY2(config.contains("std = \"lua54\""), config.constData());
        QVERIFY2(config.contains("globals = {\"smax\"}"), config.constData());
        // Assigning a global publishes a shared symbol, and a global assigned by an
        // earlier evaluation is readable here, so the whole 1xx global family is off.
        // The 6xx formatting family is hidden by default as well; whitespace and
        // line length do not matter in a notebook cell.
        QVERIFY2(config.contains("ignore = {\"111\", \"112\", \"113\", \"611\", \"612\", \"613\", "
                                 "\"614\", \"621\", \"631\"}"),
                 config.constData());
        // Locals stay checked; the ignore list must not grow into a blanket mute.
        QVERIFY2(!config.contains("\"211\""), config.constData());
    }

    void testConfigCanShowFormattingWarnings()
    {
        const QByteArray config = LuaLinter::configFile(LuaLinter::sandboxGlobals(), false);
        QVERIFY2(config.contains("ignore = {\"111\", \"112\", \"113\"}"), config.constData());
        QVERIFY2(!config.contains("\"612\""), config.constData());
        QVERIFY2(!config.contains("\"631\""), config.constData());
    }

    void testConfigEscapesGlobalNames()
    {
        const QString nullName(QChar(0));
        const QByteArray config = LuaLinter::configFile(
            {QStringLiteral("a\"b"), QStringLiteral("c\\d"), QStringLiteral("line\nbreak"),
             QStringLiteral("carriage\rreturn"), nullName, QString(), QStringLiteral("   ")});
        QVERIFY2(config.contains("\"a\\\"b\""), config.constData());
        QVERIFY2(config.contains("\"c\\\\d\""), config.constData());
        QVERIFY2(config.contains("\"line\\nbreak\""), config.constData());
        QVERIFY2(config.contains("\"carriage\\rreturn\""), config.constData());
        QVERIFY2(config.contains("\"\\000\""), config.constData());
        // Blank entries must not become empty names.
        QVERIFY2(!config.contains("\"\""), config.constData());
    }

    void testConfigWithoutGlobals()
    {
        QCOMPARE(LuaLinter::configFile({}),
                 QByteArray("std = \"lua54\"\nglobals = {}\nignore = {\"111\", \"112\", \"113\", "
                            "\"611\", \"612\", \"613\", \"614\", \"621\", \"631\"}\n"));
        QCOMPARE(LuaLinter::configFile({}, false),
                 QByteArray("std = \"lua54\"\nglobals = {}\nignore = {\"111\", \"112\", \"113\"}\n"));
    }

    // --- command line -----------------------------------------------------

    void testArgumentsReadTheCellFromStdin()
    {
        const QStringList args = LuaLinter::arguments(QStringLiteral("/tmp/luacheckrc"));
        const QStringList expected = QStringList{QStringLiteral("--no-color"), QStringLiteral("--formatter"),
                                                 QStringLiteral("plain"), QStringLiteral("--codes"),
                                                 QStringLiteral("--no-default-config"),
                                                 QStringLiteral("--config"), QStringLiteral("/tmp/luacheckrc"),
                                                 QStringLiteral("-")};
        QCOMPARE(args, expected);
        // The marker must stay last: a file name after it would be linted instead of
        // stdin, and --globals would swallow the marker, hence the config file.
        QCOMPARE(args.last(), QStringLiteral("-"));
        QCOMPARE(args.indexOf(QStringLiteral("--globals")), -1);
        QVERIFY(args.contains(QStringLiteral("--no-default-config")));
    }

    void testArgumentsWithoutConfig()
    {
        const QStringList args = LuaLinter::arguments(QString());
        const QStringList expected = QStringList{QStringLiteral("--no-color"), QStringLiteral("--formatter"),
                                                 QStringLiteral("plain"), QStringLiteral("--codes"),
                                                 QStringLiteral("--no-default-config"),
                                                 QStringLiteral("--no-config"), QStringLiteral("-")};
        QCOMPARE(args, expected);
        QCOMPARE(args.last(), QStringLiteral("-"));
        QVERIFY(args.contains(QStringLiteral("--no-config")));
    }

    // --- plain formatter parser -------------------------------------------

    void testParsePlainOutput()
    {
        const QVector<LuaDiagnostic> diagnostics = LuaLinter::parseOutput(
            QStringLiteral("stdin:3:5: (W211) unused variable 'x'\n"
                           "stdin:7:1: (W111) setting non-standard global variable 'y'\n"
                           "Total: 2 warnings / 0 errors in 1 file\n"));
        QCOMPARE(diagnostics.size(), 2);
        QCOMPARE(diagnostics.at(0).line, 3);
        QCOMPARE(diagnostics.at(0).column, 5);
        QCOMPARE(diagnostics.at(0).message, QStringLiteral("(W211) unused variable 'x'"));
        QCOMPARE(diagnostics.at(1).line, 7);
        QCOMPARE(diagnostics.at(1).column, 1);
    }

    void testParseKeepsWindowsPathsOutOfTheLocation()
    {
        // The drive letter and its colon must not be read as the location.
        const QVector<LuaDiagnostic> diagnostics = LuaLinter::parseOutput(
            QStringLiteral("C:\\tmp\\notebooks\\cell.lua:12:9: (W212) unused argument 'v'\n"));
        QCOMPARE(diagnostics.size(), 1);
        QCOMPARE(diagnostics.first().line, 12);
        QCOMPARE(diagnostics.first().column, 9);
        QCOMPARE(diagnostics.first().message, QStringLiteral("(W212) unused argument 'v'"));
    }

    void testParseIgnoresNoise()
    {
        QVERIFY(LuaLinter::parseOutput(QString()).isEmpty());
        QVERIFY(LuaLinter::parseOutput(QStringLiteral("Checking stdin                            1 warning\n")).isEmpty());
        QVERIFY(LuaLinter::parseOutput(QStringLiteral("Total: 1 warning / 0 errors in 1 file\n")).isEmpty());
        QVERIFY(LuaLinter::parseOutput(QStringLiteral("stdin: not a location\n")).isEmpty());
        QVERIFY(LuaLinter::parseOutput(QStringLiteral("\n\n   \n")).isEmpty());
        // A zero line number cannot exist in the editor.
        QVERIFY(LuaLinter::parseOutput(QStringLiteral("stdin:0:4: (W001) bogus\n")).isEmpty());
    }

    void testParseKeepsAnEmptyMessageUsable()
    {
        const QVector<LuaDiagnostic> diagnostics = LuaLinter::parseOutput(QStringLiteral("stdin:1:1:\n"));
        QCOMPARE(diagnostics.size(), 1);
        QCOMPARE(diagnostics.first().line, 1);
        QVERIFY(!diagnostics.first().message.isEmpty());
    }

    // --- process contract, driven by a fake luacheck ----------------------

    void testRunSendsTheCellOnStdin()
    {
#ifdef Q_OS_WIN
        QSKIP("The fake luacheck is a POSIX shell script.");
#endif
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString log = dir.filePath(QStringLiteral("calls.log"));
        qputenv("SMAX_LUACHECK_LOG", log.toUtf8());
        const QString fake =
            fakeLuacheck(dir, QByteArrayLiteral("stdin:2:3: (W211) unused variable 'y'\n"), 1);
        QVERIFY(!fake.isEmpty());

        const LuaLinter::Result result =
            LuaLinter::run(fake, QStringLiteral("local x = 1\nlocal y = 2\n"));
        QVERIFY(result.ran);
        QCOMPARE(result.diagnostics.size(), 1);
        QCOMPARE(result.diagnostics.first().line, 2);
        QCOMPARE(result.diagnostics.first().column, 3);

        const QString logged = readLog(log);
        QVERIFY2(logged.contains("--no-color"), qPrintable(logged));
        QVERIFY2(logged.contains("--formatter\nplain"), qPrintable(logged));
        // The generated config must carry the standard library and the sandbox
        // globals; the cell must arrive on stdin and nowhere else.
        QVERIFY2(logged.contains("std = \"lua54\""), qPrintable(logged));
        QVERIFY2(logged.contains("globals = {\"smax\"}"), qPrintable(logged));
        QVERIFY2(logged.contains("\"612\""), qPrintable(logged));
        QVERIFY2(logged.contains("local x = 1\nlocal y = 2"), qPrintable(logged));
        QVERIFY2(logged.contains("--stdin--"), qPrintable(logged));
        QVERIFY2(logged.contains("--no-default-config"), qPrintable(logged));
    }

    void testRunCanShowFormattingWarnings()
    {
#ifdef Q_OS_WIN
        QSKIP("The fake luacheck is a POSIX shell script.");
#endif
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString log = dir.filePath(QStringLiteral("calls.log"));
        qputenv("SMAX_LUACHECK_LOG", log.toUtf8());
        const QString fake = fakeLuacheck(dir, QByteArray(), 0);
        QVERIFY(!fake.isEmpty());

        const LuaLinter::Result result =
            LuaLinter::run(fake, QStringLiteral("local value = 1   "), false, false);
        QVERIFY(result.ran);
        QVERIFY(result.diagnostics.isEmpty());
        const QString logged = readLog(log);
        QVERIFY2(logged.contains("ignore = {\"111\", \"112\", \"113\"}"), qPrintable(logged));
        QVERIFY2(!logged.contains("\"612\""), qPrintable(logged));
    }

    void testRunLeavesStatementCellsAlone()
    {
#ifdef Q_OS_WIN
        QSKIP("The fake luacheck is a POSIX shell script.");
#endif
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString log = dir.filePath(QStringLiteral("calls.log"));
        qputenv("SMAX_LUACHECK_LOG", log.toUtf8());
        const QString fake = fakeLuacheck(dir, QByteArray(), 0);
        QVERIFY(!fake.isEmpty());

        const LuaLinter::Result result = LuaLinter::run(fake, QStringLiteral("local a = 1"));
        QVERIFY(result.ran);
        QVERIFY(result.diagnostics.isEmpty());
        QVERIFY2(readLog(log).contains("--stdin--\nlocal a = 1"), qPrintable(readLog(log)));
    }

    void testRunWrapsExpressionCells()
    {
#ifdef Q_OS_WIN
        QSKIP("The fake luacheck is a POSIX shell script.");
#endif
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString log = dir.filePath(QStringLiteral("calls.log"));
        qputenv("SMAX_LUACHECK_LOG", log.toUtf8());
        const QString fake = fakeLuacheck(dir, QByteArray(), 0);
        QVERIFY(!fake.isEmpty());

        // "2 + 2" is a cell the engine evaluates as "return 2 + 2"; linting the raw
        // text would report a syntax error that the user cannot see in the cell.
        const LuaLinter::Result result = LuaLinter::run(fake, QStringLiteral("2 + 2"), true);
        QVERIFY(result.ran);
        QVERIFY(result.diagnostics.isEmpty());
        QVERIFY2(readLog(log).contains("--stdin--\nreturn 2 + 2"), qPrintable(readLog(log)));
    }

    void testRunReportsCleanCells()
    {
#ifdef Q_OS_WIN
        QSKIP("The fake luacheck is a POSIX shell script.");
#endif
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("SMAX_LUACHECK_LOG", dir.filePath(QStringLiteral("calls.log")).toUtf8());
        const QString fake = fakeLuacheck(dir, QByteArray(), 0);
        QVERIFY(!fake.isEmpty());

        const LuaLinter::Result result = LuaLinter::run(fake, QStringLiteral("local a = 1"));
        QVERIFY(result.ran);
        QVERIFY(result.diagnostics.isEmpty());
    }

    void testRunTreatsToolFailuresAsNoResult()
    {
#ifdef Q_OS_WIN
        QSKIP("The fake luacheck is a POSIX shell script.");
#endif
        // 2 (syntax), 3 (file could not be checked) and 4 (bad command line or
        // config) are tool problems: reporting them would put a bogus diagnostic in
        // the cell, and reporting "no warnings" would hide the missing lint.
        for (const int exitCode : {2, 3, 4}) {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            qputenv("SMAX_LUACHECK_LOG", dir.filePath(QStringLiteral("calls.log")).toUtf8());
            const QString fake =
                fakeLuacheck(dir, QByteArrayLiteral("stdin:1:1: (E011) bogus\n"), exitCode);
            QVERIFY(!fake.isEmpty());

            const LuaLinter::Result result = LuaLinter::run(fake, QStringLiteral("local a = 1"));
            QVERIFY2(!result.ran, qPrintable(QStringLiteral("exit code %1").arg(exitCode)));
            QVERIFY(result.diagnostics.isEmpty());
        }
    }

    void testRunWithoutABinaryDoesNothing()
    {
        QVERIFY(!LuaLinter::run(QString(), QStringLiteral("local a = 1")).ran);
        QVERIFY(!LuaLinter::run(QStringLiteral("   "), QStringLiteral("local a = 1")).ran);
        QVERIFY(!LuaLinter::run(QStringLiteral("/nonexistent/luacheck"), QStringLiteral("local a = 1")).ran);
    }

    void testRunShiftsExpressionColumnsOnLineOne()
    {
#ifdef Q_OS_WIN
        QSKIP("The fake luacheck is a POSIX shell script.");
#endif
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("SMAX_LUACHECK_LOG", dir.filePath(QStringLiteral("calls.log")).toUtf8());
        const QString fake = fakeLuacheck(
            dir,
            QByteArrayLiteral("stdin:1:9: (W211) unused variable 'x'\n"
                              "stdin:2:4: (W211) unused variable 'y'\n"),
            1);
        QVERIFY(!fake.isEmpty());
        const LuaLinter::Result result =
            LuaLinter::run(fake, QStringLiteral("local x = 1\nlocal y = 2"), true);
        QVERIFY(result.ran);
        QCOMPARE(result.diagnostics.size(), 2);
        QCOMPARE(result.diagnostics.at(0).line, 1);
        QCOMPARE(result.diagnostics.at(0).column, 2);
        // A column that falls inside the synthetic prefix clamps to the first
        // real column instead of becoming zero or negative.
        QCOMPARE(result.diagnostics.at(1).line, 2);
        QCOMPARE(result.diagnostics.at(1).column, 4);

        const QString fakeClamped = fakeLuacheck(dir, QByteArrayLiteral("stdin:1:3: (W211) near prefix\n"), 1);
        QVERIFY(!fakeClamped.isEmpty());
        const LuaLinter::Result clamped = LuaLinter::run(fakeClamped, QStringLiteral("local x = 1"), true);
        QVERIFY(clamped.ran);
        QCOMPARE(clamped.diagnostics.first().column, 1);
    }

    void testRunSkipsOversizedCells()
    {
#ifdef Q_OS_WIN
        QSKIP("The fake luacheck is a POSIX shell script.");
#endif
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString log = dir.filePath(QStringLiteral("calls.log"));
        qputenv("SMAX_LUACHECK_LOG", log.toUtf8());
        const QString fake = fakeLuacheck(dir, QByteArray(), 0);
        QVERIFY(!fake.isEmpty());

        const QString oversized = QStringLiteral("-- ") + QString(600 * 1024, u'x');
        const LuaLinter::Result result = LuaLinter::run(fake, oversized);
        QVERIFY(!result.ran);
        QVERIFY(result.diagnostics.isEmpty());
        // The tool must not be started at all for input it will never see.
        QVERIFY(!QFile::exists(log));
    }

    void testRunWithInstalledLuacheck()
    {
        const QString luacheck = QStandardPaths::findExecutable(QStringLiteral("luacheck"));
        if (luacheck.isEmpty()) {
            QSKIP("luacheck is not installed on this machine.");
        }

        const LuaLinter::Result unused = LuaLinter::run(luacheck, QStringLiteral("local x = 1"));
        QVERIFY(unused.ran);
        QCOMPARE(unused.diagnostics.size(), 1);
        QVERIFY2(unused.diagnostics.first().message.contains(QStringLiteral("W211")),
                 qPrintable(unused.diagnostics.first().message));

        // The sandbox global is declared in the generated config, so a normal cell
        // using it must stay clean.
        const LuaLinter::Result sandbox = LuaLinter::run(luacheck, QStringLiteral("smax.set(\"a\", 1)"));
        QVERIFY(sandbox.ran);
        QVERIFY2(sandbox.diagnostics.isEmpty(), qPrintable(firstMessage(sandbox)));

        // An expression cell is linted as the chunk the engine evaluates.
        const LuaLinter::Result expression = LuaLinter::run(luacheck, QStringLiteral("1 + 1"), true);
        QVERIFY(expression.ran);
        QVERIFY2(expression.diagnostics.isEmpty(), qPrintable(firstMessage(expression)));

        // Assigning a global publishes a shared symbol, and reading it back in the
        // same cell must stay quiet: that is the feature, not a mistake.
        const LuaLinter::Result published =
            LuaLinter::run(luacheck, QStringLiteral("radius = 2.5\nprint(radius)"));
        QVERIFY(published.ran);
        QVERIFY2(published.diagnostics.isEmpty(), qPrintable(firstMessage(published)));

        // The ignore list is not a blanket mute: locals and read-only globals are
        // still checked, which is what keeps the layer useful.
        const LuaLinter::Result local_ = LuaLinter::run(luacheck, QStringLiteral("local unused = 2"));
        QVERIFY(local_.ran);
        QCOMPARE(local_.diagnostics.size(), 1);
        QVERIFY2(local_.diagnostics.first().message.contains(QStringLiteral("W211")),
                 qPrintable(local_.diagnostics.first().message));

        const LuaLinter::Result readOnly = LuaLinter::run(luacheck, QStringLiteral("math = 1"));
        QVERIFY(readOnly.ran);
        QCOMPARE(readOnly.diagnostics.size(), 1);
        QVERIFY2(readOnly.diagnostics.first().message.contains(QStringLiteral("W121")),
                 qPrintable(readOnly.diagnostics.first().message));

        // Formatting warnings are hidden by default, while the real finding in the
        // same cell stays. Turning the suppression off brings them back.
        const LuaLinter::Result formattingHidden =
            LuaLinter::run(luacheck, QStringLiteral("local value = 2   "));
        QVERIFY(formattingHidden.ran);
        QCOMPARE(formattingHidden.diagnostics.size(), 1);
        QVERIFY2(formattingHidden.diagnostics.first().message.contains(QStringLiteral("W211")),
                 qPrintable(formattingHidden.diagnostics.first().message));

        const LuaLinter::Result formattingShown =
            LuaLinter::run(luacheck, QStringLiteral("local value = 2   "), false, false);
        QVERIFY(formattingShown.ran);
        bool trailingSpaceReported = false;
        for (const LuaDiagnostic &diagnostic : formattingShown.diagnostics) {
            if (diagnostic.message.contains(QStringLiteral("W612"))) {
                trailingSpaceReported = true;
            }
        }
        QVERIFY2(trailingSpaceReported, qPrintable(firstMessage(formattingShown)));
    }

private:
    static QString readLog(const QString &path)
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            return QString();
        }
        return QString::fromUtf8(file.readAll());
    }

    static QString firstMessage(const LuaLinter::Result &result)
    {
        return result.diagnostics.isEmpty() ? QString() : result.diagnostics.first().message;
    }

    // Creates an executable shell script that answers like luacheck: it logs its
    // arguments, the config file it was handed and its stdin to $SMAX_LUACHECK_LOG,
    // then prints "output" and exits with "exitCode".
    static QString fakeLuacheck(QTemporaryDir &dir, const QByteArray &output, int exitCode)
    {
#ifdef Q_OS_WIN
        Q_UNUSED(dir)
        Q_UNUSED(output)
        Q_UNUSED(exitCode)
        return {};
#else
        const QString path = dir.filePath(QStringLiteral("luacheck"));
        QFile script(path);
        if (!script.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            return QString();
        }

        QByteArray body = QByteArrayLiteral("#!/bin/sh\n");
        body += QByteArrayLiteral("config=\"\"\nprevious=\"\"\n");
        body += QByteArrayLiteral("for argument in \"$@\"; do\n");
        body += QByteArrayLiteral("    if [ \"$previous\" = \"--config\" ]; then config=\"$argument\"; fi\n");
        body += QByteArrayLiteral("    previous=\"$argument\"\n");
        body += QByteArrayLiteral("done\n");
        body += QByteArrayLiteral("{\n");
        body += QByteArrayLiteral("    echo \"--args--\"\n");
        body += QByteArrayLiteral("    printf '%s\\n' \"$@\"\n");
        body += QByteArrayLiteral("    echo \"--config--\"\n");
        body += QByteArrayLiteral("    if [ -n \"$config\" ]; then cat \"$config\"; fi\n");
        body += QByteArrayLiteral("    echo \"--stdin--\"\n");
        body += QByteArrayLiteral("    cat\n");
        body += QByteArrayLiteral("    echo \"--end--\"\n");
        body += QByteArrayLiteral("} > \"$SMAX_LUACHECK_LOG\"\n");
        if (!output.isEmpty()) {
            body += QByteArrayLiteral("cat <<'SMAX_OUTPUT'\n");
            body += output;
            body += QByteArrayLiteral("SMAX_OUTPUT\n");
        }
        body += "exit " + QByteArray::number(exitCode) + "\n";

        script.write(body);
        script.close();
        QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner
                                        | QFileDevice::ReadGroup | QFileDevice::ExeGroup
                                        | QFileDevice::ReadOther | QFileDevice::ExeOther);
        return path;
#endif
    }
};

QTEST_MAIN(TestLuaCellLint)
#include "tst_luacelllint.moc"
