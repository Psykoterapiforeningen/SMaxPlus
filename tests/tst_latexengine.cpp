#include "engine/LatexEngine.h"

#include <QColor>
#include <QDir>
#include <QFileInfo>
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
        QCOMPARE(root.entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(), 2);

        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 2, 30000);
        for (const auto &result : finished) {
            QVERIFY2(result.at(2).toString().isEmpty(), qPrintable(result.at(2).toString()));
        }
        QVERIFY(QFileInfo(first).size() > 0);
        QVERIFY(QFileInfo(second).size() > 0);
        QVERIFY(root.entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());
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
};

QTEST_MAIN(TestLatexEngine)
#include "tst_latexengine.moc"
