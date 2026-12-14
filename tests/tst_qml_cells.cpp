#include "QmlTestHelper.h"

#include <QImage>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

class TestQmlCells : public QObject
{
    Q_OBJECT

private:
    static QVariantMap baseProps(NotebookDocument &doc, int row)
    {
        QVariantMap props;
        const auto map = doc.cellModel()->getCellMap(row);
        for (auto it = map.cbegin(); it != map.cend(); ++it) {
            props.insert(it.key(), it.value());
        }
        props.insert(QStringLiteral("document"), QVariant::fromValue(&doc));
        props.insert(QStringLiteral("cellRow"), row);
        return props;
    }

    static QQuickItem *findVisualItemByName(QQuickItem *root, const QString &name)
    {
        if (!root) {
            return nullptr;
        }
        if (root->objectName() == name) {
            return root;
        }
        for (QQuickItem *child : root->childItems()) {
            if (QQuickItem *found = findVisualItemByName(child, name)) {
                return found;
            }
        }
        return nullptr;
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QmlTestHelper::registerTypes();
    }

    void testEditorFocusJs()
    {
        QQmlEngine engine;
        QmlTestHelper::registerTypes();
        const QString qml = QStringLiteral(R"(
            import QtQuick
            import "%1/EditorFocus.js" as EditorFocus

            Item {
                id: root
                width: 300
                height: 100
                property bool navigateOnTab: false
                property bool lastReturn: false

                TextInput { id: first; objectName: "first"; focus: true; activeFocusOnTab: true; y: 0; width: 100; height: 20; text: "first"
                    Keys.onPressed: (event) => root.lastReturn = EditorFocus.move(first, event, root.navigateOnTab) }
                TextInput { id: middle; objectName: "middle"; focus: true; activeFocusOnTab: true; y: 30; width: 100; height: 20; text: "middle"
                    Keys.onPressed: (event) => root.lastReturn = EditorFocus.move(middle, event, root.navigateOnTab) }
                TextInput { id: last; objectName: "last"; focus: true; activeFocusOnTab: true; y: 60; width: 100; height: 20; text: "last"
                    Keys.onPressed: (event) => root.lastReturn = EditorFocus.move(last, event, root.navigateOnTab) }
            }
        )").arg(QStringLiteral(SMAXPLUS_QML_URL));
        auto rootObject = QmlTestHelper::createFromQml(engine, qml);
        QVERIFY(rootObject);
        auto host = QmlTestHelper::hostInWindow(std::move(rootObject), 300, 100);
        QVERIFY(host);
        auto &root = host.root;
        QQuickItem *first = root->findChild<QQuickItem *>(QStringLiteral("first"));
        QQuickItem *middle = root->findChild<QQuickItem *>(QStringLiteral("middle"));
        QQuickItem *last = root->findChild<QQuickItem *>(QStringLiteral("last"));
        QVERIFY(first && middle && last);

        middle->forceActiveFocus();
        QTRY_VERIFY(middle->hasActiveFocus());
        root->setProperty("navigateOnTab", false);
        QKeyEvent tabPress(QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier);
        QCoreApplication::sendEvent(middle, &tabPress);
        QCOMPARE(root->property("lastReturn").toBool(), false);
        middle->forceActiveFocus();
        QTRY_VERIFY(middle->hasActiveFocus());

        root->setProperty("navigateOnTab", true);
        QKeyEvent tabNav(QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier);
        QCoreApplication::sendEvent(middle, &tabNav);
        QTRY_VERIFY(last->hasActiveFocus());
        QCOMPARE(root->property("lastReturn").toBool(), true);

        middle->forceActiveFocus();
        QTRY_VERIFY(middle->hasActiveFocus());
        root->setProperty("navigateOnTab", false);
        QKeyEvent ctrlTab(QEvent::KeyPress, Qt::Key_Tab, Qt::ControlModifier);
        QCoreApplication::sendEvent(middle, &ctrlTab);
        QTRY_VERIFY(last->hasActiveFocus());

        middle->forceActiveFocus();
        QTRY_VERIFY(middle->hasActiveFocus());
        QKeyEvent shiftTab(QEvent::KeyPress, Qt::Key_Tab, Qt::ShiftModifier);
        QCoreApplication::sendEvent(middle, &shiftTab);
        QTRY_VERIFY(first->hasActiveFocus());

        middle->forceActiveFocus();
        QTRY_VERIFY(middle->hasActiveFocus());
        QKeyEvent backtab(QEvent::KeyPress, Qt::Key_Backtab, Qt::ShiftModifier);
        QCoreApplication::sendEvent(middle, &backtab);
        QTRY_VERIFY(first->hasActiveFocus());

        middle->forceActiveFocus();
        QTRY_VERIFY(middle->hasActiveFocus());
        QKeyEvent altTab(QEvent::KeyPress, Qt::Key_Tab, Qt::AltModifier);
        QCoreApplication::sendEvent(middle, &altTab);
        QCOMPARE(root->property("lastReturn").toBool(), false);
        QKeyEvent metaTab(QEvent::KeyPress, Qt::Key_Tab, Qt::MetaModifier);
        QCoreApplication::sendEvent(middle, &metaTab);
        QCOMPARE(root->property("lastReturn").toBool(), false);
        QKeyEvent keyA(QEvent::KeyPress, Qt::Key_A, Qt::NoModifier, QStringLiteral("a"));
        QCoreApplication::sendEvent(middle, &keyA);
        QCOMPARE(root->property("lastReturn").toBool(), false);

    }

