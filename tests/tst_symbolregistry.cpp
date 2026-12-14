#include "app/SymbolRegistry.h"

#include <QtTest>

class TestSymbolRegistry : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testIdentifierValidation()
    {
        const QStringList valid{
            QStringLiteral("a"),
            QStringLiteral("A"),
            QStringLiteral("_x"),
            QStringLiteral("x1"),
            QStringLiteral("snake_case"),
            QStringLiteral("value_42"),
            QString(128, QLatin1Char('a')),
        };
        for (const QString &name : valid) {
            QVERIFY2(SymbolRegistry::isValidIdentifier(name), qPrintable(name));
        }

        const QStringList invalid{
            QString(),
            QStringLiteral("1x"),
            QStringLiteral("a b"),
            QStringLiteral("a-b"),
            QStringLiteral("a.b"),
            QStringLiteral("a$"),
            QStringLiteral("a}"),
            QStringLiteral("a\n"),
            QStringLiteral("α"),
            QString(129, QLatin1Char('a')),
        };
        for (const QString &name : invalid) {
            QVERIFY2(!SymbolRegistry::isValidIdentifier(name), qPrintable(name));
        }

        QCOMPARE(SymbolRegistry::originToString(SymbolOrigin::Maxima), QStringLiteral("maxima"));
        QCOMPARE(SymbolRegistry::originToString(SymbolOrigin::Lua), QStringLiteral("lua"));
    }

    void testReplaceAndFallback()
    {
        SymbolRegistry registry;
        QVERIFY(!registry.contains(QStringLiteral("x")));

        QVector<SymbolStagedWrite> first{
            {QStringLiteral("x"), QStringLiteral("1"), false},
        };
        QVERIFY(registry.replaceSymbolsForCell(QStringLiteral("cell-a"), SymbolOrigin::Lua, first));
        QVERIFY(registry.contains(QStringLiteral("x")));
        QCOMPARE(registry.lookup(QStringLiteral("x"))->value, QStringLiteral("1"));
        QCOMPARE(registry.lookup(QStringLiteral("x"))->origin, SymbolOrigin::Lua);

        // Replacing with identical values is a no-op.
        QVERIFY(!registry.replaceSymbolsForCell(QStringLiteral("cell-a"), SymbolOrigin::Lua, first));

        QVector<SymbolStagedWrite> second{
            {QStringLiteral("x"), QStringLiteral("2"), false},
            {QStringLiteral("y"), QStringLiteral("3"), false},
        };
        QVERIFY(registry.replaceSymbolsForCell(QStringLiteral("cell-a"), SymbolOrigin::Lua, second));
        QCOMPARE(registry.lookup(QStringLiteral("x"))->value, QStringLiteral("2"));
        QCOMPARE(registry.lookup(QStringLiteral("y"))->value, QStringLiteral("3"));

        // A later writer owns x.
        QVERIFY(registry.replaceSymbolsForCell(
            QStringLiteral("cell-b"), SymbolOrigin::Lua,
            {{QStringLiteral("x"), QStringLiteral("10"), false}}));
        QCOMPARE(registry.lookup(QStringLiteral("x"))->value, QStringLiteral("10"));
        QCOMPARE(registry.lookup(QStringLiteral("x"))->ownerCellId, QStringLiteral("cell-b"));

        // Re-evaluating cell-a is a new write even though its value did not
        // change, so it reclaims ownership from the later writer.
        QVERIFY(registry.replaceSymbolsForCell(QStringLiteral("cell-a"), SymbolOrigin::Lua, second));
        QCOMPARE(registry.lookup(QStringLiteral("x"))->value, QStringLiteral("2"));
        QCOMPARE(registry.lookup(QStringLiteral("x"))->ownerCellId, QStringLiteral("cell-a"));

        // While cell-a is already the active owner, an identical re-evaluation
        // is a no-op.
        QVERIFY(!registry.replaceSymbolsForCell(QStringLiteral("cell-a"), SymbolOrigin::Lua, second));

        // A changed value is a new write and keeps ownership.
        QVector<SymbolStagedWrite> changed{
            {QStringLiteral("x"), QStringLiteral("5"), false},
            {QStringLiteral("y"), QStringLiteral("3"), false},
        };
        QVERIFY(registry.replaceSymbolsForCell(QStringLiteral("cell-a"), SymbolOrigin::Lua, changed));
        QCOMPARE(registry.lookup(QStringLiteral("x"))->value, QStringLiteral("5"));
        QCOMPARE(registry.lookup(QStringLiteral("x"))->ownerCellId, QStringLiteral("cell-a"));

        // Dropping x from cell-a reveals cell-b's earlier value again.
        QVector<SymbolStagedWrite> onlyY{
            {QStringLiteral("y"), QStringLiteral("3"), false},
        };
        QVERIFY(registry.replaceSymbolsForCell(QStringLiteral("cell-a"), SymbolOrigin::Lua, onlyY));
        QCOMPARE(registry.lookup(QStringLiteral("x"))->value, QStringLiteral("10"));
        QCOMPARE(registry.lookup(QStringLiteral("x"))->ownerCellId, QStringLiteral("cell-b"));

        // setSymbol() also reclaims ownership when the same value is written
        // after another cell became the active owner.
        QVERIFY(registry.setSymbol(QStringLiteral("x"), QStringLiteral("2"), SymbolOrigin::Lua,
                                   QStringLiteral("cell-a")));
        QCOMPARE(registry.lookup(QStringLiteral("x"))->value, QStringLiteral("2"));
        QCOMPARE(registry.lookup(QStringLiteral("x"))->ownerCellId, QStringLiteral("cell-a"));
        QVERIFY(!registry.setSymbol(QStringLiteral("x"), QStringLiteral("2"), SymbolOrigin::Lua,
                                    QStringLiteral("cell-a")));

        // Invalid identifiers are filtered out and do not resurrect removed symbols.
        QVector<SymbolStagedWrite> invalidOnly{
            {QStringLiteral("bad name"), QStringLiteral("1"), false},
            {QStringLiteral("1bad"), QStringLiteral("2"), false},
        };
        QVERIFY(registry.replaceSymbolsForCell(QStringLiteral("cell-a"), SymbolOrigin::Lua, invalidOnly));
        QVERIFY(!registry.contains(QStringLiteral("y")));
        QVERIFY(!registry.contains(QStringLiteral("bad name")));

        // Single-write convenience updates one symbol and preserves the cell's others.
        QVERIFY(registry.replaceSymbolsForCell(
            QStringLiteral("cell-c"), SymbolOrigin::Lua,
            {{QStringLiteral("a"), QStringLiteral("1"), false},
             {QStringLiteral("b"), QStringLiteral("2"), false}}));
        QVERIFY(registry.setSymbol(QStringLiteral("a"), QStringLiteral("9"), SymbolOrigin::Lua,
                                   QStringLiteral("cell-c")));
        QCOMPARE(registry.lookup(QStringLiteral("a"))->value, QStringLiteral("9"));
        QCOMPARE(registry.lookup(QStringLiteral("b"))->value, QStringLiteral("2"));
        QVERIFY(!registry.setSymbol(QStringLiteral("a"), QStringLiteral("9"), SymbolOrigin::Lua,
                                    QStringLiteral("cell-c")));
        QVERIFY(!registry.setSymbol(QStringLiteral("bad name"), QStringLiteral("1"), SymbolOrigin::Lua,
                                    QStringLiteral("cell-c")));
    }

    void testRemoveSnapshotRestoreAndClearOrigin()
    {
        SymbolRegistry registry;
        registry.replaceSymbolsForCell(
            QStringLiteral("cell-a"), SymbolOrigin::Maxima,
            {{QStringLiteral("x"), QStringLiteral("1"), false},
             {QStringLiteral("f"), QStringLiteral("x^2"), false}});
        registry.replaceSymbolsForCell(
            QStringLiteral("cell-b"), SymbolOrigin::Lua,
            {{QStringLiteral("y"), QStringLiteral("2"), false}});

        const QVector<SymbolEntry> snapshot = registry.snapshotForCell(QStringLiteral("cell-a"));
        QCOMPARE(snapshot.size(), 2);
        QCOMPARE(snapshot.first().name, QStringLiteral("f")); // sorted by name

        QVERIFY(registry.removeSymbolsForCell(QStringLiteral("cell-a")));
        QVERIFY(!registry.contains(QStringLiteral("x")));
        QVERIFY(registry.contains(QStringLiteral("y")));
        QVERIFY(!registry.removeSymbolsForCell(QStringLiteral("cell-a")));

        QVERIFY(registry.restoreForCell(QStringLiteral("cell-a"), snapshot));
        QVERIFY(registry.contains(QStringLiteral("x")));
        QCOMPARE(registry.lookup(QStringLiteral("x"))->origin, SymbolOrigin::Maxima);
        QVERIFY(!registry.restoreForCell(QStringLiteral("cell-a"), snapshot));

        // A later Lua write for the same name keeps precedence even after an older snapshot is restored.
        registry.setSymbol(QStringLiteral("x"), QStringLiteral("99"), SymbolOrigin::Lua,
                           QStringLiteral("cell-b"));
        QCOMPARE(registry.lookup(QStringLiteral("x"))->value, QStringLiteral("99"));
        QVERIFY(registry.removeSymbolsForCell(QStringLiteral("cell-b")));
        QVERIFY(registry.removeSymbolsForCell(QStringLiteral("cell-a")));
        QVERIFY(registry.restoreForCell(QStringLiteral("cell-a"), snapshot));
        QCOMPARE(registry.lookup(QStringLiteral("x"))->value, QStringLiteral("1"));

        // clearOrigin removes Maxima symbols and preserves Lua symbols.
        QVERIFY(registry.setSymbol(QStringLiteral("y"), QStringLiteral("2"), SymbolOrigin::Lua,
                                   QStringLiteral("cell-c")));
        QVERIFY(registry.clearOrigin(SymbolOrigin::Maxima));
        QVERIFY(!registry.contains(QStringLiteral("x")));
        QVERIFY(registry.contains(QStringLiteral("y")));
        QVERIFY(!registry.clearOrigin(SymbolOrigin::Maxima));

        registry.clear();
        QVERIFY(registry.entries().isEmpty());
        QVERIFY(!registry.contains(QStringLiteral("y")));
    }

    void testDescribeStableOrdering()
    {
        SymbolRegistry registry;
        registry.replaceSymbolsForCell(
            QStringLiteral("cell-a"), SymbolOrigin::Maxima,
            {{QStringLiteral("zeta"), QStringLiteral("1"), false},
             {QStringLiteral("Alpha"), QStringLiteral("2"), false},
             {QStringLiteral("beta"), QStringLiteral("3"), false}});

        const QString described = registry.describe();
        const QStringList lines = described.split(QLatin1Char('\n'));
        QCOMPARE(lines.size(), 3);
        QCOMPARE(lines.at(0), QStringLiteral("Alpha = 2 [maxima]"));
        QCOMPARE(lines.at(1), QStringLiteral("beta = 3 [maxima]"));
        QCOMPARE(lines.at(2), QStringLiteral("zeta = 1 [maxima]"));

        QCOMPARE(registry.describeForCell(QStringLiteral("cell-a")), described);
        QCOMPARE(registry.describeForCell(QStringLiteral("missing")), QString());

        const QVector<SymbolEntry> entries = registry.entries();
        QCOMPARE(entries.size(), 3);
        QCOMPARE(entries.at(0).name, QStringLiteral("Alpha"));
        QCOMPARE(entries.at(2).name, QStringLiteral("zeta"));

        const QVector<SymbolEntry> forCell = registry.entriesForCell(QStringLiteral("cell-a"));
        QCOMPARE(forCell.size(), 3);
        QCOMPARE(registry.entriesForCell(QStringLiteral("missing")).size(), 0);

        const QVariantList variant = registry.toVariantList();
        QCOMPARE(variant.size(), 3);
        const QVariantMap firstMap = variant.first().toMap();
        QCOMPARE(firstMap.value(QStringLiteral("name")).toString(), QStringLiteral("Alpha"));
        QCOMPARE(firstMap.value(QStringLiteral("origin")).toString(), QStringLiteral("maxima"));
        QCOMPARE(firstMap.value(QStringLiteral("ownerCellId")).toString(), QStringLiteral("cell-a"));
        QCOMPARE(firstMap.value(QStringLiteral("isString")).toBool(), false);
        QCOMPARE(registry.toVariantListForCell(QStringLiteral("cell-a")).size(), 3);
        QCOMPARE(registry.toVariantListForCell(QStringLiteral("missing")).size(), 0);

        // Removing a single symbol by origin is used when Maxima kill() removes a variable.
        QVERIFY(registry.removeSymbol(QStringLiteral("beta"), SymbolOrigin::Maxima));
        QVERIFY(!registry.contains(QStringLiteral("beta")));
        QVERIFY(!registry.removeSymbol(QStringLiteral("beta"), SymbolOrigin::Maxima));
        QVERIFY(registry.contains(QStringLiteral("Alpha")));
    }

    void testFunctionSymbols()
    {
        SymbolRegistry registry;
        QVERIFY(registry.replaceSymbolsForCell(
            QStringLiteral("cell-fn"), SymbolOrigin::Lua,
            {{QStringLiteral("f"), QStringLiteral("function(x) return x + 1 end"), false, true}}));

        const std::optional<SymbolEntry> entry = registry.lookup(QStringLiteral("f"));
        QVERIFY(entry);
        QVERIFY(entry->isFunction);
        QVERIFY(!entry->isString);
        QCOMPARE(entry->value, QStringLiteral("function(x) return x + 1 end"));
        QCOMPARE(entry->origin, SymbolOrigin::Lua);

        const QVariantMap map = registry.toVariantList().first().toMap();
        QVERIFY(map.value(QStringLiteral("isFunction")).toBool());
        QCOMPARE(registry.toVariantListForCell(QStringLiteral("cell-fn")).size(), 1);
        QCOMPARE(registry.describeForCell(QStringLiteral("cell-fn")),
                 QStringLiteral("f = function(x) return x + 1 end [lua]"));

        const QVector<SymbolEntry> snapshot = registry.snapshotForCell(QStringLiteral("cell-fn"));
        QCOMPARE(snapshot.size(), 1);
        QVERIFY(snapshot.first().isFunction);
        QVERIFY(registry.removeSymbolsForCell(QStringLiteral("cell-fn")));
        QVERIFY(registry.restoreForCell(QStringLiteral("cell-fn"), snapshot));
        QVERIFY(registry.lookup(QStringLiteral("f"))->isFunction);

        QCOMPARE(SymbolRegistry::formatForMaxima(*entry), QString());
        QCOMPARE(SymbolRegistry::formatForGnuplot(*entry), QString());

        // Bare functions and ${f}(args) are not valid placeholders; calls use ${f(args)}.
        SymbolRegistry::SubstitutionResult substitution =
            registry.substituteMathPlaceholders(QStringLiteral("${f}"));
        QVERIFY(!substitution.ok);
        QVERIFY(substitution.output.isEmpty());
        QVERIFY2(substitution.error.contains(QStringLiteral("must be called")),
                 qPrintable(substitution.error));
        substitution = registry.substituteMathPlaceholders(QStringLiteral("${f}(4)"));
        QVERIFY(!substitution.ok);
        QVERIFY2(substitution.error.contains(QStringLiteral("must be called")),
                 qPrintable(substitution.error));

        // Function calls are collected for Lua evaluation, then substituted.
        substitution = registry.substituteMathPlaceholders(QStringLiteral("${f(4)} + ${f(4)}"));
        QVERIFY2(substitution.ok, qPrintable(substitution.error));
        QCOMPARE(substitution.pendingLuaCalls, QStringList({QStringLiteral("f(4)")}));
        substitution = registry.substituteMathPlaceholders(
            QStringLiteral("${f(4)} + ${f(4)}"), {{QStringLiteral("f(4)"), QStringLiteral("5")}});
        QVERIFY2(substitution.ok, qPrintable(substitution.error));
        QCOMPARE(substitution.output, QStringLiteral("5 + 5"));
        QVERIFY(substitution.pendingLuaCalls.isEmpty());

        // Multiple arguments work for call collection as well.
        QVERIFY(registry.replaceSymbolsForCell(
            QStringLiteral("cell-fn"), SymbolOrigin::Lua,
            {{QStringLiteral("area"),
              QStringLiteral("function(a, b) return a * b end"), false, true}}));
        substitution = registry.substituteMathPlaceholders(QStringLiteral("${area(2, 3)}"));
        QVERIFY2(substitution.ok, qPrintable(substitution.error));
        QCOMPARE(substitution.pendingLuaCalls, QStringList({QStringLiteral("area(2, 3)")}));
        substitution = registry.substituteMathPlaceholders(
            QStringLiteral("${area(2, 3)}"), {{QStringLiteral("area(2, 3)"), QStringLiteral("6")}});
        QVERIFY2(substitution.ok, qPrintable(substitution.error));
        QCOMPARE(substitution.output, QStringLiteral("6"));

        // Switching the same name between a function and a value is a real change.
        QVERIFY(registry.replaceSymbolsForCell(
            QStringLiteral("cell-fn"), SymbolOrigin::Lua,
            {{QStringLiteral("f"), QStringLiteral("function(x) return x + 1 end"), false, true}}));
        QVERIFY(registry.lookup(QStringLiteral("f"))->isFunction);
        QVERIFY(registry.replaceSymbolsForCell(
            QStringLiteral("cell-fn"), SymbolOrigin::Lua,
            {{QStringLiteral("f"), QStringLiteral("42"), false, false}}));
        QVERIFY(!registry.lookup(QStringLiteral("f"))->isFunction);
        QCOMPARE(registry.lookup(QStringLiteral("f"))->value, QStringLiteral("42"));
    }

    void testFunctionCallPlaceholderParsing()
    {
        SymbolRegistry registry;
        QVERIFY(registry.replaceSymbolsForCell(
            QStringLiteral("cell-fn"), SymbolOrigin::Lua,
            {{QStringLiteral("sum"), QStringLiteral("function(t) return t[1] end"), false, true},
             {QStringLiteral("fmt"), QStringLiteral("function(s) return s end"), false, true},
             {QStringLiteral("f"), QStringLiteral("function(x) return x end"), false, true}}));

        SymbolRegistry::SubstitutionResult result = registry.substituteMathPlaceholders(
            QStringLiteral("${sum({1, 2, 3})} + ${fmt(\"}\")}"));
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(result.pendingLuaCalls,
                 QStringList({QStringLiteral("sum({1, 2, 3})"), QStringLiteral("fmt(\"}\")")}));

        result = registry.substituteMathPlaceholders(
            QStringLiteral("${sum({1, 2, 3})} + ${fmt(\"}\")}"),
            {{QStringLiteral("sum({1, 2, 3})"), QStringLiteral("6")},
             {QStringLiteral("fmt(\"}\")"), QStringLiteral("1")}});
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(result.output, QStringLiteral("6 + 1"));
        QVERIFY(result.pendingLuaCalls.isEmpty());

        result = registry.substituteMathPlaceholders(QStringLiteral("${f(1, )}"));
        QVERIFY(!result.ok);
        QVERIFY(result.output.isEmpty());
        QVERIFY2(result.error.contains(QStringLiteral("Empty argument")),
                 qPrintable(result.error));
    }

    void testFormatForMaxima()
    {
        SymbolEntry maxima;
        maxima.name = QStringLiteral("x");
        maxima.value = QStringLiteral("x^2 + 1");
        maxima.origin = SymbolOrigin::Maxima;
        QCOMPARE(SymbolRegistry::formatForMaxima(maxima), QStringLiteral("x^2 + 1"));

        SymbolEntry luaString;
        luaString.name = QStringLiteral("s");
        luaString.value = QStringLiteral("a\"b\\c");
        luaString.origin = SymbolOrigin::Lua;
        luaString.isString = true;
        QCOMPARE(SymbolRegistry::formatForMaxima(luaString), QStringLiteral("\"a\\\"b\\\\c\""));

        SymbolEntry negative;
        negative.name = QStringLiteral("n");
        negative.value = QStringLiteral("-3");
        negative.origin = SymbolOrigin::Lua;
        QCOMPARE(SymbolRegistry::formatForMaxima(negative), QStringLiteral("(-3)"));

        SymbolEntry negativeFloat;
        negativeFloat.name = QStringLiteral("n");
        negativeFloat.value = QStringLiteral("-3.5");
        negativeFloat.origin = SymbolOrigin::Lua;
        QCOMPARE(SymbolRegistry::formatForMaxima(negativeFloat), QStringLiteral("(-3.5)"));

        SymbolEntry positive;
        positive.name = QStringLiteral("n");
        positive.value = QStringLiteral("3.14");
        positive.origin = SymbolOrigin::Lua;
        QCOMPARE(SymbolRegistry::formatForMaxima(positive), QStringLiteral("3.14"));

        SymbolEntry boolean;
        boolean.name = QStringLiteral("b");
        boolean.value = QStringLiteral("true");
        boolean.origin = SymbolOrigin::Lua;
        QCOMPARE(SymbolRegistry::formatForMaxima(boolean), QStringLiteral("true"));
    }

    void testFormatForGnuplot()
    {
        SymbolEntry maxima;
        maxima.name = QStringLiteral("f");
        maxima.value = QStringLiteral("1/2*x^2");
        maxima.origin = SymbolOrigin::Maxima;
        QCOMPARE(SymbolRegistry::formatForGnuplot(maxima), QStringLiteral("1.0/2*x**2"));

        SymbolEntry luaString;
        luaString.name = QStringLiteral("label");
        luaString.value = QStringLiteral("hello");
        luaString.origin = SymbolOrigin::Lua;
        luaString.isString = true;
        QCOMPARE(SymbolRegistry::formatForGnuplot(luaString), QStringLiteral("hello"));

        SymbolEntry negative;
        negative.name = QStringLiteral("n");
        negative.value = QStringLiteral("-3");
        negative.origin = SymbolOrigin::Lua;
        QCOMPARE(SymbolRegistry::formatForGnuplot(negative), QStringLiteral("(-3)"));

        SymbolEntry positive;
        positive.name = QStringLiteral("n");
        positive.value = QStringLiteral("3.5");
        positive.origin = SymbolOrigin::Lua;
        QCOMPARE(SymbolRegistry::formatForGnuplot(positive), QStringLiteral("3.5"));
    }

    void testSubstituteMathPlaceholders()
    {
        SymbolRegistry registry;
        registry.replaceSymbolsForCell(
            QStringLiteral("cell-a"), SymbolOrigin::Maxima,
            {{QStringLiteral("x"), QStringLiteral("x^2"), false}});
        registry.replaceSymbolsForCell(
            QStringLiteral("cell-b"), SymbolOrigin::Lua,
            {{QStringLiteral("n"), QStringLiteral("42"), false},
             {QStringLiteral("neg"), QStringLiteral("-3"), false},
             {QStringLiteral("s"), QStringLiteral("hi \"there\""), true}});

        auto result = registry.substituteMathPlaceholders(QStringLiteral("${x} + ${n}"));
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(result.output, QStringLiteral("x^2 + 42"));
        QCOMPARE(result.referencedSymbols, QStringList({QStringLiteral("x"), QStringLiteral("n")}));

        result = registry.substituteMathPlaceholders(QStringLiteral("${  x  }"));
        QVERIFY(result.ok);
        QCOMPARE(result.output, QStringLiteral("x^2"));

        result = registry.substituteMathPlaceholders(QStringLiteral("f(${s})"));
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(result.output, QStringLiteral("f(\"hi \\\"there\\\"\")"));

        result = registry.substituteMathPlaceholders(QStringLiteral("-${neg}^2"));
        QVERIFY(result.ok);
        QCOMPARE(result.output, QStringLiteral("-(-3)^2"));

        result = registry.substituteMathPlaceholders(QStringLiteral("\\${x} + ${n}"));
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(result.output, QStringLiteral("${x} + 42"));
        QCOMPARE(result.referencedSymbols, QStringList({QStringLiteral("n")}));

        result = registry.substituteMathPlaceholders(
            QStringLiteral("a /* ${missing} */ + ${n}"));
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(result.output, QStringLiteral("a /* ${missing} */ + 42"));

        result = registry.substituteMathPlaceholders(
            QStringLiteral("a /* outer /* ${missing} */ still */ + ${x}"));
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(result.output, QStringLiteral("a /* outer /* ${missing} */ still */ + x^2"));

        result = registry.substituteMathPlaceholders(QStringLiteral("${missing}"));
        QVERIFY(!result.ok);
        QVERIFY(result.output.isEmpty());
        QVERIFY(result.error.contains(QStringLiteral("Unknown symbol")));

        result = registry.substituteMathPlaceholders(QStringLiteral("${}"));
        QVERIFY(!result.ok);
        QVERIFY(result.error.contains(QStringLiteral("Empty symbol")));

        result = registry.substituteMathPlaceholders(QStringLiteral("${1bad}"));
        QVERIFY(!result.ok);
        QVERIFY(result.error.contains(QStringLiteral("Invalid symbol")));

        result = registry.substituteMathPlaceholders(QStringLiteral("${x"));
        QVERIFY(!result.ok);
        QVERIFY(result.error.contains(QStringLiteral("Unclosed")));

        // Plain text and lone dollar signs pass through unchanged.
        result = registry.substituteMathPlaceholders(QStringLiteral("cost: 5$ (no placeholder)"));
        QVERIFY(result.ok);
        QCOMPARE(result.output, QStringLiteral("cost: 5$ (no placeholder)"));
        QVERIFY(result.referencedSymbols.isEmpty());
    }
};

QTEST_MAIN(TestSymbolRegistry)
#include "tst_symbolregistry.moc"
