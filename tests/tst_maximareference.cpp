#include "engine/MaximaReference.h"

#include <QSignalSpy>
#include <QStandardPaths>
#include <QtTest>

class TestMaximaReference : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testTokenExtraction()
    {
        const MaximaToken t1 = MaximaReference::extractTokenAtCursor(QStringLiteral("diff(integ"), 10);
        QCOMPARE(t1.prefix, QStringLiteral("integ"));
        QCOMPARE(t1.startPos, 5);
        QCOMPARE(t1.endPos, 10);
        QVERIFY(!t1.inStringOrComment);
        QVERIFY(!t1.nextCharIsIdent);
        QVERIFY(t1.restOfLineEmpty);

        // Inside string literal -> suppressed
        const MaximaToken tStr = MaximaReference::extractTokenAtCursor(QStringLiteral("print(\"integ"), 12);
        QVERIFY(tStr.inStringOrComment);

        // Inside /* */ comment -> suppressed
        const MaximaToken tCmt = MaximaReference::extractTokenAtCursor(QStringLiteral("/* integ"), 8);
        QVERIFY(tCmt.inStringOrComment);

        // Mid-word -> nextCharIsIdent true
        const MaximaToken tMid = MaximaReference::extractTokenAtCursor(QStringLiteral("integrate"), 4);
        QVERIFY(tMid.nextCharIsIdent);
        QCOMPARE(tMid.fullWord, QStringLiteral("integrate"));

        // Followed by '(' -> nextCharIsOpenParen true and restOfLineEmpty false
        const MaximaToken tParen = MaximaReference::extractTokenAtCursor(QStringLiteral("integ(x^2, x)"), 5);
        QVERIFY(tParen.nextCharIsOpenParen);
        QVERIFY(!tParen.restOfLineEmpty);
    }

    void testGhostCompletionModesAndPrefixRules()
    {
        MaximaReference ref;

        // Prefix too short (< 2) for normal identifier
        const QVariantMap tooShort = ref.ghostCompletion(QStringLiteral("i"), 1, {}, {}, {}, 2, QStringLiteral("parens"));
        QCOMPARE(tooShort.value(QStringLiteral("available")).toBool(), false);

        // '%' + 1 char triggers Maxima constant completion (%p -> %pi)
        const QVariantMap piGhost = ref.ghostCompletion(QStringLiteral("%p"), 2, {}, {}, {}, 2, QStringLiteral("parens"));
        QCOMPARE(piGhost.value(QStringLiteral("available")).toBool(), true);
        QCOMPARE(piGhost.value(QStringLiteral("name")).toString(), QStringLiteral("%pi"));
        QCOMPARE(piGhost.value(QStringLiteral("ghostSuffix")).toString(), QStringLiteral("i"));
        QCOMPARE(piGhost.value(QStringLiteral("replacementText")).toString(), QStringLiteral("%pi"));

        // Mode: "name"
        const QVariantMap modeName = ref.ghostCompletion(QStringLiteral("integr"), 6, {}, {}, {}, 2, QStringLiteral("name"));
        QCOMPARE(modeName.value(QStringLiteral("available")).toBool(), true);
        QCOMPARE(modeName.value(QStringLiteral("replacementText")).toString(), QStringLiteral("integrate"));
        QCOMPARE(modeName.value(QStringLiteral("ghostSuffix")).toString(), QStringLiteral("ate"));
        QCOMPARE(modeName.value(QStringLiteral("cursorOffset")).toInt(), 9);
        QCOMPARE(modeName.value(QStringLiteral("selectionStart")).toInt(), -1);

        // Mode: "parens"
        const QVariantMap modeParens = ref.ghostCompletion(QStringLiteral("integr"), 6, {}, {}, {}, 2, QStringLiteral("parens"));
        QCOMPARE(modeParens.value(QStringLiteral("available")).toBool(), true);
        QCOMPARE(modeParens.value(QStringLiteral("replacementText")).toString(), QStringLiteral("integrate()"));
        QCOMPARE(modeParens.value(QStringLiteral("ghostSuffix")).toString(), QStringLiteral("ate()"));
        QCOMPARE(modeParens.value(QStringLiteral("cursorOffset")).toInt(), 10);

        // Mode: "params"
        const QVariantMap modeParams = ref.ghostCompletion(QStringLiteral("integr"), 6, {}, {}, {}, 2, QStringLiteral("params"));
        QCOMPARE(modeParams.value(QStringLiteral("available")).toBool(), true);
        QCOMPARE(modeParams.value(QStringLiteral("replacementText")).toString(), QStringLiteral("integrate(expr, x)"));
        QCOMPARE(modeParams.value(QStringLiteral("ghostSuffix")).toString(), QStringLiteral("ate(expr, x)"));
        QCOMPARE(modeParams.value(QStringLiteral("selectionStart")).toInt(), 10);
        QCOMPARE(modeParams.value(QStringLiteral("selectionLength")).toInt(), 4); // "expr"

        // Do not duplicate parens when '(' already follows cursor
        const QVariantMap beforeParen = ref.ghostCompletion(QStringLiteral("integr(x^2, x)"), 6, {}, {}, {}, 2, QStringLiteral("params"));
        QCOMPARE(beforeParen.value(QStringLiteral("available")).toBool(), true);
        QCOMPARE(beforeParen.value(QStringLiteral("replacementText")).toString(), QStringLiteral("integrate"));
        QCOMPARE(beforeParen.value(QStringLiteral("ghostSuffix")).toString(), QStringLiteral("ate"));
    }

    void testUserSessionSymbolPriority()
    {
        MaximaReference ref;

        QVariantMap userFn;
        userFn.insert(QStringLiteral("name"), QStringLiteral("int_custom(a, b)"));
        userFn.insert(QStringLiteral("definition"), QStringLiteral("int_custom(a, b):=a+b"));

        const QVariantMap ghost = ref.ghostCompletion(
            QStringLiteral("int"), 3, {}, {userFn}, {}, 2, QStringLiteral("params"));
        QCOMPARE(ghost.value(QStringLiteral("available")).toBool(), true);
        QCOMPARE(ghost.value(QStringLiteral("name")).toString(), QStringLiteral("int_custom"));
        QCOMPARE(ghost.value(QStringLiteral("source")).toString(), QStringLiteral("session"));
        QCOMPARE(ghost.value(QStringLiteral("replacementText")).toString(), QStringLiteral("int_custom(a, b)"));
    }

    void testCalltipContext()
    {
        MaximaReference ref;

        // First argument
        const QVariantMap c0 = ref.calltipContext(QStringLiteral("integrate(x^2"), 13, {});
        QCOMPARE(c0.value(QStringLiteral("active")).toBool(), true);
        QCOMPARE(c0.value(QStringLiteral("name")).toString(), QStringLiteral("integrate"));
        QCOMPARE(c0.value(QStringLiteral("argIndex")).toInt(), 0);

        // Nested call inside first argument still points to inner function, then after ')' returns to outer
        const QVariantMap inner = ref.calltipContext(QStringLiteral("integrate(sin(x"), 15, {});
        QCOMPARE(inner.value(QStringLiteral("name")).toString(), QStringLiteral("sin"));
        QCOMPARE(inner.value(QStringLiteral("argIndex")).toInt(), 0);

        // Third argument promotes to 4-arg definite integral overload
        const QVariantMap c2 = ref.calltipContext(QStringLiteral("integrate(sin(x), x, 0"), 22, {});
        QCOMPARE(c2.value(QStringLiteral("name")).toString(), QStringLiteral("integrate"));
        QCOMPARE(c2.value(QStringLiteral("argIndex")).toInt(), 2);
        QCOMPARE(c2.value(QStringLiteral("params")).toStringList().size(), 4);

        // Commas inside list brackets do not increment outer argument index
        const QVariantMap bracketed = ref.calltipContext(QStringLiteral("plot2d([sin(x), cos(x)], [x, -1"), 31, {});
        QCOMPARE(bracketed.value(QStringLiteral("name")).toString(), QStringLiteral("plot2d"));
        QCOMPARE(bracketed.value(QStringLiteral("argIndex")).toInt(), 1);
    }

    void testHelpQueryParsingAndLookup()
    {
        const MaximaHelpQuery exactQ = MaximaReference::parseHelpQuery(QStringLiteral("? integrate;"));
        QVERIFY(exactQ.isHelpQuery);
        QVERIFY(exactQ.exact);
        QCOMPARE(exactQ.topic, QStringLiteral("integrate"));

        const MaximaHelpQuery searchQ = MaximaReference::parseHelpQuery(QStringLiteral("?? trig"));
        QVERIFY(searchQ.isHelpQuery);
        QVERIFY(!searchQ.exact);
        QCOMPARE(searchQ.topic, QStringLiteral("trig"));

        const MaximaHelpQuery normalExpr = MaximaReference::parseHelpQuery(QStringLiteral("diff(sin(x), x)"));
        QVERIFY(!normalExpr.isHelpQuery);

        MaximaReference ref;
        QCOMPARE(ref.symbolForHelpLookup(QStringLiteral("integrate(x^2, x)"), 4), QStringLiteral("integrate"));
        // Cursor on whitespace inside call falls back to enclosing function
        QCOMPARE(ref.symbolForHelpLookup(QStringLiteral("integrate(x^2, "), 15), QStringLiteral("integrate"));
    }

    void testLiveMaximaDescribeAndIndex()
    {
        const QString maximaExe = QStandardPaths::findExecutable(QStringLiteral("maxima"));
        if (maximaExe.isEmpty()) {
            QSKIP("maxima binary not found in PATH; skipping live manual lookup test");
        }

        MaximaReference ref;
        ref.setMaximaExecutable(maximaExe);

        QSignalSpy manualSpy(&ref, &MaximaReference::manualStateChanged);
        ref.fetchManualEntry(QStringLiteral("integrate"));
        QTRY_VERIFY_WITH_TIMEOUT(!ref.manualLoading() && !ref.currentManualText().isEmpty(), 10000);
        QVERIFY(ref.currentManualText().contains(QStringLiteral("integrate")));
        QVERIFY(!ref.currentManualBlocks().isEmpty());

        // Multi-entry topic ("diff" prompts for 0/1/2/all) must also load cleanly with structured blocks
        ref.fetchManualEntry(QStringLiteral("diff"));
        QTRY_VERIFY_WITH_TIMEOUT(!ref.manualLoading() && !ref.currentManualText().isEmpty(), 10000);
        QVERIFY(!ref.currentManualText().contains(QStringLiteral("Lisp error")));
        QVERIFY(ref.currentManualText().contains(QStringLiteral("Function: diff")));
        bool hasHeading = false;
        bool hasSig = false;
        bool hasPara = false;
        bool hasCode = false;
        for (const QVariant &v : ref.currentManualBlocks()) {
            const QString type = v.toMap().value(QStringLiteral("type")).toString();
            if (type == QStringLiteral("heading")) hasHeading = true;
            if (type == QStringLiteral("signature")) hasSig = true;
            if (type == QStringLiteral("paragraph")) hasPara = true;
            if (type == QStringLiteral("code")) hasCode = true;
        }
        QVERIFY(hasHeading && hasSig && hasPara && hasCode);

        QSignalSpy idxSpy(&ref, &MaximaReference::indexedSymbolsChanged);
        ref.refreshSymbolIndex();
        QTRY_VERIFY_WITH_TIMEOUT(ref.indexedSymbolCount() > 500, 10000);
    }
};

QTEST_MAIN(TestMaximaReference)
#include "tst_maximareference.moc"