    void testMarkdownCellCard()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString id = doc.addMarkdownCell();
        const int row = doc.cellModel()->indexOfId(id);
        doc.cellModel()->updateInput(row, QStringLiteral("# Heading\nBody"));

        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings);
        auto props = baseProps(doc, row);
        props.insert(QStringLiteral("cellInput"), QStringLiteral("# Heading\nBody"));
        props.insert(QStringLiteral("cellEditing"), false);
        props.insert(QStringLiteral("cellCollapsed"), false);
        props.insert(QStringLiteral("cellSummary"), QStringLiteral("Heading"));
        props.insert(QStringLiteral("cellTitle"), QString());
        auto cardObject = QmlTestHelper::createFromFile(engine, QStringLiteral("MarkdownCellCard.qml"), props);
        QVERIFY(cardObject);
        auto host = QmlTestHelper::hostInWindow(std::move(cardObject), 700, 500);
        QVERIFY(host);
        auto &card = host.root;

        QQuickItem *rendered = QmlTestHelper::findItemByText(card.get(), QStringLiteral("# Heading\nBody"));
        QVERIFY(rendered);
        QTRY_VERIFY(rendered->isVisible());

        QQuickItem *editButton = QmlTestHelper::findItemByText(card.get(), QStringLiteral("Edit"));
        QVERIFY(editButton);
        QVERIFY(QMetaObject::invokeMethod(editButton, "click"));
        QCOMPARE(doc.cellModel()->cellAt(row)->editing, true);

        card->setProperty("cellEditing", true);
        QQuickItem *editor = QmlTestHelper::findItemByAccessibleName(card.get(), QStringLiteral("Markdown cell input"));
        QVERIFY(editor);
        QTRY_VERIFY(editor->isVisible());
        editor->setProperty("text", QStringLiteral("New body"));
        QTRY_COMPARE(doc.cellModel()->cellAt(row)->input, QStringLiteral("New body"));

        QmlTestHelper::sendKey(editor, Qt::Key_Return, Qt::ShiftModifier);
        QCOMPARE(doc.cellModel()->cellAt(row)->editing, false);

        QQuickItem *collapseButton = QmlTestHelper::findItemByAccessibleName(card.get(), QStringLiteral("Collapse cell"));
        QVERIFY(collapseButton);
        QVERIFY(QMetaObject::invokeMethod(collapseButton, "click"));
        QCOMPARE(doc.cellModel()->cellAt(row)->collapsed, true);
        card->setProperty("cellCollapsed", true);
        card->setProperty("cellSummary", QStringLiteral("New body"));
        QQuickItem *summary = QmlTestHelper::findItemByText(card.get(), QStringLiteral("New body"), true);
        QVERIFY(summary);
        QTRY_VERIFY(summary->isVisible());

        card->setProperty("cellCollapsed", false);
        doc.addMathCell();
        QCOMPARE(doc.cellModel()->rowCount(), 2);
        QQuickItem *down = QmlTestHelper::findItemByAccessibleName(card.get(), QStringLiteral("Move cell down"));
        QVERIFY(down);
        QVERIFY(QMetaObject::invokeMethod(down, "click"));
        QCOMPARE(doc.cellModel()->cellAt(1)->id, id);

        card->setProperty("cellRow", 1);
        QCoreApplication::processEvents();
        QQuickItem *up = QmlTestHelper::findItemByAccessibleName(card.get(), QStringLiteral("Move cell up"));
        QVERIFY(up);
        QVERIFY(QMetaObject::invokeMethod(up, "click"));
        QCOMPARE(doc.cellModel()->cellAt(0)->id, id);

        QQuickItem *remove = QmlTestHelper::findItemByAccessibleName(card.get(), QStringLiteral("Delete cell"));
        QVERIFY(remove);
        QVERIFY(QMetaObject::invokeMethod(remove, "click"));
        QCOMPARE(doc.cellModel()->rowCount(), 1);

    }

    void testLuaCellCard()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString id = doc.addLuaCell();
        const int row = doc.cellModel()->indexOfId(id);
        doc.cellModel()->updateInput(row, QStringLiteral("a = 1\nprint(a)"));

        QQmlEngine engine;
        WorkspaceManager workspace(&settings);
        QmlTestHelper::setupContext(engine, &settings, &workspace);
        auto props = baseProps(doc, row);
        props.insert(QStringLiteral("cellInput"), doc.cellModel()->cellAt(row)->input);
        props.insert(QStringLiteral("executionCount"), 0);
        props.insert(QStringLiteral("cellBusy"), false);
        props.insert(QStringLiteral("luaOutput"), QString());
        props.insert(QStringLiteral("luaHasValue"), false);
        props.insert(QStringLiteral("luaDiagnostics"), QVariantList());
        props.insert(QStringLiteral("errorMessage"), QString());
        props.insert(QStringLiteral("cellCollapsed"), false);
        props.insert(QStringLiteral("cellSummary"), QStringLiteral("a = 1"));
        props.insert(QStringLiteral("cellTitle"), QString());
        auto cardObject = QmlTestHelper::createFromFile(engine, QStringLiteral("LuaCellCard.qml"), props);
        QVERIFY(cardObject);
        auto host = QmlTestHelper::hostInWindow(std::move(cardObject), 700, 500);
        QVERIFY(host);
        auto &card = host.root;

        QQuickItem *editor = QmlTestHelper::findItemByAccessibleName(card.get(), QStringLiteral("Lua cell input"));
        QVERIFY(editor);
        QTRY_VERIFY(editor->isVisible());
        editor->setProperty("text", QStringLiteral("b = 2"));
        QTRY_COMPARE(doc.cellModel()->cellAt(row)->input, QStringLiteral("b = 2"));

        // External input changes (Undo/Redo, MCP update_cell) must flow back
        // into the editor without breaking the current cursor position.
        card->setProperty("cellInput", QStringLiteral("a = 1"));
        QTRY_COMPARE(editor->property("text").toString(), QStringLiteral("a = 1"));

        // Diagnostics from the model surface as a "Problems" block under the
        // editor, and vanish again when the diagnostics are cleared.
        QQuickItem *syntaxBox =
            QmlTestHelper::findItemByObjectName(card.get(), QStringLiteral("luaSyntaxBox"));
        QVERIFY(syntaxBox);
        QVERIFY(!syntaxBox->isVisible());

        QVariantMap diagnostic;
        diagnostic.insert(QStringLiteral("line"), 3);
        diagnostic.insert(QStringLiteral("message"), QStringLiteral("unexpected symbol near '='"));
        card->setProperty("luaDiagnostics", QVariantList{diagnostic});
        QTRY_VERIFY(syntaxBox->isVisible());
        QVERIFY(QmlTestHelper::findItemByText(
            card.get(), QStringLiteral("Line 3: unexpected symbol near '='")));

        // A finding that carries a column, as luacheck and the language server
        // report them, shows it next to the line.
        QVariantMap lintDiagnostic;
        lintDiagnostic.insert(QStringLiteral("line"), 2);
        lintDiagnostic.insert(QStringLiteral("column"), 7);
        lintDiagnostic.insert(QStringLiteral("message"),
                              QStringLiteral("(W211) unused variable 'x'"));
        card->setProperty("luaDiagnostics", QVariantList{lintDiagnostic});
        QTRY_VERIFY(QmlTestHelper::findItemByText(
            card.get(), QStringLiteral("Line 2, column 7: (W211) unused variable 'x'")));

        card->setProperty("luaDiagnostics", QVariantList());
        QTRY_VERIFY(!syntaxBox->isVisible());

        QSignalSpy evalSpy(&doc, &NotebookDocument::cellEvaluationFinished);
        QQuickItem *evaluate = QmlTestHelper::findItemByText(card.get(), QStringLiteral("Evaluate"));
        QVERIFY(evaluate);
        QVERIFY(QMetaObject::invokeMethod(evaluate, "click"));
        QTRY_VERIFY_WITH_TIMEOUT(evalSpy.count() >= 1, 15000);
        QCOMPARE(evalSpy.last().at(2).toBool(), true);

        card->setProperty("luaOutput", QStringLiteral("one\ntwo\nthree\nfour\nfive\n"));
        card->setProperty("luaHasValue", true);
        card->setProperty("executionCount", 2);
        QQuickItem *output = QmlTestHelper::findItemByText(card.get(), QStringLiteral("one\ntwo\nthree\nfour\nfive\n"));
        QVERIFY(output);
        QTRY_VERIFY(output->isVisible());

        QQuickItem *outputBox = findVisualItemByName(qobject_cast<QQuickItem *>(card.get()), QStringLiteral("luaOutputBox"));
        QQuickItem *outputColumn = findVisualItemByName(qobject_cast<QQuickItem *>(card.get()), QStringLiteral("luaOutputColumn"));
        QVERIFY(outputBox);
        QVERIFY(outputColumn);
        QTRY_VERIFY(outputBox->implicitHeight() >= outputColumn->implicitHeight() + 8.0);

        card->setProperty("errorMessage", QStringLiteral("line 1: boom"));
        QVERIFY(QmlTestHelper::findItemByText(card.get(), QStringLiteral("line 1: boom")));

        card->setProperty("cellTitle", QStringLiteral("Script setup"));
        QVERIFY(QmlTestHelper::findItemByText(card.get(), QStringLiteral("Script setup"), true));

        // File actions: "Open in external editor" needs cell text, and
        // "Reload from file" only appears once a file exists.
        doc.setLuaCellFileUrlOpener([](const QUrl &) { return true; });
        QQuickItem *openButton = QmlTestHelper::findItemByAccessibleName(
            card.get(), QStringLiteral("Open in external editor"));
        QQuickItem *reloadButton = QmlTestHelper::findItemByAccessibleName(
            card.get(), QStringLiteral("Reload from file"));
        QVERIFY(openButton);
        QVERIFY(reloadButton);
        QVERIFY(!reloadButton->isVisible());

        card->setProperty("cellInput", QStringLiteral("print(1)"));
        QTRY_VERIFY(openButton->isEnabled());

        QVERIFY(QMetaObject::invokeMethod(openButton, "click"));
        QTRY_VERIFY(reloadButton->isVisible());

        QQuickItem *collapse = QmlTestHelper::findItemByAccessibleName(card.get(), QStringLiteral("Collapse cell"));
        QVERIFY(collapse);
        QVERIFY(QMetaObject::invokeMethod(collapse, "click"));
        QCOMPARE(doc.cellModel()->cellAt(row)->collapsed, true);
    }

    void testLuaCellFileButtonsOnAnEmptyCell()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        doc.setLuaCellFileUrlOpener([](const QUrl &) { return true; });
        const QString id = doc.addLuaCell();
        const int row = doc.cellModel()->indexOfId(id);

        QQmlEngine engine;
        WorkspaceManager workspace(&settings);
        QmlTestHelper::setupContext(engine, &settings, &workspace);
        auto props = baseProps(doc, row);
        props.insert(QStringLiteral("cellInput"), QStringLiteral(""));
        props.insert(QStringLiteral("executionCount"), 0);
        props.insert(QStringLiteral("cellBusy"), false);
        props.insert(QStringLiteral("luaOutput"), QString());
        props.insert(QStringLiteral("luaHasValue"), false);
        props.insert(QStringLiteral("luaDiagnostics"), QVariantList());
        props.insert(QStringLiteral("errorMessage"), QString());
        props.insert(QStringLiteral("cellCollapsed"), false);
        props.insert(QStringLiteral("cellSummary"), QStringLiteral(""));
        props.insert(QStringLiteral("cellTitle"), QString());
        auto cardObject = QmlTestHelper::createFromFile(engine, QStringLiteral("LuaCellCard.qml"), props);
        QVERIFY(cardObject);
        auto host = QmlTestHelper::hostInWindow(std::move(cardObject), 700, 500);
        QVERIFY(host);
        auto &card = host.root;

        // There is nothing to hand to an editor yet, so the action is disabled.
        QQuickItem *openButton = QmlTestHelper::findItemByAccessibleName(
            card.get(), QStringLiteral("Open in external editor"));
        QVERIFY(openButton);
        QTRY_VERIFY(!openButton->isEnabled());

        // No file exists yet, so no reload action is offered.
        QQuickItem *reloadButton = QmlTestHelper::findItemByAccessibleName(
            card.get(), QStringLiteral("Reload from file"));
        QVERIFY(reloadButton);
        QVERIFY(!reloadButton->isVisible());
    }

    void testPlotPlaceholderChips()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const QString luaId = doc.addLuaCell();
        const int luaRow = doc.cellModel()->indexOfId(luaId);
        doc.cellModel()->updateInput(luaRow, QStringLiteral("k = 7"));
        QSignalSpy evalSpy(&doc, &NotebookDocument::cellEvaluationFinished);
        doc.evaluateCell(luaRow);
        QTRY_VERIFY_WITH_TIMEOUT(evalSpy.count() >= 1, 15000);
        QCOMPARE(evalSpy.last().at(2).toBool(), true);

        const QString plotId = doc.addPlotCell();
        const int plotRow = doc.cellModel()->indexOfId(plotId);
        doc.cellModel()->updatePlotField(plotRow, QStringLiteral("expressions"),
                                         QStringLiteral("${k} * x"));

        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings);
        auto props = baseProps(doc, plotRow);
        props.insert(QStringLiteral("plotExpressions"), QStringLiteral("${k} * x"));
        auto cardObject = QmlTestHelper::createFromFile(engine, QStringLiteral("PlotCellCard.qml"), props);
        QVERIFY(cardObject);
        auto host = QmlTestHelper::hostInWindow(std::move(cardObject), 800, 600);
        QVERIFY(host);
        auto &card = host.root;

        QQuickItem *chipLabel = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((chipLabel = QmlTestHelper::findItemByText(
                                      card.get(), QStringLiteral("${k}"), true)) != nullptr, 3000);
        QQuickItem *originBadge = QmlTestHelper::findItemByText(card.get(), QStringLiteral("lua"), true);
        QVERIFY(originBadge);

        QQuickItem *chip = chipLabel;
        while (chip && chip->metaObject()->indexOfProperty("modelData") < 0) {
            chip = chip->parentItem();
        }
        QVERIFY(chip);

        QSignalSpy jumpSpy(card.get(), SIGNAL(jumpToCell(QString)));
        const QPointF center = chip->mapToScene(QPointF(chip->width() / 2.0, chip->height() / 2.0));
        QTest::mouseClick(host.window.get(), Qt::LeftButton, Qt::NoModifier, center.toPoint());
        QTRY_COMPARE_WITH_TIMEOUT(jumpSpy.count(), 1, 3000);
        QCOMPARE(jumpSpy.first().at(0).toString(), luaId);
    }

    void testLatexCellCard()
    {
        AppSettings settings;
        settings.setUsePdflatex(false);
        NotebookDocument doc(&settings);
        const QString id = doc.addLatexCell();
        const int row = doc.cellModel()->indexOfId(id);

        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings);
        auto props = baseProps(doc, row);
        props.insert(QStringLiteral("cellInput"), doc.cellModel()->cellAt(row)->input);
        props.insert(QStringLiteral("cellEditing"), true);
        props.insert(QStringLiteral("cellCollapsed"), false);
        props.insert(QStringLiteral("cellSummary"), QStringLiteral("LaTeX"));
        props.insert(QStringLiteral("cellTitle"), QString());
        props.insert(QStringLiteral("latexSvgPath"), QString());
        props.insert(QStringLiteral("latexError"), QString());
        props.insert(QStringLiteral("latexBusy"), false);
        props.insert(QStringLiteral("latexRevision"), 0);
        props.insert(QStringLiteral("latexFallback"), false);
        auto cardObject = QmlTestHelper::createFromFile(engine, QStringLiteral("LatexCellCard.qml"), props);
        QVERIFY(cardObject);
        auto host = QmlTestHelper::hostInWindow(std::move(cardObject), 700, 500);
        QVERIFY(host);
        auto &card = host.root;

        QQuickItem *editor = QmlTestHelper::findItemByAccessibleName(card.get(), QStringLiteral("LaTeX cell input"));
        QVERIFY(editor);
        editor->setProperty("text", QStringLiteral("x^2 + 1"));
        QTRY_COMPARE(doc.cellModel()->cellAt(row)->input, QStringLiteral("x^2 + 1"));

        QSignalSpy configSpy(card.get(), SIGNAL(requestOpenNotebookConfig()));
        QQuickItem *preamble = QmlTestHelper::findItemByText(card.get(), QStringLiteral("Preamble"));
        QVERIFY(preamble);
        QVERIFY(QMetaObject::invokeMethod(preamble, "click"));
        QCOMPARE(configSpy.count(), 1);

        QQuickItem *render = QmlTestHelper::findItemByText(card.get(), QStringLiteral("Render"));
        QVERIFY(render);
        QVERIFY(QMetaObject::invokeMethod(render, "click"));
        QTRY_VERIFY(doc.cellModel()->cellAt(row)->latexFallback);

        card->setProperty("latexFallback", true);
        auto *formula = card->findChild<MathFormulaItem *>();
        QVERIFY(formula);
        QTRY_VERIFY(formula->isVisible());
        QVERIFY(formula->latex().contains(QStringLiteral("x^2")));

        card->setProperty("latexError", QStringLiteral("Bad LaTeX"));
        QQuickItem *errorLabel = QmlTestHelper::findItemByText(card.get(), QStringLiteral("Bad LaTeX"), true);
        QVERIFY(errorLabel);
        QTRY_VERIFY(errorLabel->isVisible());

        card->setProperty("cellCollapsed", true);
        QTRY_VERIFY(!editor->isVisible());
        QVERIFY(!formula->isVisible());

    }

    void testImageCellCard()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        NotebookDocument *doc = workspace.createNotebook();
        QVERIFY(doc);
        const QString id = doc->addImageCell();
        const int row = doc->cellModel()->indexOfId(id);

        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings, &workspace);
        auto props = baseProps(*doc, row);
        props.insert(QStringLiteral("cellId"), id);
        props.insert(QStringLiteral("imageEmbedded"), true);
        props.insert(QStringLiteral("imageMimeType"), QString());
        props.insert(QStringLiteral("imageFilePath"), QString());
        props.insert(QStringLiteral("imageCaption"), QString());
        props.insert(QStringLiteral("imageWidthPercent"), 0);
        props.insert(QStringLiteral("imageAlignment"), QStringLiteral("center"));
        props.insert(QStringLiteral("imagePreviewPath"), QString());
        props.insert(QStringLiteral("imageError"), QString());
        props.insert(QStringLiteral("imageRevision"), 0);
        props.insert(QStringLiteral("imageNaturalWidth"), 0);
        props.insert(QStringLiteral("imageNaturalHeight"), 0);
        props.insert(QStringLiteral("imageByteSize"), 0.0);
        props.insert(QStringLiteral("imageHasContent"), false);
        props.insert(QStringLiteral("cellCollapsed"), false);
        props.insert(QStringLiteral("cellSummary"), QStringLiteral("Image Cell"));
        props.insert(QStringLiteral("cellTitle"), QString());
        props.insert(QStringLiteral("stableCardWidth"), 600.0);
        auto cardObject = QmlTestHelper::createFromFile(engine, QStringLiteral("ImageCellCard.qml"), props);
        QVERIFY(cardObject);
        auto host = QmlTestHelper::hostInWindow(std::move(cardObject), 700, 600);
        QVERIFY(host);
        auto &card = host.root;

        QVariant sizeResult;
        QVERIFY(QMetaObject::invokeMethod(card.get(), "formatByteSize", Q_RETURN_ARG(QVariant, sizeResult),
                                          Q_ARG(QVariant, QVariant(512))));
        QCOMPARE(sizeResult.toString(), QStringLiteral("512 B"));
        QVERIFY(QMetaObject::invokeMethod(card.get(), "formatByteSize", Q_RETURN_ARG(QVariant, sizeResult),
                                          Q_ARG(QVariant, QVariant(2048))));
        QCOMPARE(sizeResult.toString(), QStringLiteral("2.0 KB"));
        QVERIFY(QMetaObject::invokeMethod(card.get(), "formatByteSize", Q_RETURN_ARG(QVariant, sizeResult),
                                          Q_ARG(QVariant, QVariant(2 * 1024 * 1024))));
        QCOMPARE(sizeResult.toString(), QStringLiteral("2.0 MB"));

        auto suffixFor = [&](const QString &mime) {
            card->setProperty("imageMimeType", mime);
            QVariant suffix;
            QMetaObject::invokeMethod(card.get(), "defaultFileSuffix", Q_RETURN_ARG(QVariant, suffix));
            return suffix.toString();
        };
        QCOMPARE(suffixFor(QStringLiteral("image/png")), QStringLiteral("png"));
        QCOMPARE(suffixFor(QStringLiteral("image/jpeg")), QStringLiteral("jpg"));
        QCOMPARE(suffixFor(QStringLiteral("image/svg+xml")), QStringLiteral("svg"));
        QCOMPARE(suffixFor(QStringLiteral("image/webp")), QStringLiteral("webp"));
        QCOMPARE(suffixFor(QStringLiteral("image/gif")), QStringLiteral("gif"));
        QCOMPARE(suffixFor(QStringLiteral("image/bmp")), QStringLiteral("bmp"));
        QCOMPARE(suffixFor(QStringLiteral("image/unknown")), QStringLiteral("png"));

        QSignalSpy openSpy(card.get(), SIGNAL(requestOpenImage(int, bool)));
        QQuickItem *choose = QmlTestHelper::findItemByText(card.get(), QStringLiteral("Choose Image…"), true);
        QVERIFY(choose);
        QVERIFY(QMetaObject::invokeMethod(choose, "click"));
        QCOMPARE(openSpy.count(), 1);
        QCOMPARE(openSpy.first().at(1).toBool(), false);
        QQuickItem *link = QmlTestHelper::findItemByText(card.get(), QStringLiteral("Link File…"), true);
        QVERIFY(link);
        QVERIFY(QMetaObject::invokeMethod(link, "click"));
        QCOMPARE(openSpy.count(), 2);
        QCOMPARE(openSpy.at(1).at(1).toBool(), true);

        card->setProperty("imageEmbedded", true);
        card->setProperty("imageByteSize", 11.0 * 1024 * 1024);
        QTRY_VERIFY(card->property("isLargeEmbedded").toBool());

        card->setProperty("imageError", QStringLiteral("File not found"));
        QTRY_VERIFY(card->property("imageError").toString() == QStringLiteral("File not found"));

    }

    void testMathCellCard()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        MaximaReference ref;
        NotebookDocument *doc = workspace.createNotebook();
        QVERIFY(doc);
        const QString id = doc->addMathCell();
        const int row = doc->cellModel()->indexOfId(id);

        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings, &workspace, &ref);
        auto props = baseProps(*doc, row);
        props.insert(QStringLiteral("cellId"), id);
        props.insert(QStringLiteral("cellInput"), QString());
        props.insert(QStringLiteral("executionCount"), 0);
        props.insert(QStringLiteral("cellBusy"), false);
        props.insert(QStringLiteral("outputLatex"), QString());
        props.insert(QStringLiteral("outputLinear"), QString());
        props.insert(QStringLiteral("output2D"), QString());
        props.insert(QStringLiteral("errorMessage"), QString());
        props.insert(QStringLiteral("outputViewMode"), QStringLiteral("math2d"));
        props.insert(QStringLiteral("capturedPlotScript"), QString());
        props.insert(QStringLiteral("capturedPlotSvgPath"), QString());
        props.insert(QStringLiteral("capturedPlotError"), QString());
        props.insert(QStringLiteral("capturedPlotRevision"), 0);
        props.insert(QStringLiteral("linkedPlotCellId"), QString());
        props.insert(QStringLiteral("plotWidth"), 0);
        props.insert(QStringLiteral("plotHeight"), 0);
        props.insert(QStringLiteral("plotStyle"), QStringLiteral("auto"));
        props.insert(QStringLiteral("plotCollapsed"), false);
        props.insert(QStringLiteral("cellCollapsed"), false);
        props.insert(QStringLiteral("cellSummary"), QStringLiteral("Empty Math Cell"));
        props.insert(QStringLiteral("cellTitle"), QString());
        auto cardObject = QmlTestHelper::createFromFile(engine, QStringLiteral("MathCellCard.qml"), props);
        QVERIFY(cardObject);
        auto host = QmlTestHelper::hostInWindow(std::move(cardObject), 800, 700);
        QVERIFY(host);
        auto &card = host.root;

        QVariant result;
        QVERIFY(QMetaObject::invokeMethod(card.get(), "escapeHtml", Q_RETURN_ARG(QVariant, result),
                                          Q_ARG(QVariant, QVariant(QStringLiteral("<a&b>")))));
        QCOMPARE(result.toString(), QStringLiteral("&lt;a&amp;b&gt;"));

        QCOMPARE(card->property("executionCount").toInt(), 0);
        QVERIFY(QmlTestHelper::findItemByText(card.get(), QStringLiteral("[  ]")));
        card->setProperty("executionCount", 4);
        QVERIFY(QmlTestHelper::findItemByText(card.get(), QStringLiteral("[%i4]")));

        QQuickItem *editor = QmlTestHelper::findItemByAccessibleName(card.get(), QStringLiteral("Math cell input"));
        QVERIFY(editor);
        editor->forceActiveFocus();
        QTRY_VERIFY(editor->hasActiveFocus());
        editor->setProperty("text", QStringLiteral("integ"));
        editor->setProperty("cursorPosition", 5);
        QCoreApplication::processEvents();
        QMetaObject::invokeMethod(card.get(), "refreshEditorAssistanceNow");
        const QVariantMap ghost = card->property("ghostData").toMap();
        QVERIFY(ghost.value(QStringLiteral("available")).toBool());
        QVERIFY(ghost.value(QStringLiteral("ghostSuffix")).toString().startsWith(QStringLiteral("rate")));

        QMetaObject::invokeMethod(card.get(), "refreshCompletionPopup", Q_ARG(QVariant, QVariant(true)));
        QVERIFY(!card->property("completionItems").toList().isEmpty());
        const QVariant firstItem = card->property("completionItems").toList().first();
        QVERIFY(QMetaObject::invokeMethod(card.get(), "acceptCompletion", Q_ARG(QVariant, firstItem)));
        QVERIFY(editor->property("text").toString().startsWith(QStringLiteral("integrate")));

        editor->setProperty("text", QStringLiteral("integrate(x, "));
        editor->setProperty("cursorPosition", 13);
        QCoreApplication::processEvents();
        QMetaObject::invokeMethod(card.get(), "refreshEditorAssistanceNow");
        const QVariantMap calltip = card->property("calltipData").toMap();
        QVERIFY(calltip.value(QStringLiteral("active")).toBool());
        QCOMPARE(calltip.value(QStringLiteral("argIndex")).toInt(), 1);

    }

    void testPlotCellCard()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        NotebookDocument *doc = workspace.createNotebook();
        QVERIFY(doc);
        const QString id = doc->addPlotCell();
        const int row = doc->cellModel()->indexOfId(id);

        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings, &workspace);
        auto props = baseProps(*doc, row);
        props.insert(QStringLiteral("cellId"), id);
        props.insert(QStringLiteral("plotMode"), QStringLiteral("plot2d"));
        props.insert(QStringLiteral("plotExpressions"), QStringLiteral("sin(x)"));
        props.insert(QStringLiteral("plotTitle"), QString());
        props.insert(QStringLiteral("plotXLabel"), QStringLiteral("x"));
        props.insert(QStringLiteral("plotYLabel"), QStringLiteral("y"));
        props.insert(QStringLiteral("plotZLabel"), QStringLiteral("z"));
        props.insert(QStringLiteral("plotXMin"), -10.0);
        props.insert(QStringLiteral("plotXMax"), 10.0);
        props.insert(QStringLiteral("plotYMin"), -2.0);
        props.insert(QStringLiteral("plotYMax"), 2.0);
        props.insert(QStringLiteral("plotTMin"), 0.0);
        props.insert(QStringLiteral("plotTMax"), 6.28318530718);
        props.insert(QStringLiteral("plotAutoX"), false);
        props.insert(QStringLiteral("plotAutoY"), true);
        props.insert(QStringLiteral("plotShowGrid"), true);
        props.insert(QStringLiteral("plotShowLegend"), true);
        props.insert(QStringLiteral("plotSamples"), 1000);
        props.insert(QStringLiteral("plotViewRotX"), 60.0);
        props.insert(QStringLiteral("plotViewRotZ"), 30.0);
        props.insert(QStringLiteral("plotWidth"), 0);
        props.insert(QStringLiteral("plotHeight"), 0);
        props.insert(QStringLiteral("plotStyle"), QStringLiteral("auto"));
        props.insert(QStringLiteral("plotRawScript"), QString());
        props.insert(QStringLiteral("plotSvgPath"), QString());
        props.insert(QStringLiteral("plotGeneratedScript"), QString());
        props.insert(QStringLiteral("plotError"), QString());
        props.insert(QStringLiteral("plotBusy"), false);
        props.insert(QStringLiteral("plotRevision"), 0);
        props.insert(QStringLiteral("plotCollapsed"), false);
        props.insert(QStringLiteral("cellCollapsed"), false);
        props.insert(QStringLiteral("cellSummary"), QStringLiteral("sin(x)"));
        props.insert(QStringLiteral("cellTitle"), QString());
        props.insert(QStringLiteral("boundMathCellId"), QString());
        props.insert(QStringLiteral("boundAutoUpdate"), true);
        props.insert(QStringLiteral("boundPlotScript"), QString());
        auto cardObject = QmlTestHelper::createFromFile(engine, QStringLiteral("PlotCellCard.qml"), props);
        QVERIFY(cardObject);
        auto host = QmlTestHelper::hostInWindow(std::move(cardObject), 800, 700);
        QVERIFY(host);
        auto &card = host.root;

        card->setProperty("plotStyle", QStringLiteral("auto"));
        QCOMPARE(card->property("effectivePlotStyle").toString(), QStringLiteral("breeze"));
        card->setProperty("plotStyle", QStringLiteral("breeze_light"));
        QCOMPARE(card->property("plotCanvasColor").value<QColor>().name(), QStringLiteral("#fcfcfc"));
        card->setProperty("plotStyle", QStringLiteral("breeze_dark"));
        QCOMPARE(card->property("plotCanvasColor").value<QColor>().name(), QStringLiteral("#232629"));
        card->setProperty("plotStyle", QStringLiteral("gnuplot"));
        QCOMPARE(card->property("plotCanvasColor").value<QColor>().name(), QStringLiteral("#ffffff"));

        card->setProperty("boundMathCellId", QStringLiteral("math-1"));
        QTRY_VERIFY(card->property("isBoundToMaxima").toBool());

    }

    void testCellTitleEditor()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        MaximaReference ref;
        NotebookDocument *doc = workspace.createNotebook();
        QVERIFY(doc);
        const QString id = doc->addMathCell();
        const int row = doc->cellModel()->indexOfId(id);
        doc->clearUndoStack();

        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings, &workspace, &ref);
        auto props = baseProps(*doc, row);
        props.insert(QStringLiteral("cellId"), id);
        props.insert(QStringLiteral("cellCollapsed"), false);
        props.insert(QStringLiteral("cellSummary"), QStringLiteral("Empty Math Cell"));
        props.insert(QStringLiteral("cellTitle"), QString());
        auto cardObject = QmlTestHelper::createFromFile(engine, QStringLiteral("MathCellCard.qml"), props);
        QVERIFY(cardObject);
        auto host = QmlTestHelper::hostInWindow(std::move(cardObject), 800, 700);
        QVERIFY(host);
        auto &card = host.root;

        // The header offers an add-title action which opens an inline editor.
        QQuickItem *addButton = QmlTestHelper::findItemByAccessibleName(card.get(), QStringLiteral("Add cell title"));
        QVERIFY(addButton);
        QVERIFY(QMetaObject::invokeMethod(addButton, "click"));

        QQuickItem *field = QmlTestHelper::findItemByAccessibleName(card.get(), QStringLiteral("Cell title"));
        QVERIFY(field);
        QTRY_VERIFY(field->isVisible());
        QTRY_VERIFY(field->hasActiveFocus());

        // Committing trims whitespace and pushes an undoable title edit.
        field->setProperty("text", QStringLiteral("  Quadratic  "));
        QmlTestHelper::sendKey(field, Qt::Key_Return);
        QTRY_COMPARE(doc->cellModel()->cellAt(row)->title, QStringLiteral("Quadratic"));
        QTRY_VERIFY(!field->isVisible());
        QCOMPARE(doc->undoText(), QStringLiteral("Edit Cell Title"));

        // A custom title is displayed in the header, expanded and collapsed.
        card->setProperty("cellTitle", QStringLiteral("Quadratic"));
        QQuickItem *expandedTitle = QmlTestHelper::findItemByText(card.get(), QStringLiteral("Quadratic"), true);
        QVERIFY(expandedTitle);
        card->setProperty("cellCollapsed", true);
        QQuickItem *collapsedTitle = QmlTestHelper::findItemByText(card.get(), QStringLiteral("Quadratic"), true);
        QVERIFY(collapsedTitle);
        card->setProperty("cellCollapsed", false);

        // Programmatic multiline and padded titles stay single-line and trimmed in the header.
        card->setProperty("cellTitle", QStringLiteral("  First line\nSecond line  "));
        QQuickItem *normalizedTitle = QmlTestHelper::findItemByText(card.get(), QStringLiteral("First line"), true);
        QVERIFY(normalizedTitle);
        QVERIFY(!QmlTestHelper::findItemByText(card.get(), QStringLiteral("  First line\nSecond line  "), true));

        // Escape cancels the edit without changing the title or adding an undo step.
        QQuickItem *editButton = QmlTestHelper::findItemByAccessibleName(card.get(), QStringLiteral("Edit cell title"));
        QVERIFY(editButton);
        QVERIFY(QMetaObject::invokeMethod(editButton, "click"));
        QTRY_VERIFY(field->isVisible());
        field->setProperty("text", QStringLiteral("Temporary"));
        QmlTestHelper::sendKey(field, Qt::Key_Escape);
        QTRY_VERIFY(!field->isVisible());
        QCOMPARE(doc->cellModel()->cellAt(row)->title, QStringLiteral("Quadratic"));
        doc->undo();
        QCOMPARE(doc->cellModel()->cellAt(row)->title, QString());
        QVERIFY(!doc->canUndo());
        doc->redo();
        QCOMPARE(doc->cellModel()->cellAt(row)->title, QStringLiteral("Quadratic"));

        // Clearing the title removes it so the collapsed header falls back to the summary.
        editButton = QmlTestHelper::findItemByAccessibleName(card.get(), QStringLiteral("Edit cell title"));
        QVERIFY(editButton);
        QVERIFY(QMetaObject::invokeMethod(editButton, "click"));
        QTRY_VERIFY(field->isVisible());
        field->setProperty("text", QString());
        QmlTestHelper::sendKey(field, Qt::Key_Return);
        QTRY_COMPARE(doc->cellModel()->cellAt(row)->title, QString());
        card->setProperty("cellTitle", QString());
        card->setProperty("cellCollapsed", true);
        QQuickItem *summary = QmlTestHelper::findItemByText(card.get(), QStringLiteral("Empty Math Cell"), true);
        QVERIFY(summary);
    }

    void testCellDragHandle()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        doc.addMathCell();
        doc.addMarkdownCell();
        doc.addPlotCell();
        const QString firstId = doc.cellModel()->cellAt(0)->id;

        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings);
        engine.rootContext()->setContextProperty(QStringLiteral("testDoc"), &doc);
        const QString qml = QStringLiteral(R"(
            import QtQuick
            import "%1"
            Item {
                width: 600; height: 600
                ListView {
                    id: list
                    objectName: "cellList"
                    anchors.fill: parent
                    model: testDoc.cells
                    spacing: 2
                    delegate: Item {
                        width: list.width; height: 100
                        Text { text: model.cellTypeName }
                        CellDragHandle {
                            objectName: "dragHandle_" + index
                            width: 20
                            height: 20
                            document: testDoc
                            cellRow: index
                        }
                    }
                }
            }
        )").arg(QStringLiteral(SMAXPLUS_QML_URL));
        auto rootObject = QmlTestHelper::createFromQml(engine, qml);
        QVERIFY(rootObject);
        auto host = QmlTestHelper::hostInWindow(std::move(rootObject), 600, 600);
        QVERIFY(host);
        auto &root = host.root;

        QQuickItem *handle0 = nullptr;
        QQuickItem *handle2 = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((handle0 = findVisualItemByName(host.rootItem(), QStringLiteral("dragHandle_0"))) != nullptr, 3000);
        QTRY_VERIFY_WITH_TIMEOUT((handle2 = findVisualItemByName(host.rootItem(), QStringLiteral("dragHandle_2"))) != nullptr, 3000);
        QVERIFY(handle0 && handle2);

        QQuickItem *listItem = root->findChild<QQuickItem *>(QStringLiteral("cellList"));
        QVERIFY(listItem);
        QVariant listResult;
        QVERIFY(QMetaObject::invokeMethod(handle0, "findList", Q_RETURN_ARG(QVariant, listResult)));
        QCOMPARE(listResult.value<QObject *>(), listItem);
        QCOMPARE(QQmlProperty(handle0, QStringLiteral("Accessible.name"), QQmlEngine::contextForObject(handle0)).read().toString(),
                 QStringLiteral("Drag to move cell"));

        const QPoint start = handle0->mapToScene(QPointF(handle0->width() / 2, handle0->height() / 2)).toPoint();
        const QPoint target = handle2->mapToScene(QPointF(handle2->width() / 2, handle2->height() / 2)).toPoint();
        QTest::mousePress(host.window.get(), Qt::LeftButton, Qt::NoModifier, start);
        QCoreApplication::processEvents();
        QVERIFY(handle0->property("dragging").toBool());

        QTest::mouseMove(host.window.get(), start + (target - start) / 3);
        QTest::mouseMove(host.window.get(), start + (target - start) * 2 / 3);
        QTest::mouseMove(host.window.get(), target);
        QTest::mouseRelease(host.window.get(), Qt::LeftButton, Qt::NoModifier, target);

        QTRY_COMPARE(doc.cellModel()->rowOfId(firstId), 2);
        doc.undo();
        QCOMPARE(doc.cellModel()->rowOfId(firstId), 0);
        doc.redo();
        QCOMPARE(doc.cellModel()->rowOfId(firstId), 2);
    }
};

QTEST_MAIN(TestQmlCells)
#include "tst_qml_cells.moc"
