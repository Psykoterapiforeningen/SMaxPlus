#include "engine/LuaSyntaxChecker.h"
#include "engine/LuaSession.h"

#include <QElapsedTimer>
#include <QFuture>
#include <QtConcurrent>
#include <QtTest>

class TestLuaSyntaxChecker : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testStatementCellHasNoDiagnostics()
    {
        QVERIFY(LuaSyntaxChecker::check(QStringLiteral("a = 1\nprint(a)")).isEmpty());
    }

    void testExpressionCellHasNoDiagnostics()
    {
        // An expression cell is only valid wrapped as "return <source>", which is
        // the first attempt the checker makes, mirroring LuaWorker::evaluate().
        QVERIFY(LuaSyntaxChecker::check(QStringLiteral("2 + 2")).isEmpty());
        QVERIFY(LuaSyntaxChecker::check(QStringLiteral("smax.get(\"x\") + 1")).isEmpty());
    }

    void testExplicitReturnHasNoDiagnostics()
    {
        QVERIFY(LuaSyntaxChecker::check(QStringLiteral("return 42")).isEmpty());
    }

    void testEmptyHasNoDiagnostics()
    {
        QVERIFY(LuaSyntaxChecker::check(QString()).isEmpty());
        QVERIFY(LuaSyntaxChecker::check(QStringLiteral("   ")).isEmpty());
        QVERIFY(LuaSyntaxChecker::check(QStringLiteral("-- only a comment")).isEmpty());
    }

    void testUnterminatedString()
    {
        const QVector<LuaDiagnostic> diagnostics =
            LuaSyntaxChecker::check(QStringLiteral("x = \"abc"));
        QCOMPARE(diagnostics.size(), 1);
        QCOMPARE(diagnostics.first().line, 1);
        QVERIFY2(diagnostics.first().message.contains(QStringLiteral("unfinished string")),
                 qPrintable(diagnostics.first().message));
    }

    void testMissingEnd()
    {
        const QVector<LuaDiagnostic> diagnostics =
            LuaSyntaxChecker::check(QStringLiteral("if x then\n  y = 1"));
        QCOMPARE(diagnostics.size(), 1);
        QVERIFY2(diagnostics.first().message.contains(QStringLiteral("end")),
                 qPrintable(diagnostics.first().message));
    }

    void testAssignmentMissingValue()
    {
        const QVector<LuaDiagnostic> diagnostics = LuaSyntaxChecker::check(QStringLiteral("x =")); 
        QCOMPARE(diagnostics.size(), 1);
        QCOMPARE(diagnostics.first().line, 1);
        QVERIFY(!diagnostics.first().message.isEmpty());
    }

    void testBinaryChunkIsRejected()
    {
        // The checker compiles text only; a bytecode signature must be rejected
        // by Lua's text mode rather than accepted as a precompiled chunk.
        const QString binary = QString(QChar(0x1b)) + QStringLiteral("Lua");
        const QVector<LuaDiagnostic> diagnostics = LuaSyntaxChecker::check(binary);
        QCOMPARE(diagnostics.size(), 1);
        QVERIFY2(diagnostics.first().message.contains(QStringLiteral("binary chunk")),
                 qPrintable(diagnostics.first().message));
    }

    void testLineNumber()
    {
        // The error sits on line 3 of a four-line cell; the checker must report
        // the line the editor shows, not an offset from a wrapped chunk.
        const QVector<LuaDiagnostic> diagnostics = LuaSyntaxChecker::check(
            QStringLiteral("local a = 1\nlocal b = 2\nlocal = 3\nlocal d = 4\n"));
        QCOMPARE(diagnostics.size(), 1);
        QCOMPARE(diagnostics.first().line, 3);
    }

    void testCrlfMatchesLf()
    {
        const QString lf = QStringLiteral("local a = 1\nlocal = 2\n");
        const QString crlf = QStringLiteral("local a = 1\r\nlocal = 2\r\n");
        const QVector<LuaDiagnostic> fromLf = LuaSyntaxChecker::check(lf);
        const QVector<LuaDiagnostic> fromCrlf = LuaSyntaxChecker::check(crlf);
        QCOMPARE(fromLf.size(), 1);
        QCOMPARE(fromCrlf.size(), 1);
        QCOMPARE(fromCrlf.first().line, fromLf.first().line);
        QCOMPARE(fromCrlf.first().message, fromLf.first().message);
    }

    void testMatchesRuntimeWording()
    {
        // The diagnostic must read like the error evaluation would show, which is
        // what makes parseLocation() the single source of error formatting.
        const QVector<LuaDiagnostic> diagnostics = LuaSyntaxChecker::check(
            QStringLiteral("local a = 1\nlocal = 2\n"));
        QCOMPARE(diagnostics.size(), 1);
        const QString rawError = QStringLiteral("cell:%1: %2")
                                     .arg(diagnostics.first().line)
                                     .arg(diagnostics.first().message);
        QCOMPARE(LuaSession::formatLuaError(rawError),
                 QStringLiteral("line %1: %2")
                     .arg(diagnostics.first().line)
                     .arg(diagnostics.first().message));
    }

    void testParseLocation()
    {
        int line = 0;
        QString message;
        QVERIFY(LuaSyntaxChecker::parseLocation(QStringLiteral("cell:7: boom"), &line, &message));
        QCOMPARE(line, 7);
        QCOMPARE(message, QStringLiteral("boom"));

        QVERIFY(LuaSyntaxChecker::parseLocation(
            QStringLiteral("[string \"return 2 +\"]:12: unexpected symbol near <eof>"), &line,
            &message));
        QCOMPARE(line, 12);
        QCOMPARE(message, QStringLiteral("unexpected symbol near <eof>"));

        QVERIFY(!LuaSyntaxChecker::parseLocation(QStringLiteral("plain error"), &line, &message));
    }

    void testOversizedInputIsSkipped()
    {
        // 600 KB of nested parens would be a parser-stack hazard; the size cap
        // must reject it before the parser ever runs.
        const QString oversized = QStringLiteral("(").repeated(600 * 1024);
        QElapsedTimer timer;
        timer.start();
        const QVector<LuaDiagnostic> diagnostics = LuaSyntaxChecker::check(oversized);
        QVERIFY(diagnostics.isEmpty());
        QVERIFY(timer.elapsed() < 2000);
    }

    void testRepeatedCallsAreIndependent()
    {
        // Each call owns its lua_State, so no state may leak between cells.
        for (int i = 0; i < 5; ++i) {
            QVERIFY(LuaSyntaxChecker::check(QStringLiteral("return 1")).isEmpty());
            QCOMPARE(LuaSyntaxChecker::check(QStringLiteral("x = \"abc")).size(), 1);
        }
    }

    void testConcurrentCallsAreSafe()
    {
        QVector<QFuture<QVector<LuaDiagnostic>>> futures;
        for (int i = 0; i < 8; ++i) {
            futures.append(QtConcurrent::run([i] {
                const bool valid = (i % 2) == 0;
                return LuaSyntaxChecker::check(valid ? QStringLiteral("return 1")
                                                     : QStringLiteral("x = \"abc"));
            }));
        }
        for (int i = 0; i < futures.size(); ++i) {
            const QVector<LuaDiagnostic> diagnostics = futures.at(i).result();
            if ((i % 2) == 0) {
                QVERIFY(diagnostics.isEmpty());
            } else {
                QCOMPARE(diagnostics.size(), 1);
            }
        }
    }
};

QTEST_MAIN(TestLuaSyntaxChecker)
#include "tst_luasyntaxchecker.moc"
