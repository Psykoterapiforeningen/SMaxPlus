#include "engine/LatexEngine.h"

#include <QColor>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

class TestLatexEngine : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testBareMathDetection()
    {
        QVERIFY(LatexEngine::isLikelyBareMath(QStringLiteral("\\int_0^{\\infty} e^{-x^2}\\,dx = \\frac{\\sqrt{\\pi}}{2}")));
        QVERIFY(LatexEngine::isLikelyBareMath(QStringLiteral("a^2 + b^2 = c^2")));
        QVERIFY(LatexEngine::isLikelyBareMath(QStringLiteral("\\begin{pmatrix} 1 & 2 \\\\ 3 & 4 \\end{pmatrix}")));
        QVERIFY(LatexEngine::isLikelyBareMath(QStringLiteral("\\begin{cases} x & x > 0 \\\\ 0 & x \\le 0 \\end{cases}")));

        QVERIFY(!LatexEngine::isLikelyBareMath(QString()));
        QVERIFY(!LatexEngine::isLikelyBareMath(QStringLiteral("For any $x \\in \\mathbb{R}$, we have $x^2 \\ge 0$.")));
        QVERIFY(!LatexEngine::isLikelyBareMath(QStringLiteral("\\[ x^2 + 1 \\]")));
        QVERIFY(!LatexEngine::isLikelyBareMath(QStringLiteral("\\begin{align} a &= b \\\\ c &= d \\end{align}")));
        QVERIFY(!LatexEngine::isLikelyBareMath(QStringLiteral("\\textbf{Theorem.} Every even integer greater than 2...")));
        QVERIFY(!LatexEngine::isLikelyBareMath(QStringLiteral("This is a plain prose sentence.")));
    }

    void testBuildDocument()
    {
        const QString doc1 = LatexEngine::buildDocument(
            QStringLiteral("\\frac{1}{2}"),
            QStringLiteral("\\newcommand{\\R}{\\mathbb{R}}"),
            QColor(QStringLiteral("#eff0f1")));
        QVERIFY(doc1.contains(QStringLiteral("\\usepackage{amsmath,amssymb,mathtools,xcolor}")));
        QVERIFY(doc1.contains(QStringLiteral("\\newcommand{\\R}{\\mathbb{R}}")));
        QVERIFY(doc1.contains(QStringLiteral("\\definecolor{smaxfg}{HTML}{EFF0F1}")));
        QVERIFY(doc1.contains(QStringLiteral("\\[\n\\frac{1}{2}\n\\]")));

        const QString doc2 = LatexEngine::buildDocument(
            QStringLiteral("Let $x \\in \\R$."),
            QString(),
            QColor(QStringLiteral("#232629")));
        QVERIFY(!doc2.contains(QStringLiteral("\\[\nLet")));
        QVERIFY(doc2.contains(QStringLiteral("Let $x \\in \\R$.")));
    }

    void testExtractLatexError()
    {
        const QString log = QStringLiteral(
            "This is pdfTeX, Version 3.141592653\n"
            "! Undefined control sequence.\n"
            "l.9 \\badcommand\n"
            "                {x}\n"
            "No pages of output.\n");
        const QString err = LatexEngine::extractLatexError(log, QString());
        QVERIFY(err.contains(QStringLiteral("Undefined control sequence.")));
        QVERIFY(err.contains(QStringLiteral("l.9 \\badcommand")));
    }

    void testStripMathDelimiters()
    {
        QCOMPARE(LatexEngine::stripMathDelimitersForFallback(QStringLiteral("$$x^2 + 1$$")), QStringLiteral("x^2 + 1"));
        QCOMPARE(LatexEngine::stripMathDelimitersForFallback(QStringLiteral("\\[x^2 + 1\\]")), QStringLiteral("x^2 + 1"));
        QCOMPARE(LatexEngine::stripMathDelimitersForFallback(QStringLiteral("$x^2 + 1$")), QStringLiteral("x^2 + 1"));
        QCOMPARE(LatexEngine::stripMathDelimitersForFallback(QStringLiteral("\\(x^2 + 1\\)")), QStringLiteral("x^2 + 1"));
    }

    void testLiveRenderSync()
    {
        const QString pdflatex = QStandardPaths::findExecutable(QStringLiteral("pdflatex"));
        const QString dvisvgm = QStandardPaths::findExecutable(QStringLiteral("dvisvgm"));
        if (pdflatex.isEmpty() || dvisvgm.isEmpty()) {
            QSKIP("pdflatex or dvisvgm not found in PATH");
        }

        LatexEngine engine;
        engine.setPdflatexExecutable(pdflatex);
        engine.setDvisvgmExecutable(dvisvgm);

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString svgPath = dir.filePath(QStringLiteral("out.svg"));
        const QString doc = LatexEngine::buildDocument(
            QStringLiteral("\\int_0^{\\infty} e^{-x^2}\\,dx = \\frac{\\sqrt{\\pi}}{2}"),
            QString(),
            QColor(QStringLiteral("#232629")));

        QString err;
        QVERIFY2(engine.renderSync(doc, dir.path(), svgPath, &err), qPrintable(err));
        QVERIFY(QFileInfo::exists(svgPath));
        QVERIFY(QFileInfo(svgPath).size() > 100);
    }

    void testTimeoutAndCancelProcessCleanup()
    {
#ifdef Q_OS_WIN
        QSKIP("POSIX shell helper script test is Unix-only");
#else
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        const QString hangScript = dir.filePath(QStringLiteral("hang.sh"));
        {
            QFile f(hangScript);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write("#!/bin/sh\nsleep 10\n");
            f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        }

        // 1. Async timeout kills & reaps without blocking ~QProcess
        {
            LatexEngine engine;
            engine.setPdflatexExecutable(hangScript);
            engine.setDvisvgmExecutable(hangScript);
            engine.setTimeouts(150, 150);

            QSignalSpy spy(&engine, &LatexEngine::renderFinished);
            QElapsedTimer elapsed;
            elapsed.start();
            engine.renderAsync(QStringLiteral("t1"), QStringLiteral("x"), dir.path(), dir.filePath(QStringLiteral("t1.svg")));
            QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 3000);
            QCOMPARE(spy.at(0).at(2).toString(), QStringLiteral("pdflatex timed out."));
            // Process events to allow deleteLater() reaping and verify it never blocks
            QTest::qWait(100);
            QVERIFY(elapsed.elapsed() < 3000);
        }

        // 2. Sync timeout reaps killed process promptly
        {
            LatexEngine engine;
            engine.setPdflatexExecutable(hangScript);
            engine.setDvisvgmExecutable(hangScript);
            engine.setTimeouts(150, 150);

            QString err;
            QElapsedTimer elapsed;
            elapsed.start();
            QVERIFY(!engine.renderSync(QStringLiteral("x"), dir.path(), dir.filePath(QStringLiteral("sync.svg")), &err));
            QCOMPARE(err, QStringLiteral("pdflatex timed out."));
            QVERIFY(elapsed.elapsed() < 3000);
        }

        // 3. cancelAll() and destruction with running jobs complete promptly without emitting
        {
            int signalCount = 0;
            QElapsedTimer elapsed;
            elapsed.start();
            {
                LatexEngine engine;
                engine.setPdflatexExecutable(hangScript);
                engine.setDvisvgmExecutable(hangScript);
                engine.setTimeouts(10000, 10000);
                QObject::connect(&engine, &LatexEngine::renderFinished, [&signalCount]() {
                    ++signalCount;
                });
                engine.renderAsync(QStringLiteral("c1"), QStringLiteral("x"), dir.path(), dir.filePath(QStringLiteral("c1.svg")));
                engine.renderAsync(QStringLiteral("c2"), QStringLiteral("x"), dir.path(), dir.filePath(QStringLiteral("c2.svg")));
                engine.cancelAll();
            }
            QVERIFY(elapsed.elapsed() < 3000);
            QCOMPARE(signalCount, 0);
        }
#endif
    }
};

QTEST_MAIN(TestLatexEngine)
#include "tst_latexengine.moc"
