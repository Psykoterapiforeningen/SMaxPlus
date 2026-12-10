#include "math/LatexParser.h"
#include "math/MathFormulaItem.h"
#include "math/MathFormulaRenderer.h"

#include <QPainter>

#include <QtTest>

class TestLatexParser : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testFractionOverAndFrac()
    {
        auto r1 = LatexParser::parse(QStringLiteral("{{x^2 + 1}\\over{x - 1}}"));
        QVERIFY(r1.ok);
        QCOMPARE(r1.unknownCommandCount, 0);
        QVERIFY(r1.root != nullptr);
        QCOMPARE(r1.root->kind, MathAst::NodeKind::Fraction);
        QVERIFY(r1.root->primary != nullptr);
        QVERIFY(r1.root->secondary != nullptr);

        auto r2 = LatexParser::parse(QStringLiteral("\\frac{\\sqrt{b^2-4ac}}{2a}"));
        QVERIFY(r2.ok);
        QCOMPARE(r2.unknownCommandCount, 0);
        QCOMPARE(r2.root->kind, MathAst::NodeKind::Fraction);
        QCOMPARE(r2.root->primary->kind, MathAst::NodeKind::Sqrt);
    }

    void testMaximaMatrixPreprocessing()
    {
        const QString maximaTex = QStringLiteral(
            "\\ifx\\endpmatrix\\undefined\\pmatrix{\\else\\begin{pmatrix}\\fi "
            "1&2\\cr 3&4\\cr "
            "\\ifx\\endpmatrix\\undefined}\\else\\end{pmatrix}\\fi");
        auto res = LatexParser::parse(maximaTex);
        QVERIFY(res.ok);
        QCOMPARE(res.unknownCommandCount, 0);
        QCOMPARE(res.root->kind, MathAst::NodeKind::Matrix);
        QCOMPARE(res.root->matrixRows.size(), 2);
        QCOMPARE(res.root->matrixRows.at(0).size(), 2);
        QCOMPARE(res.root->matrixRows.at(1).size(), 2);
        QCOMPARE(res.root->leftDelim, QStringLiteral("("));
        QCOMPARE(res.root->rightDelim, QStringLiteral(")"));
    }

    void testBigOpsAndGreek()
    {
        auto res = LatexParser::parse(QStringLiteral("\\int_0^{\\infty} e^{-\\alpha x} dx"));
        QVERIFY(res.ok);
        QCOMPARE(res.unknownCommandCount, 0);
        QCOMPARE(res.root->kind, MathAst::NodeKind::Row);
        QVERIFY(!res.root->children.isEmpty());
        QCOMPARE(res.root->children.first()->kind, MathAst::NodeKind::BigOp);
        QCOMPARE(res.root->children.first()->text, QStringLiteral("∫"));
        QVERIFY(res.root->children.first()->secondary != nullptr);
        QVERIFY(res.root->children.first()->tertiary != nullptr);
    }

    void testUnknownCommandFlagged()
    {
        auto res = LatexParser::parse(QStringLiteral("\\weirdmacro{x}"));
        QVERIFY(res.ok);
        QCOMPARE(res.unknownCommandCount, 1);
    }

    void testHandwrittenLatexExtensions()
    {
        // $...$ stripping, \text{}, \mathbb{}, \vec{}, \binom{}, aligned
        auto r1 = LatexParser::parse(QStringLiteral("$x \\in \\mathbb{R},\\ \\text{for all } n$"));
        QVERIFY(r1.ok);
        QCOMPARE(r1.unknownCommandCount, 0);

        auto r2 = LatexParser::parse(QStringLiteral("\\binom{n}{k} + \\vec{v} + \\hat{x} + \\bar{y}"));
        QVERIFY(r2.ok);
        QCOMPARE(r2.unknownCommandCount, 0);

        auto r3 = LatexParser::parse(QStringLiteral("\\begin{align*} a &= b \\\\ c &= d \\end{align*}"));
        QVERIFY(r3.ok);
        QCOMPARE(r3.unknownCommandCount, 0);
        QCOMPARE(r3.root->kind, MathAst::NodeKind::Matrix);
        QCOMPARE(r3.root->matrixRows.size(), 2);
    }

    void testPreparedLayoutCanBeRepainted()
    {
        const QString latex = QStringLiteral(
            "\\left[\\begin{pmatrix}\\sqrt[3]{x_2}&\\frac{1}{2}\\cr "
            "\\pi&\\sum_{a}^{b}\\cr\\end{pmatrix}\\right]");
        auto parsed = LatexParser::parse(latex);
        QVERIFY(parsed.ok);
        auto layout = MathFormulaRenderer::prepareLayout(parsed, 18.0);
        QCOMPARE(layout.size(), MathFormulaRenderer::layoutSize(parsed, 18.0));
        QVERIFY(MathFormulaRenderer::prepareLayout(parsed, 32.0).size().width() > layout.size().width());

        // The layout owns its paint data even after the parsed expression is discarded.
        parsed.root.reset();
        const auto paint = [&layout](const QColor &color) {
            QImage canvas(layout.size().toSize(), QImage::Format_ARGB32_Premultiplied);
            canvas.fill(Qt::transparent);
            QPainter painter(&canvas);
            MathFormulaRenderer::paint(&painter, layout, color);
            painter.end();
            return canvas;
        };

        const QImage red = paint(Qt::red);
        const QImage blue = paint(Qt::blue);
        QCOMPARE(paint(Qt::red), red);
        QVERIFY(red != blue);
        bool hasInk = false;
        for (int y = 0; y < red.height(); ++y) {
            for (int x = 0; x < red.width(); ++x) {
                const QColor warm = red.pixelColor(x, y);
                const QColor cool = blue.pixelColor(x, y);
                QCOMPARE(warm.alpha(), cool.alpha());
                if (warm.alpha() != 0) {
                    hasInk = true;
                    QCOMPARE(warm.red(), 255);
                    QCOMPARE(cool.blue(), 255);
                }
            }
        }
        QVERIFY(hasInk);
    }

    void testFormulaItemRelayoutKeepsParserStatus()
    {
        MathFormulaItem item;
        item.setLatex(QStringLiteral("\\unknown{\\sqrt{x}}"));
        QVERIFY(item.fallbackRecommended());
        const auto oldWidth = item.implicitWidth();
        QSignalSpy latexChanged(&item, &MathFormulaItem::latexChanged);
        item.setFontSize(28.0);
        QVERIFY(item.fallbackRecommended());
        QVERIFY(item.implicitWidth() > oldWidth);
        QCOMPARE(latexChanged.count(), 0);
    }

    void testUprightPiAndNonGreekSymbols()
    {
        auto rPi = LatexParser::parse(QStringLiteral("\\pi"));
        QVERIFY(rPi.ok);
        QCOMPARE(rPi.root->kind, MathAst::NodeKind::Text);
        QCOMPARE(rPi.root->text, QStringLiteral("π"));
        QCOMPARE(rPi.root->italic, false);

        auto rInf = LatexParser::parse(QStringLiteral("\\infty"));
        QVERIFY(rInf.ok);
        QCOMPARE(rInf.root->kind, MathAst::NodeKind::Text);
        QCOMPARE(rInf.root->text, QStringLiteral("∞"));
        QCOMPARE(rInf.root->italic, false);

        auto rPartial = LatexParser::parse(QStringLiteral("\\partial"));
        QVERIFY(rPartial.ok);
        QCOMPARE(rPartial.root->kind, MathAst::NodeKind::Text);
        QCOMPARE(rPartial.root->text, QStringLiteral("∂"));
        QCOMPARE(rPartial.root->italic, false);

        auto rAlpha = LatexParser::parse(QStringLiteral("\\alpha"));
        QVERIFY(rAlpha.ok);
        QCOMPARE(rAlpha.root->kind, MathAst::NodeKind::Text);
        QCOMPARE(rAlpha.root->text, QStringLiteral("α"));
        QCOMPARE(rAlpha.root->italic, true);
    }
};

QTEST_MAIN(TestLatexParser)
#include "tst_latexparser.moc"
