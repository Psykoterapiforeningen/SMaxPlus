#include "app/AppSettings.h"
#include "app/NotebookDocument.h"
#include "engine/LatexEngine.h"

#include <QColor>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

class TestLatexEngine : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
    }

    void testBareMathDetection()
    {
        QVERIFY(LatexEngine::isLikelyBareMath(QStringLiteral("\\int_0^{\\infty} e^{-x^2}\\,dx = \\frac{\\sqrt{\\pi}}{2}")));
        QVERIFY(LatexEngine::isLikelyBareMath(QStringLiteral("a^2 + b^2 = c^2")));
        QVERIFY(LatexEngine::isLikelyBareMath(QStringLiteral("\\begin{pmatrix} 1 & 2 \\\\ 3 & 4 \\end{pmatrix}")));
        QVERIFY(LatexEngine::isLikelyBareMath(QStringLiteral("\\begin{cases} x & x > 0 \\\\ 0 & x \\le 0 \\end{cases}")));
        QVERIFY(LatexEngine::isLikelyBareMath(QStringLiteral("\\begin{cases} x & x > 0 \\\\[6pt] 0 & x \\le 0 \\end{cases}")));
        QVERIFY(LatexEngine::isLikelyBareMath(QStringLiteral("1/2")));
        QVERIFY(LatexEngine::isLikelyBareMath(QStringLiteral("x/y")));
        QVERIFY(LatexEngine::isLikelyBareMath(QStringLiteral("sin(x)/cos(x)")));
        QVERIFY(LatexEngine::isLikelyBareMath(QStringLiteral("x = \\text{cost in \\$} + 1")));
        QVERIFY(LatexEngine::isLikelyBareMath(QStringLiteral("% \\section{Heading} with $x$\nx^2 + 1")));

        QVERIFY(!LatexEngine::isLikelyBareMath(QString()));
        QVERIFY(!LatexEngine::isLikelyBareMath(QStringLiteral("% just a comment")));
        QVERIFY(!LatexEngine::isLikelyBareMath(QStringLiteral("For any $x \\in \\mathbb{R}$, we have $x^2 \\ge 0$.")));
        QVERIFY(!LatexEngine::isLikelyBareMath(QStringLiteral("\\[ x^2 + 1 \\]")));
        QVERIFY(!LatexEngine::isLikelyBareMath(QStringLiteral("\\begin{align} a &= b \\\\ c &= d \\end{align}")));
        QVERIFY(!LatexEngine::isLikelyBareMath(QStringLiteral("\\textbf{Theorem.} Every even integer greater than 2...")));
        QVERIFY(!LatexEngine::isLikelyBareMath(QStringLiteral("\\texttt{my_func} returns a value.")));
        QVERIFY(!LatexEngine::isLikelyBareMath(QStringLiteral("\\underline{Important} note here.")));
        QVERIFY(!LatexEngine::isLikelyBareMath(QStringLiteral("This is a plain prose sentence.")));
        QVERIFY(!LatexEngine::isLikelyBareMath(QStringLiteral("This is a plain prose sentence. % a + b = c")));
        QVERIFY(!LatexEngine::isLikelyBareMath(QStringLiteral("The price is \\$5 today.")));
        QVERIFY(!LatexEngine::isLikelyBareMath(QStringLiteral("Save 50\\% on all items.")));
        QVERIFY(!LatexEngine::isLikelyBareMath(QStringLiteral("Input/output handling in this notebook.")));
        QVERIFY(!LatexEngine::isLikelyBareMath(QStringLiteral("Use true/false values here.")));
        QVERIFY(!LatexEngine::isLikelyBareMath(QStringLiteral("See https://example.com/docs for details.")));
        QVERIFY(!LatexEngine::isLikelyBareMath(QStringLiteral("Date 2026/04/10 is the deadline.")));
    }

    void testBuildDocument()
    {
        const QString doc1 = LatexEngine::buildDocument(
            QStringLiteral("\\frac{1}{2}"),
            QStringLiteral("\\newcommand{\\R}{\\mathbb{R}}"),
            QColor(QStringLiteral("#eff0f1")));
        QVERIFY(doc1.contains(QStringLiteral("\\usepackage{amsmath,amssymb,mathtools}")));
        QVERIFY(doc1.contains(QStringLiteral("\\usepackage{xcolor}")));
        QVERIFY(doc1.contains(QStringLiteral("\\newcommand{\\R}{\\mathbb{R}}")));
        QVERIFY(doc1.contains(QStringLiteral("\\definecolor{smaxfg}{HTML}{EFF0F1}")));
        QVERIFY(doc1.contains(QStringLiteral("\\[\n\\frac{1}{2}\n\\]")));
        QVERIFY(doc1.indexOf(QStringLiteral("\\usepackage{xcolor}"))
                < doc1.indexOf(QStringLiteral("\\newcommand{\\R}{\\mathbb{R}}")));

        const QString doc2 = LatexEngine::buildDocument(
            QStringLiteral("Let $x \\in \\R$."),
            QString(),
            QColor(QStringLiteral("#232629")));
        QVERIFY(!doc2.contains(QStringLiteral("\\[\nLet")));
        QVERIFY(doc2.contains(QStringLiteral("Let $x \\in \\R$.")));

        // User preamble configuring xcolor with options must not be preceded by \usepackage{xcolor}.
        const QString doc3 = LatexEngine::buildDocument(
            QStringLiteral("\\textcolor{RoyalBlue}{x^2}"),
            QStringLiteral("\\usepackage[dvipsnames]{xcolor}"),
            QColor(QStringLiteral("#232629")));
        const qsizetype userXcolorPos = doc3.indexOf(QStringLiteral("\\usepackage[dvipsnames]{xcolor}"));
        const qsizetype plainXcolorPos = doc3.indexOf(QStringLiteral("\\usepackage{xcolor}"));
        QVERIFY(userXcolorPos >= 0);
        QVERIFY(plainXcolorPos > userXcolorPos);

        // PassOptionsToPackage also defers \usepackage{xcolor} until after the preamble.
        const QString doc4 = LatexEngine::buildDocument(
            QStringLiteral("x^2"),
            QStringLiteral("\\PassOptionsToPackage{svgnames}{xcolor}"),
            QColor(QStringLiteral("#232629")));
        const qsizetype passOptPos = doc4.indexOf(QStringLiteral("\\PassOptionsToPackage{svgnames}{xcolor}"));
        const qsizetype plainXcolorPos4 = doc4.indexOf(QStringLiteral("\\usepackage{xcolor}"));
        QVERIFY(passOptPos >= 0);
        QVERIFY(plainXcolorPos4 > passOptPos);
    }

    void testSanitizeJobNameAndPdflatexArgs()
    {
        const QStringList ids = {
            QStringLiteral("cell:1"),
            QStringLiteral("cell/1"),
            QStringLiteral("cell_1"),
            QStringLiteral("cell#1"),
            QStringLiteral("cell 1"),
            QStringLiteral("cell.1"),
            QStringLiteral(""),
        };
        QSet<QString> seen;
        const QRegularExpression asciiSafeRe(QStringLiteral("^[A-Za-z0-9_-]+$"));
        for (const QString &id : ids) {
            const QString jobName = LatexEngine::sanitizeJobName(id);
            QVERIFY2(asciiSafeRe.match(jobName).hasMatch(), qPrintable(jobName));
            QVERIFY2(!seen.contains(jobName), qPrintable(QStringLiteral("Collision for %1 -> %2").arg(id, jobName)));
            seen.insert(jobName);
        }

        const QString sampleJob = LatexEngine::sanitizeJobName(QStringLiteral("cell-1#2"));
        const QStringList args = LatexEngine::pdflatexArguments(sampleJob);
        QVERIFY(args.contains(QStringLiteral("-output-directory=.")));
        QVERIFY(args.contains(QStringLiteral("-jobname=%1").arg(sampleJob)));
        QCOMPARE(args.last(), sampleJob + QStringLiteral(".tex"));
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

    void testConcurrentRenderLimitAndQueuedReplacement()
    {
        const auto pdflatex = QStandardPaths::findExecutable(QStringLiteral("pdflatex"));
        const auto dvisvgm = QStandardPaths::findExecutable(QStringLiteral("dvisvgm"));
        if (pdflatex.isEmpty() || dvisvgm.isEmpty()) {
            QSKIP("pdflatex or dvisvgm binary not found in PATH");
        }
        QTemporaryDir work;
        QVERIFY(work.isValid());
        LatexEngine engine;
        engine.setPdflatexExecutable(pdflatex);
        engine.setDvisvgmExecutable(dvisvgm);
        QSignalSpy finished(&engine, &LatexEngine::renderFinished);
        const auto tex = LatexEngine::buildDocument(QStringLiteral("x^2"), {}, Qt::black);

        for (const auto &id : {QStringLiteral("first"), QStringLiteral("second"), QStringLiteral("third")}) {
            engine.renderAsync(id, tex, work.path(), work.filePath(id + QStringLiteral(".svg")));
        }
        const auto replacement = work.filePath(QStringLiteral("replacement.svg"));
        engine.renderAsync(QStringLiteral("third"), tex, work.path(), replacement);
        QCOMPARE(engine.findChildren<QProcess *>().size(), 2);

        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 3, 30000);
        for (const auto &result : finished) {
            QVERIFY2(result.at(2).toString().isEmpty(), qPrintable(result.at(2).toString()));
        }
        QVERIFY(QFileInfo(replacement).size() > 0);
        QVERIFY(!QFileInfo::exists(work.filePath(QStringLiteral("third.svg"))));
    }

    void testConcurrentJobsUseSeparateDirectories()
    {
        const QString pdflatex = QStandardPaths::findExecutable(QStringLiteral("pdflatex"));
        const QString dvisvgm = QStandardPaths::findExecutable(QStringLiteral("dvisvgm"));
        if (pdflatex.isEmpty() || dvisvgm.isEmpty()) {
            QSKIP("pdflatex or dvisvgm not found in PATH");
        }

        LatexEngine engine;
        engine.setPdflatexExecutable(pdflatex);
        engine.setDvisvgmExecutable(dvisvgm);
        QTemporaryDir work;
        QVERIFY(work.isValid());
        const QDir root(work.path());
        const QString first = root.filePath(QStringLiteral("first.svg"));
        const QString second = root.filePath(QStringLiteral("second.svg"));
        const auto tex = LatexEngine::buildDocument(QStringLiteral("x^2"), {}, Qt::black);

        QSignalSpy finished(&engine, &LatexEngine::renderFinished);
        engine.renderAsync(QStringLiteral("first"), tex, work.path(), first);
        engine.renderAsync(QStringLiteral("second"), tex, work.path(), second);
        QCOMPARE(root.entryList({QStringLiteral("latex_*.tex")}, QDir::Files).size(), 2);

        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 2, 30000);
        for (const auto &result : finished) {
            QVERIFY2(result.at(2).toString().isEmpty(), qPrintable(result.at(2).toString()));
        }
        QVERIFY(QFileInfo(first).size() > 0);
        QVERIFY(QFileInfo(second).size() > 0);
        QVERIFY(root.entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());
    }

    void testLiveRenderSyncSpecialPathAndCleanup()
    {
        const QString pdflatex = QStandardPaths::findExecutable(QStringLiteral("pdflatex"));
        const QString dvisvgm = QStandardPaths::findExecutable(QStringLiteral("dvisvgm"));
        if (pdflatex.isEmpty() || dvisvgm.isEmpty()) {
            QSKIP("pdflatex or dvisvgm not found in PATH");
        }

        LatexEngine engine;
        engine.setPdflatexExecutable(pdflatex);
        engine.setDvisvgmExecutable(dvisvgm);

        QTemporaryDir baseDir;
        QVERIFY(baseDir.isValid());
        // Simulate Windows 8.3 ~1 temp path + spaces + TeX-active characters (%, #, $).
        const QString specialWorkDir = baseDir.filePath(QStringLiteral("JOHNDO~1 space % # $ dir"));
        QVERIFY(QDir().mkpath(specialWorkDir));

        const QString svgPath = QDir(specialWorkDir).filePath(QStringLiteral("out.svg"));
        const QString doc = LatexEngine::buildDocument(
            QStringLiteral("\\textcolor{RoyalBlue}{\\int_0^{\\infty} e^{-x^2}\\,dx = \\frac{\\sqrt{\\pi}}{2}}"),
            QStringLiteral("\\usepackage[dvipsnames]{xcolor}"),
            QColor(QStringLiteral("#232629")));

        QString err;
        QVERIFY2(engine.renderSync(doc, specialWorkDir, svgPath, &err), qPrintable(err));
        QVERIFY(QFileInfo::exists(svgPath));
        QVERIFY(QFileInfo(svgPath).size() > 100);

        // Verify intermediate .tex/.dvi/.aux/.log files were cleaned up.
        const QStringList leftover = QDir(specialWorkDir).entryList(
            {QStringLiteral("*.tex"), QStringLiteral("*.dvi"), QStringLiteral("*.aux"), QStringLiteral("*.log")},
            QDir::Files);
        QVERIFY2(leftover.isEmpty(), qPrintable(leftover.join(QStringLiteral(", "))));
    }

    void testLiveRenderAsyncCancelAndCleanup()
    {
        const QString pdflatex = QStandardPaths::findExecutable(QStringLiteral("pdflatex"));
        const QString dvisvgm = QStandardPaths::findExecutable(QStringLiteral("dvisvgm"));
        if (pdflatex.isEmpty() || dvisvgm.isEmpty()) {
            QSKIP("pdflatex or dvisvgm not found in PATH");
        }

        LatexEngine engine;
        engine.setPdflatexExecutable(pdflatex);
        engine.setDvisvgmExecutable(dvisvgm);

        QTemporaryDir baseDir;
        QVERIFY(baseDir.isValid());
        const QString specialWorkDir = baseDir.filePath(QStringLiteral("USER~1 async dir"));
        QVERIFY(QDir().mkpath(specialWorkDir));

        const QString svgPath = QDir(specialWorkDir).filePath(QStringLiteral("async_out.svg"));
        const QString doc = LatexEngine::buildDocument(
            QStringLiteral("a^2 + b^2 = c^2"),
            QString(),
            QColor(QStringLiteral("#232629")));

        QSignalSpy spy(&engine, &LatexEngine::renderFinished);
        engine.renderAsync(QStringLiteral("req:1#1"), doc, specialWorkDir, svgPath);
        QVERIFY(spy.wait(20000));
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toString(), QStringLiteral("req:1#1"));
        QCOMPARE(spy.at(0).at(2).toString(), QString());
        QVERIFY(QFileInfo::exists(svgPath));

        const QStringList leftover = QDir(specialWorkDir).entryList(
            {QStringLiteral("*.tex"), QStringLiteral("*.dvi"), QStringLiteral("*.aux"), QStringLiteral("*.log")},
            QDir::Files);
        QVERIFY2(leftover.isEmpty(), qPrintable(leftover.join(QStringLiteral(", "))));

        // Now start a job and cancel it immediately; no renderFinished signal and no leftovers.
        spy.clear();
        const QString cancelSvgPath = QDir(specialWorkDir).filePath(QStringLiteral("cancelled.svg"));
        engine.renderAsync(QStringLiteral("req:cancel#2"), doc, specialWorkDir, cancelSvgPath);
        engine.cancelJob(QStringLiteral("req:cancel#2"));
        QTest::qWait(200);
        QCOMPARE(spy.count(), 0);

        const QStringList leftoverAfterCancel = QDir(specialWorkDir).entryList(
            {QStringLiteral("*.tex"), QStringLiteral("*.dvi"), QStringLiteral("*.aux"), QStringLiteral("*.log")},
            QDir::Files);
        QVERIFY2(leftoverAfterCancel.isEmpty(), qPrintable(leftoverAfterCancel.join(QStringLiteral(", "))));
    }

    void testNotebookDocumentCancelsStaleLatexCallbacks()
    {
        const QString pdflatex = QStandardPaths::findExecutable(QStringLiteral("pdflatex"));
        const QString dvisvgm = QStandardPaths::findExecutable(QStringLiteral("dvisvgm"));
        if (pdflatex.isEmpty() || dvisvgm.isEmpty()) {
            QSKIP("pdflatex or dvisvgm not found in PATH");
        }

        AppSettings settings;
        settings.setPdflatexPath(pdflatex);
        settings.setDvisvgmPath(dvisvgm);
        settings.setUsePdflatex(true);

        NotebookDocument doc(&settings);
        const QString cellId = doc.addLatexCell();
        const int row = doc.cellModel()->indexOfId(cellId);
        QVERIFY(row >= 0);
        doc.cellModel()->updateInput(row, QStringLiteral("x^2 + y^2 = z^2"));

        // Case 1: Start pdflatex render, then immediately clear cell input and re-render.
        doc.renderLatexCell(row, true);
        QVERIFY(doc.cellModel()->cellAt(row)->latexBusy);

        doc.cellModel()->updateInput(row, QString());
        doc.renderLatexCell(row, true);
        QVERIFY(!doc.cellModel()->cellAt(row)->latexBusy);
        QVERIFY(doc.cellModel()->cellAt(row)->latexSvgPath.isEmpty());

        // Wait long enough that an uncancelled pdflatex job would have finished.
        QTest::qWait(800);
        QVERIFY(!doc.cellModel()->cellAt(row)->latexBusy);
        QVERIFY(doc.cellModel()->cellAt(row)->latexSvgPath.isEmpty());
        QVERIFY(doc.cellModel()->cellAt(row)->latexError.isEmpty());

        // Case 2: Start pdflatex render, then immediately switch off pdflatex and re-render.
        doc.cellModel()->updateInput(row, QStringLiteral("\\frac{1}{2}"));
        doc.renderLatexCell(row, true);
        QVERIFY(doc.cellModel()->cellAt(row)->latexBusy);

        settings.setUsePdflatex(false);
        doc.renderLatexCell(row, true);
        QVERIFY(doc.cellModel()->cellAt(row)->latexFallback);
        QVERIFY(!doc.cellModel()->cellAt(row)->latexBusy);
        QVERIFY(doc.cellModel()->cellAt(row)->latexSvgPath.isEmpty());

        QTest::qWait(800);
        QVERIFY(doc.cellModel()->cellAt(row)->latexFallback);
        QVERIFY(!doc.cellModel()->cellAt(row)->latexBusy);
        QVERIFY(doc.cellModel()->cellAt(row)->latexSvgPath.isEmpty());
        QVERIFY(doc.cellModel()->cellAt(row)->latexError.isEmpty());

        // Case 3: Start pdflatex render, then immediately delete the cell.
        settings.setUsePdflatex(true);
        QSignalSpy updatedSpy(&doc, &NotebookDocument::latexUpdated);
        doc.renderLatexCell(row, true);
        QVERIFY(doc.cellModel()->cellAt(row)->latexBusy);
        doc.removeCellDirect(row);
        QCOMPARE(doc.cellModel()->indexOfId(cellId), -1);

        QTest::qWait(800);
        QCOMPARE(updatedSpy.count(), 0);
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

    void testAvailabilityTimeoutsAndMissingToolErrors()
    {
        LatexEngine engine;
        QVERIFY(!engine.isAvailable());
        engine.setPdflatexExecutable(QStringLiteral("/nonexistent/pdflatex"));
        QVERIFY(!engine.isAvailable());
        engine.setDvisvgmExecutable(QStringLiteral("/nonexistent/dvisvgm"));
        QVERIFY(engine.isAvailable());
        engine.setTimeouts(1000, 1000);

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QString error;
        QVERIFY(!engine.renderSync(QStringLiteral("\\documentclass{article}\\begin{document}x\\end{document}"),
                                   dir.path(), dir.filePath(QStringLiteral("out.svg")), &error));
        QVERIFY(!error.isEmpty());
        QVERIFY2(error.contains(QStringLiteral("Failed to run pdflatex")), qPrintable(error));
        QVERIFY2(!error.contains(QStringLiteral("timed out"), Qt::CaseInsensitive), qPrintable(error));

        QSignalSpy finished(&engine, &LatexEngine::renderFinished);
        engine.renderAsync(QStringLiteral("missing-tool"),
                           QStringLiteral("x"),
                           dir.path(),
                           dir.filePath(QStringLiteral("missing.svg")));
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first().at(0).toString(), QStringLiteral("missing-tool"));
        QCOMPARE(finished.first().at(1).toString(), QString());
        QVERIFY(!finished.first().at(2).toString().isEmpty());

        // extractLatexError falls back to stderr and then to a generic message.
        const QString stderrOnly = LatexEngine::extractLatexError(
            QString(), QStringLiteral("some stderr detail\nsecond line"));
        QVERIFY(stderrOnly.contains(QStringLiteral("some stderr detail")));
        QVERIFY(LatexEngine::extractLatexError(QString(), QString()).contains(QStringLiteral("failed")));
    }

    void testCancelJobDequeuesAndStartsPendingAndDestructorCleansUp()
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

        const QString failFastScript = dir.filePath(QStringLiteral("fail_fast.sh"));
        {
            QFile f(failFastScript);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write("#!/bin/sh\necho '! fail fast'\nexit 1\n");
            f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        }

        // cancelJob() on an active job must promote a queued job; cancelJob() on a queued job removes it.
        {
            LatexEngine engine;
            engine.setPdflatexExecutable(hangScript);
            engine.setDvisvgmExecutable(hangScript);
            engine.setTimeouts(10000, 10000);

            QSignalSpy finished(&engine, &LatexEngine::renderFinished);
            engine.renderAsync(QStringLiteral("j1"), QStringLiteral("x"), dir.path(), dir.filePath(QStringLiteral("j1.svg")));
            engine.renderAsync(QStringLiteral("j2"), QStringLiteral("x"), dir.path(), dir.filePath(QStringLiteral("j2.svg")));
            // j3 and j4 are queued (kMaxActiveJobs == 2).
            engine.renderAsync(QStringLiteral("j3"), QStringLiteral("x"), dir.path(), dir.filePath(QStringLiteral("j3.svg")));
            engine.setPdflatexExecutable(failFastScript);
            engine.renderAsync(QStringLiteral("j4"), QStringLiteral("x"), dir.path(), dir.filePath(QStringLiteral("j4.svg")));

            // Cancel queued j3 and active j1; j4 should now start and finish quickly.
            engine.cancelJob(QStringLiteral("j3"));
            engine.cancelJob(QStringLiteral("j1"));

            QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 3000);
            QCOMPARE(finished.at(0).at(0).toString(), QStringLiteral("j4"));
        }

        // Destructor must clean up intermediate .tex files for active jobs.
        QVERIFY2(QDir(dir.path(), QStringLiteral("*.tex")).entryList(QDir::Files).isEmpty(),
                 "Expected ~LatexEngine() to clean up all intermediate .tex files");
#endif
    }
};

QTEST_MAIN(TestLatexEngine)
#include "tst_latexengine.moc"
