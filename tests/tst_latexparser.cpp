#include "math/LatexParser.h"
#include "math/MathFormulaItem.h"
#include "math/MathFormulaRenderer.h"

#include <QBuffer>
#include <QFile>
#include <QImage>
#include <QPainter>
#include <QSignalSpy>
#include <QTemporaryDir>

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

    void testMaximaBinomialAndDirectionalSymbols()
    {
        const auto binomial = LatexParser::parse(QStringLiteral("{{n}\\choose{k}}"));
        QVERIFY(binomial.ok);
        QCOMPARE(binomial.unknownCommandCount, 0);
        QCOMPARE(binomial.root->kind, MathAst::NodeKind::Matrix);
        QCOMPARE(binomial.root->matrixRows.size(), 2);
        QCOMPARE(binomial.root->leftDelim, QStringLiteral("("));
        QCOMPARE(binomial.root->rightDelim, QStringLiteral(")"));
        QCOMPARE(binomial.root->matrixRows.at(0).at(0)->text, QStringLiteral("n"));
        QCOMPARE(binomial.root->matrixRows.at(1).at(0)->text, QStringLiteral("k"));

        const auto limit = LatexParser::parse(QStringLiteral("\\lim_{x\\downarrow 0} + \\lim_{x\\uparrow 0}"));
        QVERIFY(limit.ok);
        QCOMPARE(limit.unknownCommandCount, 0);
        QCOMPARE(limit.root->children.first()->secondary->children.at(1)->text, QStringLiteral("↓"));
        QCOMPARE(limit.root->children.last()->secondary->children.at(1)->text, QStringLiteral("↑"));

        const auto power = LatexParser::parse(QStringLiteral("a^{\\langle 2\\rangle}"));
        QVERIFY(power.ok);
        QCOMPARE(power.unknownCommandCount, 0);
        QCOMPARE(power.root->tertiary->children.first()->text, QStringLiteral("⟨"));
        QCOMPARE(power.root->tertiary->children.last()->text, QStringLiteral("⟩"));
    }

    void testAccentsAndEscapedText()
    {
        const auto blackboard = LatexParser::parse(QStringLiteral("\\hat{\\mathbb{E}}"));
        QVERIFY(blackboard.ok);
        QCOMPARE(blackboard.root->text, QStringLiteral("𝔼̂"));

        const auto scripted = LatexParser::parse(QStringLiteral("\\hat{x_1}"));
        QVERIFY(scripted.ok);
        QCOMPARE(scripted.root->kind, MathAst::NodeKind::Script);
        QCOMPARE(scripted.root->primary->text, QStringLiteral("x̂"));
        QCOMPARE(scripted.root->secondary->text, QStringLiteral("1"));

        const auto text = LatexParser::parse(QStringLiteral("\\mbox{ a\\_b \\{c\\} \\% \\\\ }+x"));
        QVERIFY(text.ok);
        QCOMPARE(text.unknownCommandCount, 0);
        QCOMPARE(text.root->children.first()->text, QStringLiteral(" a_b {c} % \\ "));
        QCOMPARE(text.root->children.last()->text, QStringLiteral("x"));
    }

    void testPrimesAndBoldGroups()
    {
        const auto primes = LatexParser::parse(QStringLiteral("y''^2 + f^2'"));
        QVERIFY(primes.ok);
        const auto before = primes.root->children.first()->tertiary;
        const auto after = primes.root->children.last()->tertiary;
        QCOMPARE(before->children.at(0)->text, QStringLiteral("′′"));
        QCOMPARE(before->children.at(1)->text, QStringLiteral("2"));
        QCOMPARE(after->children.at(0)->text, QStringLiteral("2"));
        QCOMPARE(after->children.at(1)->text, QStringLiteral("′"));

        const auto bold = LatexParser::parse(QStringLiteral("\\mathbf{a+{b_1}}+{\\bf c+{d}}+e"));
        QVERIFY(bold.ok);
        const auto command = bold.root->children.at(0);
        const auto declaration = bold.root->children.at(2);
        QVERIFY(command->children.at(0)->bold);
        QVERIFY(!command->children.at(0)->italic);
        QVERIFY(command->children.at(1)->bold);
        QVERIFY(command->children.at(2)->primary->bold);
        QVERIFY(command->children.at(2)->secondary->bold);
        QVERIFY(declaration->children.at(0)->bold);
        QVERIFY(declaration->children.at(2)->bold);
        QVERIFY(!bold.root->children.last()->bold);
    }

    void testBracesAndDisplayBlocks()
    {
        const auto brace = LatexParser::parse(QStringLiteral("x}+y"));
        QVERIFY(!brace.ok);
        QCOMPARE(brace.root->children.last()->text, QStringLiteral("y"));

        const auto display = LatexParser::parse(QStringLiteral(
            "$$x % ignored $$ and \\unknown\n+\\%$$ % between blocks\n$$y+\\$z$$ % after"));
        QVERIFY(display.ok);
        QCOMPARE(display.unknownCommandCount, 0);
        QCOMPARE(display.root->children.at(2)->text, QStringLiteral("%"));
        QCOMPARE(display.root->children.at(3)->kind, MathAst::NodeKind::Space);
        QCOMPARE(display.root->children.at(4)->text, QStringLiteral("y"));
        QCOMPARE(display.root->children.at(6)->text, QStringLiteral("$"));
        QCOMPARE(display.root->children.last()->text, QStringLiteral("z"));
    }

    void testNestingLimits()
    {
        const int limit = MathAst::kMaxNestingDepth;
        const auto nestedGroup = [=](int depth) {
            return QString(depth, QLatin1Char('{')) + QStringLiteral("x") + QString(depth, QLatin1Char('}'));
        };
        QVERIFY(LatexParser::parse(nestedGroup(limit - 1)).ok);
        QVERIFY(!LatexParser::parse(nestedGroup(limit)).ok);

        const QString root = QStringLiteral("\\sqrt{").repeated(limit) + QStringLiteral("x")
            + QString(limit, QLatin1Char('}'));
        const QString fraction = QStringLiteral("\\frac{").repeated(limit) + QStringLiteral("x")
            + QStringLiteral("}{1}").repeated(limit);
        QVERIFY(!LatexParser::parse(root).ok);
        QVERIFY(!LatexParser::parse(fraction).ok);
        QVERIFY(MathFormulaRenderer::renderToImage(root).isNull());
        QVERIFY(!MathFormulaRenderer::renderToImage(QStringLiteral("{{n}\\choose{k}}")).isNull());
    }

    void testRendererNestingLimit()
    {
        MathAst::ParseResult parsed;
        parsed.root = MathAst::Node::makeText(QStringLiteral("x"));
        for (int i = 0; i <= 2 * MathAst::kMaxNestingDepth; ++i) {
            parsed.root = MathAst::Node::makeRow({parsed.root});
        }
        MathFormulaRenderer::BoxMetrics metrics;
        MathFormulaRenderer::layoutSize(parsed, 18.0, &metrics);
        QCOMPARE(metrics.width, 0.0);

        QImage canvas(100, 40, QImage::Format_ARGB32_Premultiplied);
        canvas.fill(Qt::transparent);
        QPainter painter(&canvas);
        MathFormulaRenderer::paint(&painter, parsed, metrics, 18.0, Qt::black);
        painter.end();
        QCOMPARE(canvas.pixelColor(15, 15), QColor(Qt::transparent));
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

    void testMathFormulaRendererStaticApis()
    {
        const QFont font = MathFormulaRenderer::makeFont(18.0, true, true);
        QVERIFY(font.pixelSize() > 0 || font.pointSizeF() > 0);
        QVERIFY(font.bold());
        QVERIFY(font.italic());

        QSizeF logicalSize;
        const QImage image = MathFormulaRenderer::renderToImage(
            QStringLiteral("\\frac{x^2 + 1}{2}"), 18.0, QColor(QStringLiteral("#000000")), 3.0, &logicalSize);
        QVERIFY(!image.isNull());
        QVERIFY(logicalSize.width() > 0);
        QVERIFY(logicalSize.height() > 0);
        bool hasInk = false;
        for (int y = 0; y < image.height() && !hasInk; ++y) {
            const QRgb *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            for (int x = 0; x < image.width(); ++x) {
                if (qAlpha(row[x]) > 0) {
                    hasInk = true;
                    break;
                }
            }
        }
        QVERIFY(hasInk);

        const QImage scaled = MathFormulaRenderer::renderToImage(QStringLiteral("x"), 18.0, Qt::black, 1.0);
        const QImage large = MathFormulaRenderer::renderToImage(QStringLiteral("x"), 18.0, Qt::black, 4.0);
        QVERIFY(large.width() > scaled.width());

        QSizeF emptyLogical;
        QVERIFY(MathFormulaRenderer::renderToImage(QString(), 18.0, Qt::black, 3.0, &emptyLogical).isNull());

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString pngPath = dir.filePath(QStringLiteral("formula.png"));
        QVERIFY(MathFormulaRenderer::renderToPngFile(QStringLiteral("x^2"), pngPath));
        QFile png(pngPath);
        QVERIFY(png.open(QIODevice::ReadOnly));
        QCOMPARE(png.read(8), QByteArray("\x89PNG\r\n\x1a\n", 8));
        QVERIFY(!MathFormulaRenderer::renderToPngFile(QStringLiteral("x^2"),
                                                      QStringLiteral("/nonexistent-dir-xyz/formula.png")));

        // Both paint() overloads produce ink.
        const auto parsed = LatexParser::parse(QStringLiteral("a+b"));
        QImage canvas(240, 120, QImage::Format_ARGB32_Premultiplied);
        canvas.fill(Qt::transparent);
        {
            QPainter painter(&canvas);
            const auto metrics = MathFormulaRenderer::measure(parsed.root, 18.0);
            MathFormulaRenderer::paint(&painter, parsed, metrics, 18.0, Qt::black);
        }
        bool parsedInk = false;
        for (int y = 0; y < canvas.height() && !parsedInk; ++y) {
            const QRgb *row = reinterpret_cast<const QRgb *>(canvas.constScanLine(y));
            for (int x = 0; x < canvas.width(); ++x) {
                if (qAlpha(row[x]) > 0) {
                    parsedInk = true;
                    break;
                }
            }
        }
        QVERIFY(parsedInk);

        canvas.fill(Qt::transparent);
        {
            QPainter painter(&canvas);
            MathFormulaRenderer::paint(&painter, MathFormulaRenderer::prepareLayout(parsed, 18.0), Qt::black);
        }
        bool layoutInk = false;
        for (int y = 0; y < canvas.height() && !layoutInk; ++y) {
            const QRgb *row = reinterpret_cast<const QRgb *>(canvas.constScanLine(y));
            for (int x = 0; x < canvas.width(); ++x) {
                if (qAlpha(row[x]) > 0) {
                    layoutInk = true;
                    break;
                }
            }
        }
        QVERIFY(layoutInk);
    }

    void testMathFormulaItemProperties()
    {
        MathFormulaItem item;
        QSignalSpy textSpy(&item, &MathFormulaItem::textColorChanged);
        QSignalSpy accentSpy(&item, &MathFormulaItem::accentColorChanged);
        QSignalSpy fontSpy(&item, &MathFormulaItem::fontSizeChanged);

        item.setTextColor(QColor(QStringLiteral("#ff0000")));
        QCOMPARE(textSpy.count(), 1);
        item.setTextColor(QColor(QStringLiteral("#ff0000")));
        QCOMPARE(textSpy.count(), 1);

        item.setAccentColor(QColor(QStringLiteral("#00ff00")));
        QCOMPARE(accentSpy.count(), 1);
        item.setAccentColor(QColor(QStringLiteral("#00ff00")));
        QCOMPARE(accentSpy.count(), 1);

        item.setFontSize(24.0);
        QCOMPARE(fontSpy.count(), 1);
        QCOMPARE(item.fontSize(), 24.0);
        item.setFontSize(24.0);
        QCOMPARE(fontSpy.count(), 1);
        item.setFontSize(999.0);
        QCOMPARE(item.fontSize(), 42.0);
        item.setFontSize(1.0);
        QCOMPARE(item.fontSize(), 10.0);

        item.setLatex(QStringLiteral("x^2 + y^2"));
        QVERIFY(item.implicitWidth() > 0);
        QVERIFY(item.implicitHeight() > 0);
        const qreal fullWidth = item.implicitWidth();
        QVERIFY(!item.fallbackRecommended());

        item.setLatex(QString());
        QCOMPARE(item.latex(), QString());
        QCOMPARE(item.implicitWidth(), 0.0);
        QCOMPARE(item.implicitHeight(), 0.0);
        QVERIFY(!item.fallbackRecommended());

        item.setLatex(QStringLiteral("\\unknowncommand{x}"));
        QVERIFY(item.fallbackRecommended());

        item.setLatex(QStringLiteral("a+b"));
        QCOMPARE(item.fallbackRecommended(), false);
        const qreal baseWidth = item.implicitWidth();
        item.setFontSize(30.0);
        QVERIFY(item.implicitWidth() > baseWidth);

        item.setLatex(QStringLiteral("x+y+z+w+a+b+c+d+e+f"));
        item.setWidth(80.0);
        item.setHeight(60.0);
        QSignalSpy viewportSpy(&item, &MathFormulaItem::viewportChanged);
        QImage canvas0(80, 60, QImage::Format_ARGB32_Premultiplied);
        canvas0.fill(Qt::transparent);
        {
            QPainter painter(&canvas0);
            item.paint(&painter);
        }
        auto hasInk = [](const QImage &img) {
            for (int y = 0; y < img.height(); ++y) {
                const QRgb *row = reinterpret_cast<const QRgb *>(img.constScanLine(y));
                for (int x = 0; x < img.width(); ++x) {
                    if (qAlpha(row[x]) > 0) return true;
                }
            }
            return false;
        };
        QVERIFY(hasInk(canvas0));

        const qreal scrollX = qMax(10.0, item.implicitWidth() * 0.4);
        item.setViewportX(scrollX);
        item.setViewportY(0.0);
        QCOMPARE(viewportSpy.count(), 1);
        item.setViewportX(scrollX);
        QCOMPARE(viewportSpy.count(), 1);

        QImage canvasScrolled(80, 60, QImage::Format_ARGB32_Premultiplied);
        canvasScrolled.fill(Qt::transparent);
        {
            QPainter painter(&canvasScrolled);
            item.paint(&painter);
        }
        QVERIFY(hasInk(canvasScrolled));
        QVERIFY(canvasScrolled != canvas0);
    }

    void testAdditionalLatexConstructs()
    {
        const QStringList constructs = {
            QStringLiteral("\\begin{bmatrix}1&2\\\\3&4\\end{bmatrix}"),
            QStringLiteral("\\begin{vmatrix}a&b\\\\c&d\\end{vmatrix}"),
            QStringLiteral("\\begin{matrix}1&2\\\\3&4\\end{matrix}"),
            QStringLiteral("\\begin{array}{lcr}a&b&c\\end{array}"),
            QStringLiteral("\\sqrt[3]{x+1}"),
            QStringLiteral("\\sum_{k=1}^{n} k"),
            QStringLiteral("\\prod_{i=1}^{m} a_i"),
            QStringLiteral("\\lim_{x \\to 0^+} f(x)"),
            QStringLiteral("\\left| x \\right|"),
            QStringLiteral("\\left\\| v \\right\\|"),
            QStringLiteral("\\left. \\frac{df}{dx} \\right|_{x=0}"),
            QStringLiteral("\\mathrm{d}x"),
            QStringLiteral("\\it x"),
            QStringLiteral("\\rm x"),
            QStringLiteral("\\quad"),
            QStringLiteral("\\qquad"),
            QStringLiteral("\\,"),
            QStringLiteral("\\;"),
            QStringLiteral("\\!"),
        };
        for (const QString &latex : constructs) {
            const auto parsed = LatexParser::parse(latex);
            QVERIFY2(parsed.root != nullptr, qPrintable(latex));
            QVERIFY2(parsed.ok, qPrintable(latex));
            QCOMPARE(parsed.unknownCommandCount, 0);
            const QSizeF size = MathFormulaRenderer::layoutSize(parsed, 18.0);
            QVERIFY2(size.width() >= 0, qPrintable(latex));
            QVERIFY2(size.height() >= 0, qPrintable(latex));
        }

        const auto matrix = LatexParser::parse(QStringLiteral("\\begin{bmatrix}1&2\\\\3&4\\end{bmatrix}"));
        QCOMPARE(matrix.root->kind, MathAst::NodeKind::Matrix);
        QCOMPARE(matrix.root->matrixRows.size(), 2);
        QCOMPARE(matrix.root->matrixRows.at(0).size(), 2);

        const auto root3 = LatexParser::parse(QStringLiteral("\\sqrt[3]{x+1}"));
        QCOMPARE(root3.root->kind, MathAst::NodeKind::Sqrt);
        QVERIFY(root3.root->secondary != nullptr);
    }
};

QTEST_MAIN(TestLatexParser)
#include "tst_latexparser.moc"
