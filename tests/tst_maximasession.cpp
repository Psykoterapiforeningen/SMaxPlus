#include "engine/MaximaSession.h"

#include <QRegularExpression>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QStringDecoder>
#include <QtTest>

class TestMaximaSession : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testNormalizeExpression()
    {
        QCOMPARE(MaximaSession::normalizeExpression(QStringLiteral("x^2 + 1;")),
                 QStringLiteral("x^2 + 1"));
        QCOMPARE(MaximaSession::normalizeExpression(QStringLiteral("a: 2; b: 3; a + b;")),
                 QStringLiteral("(a: 2, b: 3, a + b)"));

        // Trailing and standalone comments
        QCOMPARE(MaximaSession::normalizeExpression(QStringLiteral("x: 1; /* note */")),
                 QStringLiteral("x: 1"));
        QCOMPARE(MaximaSession::normalizeExpression(QStringLiteral("/* comment only */")),
                 QString());
        QCOMPARE(MaximaSession::normalizeExpression(QStringLiteral("/* outer /* inner */ still */")),
                 QString());
        QCOMPARE(MaximaSession::normalizeExpression(QStringLiteral("a: 1; /* mid */; b: 2;")),
                 QStringLiteral("(a: 1, b: 2)"));

        // Nested comments containing semicolons
        QCOMPARE(MaximaSession::normalizeExpression(
                     QStringLiteral("/* outer /* inner ; */ still ; comment */ x: 1; /* tail */")),
                 QStringLiteral("/* outer /* inner ; */ still ; comment */ x: 1"));

        // Multi-statement ev shorthand
        QCOMPARE(MaximaSession::normalizeExpression(
                     QStringLiteral("n: 5; sum(k^2, k, 1, n), simpsum;")),
                 QStringLiteral("(n: 5, ev(sum(k^2, k, 1, n), simpsum))"));
        QCOMPARE(MaximaSession::normalizeExpression(
                     QStringLiteral("a: 2; x^2 + a, x = 3, numer;")),
                 QStringLiteral("(a: 2, ev(x^2 + a, x = 3, numer))"));

        // Single-statement ev shorthand stays unwrapped
        QCOMPARE(MaximaSession::normalizeExpression(
                     QStringLiteral("sum(k^2, k, 1, 5), simpsum;")),
                 QStringLiteral("sum(k^2, k, 1, 5), simpsum"));

        // Commas inside sets, lists, calls, strings, or comments must not trigger ev(...)
        QCOMPARE(MaximaSession::normalizeExpression(QStringLiteral("a: 1; {1, 2, 3};")),
                 QStringLiteral("(a: 1, {1, 2, 3})"));
        QCOMPARE(MaximaSession::normalizeExpression(QStringLiteral("a: 1; \"x, y\";")),
                 QStringLiteral("(a: 1, \"x, y\")"));
        QCOMPARE(MaximaSession::normalizeExpression(QStringLiteral("a: 1; /* x, y */ b: 2;")),
                 QStringLiteral("(a: 1, /* x, y */ b: 2)"));
    }

    void testExtractAssignedVariableNames()
    {
        QCOMPARE(MaximaSession::extractAssignedVariableNames(QStringLiteral("x : 5; y: 6")),
                 QStringList({QStringLiteral("x"), QStringLiteral("y")}));
        QCOMPARE(MaximaSession::extractAssignedVariableNames(QStringLiteral("f(x) := x^2")),
                 QStringList());
        QCOMPARE(MaximaSession::extractAssignedVariableNames(QStringLiteral("/* x : 1 */ y : 2")),
                 QStringList({QStringLiteral("y")}));
        QCOMPARE(MaximaSession::extractAssignedVariableNames(QStringLiteral("s: \"a : b\"; z : 3")),
                 QStringList({QStringLiteral("s"), QStringLiteral("z")}));
        QCOMPARE(MaximaSession::extractAssignedVariableNames(QStringLiteral("a[1] : 5")),
                 QStringList());
        QCOMPARE(MaximaSession::extractAssignedVariableNames(QStringLiteral("x : y : 5")),
                 QStringList({QStringLiteral("x"), QStringLiteral("y")}));
        QCOMPARE(MaximaSession::extractAssignedVariableNames(QStringLiteral("x = 5")),
                 QStringList());
        QCOMPARE(MaximaSession::extractAssignedVariableNames(QStringLiteral("  alpha_1:2 + beta:3")),
                 QStringList({QStringLiteral("alpha_1"), QStringLiteral("beta")}));
    }

    void testEscapeForMaximaString()
    {
        QCOMPARE(MaximaSession::escapeForMaximaString(QStringLiteral("s: \"line1\nline2\"")),
                 QStringLiteral("s: \\\"line1\nline2\\\""));
        QCOMPARE(MaximaSession::escapeForMaximaString(QStringLiteral("a\r\nb\\c")),
                 QStringLiteral("a\nb\\\\c"));
    }

    void testFormatInteractivePromptError()
    {
        const QString eqMsg = MaximaSession::formatInteractivePromptError(QStringLiteral("Is n equal to -1?"));
        QVERIFY(eqMsg.contains(QStringLiteral("Is n equal to -1?")));
        QVERIFY(eqMsg.contains(QStringLiteral("assume(notequal")));

        const QString signMsg = MaximaSession::formatInteractivePromptError(QStringLiteral("Is a positive, negative or zero?"));
        QVERIFY(signMsg.contains(QStringLiteral("Is a positive, negative or zero?")));
        QVERIFY(signMsg.contains(QStringLiteral("assume(")));

        const QString intMsg = MaximaSession::formatInteractivePromptError(QStringLiteral("Is n an integer?"));
        QVERIFY(intMsg.contains(QStringLiteral("Is n an integer?")));
        QVERIFY(intMsg.contains(QStringLiteral("declare(")));
    }

    void testSelectErrorMessage()
    {
        // 1. Syntax error: Maxima prints real diagnostic + caret in preErr, generic errcatch in postErr
        const QString syntaxPre = QStringLiteral(
            "/usr/share/maxima/stringproc.mac:1:5:incorrect syntax: * is not a prefix operator\n"
            "1 + * \n"
            "    ^");
        const QString genericPost = QStringLiteral("An error was caught by errcatch.\ndone ");
        QCOMPARE(MaximaSession::selectErrorMessage(syntaxPre, genericPost),
                 syntaxPre);

        // 2. Runtime error: preErr and postErr duplicate the same message
        const QString runtimeMsg = QStringLiteral("expt: undefined: 0 to a negative exponent.");
        QCOMPARE(MaximaSession::selectErrorMessage(runtimeMsg, runtimeMsg + QStringLiteral("\ndone")),
                 runtimeMsg);

        // 3. Distinct non-generic preErr and postErr are combined
        QCOMPARE(MaximaSession::selectErrorMessage(QStringLiteral("warning: foo"),
                                                   QStringLiteral("error: bar\ndone")),
                 QStringLiteral("warning: foo\nerror: bar"));

        // 4. Empty preErr + generic postErr falls back to stderr when available
        QCOMPARE(MaximaSession::selectErrorMessage(QString(),
                                                   genericPost,
                                                   QStringLiteral("stderr diagnostic")),
                 QStringLiteral("stderr diagnostic"));

        // 5. Empty preErr + non-generic postErr uses postErr
        QCOMPARE(MaximaSession::selectErrorMessage(QString(),
                                                   QStringLiteral("division by zero\ndone")),
                 QStringLiteral("division by zero"));

        // 6. All empty falls back to default message
        QCOMPARE(MaximaSession::selectErrorMessage(QString(), QStringLiteral("done"), QString()),
                 QStringLiteral("Maxima evaluation error."));
    }

    void testBuildEvalCommandSinglePassArg()
    {
        const QString tok = QStringLiteral("deadbeef01234567");

        // %6 inside user input must NOT be replaced by symsSnippet or deleted
        const QString cmdWithSyms = MaximaSession::buildEvalCommand(
            QStringLiteral("load(\"foo\"), \"%6\""),
            tok,
            QStringLiteral("/tmp/plot_%5_%6.gp"),
            false,
            16,
            true);
        QVERIFY(cmdWithSyms.contains(QStringLiteral("eval_string(\"load(\\\"foo\\\"), \\\"%6\\\"\")")));
        QVERIFY(cmdWithSyms.contains(QStringLiteral("gnuplot_out_file, \"/tmp/plot_%5_%6.gp\"")));
        QVERIFY(cmdWithSyms.contains(QStringLiteral("@@SMAX_SYMS_deadbeef01234567@@")));

        // %1..%6 inside user input must all survive untouched
        const QString cmdNoSyms = MaximaSession::buildEvalCommand(
            QStringLiteral("\"%1 %2 %3 %4 %5 %6\""),
            tok,
            QStringLiteral("/tmp/plot.gp"),
            true,
            32,
            false);
        QVERIFY(cmdNoSyms.contains(QStringLiteral("eval_string(\"\\\"%1 %2 %3 %4 %5 %6\\\"\")")));
        QVERIFY(cmdNoSyms.contains(QStringLiteral("fpprec: 32, numer: true")));
    }

    void testRandomRequestToken()
    {
        const QString t1 = MaximaSession::generateRequestToken();
        const QString t2 = MaximaSession::generateRequestToken();
        static const QRegularExpression hex16(QStringLiteral("^[0-9a-f]{16}$"));
        QVERIFY2(hex16.match(t1).hasMatch(), qPrintable(t1));
        QVERIFY2(hex16.match(t2).hasMatch(), qPrintable(t2));
        QVERIFY(t1 != t2);
    }

    void testLineAnchoredMarkersAndUtf8Chunks()
    {
        const QByteArray marker = QByteArrayLiteral("@@SMAX_END_0123456789abcdef@@");

        // Spoofed inline marker and marker with trailing text must not match
        const QByteArray spoofed = QByteArrayLiteral("prefix @@SMAX_END_0123456789abcdef@@ \n"
                                                     "@@SMAX_END_0123456789abcdef@@trailing\n");
        QCOMPARE(MaximaSession::findLineAnchoredMarker(spoofed, marker), qsizetype(-1));

        // Complete line-anchored marker matches and reports lineEnd right after '\n'
        const QByteArray valid = spoofed + QByteArrayLiteral("@@SMAX_END_0123456789abcdef@@ \nnext");
        qsizetype lineEnd = 0;
        const qsizetype pos = MaximaSession::findLineAnchoredMarker(valid, marker, 0, &lineEnd);
        QCOMPARE(pos, spoofed.size());
        QCOMPARE(valid.mid(lineEnd), QByteArrayLiteral("next"));

        // Incremental scan offset across split chunks (including split multi-byte UTF-8)
        const QString utf8Payload = QStringLiteral("π ≈ 3.14159, 𝐴 = 42");
        const QByteArray fullStream = QByteArrayLiteral("@@SMAX_BEGIN_0123456789abcdef@@ \n")
                                      + utf8Payload.toUtf8()
                                      + QByteArrayLiteral("\n@@SMAX_END_0123456789abcdef@@ \n");

        QByteArray buf;
        qsizetype scanOffset = 0;
        qsizetype foundPos = -1;
        qsizetype foundEnd = 0;
        // Feed 1 byte at a time to stress both UTF-8 splits and marker splits
        for (qsizetype i = 0; i < fullStream.size(); ++i) {
            buf.append(fullStream.at(i));
            foundPos = MaximaSession::findLineAnchoredMarker(buf, marker, scanOffset, &foundEnd);
            if (foundPos != -1) {
                break;
            }
            scanOffset = qMax<qsizetype>(0, buf.size() - (marker.size() + 16));
        }
        QVERIFY(foundPos != -1);
        QCOMPARE(foundEnd, fullStream.size());

        QStringDecoder decoder(QStringDecoder::Utf8);
        const QString decoded = decoder.decode(buf.left(foundEnd));
        QVERIFY(decoded.contains(utf8Payload));
        QVERIFY(!decoded.contains(QChar(0xFFFD)));
    }

    void testParseEvalBlockMultilineAndErrors()
    {
        const QString tok = QStringLiteral("abcdef0123456789");

        // 1. Multi-line variable value & function definition + spoofed inline ERR marker
        const QString okBlock = QStringLiteral(
            "@@SMAX_BEGIN_%1@@ \n"
            "user printed @@SMAX_ERR_%1@@ inline\n"
            "@@SMAX_TEX_%1@@ \n"
            "\\mbox{ok} \n"
            "@@SMAX_LIN_%1@@ \n"
            "\"ok\" \n"
            "@@SMAX_2D_%1@@ \n"
            "ok\n"
            "@@SMAX_VARS_%1@@ \n"
            "@@SMAX_REC_%1@@s@@SMAX_EQ_%1@@\"line1\n"
            "line2@@EQ@@still_line2\" \n"
            "@@SMAX_REC_%1@@x@@SMAX_EQ_%1@@42 \n"
            "@@SMAX_FUNCS_%1@@ \n"
            "@@SMAX_REC_%1@@f(t)@@SMAX_EQ_%1@@f(t):=block(\n"
            "  t+1) \n"
            "@@SMAX_END_%1@@ \n")
                                    .arg(tok);

        const MaximaEvalResult okRes = MaximaSession::parseEvalBlock(
            okBlock, QString(), tok, QStringLiteral("cell1"), 1, true);
        QVERIFY2(okRes.success, qPrintable(okRes.errorMessage));
        QCOMPARE(okRes.variables.size(), 2);
        QCOMPARE(okRes.variables.at(0).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("s"));
        QCOMPARE(okRes.variables.at(0).toMap().value(QStringLiteral("value")).toString(),
                 QStringLiteral("\"line1\nline2@@EQ@@still_line2\""));
        QCOMPARE(okRes.variables.at(1).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("x"));
        QCOMPARE(okRes.variables.at(1).toMap().value(QStringLiteral("value")).toString(),
                 QStringLiteral("42"));
        QCOMPARE(okRes.functions.size(), 1);
        QCOMPARE(okRes.functions.at(0).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("f(t)"));
        QCOMPARE(okRes.functions.at(0).toMap().value(QStringLiteral("definition")).toString(),
                 QStringLiteral("f(t):=block(\n  t+1)"));

        // 2. Syntax error block preserves real diagnostic instead of generic errcatch
        const QString errBlock = QStringLiteral(
            "@@SMAX_BEGIN_%1@@ \n"
            "stringproc.mac:1:5:incorrect syntax: * is not a prefix operator\n"
            "1 + * \n"
            "    ^\n"
            "@@SMAX_ERR_%1@@ \n"
            "An error was caught by errcatch.\n"
            "done \n"
            "@@SMAX_END_%1@@ \n")
                                     .arg(tok);

        const MaximaEvalResult errRes = MaximaSession::parseEvalBlock(
            errBlock, QString(), tok, QStringLiteral("cell2"), 2, true);
        QVERIFY(!errRes.success);
        QVERIFY(errRes.errorMessage.contains(QStringLiteral("incorrect syntax")));
        QVERIFY(errRes.errorMessage.contains(QStringLiteral("^")));
        QVERIFY(!errRes.errorMessage.contains(QStringLiteral("An error was caught by errcatch")));
    }

    void testLiveMaximaEvaluationAndRecovery()
    {
        const QString maximaBin = QStandardPaths::findExecutable(QStringLiteral("maxima"));
        if (maximaBin.isEmpty()) {
            QSKIP("maxima binary not found in PATH");
        }

        MaximaSession session;
        session.setMaximaExecutable(maximaBin);
        QVERIFY(session.start());

        auto evalAndWait = [&](const QString &id, const QString &expr) -> MaximaEvalResult {
            MaximaEvalResult captured;
            QEventLoop loop;
            QMetaObject::Connection conn = connect(
                &session, &MaximaSession::evaluationFinished, &loop,
                [&](const MaximaEvalResult &r) {
                    if (r.cellId == id) {
                        captured = r;
                        loop.quit();
                    }
                });
            QTimer::singleShot(10000, &loop, &QEventLoop::quit);
            session.evaluate(id, expr);
            loop.exec();
            disconnect(conn);
            return captured;
        };

        // 1. Symbolic integration
        const MaximaEvalResult r1 = evalAndWait(QStringLiteral("c1"), QStringLiteral("integrate(x^2/(1+x^2), x)"));
        QVERIFY2(r1.success, qPrintable(r1.errorMessage));
        QCOMPARE(r1.linear, QStringLiteral("x-atan(x)"));
        QVERIFY(r1.latex.contains(QStringLiteral("arctan")));

        // 2. Variable & function definitions reflected in session symbols
        const MaximaEvalResult r2 = evalAndWait(QStringLiteral("c2"), QStringLiteral("k : 7; g(t) := t^2 + k; g(3)"));
        QVERIFY2(r2.success, qPrintable(r2.errorMessage));
        QCOMPARE(r2.linear, QStringLiteral("16"));
        QVERIFY(!r2.variables.isEmpty());
        QVERIFY(!r2.functions.isEmpty());

        // 3. Error recovery (1/0 fails cleanly, next expression succeeds)
        const MaximaEvalResult rErr = evalAndWait(QStringLiteral("c3"), QStringLiteral("1/0"));
        QVERIFY(!rErr.success);
        QVERIFY(!rErr.errorMessage.isEmpty());

        const MaximaEvalResult rAfter = evalAndWait(QStringLiteral("c4"), QStringLiteral("k * 6"));
        QVERIFY2(rAfter.success, qPrintable(rAfter.errorMessage));
        QCOMPARE(rAfter.linear, QStringLiteral("42"));

        // 4. Real Maxima syntax error is shown instead of generic errcatch message
        const MaximaEvalResult rSyntax = evalAndWait(QStringLiteral("c_syntax"), QStringLiteral("1 + * 2"));
        QVERIFY(!rSyntax.success);
        QVERIFY2(rSyntax.errorMessage.contains(QStringLiteral("incorrect syntax"), Qt::CaseInsensitive),
                 qPrintable(rSyntax.errorMessage));
        QVERIFY2(!rSyntax.errorMessage.contains(QStringLiteral("An error was caught by errcatch"), Qt::CaseInsensitive),
                 qPrintable(rSyntax.errorMessage));

        // 5. User input containing %6 is not corrupted by .arg() substitution
        const MaximaEvalResult rPct = evalAndWait(QStringLiteral("c_pct"), QStringLiteral("\"%6\""));
        QVERIFY2(rPct.success, qPrintable(rPct.errorMessage));
        QCOMPARE(rPct.linear, QStringLiteral("\"%6\""));

        // 6. Multi-line variable values are preserved without truncation
        const MaximaEvalResult rMl = evalAndWait(
            QStringLiteral("c_ml"),
            QStringLiteral("ml : sconcat(\"line1\", ascii(10), \"line2\")"));
        QVERIFY2(rMl.success, qPrintable(rMl.errorMessage));
        QString mlValue;
        for (const QVariant &v : rMl.variables) {
            const QVariantMap m = v.toMap();
            if (m.value(QStringLiteral("name")).toString() == QStringLiteral("ml")) {
                mlValue = m.value(QStringLiteral("value")).toString();
            }
        }
        QCOMPARE(mlValue, QStringLiteral("\"line1\nline2\""));

        // 7. Inline Maxima plot2d gnuplot capture
        const MaximaEvalResult rPlot = evalAndWait(QStringLiteral("c5"), QStringLiteral("plot2d(sin(u), [u, -3, 3])"));
        QVERIFY2(rPlot.success, qPrintable(rPlot.errorMessage));
        QVERIFY(!rPlot.capturedPlotScript.isEmpty());
        QVERIFY(rPlot.capturedPlotScript.contains(QStringLiteral("plot")));

        // 8. 2D text formats Maxima symbols while Linear keeps raw Maxima syntax
        const MaximaEvalResult rSym = evalAndWait(QStringLiteral("c6"), QStringLiteral("%pi / 2"));
        QVERIFY2(rSym.success, qPrintable(rSym.errorMessage));
        QCOMPARE(rSym.linear, QStringLiteral("%pi/2"));
        QVERIFY(rSym.pretty2D.contains(QStringLiteral("π")));
        QVERIFY(!rSym.pretty2D.contains(QStringLiteral("%pi")));

        // 9. Disabling symbol formatting leaves 2D text with raw Maxima symbols
        session.setFormatSymbols(false);
        const MaximaEvalResult rSymOff = evalAndWait(QStringLiteral("c7"), QStringLiteral("%pi / 2"));
        QVERIFY2(rSymOff.success, qPrintable(rSymOff.errorMessage));
        QVERIFY(rSymOff.pretty2D.contains(QStringLiteral("%pi")));
        session.setFormatSymbols(true);

        // 7. Trailing comments, nested comments, multi-statement ev shorthand, and multi-line strings
        const MaximaEvalResult rTrail = evalAndWait(QStringLiteral("c8"), QStringLiteral("x_trail: 11; /* note */"));
        QVERIFY2(rTrail.success, qPrintable(rTrail.errorMessage));
        QCOMPARE(rTrail.linear, QStringLiteral("11"));

        const MaximaEvalResult rNested = evalAndWait(
            QStringLiteral("c9"), QStringLiteral("/* outer /* inner ; */ still comment */ 3 + 4;"));
        QVERIFY2(rNested.success, qPrintable(rNested.errorMessage));
        QCOMPARE(rNested.linear, QStringLiteral("7"));

        const MaximaEvalResult rEv = evalAndWait(
            QStringLiteral("c10"), QStringLiteral("n_ev: 5; sum(k^2, k, 1, n_ev), simpsum;"));
        QVERIFY2(rEv.success, qPrintable(rEv.errorMessage));
        QCOMPARE(rEv.linear, QStringLiteral("55"));

        const MaximaEvalResult rMultiLineStr = evalAndWait(
            QStringLiteral("c11"), QStringLiteral("s_ml: \"line1\nline2\"; slength(s_ml);"));
        QVERIFY2(rMultiLineStr.success, qPrintable(rMultiLineStr.errorMessage));
        QCOMPARE(rMultiLineStr.linear, QStringLiteral("11"));

        // 8. Interactive asksign prompt fails cleanly without hanging or wiping session variables
        QElapsedTimer promptTimer;
        promptTimer.start();
        const MaximaEvalResult rAsk = evalAndWait(QStringLiteral("c12"), QStringLiteral("integrate(x^n_ask, x)"));
        QVERIFY(!rAsk.success);
        QVERIFY2(promptTimer.elapsed() < 5000, "Interactive prompt should fail immediately without timing out");
        QVERIFY2(rAsk.errorMessage.contains(QStringLiteral("Is n_ask equal to -1?")), qPrintable(rAsk.errorMessage));
        QVERIFY2(rAsk.errorMessage.contains(QStringLiteral("assume(")), qPrintable(rAsk.errorMessage));

        // Verify user variable `k` from earlier cell is still intact (session was NOT restarted)
        const MaximaEvalResult rStillAlive = evalAndWait(QStringLiteral("c13"), QStringLiteral("k * 6"));
        QVERIFY2(rStillAlive.success, qPrintable(rStillAlive.errorMessage));
        QCOMPARE(rStillAlive.linear, QStringLiteral("42"));

        session.stop();
    }

    void testStartFailureReleasesAllEvaluations()
    {
        MaximaSession session;
        session.setMaximaExecutable(QStringLiteral("/nonexistent/smaxplus-maxima-binary"));

        QList<MaximaEvalResult> results;
        connect(&session, &MaximaSession::evaluationFinished, this, [&](const MaximaEvalResult &r) {
            results.append(r);
        });

        session.evaluate(QStringLiteral("f1"), QStringLiteral("1 + 1"), false, 16, QStringLiteral("request-1"));
        session.evaluate(QStringLiteral("f2"), QStringLiteral("2 + 2"));

        QTRY_COMPARE_WITH_TIMEOUT(results.size(), 2, 3000);
        QCOMPARE(results[0].cellId, QStringLiteral("f1"));
        QCOMPARE(results[0].requestId, QStringLiteral("request-1"));
        QVERIFY(!results[0].success);
        QVERIFY(!results[0].errorMessage.isEmpty());
        QCOMPARE(results[1].cellId, QStringLiteral("f2"));
        QVERIFY(!results[1].success);
        QVERIFY(!results[1].errorMessage.isEmpty());
        QVERIFY(!session.isBusy());
    }

    void testUnexpectedExitReleasesQueuedCells()
    {
        const QString maximaBin = QStandardPaths::findExecutable(QStringLiteral("maxima"));
        if (maximaBin.isEmpty()) {
            QSKIP("maxima binary not found in PATH");
        }

        MaximaSession session;
        session.setMaximaExecutable(maximaBin);
        QVERIFY(session.start());

        QList<MaximaEvalResult> results;
        QEventLoop loop;
        connect(&session, &MaximaSession::evaluationFinished, &loop, [&](const MaximaEvalResult &r) {
            results.append(r);
            if (results.size() >= 3) {
                loop.quit();
            }
        });
        QTimer::singleShot(10000, &loop, &QEventLoop::quit);

        session.evaluate(QStringLiteral("q1"), QStringLiteral("quit()"));
        session.evaluate(QStringLiteral("q2"), QStringLiteral("1 + 1"));
        session.evaluate(QStringLiteral("q3"), QStringLiteral("2 + 2"));
        loop.exec();

        QCOMPARE(results.size(), 3);
        QCOMPARE(results[0].cellId, QStringLiteral("q1"));
        QVERIFY(!results[0].success);
        QVERIFY(!results[0].errorMessage.isEmpty());
        QCOMPARE(results[1].cellId, QStringLiteral("q2"));
        QVERIFY(!results[1].success);
        QVERIFY(!results[1].errorMessage.isEmpty());
        QCOMPARE(results[2].cellId, QStringLiteral("q3"));
        QVERIFY(!results[2].success);
        QVERIFY(!results[2].errorMessage.isEmpty());
        QVERIFY(!session.isBusy());
        QVERIFY(!session.isRunning());

        // Session should automatically restart and evaluate cleanly afterward
        MaximaEvalResult recovered;
        QEventLoop recoverLoop;
        connect(&session, &MaximaSession::evaluationFinished, &recoverLoop, [&](const MaximaEvalResult &r) {
            if (r.cellId == QStringLiteral("q4")) {
                recovered = r;
                recoverLoop.quit();
            }
        });
        QTimer::singleShot(10000, &recoverLoop, &QEventLoop::quit);
        session.evaluate(QStringLiteral("q4"), QStringLiteral("3 + 4"));
        recoverLoop.exec();

        QVERIFY2(recovered.success, qPrintable(recovered.errorMessage));
        QCOMPARE(recovered.linear, QStringLiteral("7"));
        session.stop();
    }

    void testTimeoutReleasesQueuedCellsAndDistinguishesFromInterrupt()
    {
        const QString maximaBin = QStandardPaths::findExecutable(QStringLiteral("maxima"));
        if (maximaBin.isEmpty()) {
            QSKIP("maxima binary not found in PATH");
        }

        MaximaSession session;
        session.setMaximaExecutable(maximaBin);
        session.setTimeoutMs(400);
        QCOMPARE(session.timeoutMs(), 400);
        QVERIFY(session.start());

        QList<MaximaEvalResult> results;
        QEventLoop loop;
        connect(&session, &MaximaSession::evaluationFinished, &loop, [&](const MaximaEvalResult &r) {
            results.append(r);
            if (results.size() >= 2) {
                loop.quit();
            }
        });
        QTimer::singleShot(10000, &loop, &QEventLoop::quit);

        session.evaluate(QStringLiteral("t1"), QStringLiteral("for i:1 step 0 do 1"));
        session.evaluate(QStringLiteral("t2"), QStringLiteral("1 + 1"));
        loop.exec();

        QTRY_COMPARE_WITH_TIMEOUT(results.size(), 2, 3000);
        QCOMPARE(results[0].cellId, QStringLiteral("t1"));
        QVERIFY(!results[0].success);
        QVERIFY(results[0].errorMessage.contains(QStringLiteral("timed out"), Qt::CaseInsensitive));
        QVERIFY(!results[0].errorMessage.contains(QStringLiteral("interrupted"), Qt::CaseInsensitive));

        QCOMPARE(results[1].cellId, QStringLiteral("t2"));
        QVERIFY(!results[1].success);
        QVERIFY(results[1].errorMessage.contains(QStringLiteral("timed out"), Qt::CaseInsensitive));
        QVERIFY(session.statusText().contains(QStringLiteral("Timed out"), Qt::CaseInsensitive));
        QVERIFY(!session.isBusy());
        QTRY_VERIFY_WITH_TIMEOUT(session.isRunning(), 3000);

        // Subsequent evaluation works cleanly after timeout restart
        session.setTimeoutMs(10000);
        MaximaEvalResult after;
        QEventLoop afterLoop;
        connect(&session, &MaximaSession::evaluationFinished, &afterLoop, [&](const MaximaEvalResult &r) {
            if (r.cellId == QStringLiteral("t3")) {
                after = r;
                afterLoop.quit();
            }
        });
        QTimer::singleShot(10000, &afterLoop, &QEventLoop::quit);
        session.evaluate(QStringLiteral("t3"), QStringLiteral("6 * 7"));
        afterLoop.exec();

        QVERIFY2(after.success, qPrintable(after.errorMessage));
        QCOMPARE(after.linear, QStringLiteral("42"));
        session.stop();
    }

    void testManualInterruptReleasesQueuedCells()
    {
        const QString maximaBin = QStandardPaths::findExecutable(QStringLiteral("maxima"));
        if (maximaBin.isEmpty()) {
            QSKIP("maxima binary not found in PATH");
        }

        MaximaSession session;
        session.setMaximaExecutable(maximaBin);
        QVERIFY(session.start());

        QList<MaximaEvalResult> results;
        QEventLoop loop;
        connect(&session, &MaximaSession::evaluationFinished, &loop, [&](const MaximaEvalResult &r) {
            results.append(r);
            if (results.size() >= 2) {
                loop.quit();
            }
        });
        QTimer::singleShot(10000, &loop, &QEventLoop::quit);
        QTimer::singleShot(150, &session, &MaximaSession::interrupt);

        session.evaluate(QStringLiteral("i1"), QStringLiteral("for i:1 step 0 do 1"));
        session.evaluate(QStringLiteral("i2"), QStringLiteral("1 + 1"));
        loop.exec();

        QTRY_COMPARE_WITH_TIMEOUT(results.size(), 2, 3000);
        QCOMPARE(results[0].cellId, QStringLiteral("i1"));
        QVERIFY(!results[0].success);
        QVERIFY(results[0].errorMessage.contains(QStringLiteral("interrupted"), Qt::CaseInsensitive));

        QCOMPARE(results[1].cellId, QStringLiteral("i2"));
        QVERIFY(!results[1].success);
        QVERIFY(results[1].errorMessage.contains(QStringLiteral("interrupted"), Qt::CaseInsensitive));
        QVERIFY(session.statusText().contains(QStringLiteral("Interrupted"), Qt::CaseInsensitive));
        QVERIFY(!session.isBusy());
        QTRY_VERIFY_WITH_TIMEOUT(session.isRunning(), 3000);
        session.stop();
    }

    void testWideRangePlotSamplingQuality()
    {
        const QString maximaBin = QStandardPaths::findExecutable(QStringLiteral("maxima"));
        if (maximaBin.isEmpty()) {
            QSKIP("maxima binary not found in PATH");
        }

        MaximaSession session;
        session.setMaximaExecutable(maximaBin);
        QVERIFY(session.start());

        auto evalAndWait = [&](const QString &cellId, const QString &expr) -> MaximaEvalResult {
            MaximaEvalResult captured;
            QEventLoop loop;
            auto conn = connect(&session, &MaximaSession::evaluationFinished, &loop, [&](const MaximaEvalResult &res) {
                if (res.cellId == cellId) {
                    captured = res;
                    loop.quit();
                }
            });
            QTimer::singleShot(15000, &loop, &QEventLoop::quit);
            session.evaluate(cellId, expr, false, 16);
            loop.exec();
            disconnect(conn);
            return captured;
        };

        // Wide x-range curve should have dense sampling rather than Maxima's coarse default (nticks=29 -> 117 pts, dx=8.62)
        const MaximaEvalResult rPlot = evalAndWait(QStringLiteral("p1"), QStringLiteral("plot2d(x^2, [x, 0, 1000])"));
        QVERIFY2(rPlot.success, qPrintable(rPlot.errorMessage));
        QVERIFY(!rPlot.capturedPlotScript.isEmpty());

        QList<double> xs;
        bool inData = false;
        for (const QString &rawLine : rPlot.capturedPlotScript.split(QLatin1Char('\n'))) {
            const QString line = rawLine.trimmed();
            if (!inData) {
                if (line.startsWith(QStringLiteral("plot "))) {
                    inData = true;
                }
                continue;
            }
            if (line == QStringLiteral("e") || line.isEmpty()) {
                break;
            }
            const QStringList cols = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
            if (cols.size() >= 2) {
                bool ok = false;
                const double x = cols.at(0).toDouble(&ok);
                if (ok) {
                    xs.append(x);
                }
            }
        }

        QVERIFY2(xs.size() >= 600,
                 qPrintable(QStringLiteral("Expected >= 600 sampled points over [0, 1000], got %1").arg(xs.size())));
        double maxDx = 0.0;
        for (int i = 1; i < xs.size(); ++i) {
            maxDx = qMax(maxDx, xs.at(i) - xs.at(i - 1));
        }
        QVERIFY2(maxDx <= 2.0,
                 qPrintable(QStringLiteral("Expected max dx <= 2.0 over [0, 1000], got %1").arg(maxDx)));

        // Explicit user set_plot_option([nticks, 50]) must persist and not be overwritten by eval wrapper
        const MaximaEvalResult rSet = evalAndWait(QStringLiteral("p2"), QStringLiteral("set_plot_option([nticks, 50])"));
        QVERIFY2(rSet.success, qPrintable(rSet.errorMessage));
        const MaximaEvalResult rGet = evalAndWait(QStringLiteral("p3"), QStringLiteral("get_plot_option(nticks)"));
        QVERIFY2(rGet.success, qPrintable(rGet.errorMessage));
        QCOMPARE(rGet.linear, QStringLiteral("[nticks,50]"));

        session.stop();
    }

    void testBatchPlaceholderResultParsing()
    {
        // 1. Pure parser unit test (success + error cases)
        const QString sep = QStringLiteral("@@SMAX_PH_TEST@@");
        const QStringList exprs = {QStringLiteral("a"), QStringLiteral("f(x)")};
        QHash<QString, QString> parsed;
        QString err;
        QVERIFY(MaximaSession::parseBatchEvalResult(
            QStringLiteral("\"@@SMAX_PH_TEST@@OK:3/2@@SMAX_PH_TEST@@OK:3/2*x^2+1\""),
            exprs, sep, &parsed, &err));
        QCOMPARE(parsed.value(QStringLiteral("a")), QStringLiteral("3/2"));
        QCOMPARE(parsed.value(QStringLiteral("f(x)")), QStringLiteral("3/2*x^2+1"));

        QVERIFY(!MaximaSession::parseBatchEvalResult(
            QStringLiteral("\"@@SMAX_PH_TEST@@OK:3/2@@SMAX_PH_TEST@@ERR:\\\"division by zero\\\"\""),
            exprs, sep, &parsed, &err));
        QVERIFY(err.contains(QStringLiteral("f(x)")));
        QVERIFY(err.contains(QStringLiteral("division by zero")));
        QVERIFY(parsed.isEmpty());
    }

    void testLivePlaceholderEvaluationPreservesLastResult()
    {
        const QString sep = QStringLiteral("@@SMAX_PH_TEST@@");
        const QString maximaBin = QStandardPaths::findExecutable(QStringLiteral("maxima"));
        if (maximaBin.isEmpty()) {
            QSKIP("maxima binary not found in PATH");
        }

        MaximaSession session;
        session.setMaximaExecutable(maximaBin);
        QVERIFY(session.start());

        auto evalAndWait = [&](const QString &cellId, const QString &expr, bool internal = false) -> MaximaEvalResult {
            MaximaEvalResult captured;
            QEventLoop loop;
            auto conn = connect(&session, &MaximaSession::evaluationFinished, &loop, [&](const MaximaEvalResult &res) {
                if (res.cellId == cellId) {
                    captured = res;
                    loop.quit();
                }
            });
            QTimer::singleShot(15000, &loop, &QEventLoop::quit);
            session.evaluate(cellId, expr, false, 16, {}, internal);
            loop.exec();
            disconnect(conn);
            return captured;
        };

        const MaximaEvalResult setup = evalAndWait(
            QStringLiteral("s1"), QStringLiteral("a: 3/2; f(x) := a*x^2 + 1; 42"));
        QVERIFY2(setup.success, qPrintable(setup.errorMessage));
        QCOMPARE(setup.linear, QStringLiteral("42"));

        const QStringList phList = {
            QStringLiteral("a"),
            QStringLiteral("f(x)"),
            QStringLiteral("diff(f(x), x)"),
        };
        const QString batchExpr = MaximaSession::buildBatchEvalExpression(phList, sep);
        const MaximaEvalResult batchRes = evalAndWait(QStringLiteral("plotph:p1"), batchExpr, true);
        QVERIFY2(batchRes.success, qPrintable(batchRes.errorMessage));
        QCOMPARE(batchRes.executionCount, 0);

        QHash<QString, QString> liveValues;
        QString parseErr;
        QVERIFY2(MaximaSession::parseBatchEvalResult(batchRes.linear, phList, sep, &liveValues, &parseErr),
                 qPrintable(parseErr));
        QCOMPARE(liveValues.value(QStringLiteral("a")), QStringLiteral("3/2"));
        QCOMPARE(liveValues.value(QStringLiteral("f(x)")), QStringLiteral("(3*x^2)/2+1"));
        QCOMPARE(liveValues.value(QStringLiteral("diff(f(x), x)")), QStringLiteral("3*x"));

        // Verify '%' was preserved as 42
        const MaximaEvalResult checkPct = evalAndWait(QStringLiteral("s2"), QStringLiteral("% + 8"));
        QVERIFY2(checkPct.success, qPrintable(checkPct.errorMessage));
        QCOMPARE(checkPct.linear, QStringLiteral("50"));
        QCOMPARE(checkPct.executionCount, 2);

        session.stop();
    }

    void testSessionPropertiesCancelQueuedAndStringViewMarker()
    {
        MaximaSession session;
        session.setFormatSymbols(false);
        QVERIFY(!session.formatSymbols());
        session.setFormatSymbols(true);
        QVERIFY(session.formatSymbols());
        session.setTimeoutMs(1234);
        QCOMPARE(session.timeoutMs(), 1234);

        // stop() when idle is a safe no-op
        QVERIFY(!session.isRunning());
        session.stop();
        QVERIFY(!session.isRunning());

        const QString text = QStringLiteral("before\nTOKEN\r\nafter");
        qsizetype contentStart = -1;
        QCOMPARE(MaximaSession::findLineAnchoredMarker(QStringView(text), QStringView(u"TOKEN"), 0, &contentStart),
                 qsizetype(7));
        QCOMPARE(contentStart, qsizetype(14));

        const QString endsWithoutNewline = QStringLiteral("TOKEN");
        qsizetype endStart = -1;
        QCOMPARE(MaximaSession::findLineAnchoredMarker(QStringView(endsWithoutNewline), QStringView(u"TOKEN"), 0, &endStart),
                 qsizetype(0));
        QCOMPARE(endStart, qsizetype(5));

        // Inline occurrences are not line anchors.
        QCOMPARE(MaximaSession::findLineAnchoredMarker(QStringView(QStringLiteral("beforeTOKEN\nafter")),
                                                       QStringView(u"TOKEN")),
                 qsizetype(-1));
        QCOMPARE(MaximaSession::findLineAnchoredMarker(QStringView(QStringLiteral("TOKEN trailing text")),
                                                       QStringView(u"TOKEN")),
                 qsizetype(-1));
        QCOMPARE(MaximaSession::findLineAnchoredMarker(QStringView(QStringLiteral("a\nTOKEN\nb")),
                                                       QStringView(u"")),
                 qsizetype(-1));

        const QByteArray bytes = "abc\nTOKEN\r\nnext";
        qsizetype lineEnd = -1;
        QCOMPARE(MaximaSession::findLineAnchoredMarker(QByteArrayView(bytes), QByteArrayView("TOKEN"), 0, &lineEnd),
                 qsizetype(4));
        QCOMPARE(lineEnd, qsizetype(11));

        // cancelQueuedCellEvaluations on an idle session is safe.
        session.cancelQueuedCellEvaluations(QStringLiteral("cell-1"));

        const QString maxima = QStandardPaths::findExecutable(QStringLiteral("maxima"));
        if (maxima.isEmpty()) {
            return;
        }
        session.setMaximaExecutable(maxima);
        QVERIFY(session.start());
        QTRY_VERIFY_WITH_TIMEOUT(session.isRunning(), 10000);
        QSignalSpy finished(&session, &MaximaSession::evaluationFinished);
        session.evaluate(QStringLiteral("cell-a"), QStringLiteral("1+1"));
        session.evaluate(QStringLiteral("cell-b"), QStringLiteral("2+2"));
        session.cancelQueuedCellEvaluations(QStringLiteral("cell-b"));
        QTRY_VERIFY_WITH_TIMEOUT(finished.size() >= 1, 15000);
        session.stop();
    }
};

QTEST_MAIN(TestMaximaSession)
#include "tst_maximasession.moc"
