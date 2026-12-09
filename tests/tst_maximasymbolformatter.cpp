#include "math/MaximaSymbolFormatter.h"

#include <QtTest>

class TestMaximaSymbolFormatter : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testInlineConstantsAndGreek()
    {
        QCOMPARE(MaximaSymbolFormatter::formatInline(QStringLiteral("%pi + %e^%i + %phi + %gamma")),
                 QStringLiteral("π + e^i + φ + γ"));
        QCOMPARE(MaximaSymbolFormatter::formatInline(QStringLiteral("integrate(sin(alpha*x), x, minf, inf)")),
                 QStringLiteral("integrate(sin(α*x), x, -∞, ∞)"));
        QCOMPARE(MaximaSymbolFormatter::formatInline(QStringLiteral("Omega * theta + Delta")),
                 QStringLiteral("Ω * θ + Δ"));

        // Identifier boundaries and function calls must not be mangled
        QCOMPARE(MaximaSymbolFormatter::formatInline(QStringLiteral("info + alpha1 + x_pi + gamma(x) + beta(a, b)")),
                 QStringLiteral("info + alpha1 + x_pi + gamma(x) + beta(a, b)"));
    }

    void test2DTextSingleAndMultiLineAlignment()
    {
        // Single-line 2D text is compact
        QCOMPARE(MaximaSymbolFormatter::format2DText(QStringLiteral("2 %pi + alpha")),
                 QStringLiteral("2 π + α"));

        // Multi-line 2D fraction preserves column alignment
        const QString frac = QStringLiteral(
            "%pi\n"
            "---\n"
            " 2");
        const QString expectedFrac = QStringLiteral(
            " π\n"
            "---\n"
            " 2");
        QCOMPARE(MaximaSymbolFormatter::format2DText(frac), expectedFrac);

        // Multi-line exponent stays aligned with its base
        const QString expr = QStringLiteral(
            "             %i\n"
            "sin(%pi x) + %e");
        const QString formatted = MaximaSymbolFormatter::format2DText(expr);
        const QStringList lines = formatted.split(QLatin1Char('\n'));
        QCOMPARE(lines.size(), 2);
        QVERIFY(lines.at(0).contains(QStringLiteral("i")));
        QVERIFY(lines.at(1).contains(QStringLiteral("π")));
        QVERIFY(lines.at(1).contains(QStringLiteral("e")));
        // Column of 'e' on line 1 is right before column of 'i' on line 0
        QCOMPARE(lines.at(0).indexOf(QLatin1Char('i')), 13);
        QCOMPARE(lines.at(1).indexOf(QLatin1Char('e')), 13);
    }

    void testGnuplotScriptStrings()
    {
        const QString script = QStringLiteral(
            "set output \"/tmp/out_%pi.svg\"\n"
            "set format y \"%.2e\"\n"
            "set format x \"%e\"\n"
            "set title \"Wave: sin(%pi*x) + alpha\"\n"
            "set xlabel 'theta (%pi)'\n"
            "# Comment with \"%pi\" stays untouched\n"
            "plot sin(pi*x) title \"sin(%pi*x)\"\n");

        const QString formatted = MaximaSymbolFormatter::formatGnuplotScriptStrings(script);
        QVERIFY(formatted.contains(QStringLiteral("set output \"/tmp/out_%pi.svg\"")));
        QVERIFY(formatted.contains(QStringLiteral("set format y \"%.2e\"")));
        QVERIFY(formatted.contains(QStringLiteral("set format x \"%e\"")));
        QVERIFY(formatted.contains(QStringLiteral("set title \"Wave: sin(π*x) + α\"")));
        QVERIFY(formatted.contains(QStringLiteral("set xlabel 'θ (π)'")));
        QVERIFY(formatted.contains(QStringLiteral("# Comment with \"%pi\" stays untouched")));
        QVERIFY(formatted.contains(QStringLiteral("plot sin(pi*x) title \"sin(π*x)\"")));
    }
};

QTEST_MAIN(TestMaximaSymbolFormatter)
#include "tst_maximasymbolformatter.moc"
