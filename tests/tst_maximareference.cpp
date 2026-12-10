#include "engine/MaximaReference.h"

#include <QElapsedTimer>
#include <QFile>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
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

    void testManualBlockParsing()
    {
        const QString sampleRaw = QStringLiteral(
            " 0: diff  (Functions and Variables for Differentiation)\n"
            " 1: diff <1>  (Functions and Variables for Differentiation)\n"
            "Enter space-separated numbers, `all' or `none':\n\n"
            " -- Function: diff\n"
            "          diff (<expr>, <x>)\n"
            "          diff (<expr>, <x>, <n>)\n\n"
            "     Returns the derivative of <expr> with\n"
            "     respect to ‘x’.\n\n"
            "     Examples:\n\n"
            "          (%i1) diff(x^2, x);\n"
            "          (%o1)  2 x\n\n"
            "true\n");

        const QString cleaned = MaximaReference::cleanDescribeOutput(sampleRaw, QStringLiteral("diff"));
        QVERIFY(!cleaned.contains(QStringLiteral("Enter space-separated")));
        QVERIFY(cleaned.contains(QStringLiteral("-- Function: diff")));

        const QVariantList blocks = MaximaReference::parseManualBlocks(cleaned);
        bool hasHeading = false;
        bool hasSig = false;
        bool hasPara = false;
        bool hasCode = false;
        for (const QVariant &v : blocks) {
            const QVariantMap m = v.toMap();
            const QString type = m.value(QStringLiteral("type")).toString();
            const QString text = m.value(QStringLiteral("text")).toString();
            if (type == QStringLiteral("heading") && text.contains(QStringLiteral("Function: diff"))) hasHeading = true;
            if (type == QStringLiteral("signature") && text.contains(QStringLiteral("diff (<expr>, <x>)"))) hasSig = true;
            if (type == QStringLiteral("paragraph") && text.contains(QStringLiteral("<code>x</code>"))) hasPara = true;
            if (type == QStringLiteral("code") && text.contains(QStringLiteral("(%i1) diff(x^2, x);"))) hasCode = true;
        }
        QVERIFY(hasHeading && hasSig && hasPara && hasCode);
    }

    void testLiveMaximaDescribeAndIndex()
    {
        const QString maximaExe = QStandardPaths::findExecutable(QStringLiteral("maxima"));
        if (maximaExe.isEmpty()) {
            QSKIP("maxima binary not found in PATH; skipping live manual lookup test");
        }

        MaximaReference ref;
        ref.setMaximaExecutable(maximaExe);

        // Verify apropos("") symbol indexing works whenever maxima is installed
        QSignalSpy idxSpy(&ref, &MaximaReference::indexedSymbolsChanged);
        ref.refreshSymbolIndex();
        QTRY_VERIFY_WITH_TIMEOUT(ref.indexedSymbolCount() > 500, 15000);

        // Verify live describe() manual lookup (gracefully skip only if maxima-doc is absent)
        QSignalSpy manualSpy(&ref, &MaximaReference::manualStateChanged);
        ref.fetchManualEntry(QStringLiteral("integrate"));
        QTRY_VERIFY_WITH_TIMEOUT(!ref.manualLoading(), 15000);
        if (ref.currentManualText().isEmpty()) {
            QSKIP("Maxima info documentation (maxima-doc) not installed; skipping live describe assertions");
        }
        QVERIFY(ref.currentManualText().contains(QStringLiteral("integrate")));
        QVERIFY(!ref.currentManualBlocks().isEmpty());

        // Multi-entry topic ("diff" prompts for 0/1/2/all) must also load cleanly with structured blocks
        ref.fetchManualEntry(QStringLiteral("diff"));
        QTRY_VERIFY_WITH_TIMEOUT(!ref.manualLoading(), 15000);
        QVERIFY(!ref.currentManualText().isEmpty());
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
    }

    void testNestedComments()
    {
        const QString code = QStringLiteral("/* outer /* inner */ still_comment */ integrate(x, x)");
        const int innerWordPos = code.indexOf(QStringLiteral("still_comment")) + 3;
        const MaximaToken tokInside = MaximaReference::extractTokenAtCursor(code, innerWordPos);
        QVERIFY(tokInside.inStringOrComment);

        const int outerWordPos = code.indexOf(QStringLiteral("integrate")) + 3;
        const MaximaToken tokOutside = MaximaReference::extractTokenAtCursor(code, outerWordPos);
        QVERIFY(!tokOutside.inStringOrComment);
        QCOMPARE(tokOutside.fullWord, QStringLiteral("integrate"));

        const QString callInComment = QStringLiteral("/* outer /* inner */ integrate(x, ");
        MaximaReference ref;
        const QVariantMap ctx = ref.calltipContext(callInComment, callInComment.size(), {});
        QCOMPARE(ctx.value(QStringLiteral("active")).toBool(), false);
    }

    void testTimeoutsAndSetExecutableRefreshesIndex()
    {
#ifdef Q_OS_WIN
        QSKIP("POSIX shell helper script test is Unix-only");
#else
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        auto makeScript = [&](const QString &name, const QByteArray &body) {
            const QString p = dir.filePath(name);
            QFile f(p);
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                f.write(body);
                f.close();
                f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
            }
            return p;
        };

        const QString hangScript = makeScript(QStringLiteral("hang.sh"), "#!/bin/sh\nsleep 10\n");
        const QString idxScript1 = makeScript(QStringLiteral("idx1.sh"), "#!/bin/sh\necho '[alpha_sym, beta_sym]'\n");
        const QString idxScript2 = makeScript(QStringLiteral("idx2.sh"), "#!/bin/sh\necho '[gamma_sym, delta_sym, epsilon_sym]'\n");
        QVERIFY(QFileInfo::exists(hangScript));
        QVERIFY(QFileInfo::exists(idxScript1));
        QVERIFY(QFileInfo::exists(idxScript2));

        // 1. Manual lookup timeout kills hanging process cleanly
        {
            MaximaReference ref;
            ref.setProcessTimeoutMs(150);
            ref.setMaximaExecutable(hangScript);

            QElapsedTimer elapsed;
            elapsed.start();
            ref.fetchManualEntry(QStringLiteral("integrate"));
            QTRY_VERIFY_WITH_TIMEOUT(!ref.manualLoading(), 3000);
            QCOMPARE(ref.currentManualError(), QStringLiteral("Maxima manual lookup timed out."));
            QVERIFY(elapsed.elapsed() < 3000);
        }

        // 2. setMaximaExecutable refreshes m_indexedSymbols even when already populated
        {
            MaximaReference ref;
            ref.setProcessTimeoutMs(3000);
            ref.setMaximaExecutable(idxScript1);
            QTRY_COMPARE_WITH_TIMEOUT(ref.indexedSymbolCount(), 2, 3000);

            ref.setMaximaExecutable(idxScript2);
            QTRY_COMPARE_WITH_TIMEOUT(ref.indexedSymbolCount(), 3, 3000);

            ref.setMaximaExecutable(QString());
            QCOMPARE(ref.indexedSymbolCount(), 0);
        }
#endif
    }
};

QTEST_MAIN(TestMaximaReference)
#include "tst_maximareference.moc"
