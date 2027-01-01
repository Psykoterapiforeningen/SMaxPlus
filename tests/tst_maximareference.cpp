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
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QFile::remove(MaximaReference::symbolCacheFilePath());
    }

    void cleanupTestCase()
    {
        QFile::remove(MaximaReference::symbolCacheFilePath());
    }

    void testLimitedResultsMatchFullRanking()
    {
        MaximaReference ref;
        const QVariantList vars = {QVariantMap{{QStringLiteral("name"), QStringLiteral("sin_var")}}};
        const QVariantList funcs = {QVariantMap{{QStringLiteral("name"), QStringLiteral("sin_fn(t)")}}};
        QStringList symbols = {QStringLiteral("sin"), QStringLiteral("sin_var"), QStringLiteral("Sin"),
                               QStringLiteral("sin_fn"), QStringLiteral("asin"), QStringLiteral("asin")};
        for (int i = 200; i >= 0; --i) {
            symbols.append(QStringLiteral("sin_%1").arg(i));
            symbols.append(QStringLiteral("z_sin_%1").arg(i));
        }
        for (const auto &query : {QStringLiteral("sin"), QStringLiteral("si"), QString()}) {
            auto complete = [&](int limit) {
                return ref.completions(query, query.size(), vars, funcs, symbols, QStringLiteral("parens"), limit);
            };
            auto search = [&](int limit) {
                return ref.searchReference(query, QStringLiteral("All"), vars, funcs, symbols, limit);
            };
            const auto allCompletions = complete(0);
            const auto allEntries = search(0);
            for (const int limit : {1, 2, 8, 30, 100, 1000}) {
                QCOMPARE(complete(limit), allCompletions.mid(0, limit));
                QCOMPARE(search(limit), allEntries.mid(0, limit));
            }
        }
    }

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

    void testCompletionListCarriesLinePosition()
    {
        MaximaReference ref;
        const auto midLine = ref.completions(QStringLiteral("i + 2"), 1, {}, {}, {}, QStringLiteral("parens"), 20);
        const auto endOfLine = ref.completions(QStringLiteral("i\n2"), 1, {}, {}, {}, QStringLiteral("parens"), 20);
        QVERIFY(!midLine.isEmpty());
        QVERIFY(!endOfLine.isEmpty());
        QCOMPARE(midLine.first().toMap().value(QStringLiteral("restOfLineEmpty")), QVariant(false));
        QCOMPARE(endOfLine.first().toMap().value(QStringLiteral("restOfLineEmpty")), QVariant(true));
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

    void testManualBlockParsingSixSpaceExampleNoHang()
    {
        // Regression test for Issue #40: a 6-space indented line inside Examples:
        // previously triggered an infinite loop in parseManualBlocks().
        const QString cleaned = QStringLiteral(
            " -- Function: foo\n"
            "          foo (<x>)\n\n"
            "     Computes foo.\n\n"
            "     Examples:\n\n"
            "      foo(1) => 2\n\n"
            "      foo(2) => 4\n\n"
            "     Trailing paragraph.\n");

        const QVariantList blocks = MaximaReference::parseManualBlocks(cleaned);
        bool hasSixSpaceCode = false;
        bool hasTrailingPara = false;
        for (const QVariant &v : blocks) {
            const QVariantMap m = v.toMap();
            const QString type = m.value(QStringLiteral("type")).toString();
            const QString text = m.value(QStringLiteral("text")).toString();
            if (type == QStringLiteral("code")
                && text.contains(QStringLiteral("foo(1) => 2"))
                && text.contains(QStringLiteral("foo(2) => 4"))) {
                hasSixSpaceCode = true;
            }
            if (type == QStringLiteral("paragraph") && text.contains(QStringLiteral("Trailing paragraph."))) {
                hasTrailingPara = true;
            }
        }
        QVERIFY(hasSixSpaceCode);
        QVERIFY(hasTrailingPara);
    }

    void testCleanDescribeOutputPreservesQuotedPrompt()
    {
        // Manual entries like `describe` quote "Enter space-separated numbers" inside examples;
        // cleanDescribeOutput must not truncate the entry.
        const QString describeManual = QStringLiteral(
            ";;; Loading #P\"/usr/lib/ecl/sockets.fas\"\n\n"
            " -- Function: describe\n"
            "          describe (<string>)\n\n"
            "     Displays documentation.\n\n"
            "     Example:\n\n"
            "          (%i1) ?? integ\n"
            "           0: integrate  (Functions and Variables for Integration)\n"
            "          Enter space-separated numbers, `all' or `none': 0\n\n"
            "           -- Function: integrate (<expr>, <x>)\n"
            "true\n");

        const QString cleaned = MaximaReference::cleanDescribeOutput(describeManual, QStringLiteral("describe"));
        QVERIFY(cleaned.contains(QStringLiteral("-- Function: describe")));
        QVERIFY(cleaned.contains(QStringLiteral("Displays documentation.")));
        QVERIFY(cleaned.contains(QStringLiteral("Enter space-separated numbers")));

        // Leading disambiguation menu (even with leading Lisp diagnostics and wrapped lines) IS stripped.
        const QString menuRaw = QStringLiteral(
            ";;; Loading #P\"/usr/lib/ecl/sockets.fas\"\n\n"
            " 0: integrate_use_rootsof  (Functions and Variables for\n"
            "    Integration)\n"
            " 1: integrate  (Functions and Variables for Integration)\n"
            "Enter space-separated numbers, `all' or `none': \n\n"
            " -- Function: integrate\n\n"
            "     Computes an integral.\n"
            "true\n");

        const QString cleanedMenu = MaximaReference::cleanDescribeOutput(menuRaw, QStringLiteral("integrate"));
        QVERIFY(!cleanedMenu.contains(QStringLiteral("Enter space-separated numbers")));
        QVERIFY(cleanedMenu.contains(QStringLiteral("-- Function: integrate")));
        QVERIFY(cleanedMenu.contains(QStringLiteral("Computes an integral.")));
    }

    void testCaseSensitiveSymbolDeduplication()
    {
        // parseAproposOutput preserves case-distinct symbols
        const QStringList apropos = MaximaReference::parseAproposOutput(QStringLiteral("[X, x, Foo, foo, foo]"));
        QCOMPARE(apropos.size(), 4);
        QVERIFY(apropos.contains(QStringLiteral("X")));
        QVERIFY(apropos.contains(QStringLiteral("x")));
        QVERIFY(apropos.contains(QStringLiteral("Foo")));
        QVERIFY(apropos.contains(QStringLiteral("foo")));

        MaximaReference ref;
        QVariantMap varUpper;
        varUpper.insert(QStringLiteral("name"), QStringLiteral("Xval"));
        varUpper.insert(QStringLiteral("value"), QStringLiteral("10"));
        QVariantMap varLower;
        varLower.insert(QStringLiteral("name"), QStringLiteral("xval"));
        varLower.insert(QStringLiteral("value"), QStringLiteral("20"));

        const QVariantList userVars = {varUpper, varLower};
        const QStringList sessionSyms = {QStringLiteral("AlphaSym"), QStringLiteral("alphasym")};

        // completions() preserves both Xval and xval, and both AlphaSym and alphasym
        const QVariantList varComps = ref.completions(QStringLiteral("xv"), 2, userVars, {}, sessionSyms);
        QStringList varNames;
        for (const QVariant &v : varComps) {
            varNames.append(v.toMap().value(QStringLiteral("name")).toString());
        }
        QVERIFY(varNames.contains(QStringLiteral("Xval")));
        QVERIFY(varNames.contains(QStringLiteral("xval")));

        const QVariantList symComps = ref.completions(QStringLiteral("alpha"), 5, userVars, {}, sessionSyms);
        QStringList symNames;
        for (const QVariant &v : symComps) {
            symNames.append(v.toMap().value(QStringLiteral("name")).toString());
        }
        QVERIFY(symNames.contains(QStringLiteral("AlphaSym")));
        QVERIFY(symNames.contains(QStringLiteral("alphasym")));

        // searchReference() preserves both Xval and xval
        const QVariantList searchRes = ref.searchReference(QStringLiteral("xval"), QStringLiteral("All"), userVars, {}, sessionSyms);
        QStringList searchNames;
        for (const QVariant &v : searchRes) {
            searchNames.append(v.toMap().value(QStringLiteral("name")).toString());
        }
        QVERIFY(searchNames.contains(QStringLiteral("Xval")));
        QVERIFY(searchNames.contains(QStringLiteral("xval")));
    }

    void testManualCacheCaseSensitivityAndFailureRecovery()
    {
#ifndef Q_OS_UNIX
        QSKIP("POSIX shell mock executable test runs on Unix only");
#else
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString sentinelPath = tempDir.filePath(QStringLiteral("failed_once"));
        const QString mockMaximaPath = tempDir.filePath(QStringLiteral("mock_maxima.sh"));

        QFile script(mockMaximaPath);
        QVERIFY(script.open(QIODevice::WriteOnly | QIODevice::Text));
        const QString scriptContent = QStringLiteral(
            "#!/bin/sh\n"
            "args=\"$*\"\n"
            "payload=\"$args\"\n"
            "for arg in \"$@\"; do\n"
            "  case \"$arg\" in\n"
            "    --batch=*)\n"
            "      batch_file=\"${arg#--batch=}\"\n"
            "      if [ -f \"$batch_file\" ]; then\n"
            "        payload=\"$(cat \"$batch_file\")\"\n"
            "      fi\n"
            "      ;;\n"
            "  esac\n"
            "done\n"
            "case \"$payload\" in\n"
            "  *'apropos'*) echo '[li, LI]'; exit 0 ;;\n"
            "  *'\"LI\"'*) echo 'No exact match found for topic \"LI\".'; exit 0 ;;\n"
            "  *'\"li\"'*)\n"
            "    printf ' -- Function: li\\n\\n     Polylogarithm function.\\ntrue\\n'\n"
            "    exit 0\n"
            "    ;;\n"
            "  *'\"retry_topic\"'*)\n"
            "    if [ ! -f '%1' ]; then\n"
            "      touch '%1'\n"
            "      exit 1\n"
            "    fi\n"
            "    printf ' -- Function: retry_topic\\n\\n     Recovered after transient failure.\\ntrue\\n'\n"
            "    exit 0\n"
            "    ;;\n"
            "esac\n"
            "exit 0\n")
                                          .arg(sentinelPath);
        script.write(scriptContent.toUtf8());
        script.close();
        QVERIFY(script.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));

        MaximaReference ref;
        ref.setMaximaExecutable(mockMaximaPath);

        // 1. Looking up "LI" (no match) must NOT poison the cache for "li"
        ref.fetchManualEntry(QStringLiteral("LI"));
        QTRY_VERIFY_WITH_TIMEOUT(!ref.manualLoading(), 5000);
        QVERIFY(ref.currentManualText().isEmpty());
        QVERIFY(!ref.currentManualError().isEmpty());

        ref.fetchManualEntry(QStringLiteral("li"));
        QTRY_VERIFY_WITH_TIMEOUT(!ref.manualLoading(), 5000);
        QVERIFY(ref.currentManualError().isEmpty());
        QVERIFY(ref.currentManualText().contains(QStringLiteral("Polylogarithm function.")));

        // 2. Non-zero exit code must NOT be cached as an empty entry
        ref.fetchManualEntry(QStringLiteral("retry_topic"));
        QTRY_VERIFY_WITH_TIMEOUT(!ref.manualLoading(), 5000);
        QVERIFY(ref.currentManualText().isEmpty());
        QVERIFY(ref.currentManualError().contains(QStringLiteral("Failed")));

        // Retrying the same topic must re-invoke Maxima and succeed
        ref.fetchManualEntry(QStringLiteral("retry_topic"));
        QTRY_VERIFY_WITH_TIMEOUT(!ref.manualLoading(), 5000);
        QVERIFY(ref.currentManualError().isEmpty());
        QVERIFY(ref.currentManualText().contains(QStringLiteral("Recovered after transient failure.")));
#endif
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

        // `describe` manual entry itself quotes "Enter space-separated numbers" in its example
        ref.fetchManualEntry(QStringLiteral("describe"));
        QTRY_VERIFY_WITH_TIMEOUT(!ref.manualLoading(), 15000);
        QVERIFY(ref.currentManualText().contains(QStringLiteral("Function: describe")));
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

        // 3. setMaximaExecutable cancels in-flight manual lookup and clears loading state
        {
            MaximaReference ref;
            ref.setProcessTimeoutMs(10000);
            ref.setMaximaExecutable(hangScript);

            QSignalSpy manualSpy(&ref, &MaximaReference::manualStateChanged);
            ref.fetchManualEntry(QStringLiteral("integrate"));
            QVERIFY(ref.manualLoading());

            QElapsedTimer elapsed;
            elapsed.start();
            ref.setMaximaExecutable(idxScript1);
            QVERIFY(!ref.manualLoading());
            QVERIFY(manualSpy.count() >= 2);
            QVERIFY(elapsed.elapsed() < 3000);
        }
#endif
    }

    void testBuildManualLookupScriptAndBatchNoiseCleaning()
    {
        const QString script = MaximaReference::buildManualLookupScript(QStringLiteral("diff\" & | ^ \\x"));
        QVERIFY(script.contains(QStringLiteral(":lisp")));
        QVERIFY(script.contains(QStringLiteral("*standard-input*")));
        QVERIFY(script.contains(QStringLiteral("*query-io*")));
        QVERIFY(script.contains(QStringLiteral("($describe)")));
        QVERIFY(script.contains(QStringLiteral("\"diff\\\" & | ^ \\\\x\"")));

        const QString noisy = QStringLiteral(
            "batch(\"/tmp/smaxplus-manual-abc123.mac\")\n"
            "\n"
            " -- Function: diff\n"
            "     Computes derivative.\n"
            "true\n");
        const QString cleaned = MaximaReference::cleanDescribeOutput(noisy, QStringLiteral("diff"));
        QVERIFY(!cleaned.contains(QStringLiteral("batch(")));
        QVERIFY(cleaned.contains(QStringLiteral("-- Function: diff")));
    }

    void testAproposUserFuncCategoriesAndSearchLookup()
    {
        QCOMPARE(MaximaReference::parseAproposOutput(QStringLiteral("[alpha, beta, __smax_x, ?foo, invalid_name!]")),
                 QStringList({QStringLiteral("alpha"), QStringLiteral("beta")}));
        QCOMPARE(MaximaReference::parseAproposOutput(QStringLiteral("prefix\n[gamma,\n delta]\nsuffix")),
                 QStringList({QStringLiteral("delta"), QStringLiteral("gamma")}));
        QCOMPARE(MaximaReference::parseAproposOutput(QStringLiteral("no brackets here")), QStringList());

        QString base;
        QStringList params;
        MaximaReference::parseUserFunctionSpec(QStringLiteral("f(x, y)"), &base, &params);
        QCOMPARE(base, QStringLiteral("f"));
        QCOMPARE(params, QStringList({QStringLiteral("x"), QStringLiteral("y")}));
        MaximaReference::parseUserFunctionSpec(QStringLiteral("g()"), &base, &params);
        QCOMPARE(base, QStringLiteral("g"));
        QVERIFY(params.isEmpty());
        MaximaReference::parseUserFunctionSpec(QStringLiteral("h"), &base, &params);
        QCOMPARE(base, QStringLiteral("h"));
        QVERIFY(params.isEmpty());

        MaximaReference ref;
        const QStringList cats = ref.categories();
        QVERIFY(!cats.isEmpty());
        QCOMPARE(cats.first(), QStringLiteral("All"));
        QVERIFY(cats.contains(QStringLiteral("Calculus")));
        QVERIFY(cats.contains(QStringLiteral("Algebra")));
        QVERIFY(cats.contains(QStringLiteral("Matrices")));

        const QVariantList vars = {QVariantMap{{QStringLiteral("name"), QStringLiteral("mymat")},
                                               {QStringLiteral("value"), QStringLiteral("matrix([1,2],[3,4])")}}};
        const QVariantList funcs = {QVariantMap{{QStringLiteral("name"), QStringLiteral("f(x, y)")},
                                                {QStringLiteral("definition"), QStringLiteral("x^2 + y")}}};
        const QStringList symbols = {QStringLiteral("integrate"), QStringLiteral("solve"), QStringLiteral("matrix")};

        const auto all = ref.searchReference(QString(), QStringLiteral("All"), vars, funcs, symbols);
        QVERIFY(all.size() > 3);
        const auto matrixOnly = ref.searchReference(QString(), QStringLiteral("Matrices"), vars, funcs, symbols);
        QVERIFY(!matrixOnly.isEmpty());
        for (const QVariant &v : matrixOnly) {
            QCOMPARE(v.toMap().value(QStringLiteral("category")).toString(), QStringLiteral("Matrices"));
        }

        const auto integrate = ref.searchReference(QStringLiteral("integrate"), QStringLiteral("All"), vars, funcs, symbols);
        QVERIFY(!integrate.isEmpty());
        QCOMPARE(integrate.first().toMap().value(QStringLiteral("name")).toString(), QStringLiteral("integrate"));

        const auto substring = ref.searchReference(QStringLiteral("mymat"), QStringLiteral("All"), vars, funcs, symbols);
        QVERIFY(!substring.isEmpty());
        QCOMPARE(substring.first().toMap().value(QStringLiteral("name")).toString(), QStringLiteral("mymat"));

        const auto builtin = ref.lookupEntry(QStringLiteral("integrate"), vars, funcs);
        QVERIFY(builtin.value(QStringLiteral("found")).toBool());
        QVERIFY(builtin.value(QStringLiteral("curated")).toBool());
        QCOMPARE(builtin.value(QStringLiteral("name")).toString(), QStringLiteral("integrate"));

        const auto variable = ref.lookupEntry(QStringLiteral("mymat"), vars, funcs);
        QVERIFY(variable.value(QStringLiteral("found")).toBool());
        QCOMPARE(variable.value(QStringLiteral("kind")).toString(), QStringLiteral("variable"));
        QCOMPARE(variable.value(QStringLiteral("category")).toString(), QStringLiteral("Session"));

        const auto function = ref.lookupEntry(QStringLiteral("f"), vars, funcs);
        QVERIFY(function.value(QStringLiteral("found")).toBool());
        QCOMPARE(function.value(QStringLiteral("kind")).toString(), QStringLiteral("function"));
        QCOMPARE(function.value(QStringLiteral("params")).toStringList(), QStringList({QStringLiteral("x"), QStringLiteral("y")}));

        const auto unknown = ref.lookupEntry(QStringLiteral("definitely-unknown-symbol"), vars, funcs);
        QVERIFY(unknown.value(QStringLiteral("found")).toBool());
        QCOMPARE(unknown.value(QStringLiteral("curated")).toBool(), false);
        QCOMPARE(unknown.value(QStringLiteral("kind")).toString(), QStringLiteral("symbol"));
    }

    void testSymbolIndexDiskCache()
    {
#ifdef Q_OS_WIN
        QSKIP("POSIX shell helper script test is Unix-only");
#else
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString cachePath = MaximaReference::symbolCacheFilePath();
        QVERIFY(!cachePath.isEmpty());
        QFile::remove(cachePath);

        const QString countLog = dir.filePath(QStringLiteral("runs.log"));
        const QString scriptPath = dir.filePath(QStringLiteral("mock_maxima.sh"));
        auto writeScript = [&](const QByteArray &symbols) {
            QFile f(scriptPath);
            if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
            f.write("#!/bin/sh\necho run >> \"");
            f.write(countLog.toUtf8());
            f.write("\"\necho '");
            f.write(symbols);
            f.write("'\n");
            f.close();
            return f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        };
        auto runCount = [&]() {
            QFile f(countLog);
            if (!f.open(QIODevice::ReadOnly)) return 0;
            return int(f.readAll().count('\n'));
        };

        QVERIFY(writeScript("[cache_a, cache_b, cache_c]"));

        // 1. Cold cache: runs script and writes cache file.
        {
            MaximaReference ref;
            ref.setProcessTimeoutMs(3000);
            ref.setMaximaExecutable(scriptPath);
            QTRY_COMPARE_WITH_TIMEOUT(ref.indexedSymbolCount(), 3, 3000);
            QCOMPARE(runCount(), 1);
            QVERIFY(QFileInfo::exists(cachePath));
        }

        // 2. Warm cache: loads from disk without re-running script.
        {
            MaximaReference ref;
            ref.setProcessTimeoutMs(3000);
            ref.setMaximaExecutable(scriptPath);
            QTRY_COMPARE_WITH_TIMEOUT(ref.indexedSymbolCount(), 3, 3000);
            QCOMPARE(runCount(), 1);
        }

        // 3. Corrupted cache falls back to running script.
        {
            QFile cf(cachePath);
            QVERIFY(cf.open(QIODevice::WriteOnly | QIODevice::Truncate));
            cf.write("garbage\n");
            cf.close();

            MaximaReference ref;
            ref.setProcessTimeoutMs(3000);
            ref.setMaximaExecutable(scriptPath);
            QTRY_COMPARE_WITH_TIMEOUT(ref.indexedSymbolCount(), 3, 3000);
            QCOMPARE(runCount(), 2);
        }

        // 4. Modifying executable invalidates cache and refreshes symbols.
        QVERIFY(writeScript("[cache_a, cache_b, cache_c, cache_d]"));
        {
            MaximaReference ref;
            ref.setProcessTimeoutMs(3000);
            ref.setMaximaExecutable(scriptPath);
            QTRY_COMPARE_WITH_TIMEOUT(ref.indexedSymbolCount(), 4, 3000);
            QCOMPARE(runCount(), 3);
        }

        QFile::remove(cachePath);
#endif
    }

    void testUnicodeCaseInsensitiveMatching()
    {
        MaximaReference ref;
        const QStringList symbols = {
            QStringLiteral("α_one"),
            QStringLiteral("Α_two"),
            QStringLiteral("beta_α"),
            QStringLiteral("gamma"),
            QStringLiteral("GAMMA_2"),
        };

        const auto greekComp = ref.completions(QStringLiteral("α"), 1, {}, {}, symbols, QStringLiteral("parens"), 10);
        QVERIFY(greekComp.size() >= 3);
        QVERIFY(greekComp.first().toMap().value(QStringLiteral("name")).toString().startsWith(QStringLiteral("α"), Qt::CaseInsensitive));

        const auto greekSearch = ref.searchReference(QStringLiteral("Α"), QStringLiteral("All"), {}, {}, symbols, 10);
        QVERIFY(greekSearch.size() >= 3);

        const auto asciiDup = ref.searchReference(QStringLiteral("gamma"), QStringLiteral("All"), {}, {}, symbols, 2);
        QCOMPARE(asciiDup.size(), 2);
        QCOMPARE(asciiDup.at(0).toMap().value(QStringLiteral("name")).toString(), QStringLiteral("gamma"));
        QCOMPARE(asciiDup.at(1).toMap().value(QStringLiteral("name")).toString(), QStringLiteral("GAMMA_2"));
    }
};

QTEST_MAIN(TestMaximaReference)
#include "tst_maximareference.moc"
