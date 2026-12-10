#include "engine/MaximaSession.h"

#include <QSignalSpy>
#include <QStandardPaths>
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

        // 4. Inline Maxima plot2d gnuplot capture
        const MaximaEvalResult rPlot = evalAndWait(QStringLiteral("c5"), QStringLiteral("plot2d(sin(u), [u, -3, 3])"));
        QVERIFY2(rPlot.success, qPrintable(rPlot.errorMessage));
        QVERIFY(!rPlot.capturedPlotScript.isEmpty());
        QVERIFY(rPlot.capturedPlotScript.contains(QStringLiteral("plot")));

        // 5. 2D text formats Maxima symbols while Linear keeps raw Maxima syntax
        const MaximaEvalResult rSym = evalAndWait(QStringLiteral("c6"), QStringLiteral("%pi / 2"));
        QVERIFY2(rSym.success, qPrintable(rSym.errorMessage));
        QCOMPARE(rSym.linear, QStringLiteral("%pi/2"));
        QVERIFY(rSym.pretty2D.contains(QStringLiteral("π")));
        QVERIFY(!rSym.pretty2D.contains(QStringLiteral("%pi")));

        // 6. Disabling symbol formatting leaves 2D text with raw Maxima symbols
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

        session.evaluate(QStringLiteral("f1"), QStringLiteral("1 + 1"));
        session.evaluate(QStringLiteral("f2"), QStringLiteral("2 + 2"));

        QCOMPARE(results.size(), 2);
        QCOMPARE(results[0].cellId, QStringLiteral("f1"));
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

        QCOMPARE(results.size(), 2);
        QCOMPARE(results[0].cellId, QStringLiteral("t1"));
        QVERIFY(!results[0].success);
        QVERIFY(results[0].errorMessage.contains(QStringLiteral("timed out"), Qt::CaseInsensitive));
        QVERIFY(!results[0].errorMessage.contains(QStringLiteral("interrupted"), Qt::CaseInsensitive));

        QCOMPARE(results[1].cellId, QStringLiteral("t2"));
        QVERIFY(!results[1].success);
        QVERIFY(results[1].errorMessage.contains(QStringLiteral("timed out"), Qt::CaseInsensitive));
        QVERIFY(session.statusText().contains(QStringLiteral("Timed out"), Qt::CaseInsensitive));
        QVERIFY(!session.isBusy());
        QVERIFY(session.isRunning());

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

        QCOMPARE(results.size(), 2);
        QCOMPARE(results[0].cellId, QStringLiteral("i1"));
        QVERIFY(!results[0].success);
        QVERIFY(results[0].errorMessage.contains(QStringLiteral("interrupted"), Qt::CaseInsensitive));

        QCOMPARE(results[1].cellId, QStringLiteral("i2"));
        QVERIFY(!results[1].success);
        QVERIFY(results[1].errorMessage.contains(QStringLiteral("interrupted"), Qt::CaseInsensitive));
        QVERIFY(session.statusText().contains(QStringLiteral("Interrupted"), Qt::CaseInsensitive));
        QVERIFY(!session.isBusy());
        QVERIFY(session.isRunning());
        session.stop();
    }
};

QTEST_MAIN(TestMaximaSession)
#include "tst_maximasession.moc"
