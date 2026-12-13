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

    void testCombiningMarksStayWithReplacements()
    {
        QCOMPARE(MaximaSymbolFormatter::format2DText(QStringLiteral("alpha\u0302\u0301 + %pi\u0304\n-----")),
                 QStringLiteral("  α\u0302\u0301   +  π\u0304\n-----"));
    }

    void testGnuplotScriptPreservesSyntax()
    {
        const QString script = QStringLiteral(
            "set table '/tmp/pi'; set print '/tmp/alpha'; print 'theta'\n"
            "set xtics format \"%e\"; plot '/home/pi/data.dat' using (sprintf(\"%e\", $1))\n"
            "set title sprintf(\"%e\", 1); set xlabel \"%pi\" font \"alpha\"\n"
            "plot \"/tmp/\\\"alpha.dat\" title \"pi\\nalpha\\n%pi\" with lines, \\\n"
            "     'theta.dat' title 'theta''s curve' # \"pi\"\n"
            "set ylabel \"alpha \\\n"
            "theta\"; set key title \"pi\"\n"
            "set title \"alpha");
        const QString expected = QStringLiteral(
            "set table '/tmp/pi'; set print '/tmp/alpha'; print 'theta'\n"
            "set xtics format \"%e\"; plot '/home/pi/data.dat' using (sprintf(\"%e\", $1))\n"
            "set title sprintf(\"%e\", 1); set xlabel \"π\" font \"alpha\"\n"
            "plot \"/tmp/\\\"alpha.dat\" title \"π\\nα\\nπ\" with lines, \\\n"
            "     'theta.dat' title 'θ''s curve' # \"pi\"\n"
            "set ylabel \"α \\\n"
            "θ\"; set key title \"π\"\n"
            "set title \"alpha");
        QCOMPARE(MaximaSymbolFormatter::formatGnuplotScriptStrings(script), expected);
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

    void testFullGreekAlphabetAndGnuplotLineStrings()
    {
        struct Pair {
            const char *name;
            const char *symbol;
        };
        const Pair lowercase[] = {
            {"alpha", "α"}, {"beta", "β"}, {"gamma", "γ"}, {"delta", "δ"},
            {"epsilon", "ε"}, {"zeta", "ζ"}, {"eta", "η"}, {"theta", "θ"},
            {"iota", "ι"}, {"kappa", "κ"}, {"lambda", "λ"}, {"mu", "μ"},
            {"nu", "ν"}, {"xi", "ξ"}, {"omicron", "ο"}, {"pi", "π"},
            {"rho", "ρ"}, {"sigma", "σ"}, {"tau", "τ"}, {"upsilon", "υ"},
            {"phi", "φ"}, {"chi", "χ"}, {"psi", "ψ"}, {"omega", "ω"},
        };
        for (const Pair &pair : lowercase) {
            const QString name = QString::fromUtf8(pair.name);
            QCOMPARE(MaximaSymbolFormatter::formatInline(name), QString::fromUtf8(pair.symbol));
        }

        const Pair uppercase[] = {
            {"Gamma", "Γ"}, {"Delta", "Δ"}, {"Theta", "Θ"}, {"Lambda", "Λ"},
            {"Xi", "Ξ"}, {"Pi", "Π"}, {"Sigma", "Σ"}, {"Upsilon", "Υ"},
            {"Phi", "Φ"}, {"Psi", "Ψ"}, {"Omega", "Ω"},
        };
        for (const Pair &pair : uppercase) {
            const QString name = QString::fromUtf8(pair.name);
            QCOMPARE(MaximaSymbolFormatter::formatInline(name), QString::fromUtf8(pair.symbol));
        }

        QCOMPARE(MaximaSymbolFormatter::formatInline(QStringLiteral("%pi")), QStringLiteral("π"));
        QCOMPARE(MaximaSymbolFormatter::formatInline(QStringLiteral("%e")), QStringLiteral("e"));
        QCOMPARE(MaximaSymbolFormatter::formatInline(QStringLiteral("%i")), QStringLiteral("i"));
        QCOMPARE(MaximaSymbolFormatter::formatInline(QStringLiteral("%phi")), QStringLiteral("φ"));
        QCOMPARE(MaximaSymbolFormatter::formatInline(QStringLiteral("%gamma")), QStringLiteral("γ"));
        QCOMPARE(MaximaSymbolFormatter::formatInline(QStringLiteral("inf")), QStringLiteral("∞"));
        QCOMPARE(MaximaSymbolFormatter::formatInline(QStringLiteral("minf")), QStringLiteral("-∞"));
        QCOMPARE(MaximaSymbolFormatter::formatInline(QString()), QString());
        QCOMPARE(MaximaSymbolFormatter::formatInline(QStringLiteral("alphabet")), QStringLiteral("alphabet"));
        QCOMPARE(MaximaSymbolFormatter::formatInline(QStringLiteral("gamma(x)")), QStringLiteral("gamma(x)"));

        QCOMPARE(MaximaSymbolFormatter::formatGnuplotLineStrings(QStringLiteral("set xlabel \"alpha\"")),
                 QStringLiteral("set xlabel \"α\""));
        QCOMPARE(MaximaSymbolFormatter::formatGnuplotLineStrings(QStringLiteral("set title \"2*%pi\"")),
                 QStringLiteral("set title \"2*π\""));
        QCOMPARE(MaximaSymbolFormatter::formatGnuplotLineStrings(QStringLiteral("plot sin(x)")),
                 QStringLiteral("plot sin(x)"));
    }
};

QTEST_MAIN(TestMaximaSymbolFormatter)
#include "tst_maximasymbolformatter.moc"
