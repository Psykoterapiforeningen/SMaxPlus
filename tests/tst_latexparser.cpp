#include "math/LatexParser.h"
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

    void testFractionalScriptsFitAroundBaseline()
    {
        constexpr qreal pxSize = 24.0;
        const auto parsed = LatexParser::parse(QStringLiteral("x_{\\frac{1}{2}}^{\\frac{1}{3}}"));
        QCOMPARE(parsed.root->kind, MathAst::NodeKind::Script);
        const auto box = MathFormulaRenderer::measure(parsed.root, pxSize);
        const auto exponent = MathFormulaRenderer::measure(parsed.root->tertiary, pxSize * 0.72);
        const auto subscript = MathFormulaRenderer::measure(parsed.root->secondary, pxSize * 0.72);
        QVERIFY(box.ascent > exponent.height());
        QVERIFY(box.descent > subscript.descent);
        QVERIFY(box.height() > exponent.height() + subscript.height());
    }

    void testIntegralLimitsAndStretchingDelimiters()
    {
        constexpr qreal pxSize = 24.0;
        for (const QString &cmd : {QStringLiteral("\\int"), QStringLiteral("\\iint"),
                                   QStringLiteral("\\iiint"), QStringLiteral("\\oint")}) {
            const auto parsed = LatexParser::parse(cmd + QStringLiteral("_{\\frac{1}{2}}^{\\frac{3}{4}}"));
            QCOMPARE(parsed.root->kind, MathAst::NodeKind::BigOp);
            const auto box = MathFormulaRenderer::measure(parsed.root, pxSize);
            const auto glyph = MathFormulaRenderer::measure(LatexParser::parse(cmd).root, pxSize);
            QVERIFY(box.width > glyph.width);
            QVERIFY(box.ascent >= glyph.ascent);
            QVERIFY(box.descent >= glyph.descent);
        }

        for (const QString &left : {QStringLiteral("\\lfloor"), QStringLiteral("\\lceil"), QStringLiteral("\\langle")}) {
            const auto parsed = LatexParser::parse(QStringLiteral("\\left") + left
                + QStringLiteral("\\frac{1}{\\frac{2}{3}}\\right."));
            MathFormulaRenderer::BoxMetrics root;
            const QSizeF size = MathFormulaRenderer::layoutSize(parsed, pxSize, &root);
            QImage canvas(size.toSize(), QImage::Format_ARGB32_Premultiplied);
            canvas.fill(Qt::transparent);
            QPainter painter(&canvas);
            MathFormulaRenderer::paint(&painter, parsed, root, pxSize, Qt::black);
            painter.end();

            int first = canvas.height();
            int last = -1;
            const int delimiterRight = qFloor(MathFormulaRenderer::kPaddingX + pxSize * 0.36);
            for (int y = 0; y < canvas.height(); ++y) {
                for (int x = qFloor(MathFormulaRenderer::kPaddingX); x < delimiterRight; ++x) {
                    if (canvas.pixelColor(x, y).alpha() > 0) {
                        first = qMin(first, y);
                        last = qMax(last, y);
                    }
                }
            }
            QVERIFY(last - first > root.height() * 0.85);
        }
    }

    void testAlignmentAndSpacing()
    {
        using namespace MathAst;
        const auto aligned = LatexParser::parse(QStringLiteral("\\begin{aligned}x&=1\\\\abc&=1+2\\end{aligned}"));
        QCOMPARE(aligned.root->matrixAlignment, MatrixAlignment::AlternatingRightLeft);
        const auto cases = LatexParser::parse(QStringLiteral("\\begin{cases}x&x<0\\\\abc&x>0\\end{cases}"));
        QCOMPARE(cases.root->matrixAlignment, MatrixAlignment::Left);

        const auto signs = LatexParser::parse(QStringLiteral("-x + -y"));
        QCOMPARE(signs.root->children.at(0)->kind, NodeKind::Text);
        QCOMPARE(signs.root->children.at(2)->kind, NodeKind::Operator);
        QCOMPARE(signs.root->children.at(3)->kind, NodeKind::Text);
        const auto fn = LatexParser::parse(QStringLiteral("\\sin^2"));
        QCOMPARE(fn.root->children.first()->kind, NodeKind::Script);
        QCOMPARE(fn.root->children.first()->primary->text, QStringLiteral("sin"));
        QCOMPARE(fn.root->children.last()->kind, NodeKind::Space);

        const QImage plain = MathFormulaRenderer::renderToImage(QStringLiteral("x"));
        QVERIFY(!plain.isNull());
        const QString negativeSpace = QStringLiteral("\\!").repeated(20);
        QCOMPARE(MathFormulaRenderer::renderToImage(negativeSpace + QStringLiteral("x") + negativeSpace), plain);

        const QImage nested = MathFormulaRenderer::renderToImage(QStringLiteral(
            "\\begin{pmatrix}\\sqrt[\\frac{x}{y}]{z}&\\begin{pmatrix}u\\cr v\\end{pmatrix}\\cr\\end{pmatrix}"));
        QVERIFY(!nested.isNull());
        QVERIFY(nested.height() > plain.height());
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
