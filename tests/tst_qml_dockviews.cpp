#include "QmlTestHelper.h"

#include <QQuickWindow>
#include <QSignalSpy>
#include <QtTest>

class TestQmlDockViews : public QObject
{
    Q_OBJECT

private:
    static QObject *findLoader(QObject *root)
    {
        for (QObject *obj : root->findChildren<QObject *>()) {
            if (QString::fromLatin1(obj->metaObject()->className()) == QStringLiteral("QQuickLoader")) {
                return obj;
            }
        }
        return nullptr;
    }

    static QQuickItem *findByPlaceholder(QObject *root, const QString &placeholder)
    {
        for (QQuickItem *item : root->findChildren<QQuickItem *>()) {
            if (item->property("placeholderText").toString() == placeholder) {
                return item;
            }
        }
        return nullptr;
    }

    static QQuickItem *findFieldWithText(QObject *root, const QString &text)
    {
        for (QQuickItem *item : root->findChildren<QQuickItem *>()) {
            if (item->property("text").toString() == text
                && QString::fromLatin1(item->metaObject()->className()).contains(QStringLiteral("TextField"))) {
                return item;
            }
        }
        return nullptr;
    }

    static QVariant invokeArg(QObject *obj, const char *method, const QVariant &arg)
    {
        QVariant result;
        QMetaObject::invokeMethod(obj, method, Q_RETURN_ARG(QVariant, result), Q_ARG(QVariant, arg));
        return result;
    }

    static QVariant invoke0(QObject *obj, const char *method)
    {
        QVariant result;
        QMetaObject::invokeMethod(obj, method, Q_RETURN_ARG(QVariant, result));
        return result;
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QmlTestHelper::registerTypes();
    }

    void testDockPanel()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        MaximaReference ref;
        NotebookDocument *doc = workspace.createNotebook();
        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings, &workspace, &ref);
        QVariantMap props;
        props.insert(QStringLiteral("panelSide"), QStringLiteral("left"));
        props.insert(QStringLiteral("viewIds"), QVariantList{QStringLiteral("palette"), QStringLiteral("outline"), QStringLiteral("pages"),
                                                             QStringLiteral("inspector"), QStringLiteral("symbols"),
                                                             QStringLiteral("reference")});
        props.insert(QStringLiteral("activeViewId"), QStringLiteral("palette"));
        props.insert(QStringLiteral("document"), QVariant::fromValue(doc));
        auto panelObject = QmlTestHelper::createFromFile(engine, QStringLiteral("DockPanel.qml"), props);
        QVERIFY(panelObject);
        auto host = QmlTestHelper::hostInWindow(std::move(panelObject), 900, 700);
        QVERIFY(host);
        auto &panel = host.root;

        QCOMPARE(invokeArg(panel.get(), "viewTitle", QStringLiteral("palette")).toString(), QStringLiteral("Palette"));
        QCOMPARE(invokeArg(panel.get(), "viewTitle", QStringLiteral("outline")).toString(), QStringLiteral("Outline"));
        QCOMPARE(invokeArg(panel.get(), "viewTitle", QStringLiteral("pages")).toString(), QStringLiteral("Pages"));
        QCOMPARE(invokeArg(panel.get(), "viewTitle", QStringLiteral("inspector")).toString(), QStringLiteral("Inspector"));
        QCOMPARE(invokeArg(panel.get(), "viewTitle", QStringLiteral("symbols")).toString(), QStringLiteral("Symbols"));
        QCOMPARE(invokeArg(panel.get(), "viewTitle", QStringLiteral("reference")).toString(), QStringLiteral("Reference"));
        QCOMPARE(invokeArg(panel.get(), "viewTitle", QStringLiteral("custom")).toString(), QStringLiteral("custom"));
        QCOMPARE(invokeArg(panel.get(), "viewIcon", QStringLiteral("palette")).toString(),
                 QStringLiteral("accessories-calculator"));
        QCOMPARE(invokeArg(panel.get(), "viewIcon", QStringLiteral("custom")).toString(),
                 QStringLiteral("view-list-details"));
        QCOMPARE(panel->property("oppositeSide").toString(), QStringLiteral("right"));
        panel->setProperty("panelSide", QStringLiteral("right"));
        QCOMPARE(panel->property("oppositeSide").toString(), QStringLiteral("left"));

        QObject *loader = findLoader(panel.get());
        QVERIFY(loader);
        for (const QString &viewId : {QStringLiteral("palette"), QStringLiteral("outline"), QStringLiteral("pages"),
                                      QStringLiteral("inspector"), QStringLiteral("symbols"),
                                      QStringLiteral("reference")}) {
            panel->setProperty("activeViewId", viewId);
            QTRY_VERIFY(loader->property("item").value<QObject *>() != nullptr);
        }

        QSignalSpy activatedSpy(panel.get(), SIGNAL(viewActivated(QString)));
        QQuickItem *outlineTab = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((outlineTab = QmlTestHelper::findItemByText(panel.get(), QStringLiteral("Outline"))) != nullptr, 3000);
        QVERIFY(QMetaObject::invokeMethod(outlineTab, "click"));
        QCOMPARE(activatedSpy.count(), 1);
        QCOMPARE(activatedSpy.first().at(0).toString(), QStringLiteral("outline"));

        QSignalSpy hideSpy(panel.get(), SIGNAL(hidePanelRequested()));
        QQuickItem *hide = QmlTestHelper::findItemByAccessibleName(panel.get(), QStringLiteral("Hide Right Panel"));
        QVERIFY(hide);
        QVERIFY(QMetaObject::invokeMethod(hide, "click"));
        QCOMPARE(hideSpy.count(), 1);

    }

    void testPaletteView()
    {
        AppSettings settings;
        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings);
        auto viewObject = QmlTestHelper::createFromFile(engine, QStringLiteral("PaletteView.qml"));
        QVERIFY(viewObject);
        auto host = QmlTestHelper::hostInWindow(std::move(viewObject), 400, 800);
        QVERIFY(host);
        auto &view = host.root;

        QSignalSpy snippetSpy(view.get(), SIGNAL(insertSnippet(QString)));
        QQuickItem *piButton = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((piButton = QmlTestHelper::findItemByText(view.get(), QStringLiteral("π"))) != nullptr, 3000);
        QVERIFY(QMetaObject::invokeMethod(piButton, "click"));
        QCOMPARE(snippetSpy.count(), 1);
        QCOMPARE(snippetSpy.first().at(0).toString(), QStringLiteral("%pi"));

        QQuickItem *solve = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((solve = QmlTestHelper::findItemByText(view.get(), QStringLiteral("solve(eq, x)"))) != nullptr, 3000);
        QVERIFY(QMetaObject::invokeMethod(solve, "click"));
        QCOMPARE(snippetSpy.count(), 2);
        QCOMPARE(snippetSpy.at(1).at(0).toString(), QStringLiteral("solve(x^2 - 5*x + 6 = 0, x)"));

    }

    void testOutlineView()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings);
        auto viewObject = QmlTestHelper::createFromFile(engine, QStringLiteral("OutlineView.qml"),
                                                  {{QStringLiteral("document"), QVariant::fromValue(&doc)}});
        QVERIFY(viewObject);
        auto host = QmlTestHelper::hostInWindow(std::move(viewObject), 400, 700);
        QVERIFY(host);
        auto &view = host.root;

        QCOMPARE(view->property("count").toInt(), 0);
        QQuickItem *placeholder = QmlTestHelper::findItemByText(view.get(), QStringLiteral("No Cells"));
        QVERIFY(placeholder);
        QTRY_VERIFY(placeholder->isVisible());

        const QString mathId = doc.addMathCell();
        doc.cellModel()->updateInput(doc.cellModel()->indexOfId(mathId), QStringLiteral("integrate(x^2, x)"));
        doc.addPlotCell();
        doc.addMarkdownCell();
        doc.addLatexCell();
        doc.addImageCell();
        QCOMPARE(view->property("count").toInt(), 5);
        QTRY_VERIFY(!placeholder->isVisible());

        QSignalSpy selectSpy(view.get(), SIGNAL(selectCell(int)));
        QQuickItem *third = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((third = QmlTestHelper::findItemByText(view.get(), QStringLiteral("3. Section Notes"))) != nullptr, 3000);
        QVERIFY(QMetaObject::invokeMethod(third, "click"));
        QCOMPARE(selectSpy.count(), 1);
        QCOMPARE(selectSpy.first().at(0).toInt(), 2);

        // The outline shows a custom cell title and falls back to the expression when cleared.
        QQuickItem *mathItem = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((mathItem = QmlTestHelper::findItemByText(view.get(), QStringLiteral("1. integrate(x^2, x)"))) != nullptr, 3000);
        doc.cellModel()->updateTitle(0, QStringLiteral("Integral Example"));
        QTRY_VERIFY_WITH_TIMEOUT(QmlTestHelper::findItemByText(view.get(), QStringLiteral("1. Integral Example")) != nullptr, 3000);
        doc.cellModel()->updateTitle(0, QString());
        QTRY_VERIFY_WITH_TIMEOUT(QmlTestHelper::findItemByText(view.get(), QStringLiteral("1. integrate(x^2, x)")) != nullptr, 3000);

        // Plot cells prefer their notebook title, then fall back to the Gnuplot title.
        doc.cellModel()->updateTitle(1, QStringLiteral("Custom Wave Cell"));
        QTRY_VERIFY_WITH_TIMEOUT(QmlTestHelper::findItemByText(view.get(), QStringLiteral("2. Custom Wave Cell")) != nullptr, 3000);
        doc.cellModel()->updateTitle(1, QString());
        QTRY_VERIFY_WITH_TIMEOUT(QmlTestHelper::findItemByText(view.get(), QStringLiteral("2. Trigonometric Waves")) != nullptr, 3000);

    }

    void testPageNavigation()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        doc.addMathCell();
        doc.cellModel()->updateTitle(0, QStringLiteral("Limits"));
        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings);
        const QVariantMap props{{QStringLiteral("document"), QVariant::fromValue(&doc)}};
        auto outline = QmlTestHelper::hostInWindow(
            QmlTestHelper::createFromFile(engine, QStringLiteral("OutlineView.qml"), props), 265, 400);
        auto pages = QmlTestHelper::hostInWindow(
            QmlTestHelper::createFromFile(engine, QStringLiteral("PagesView.qml"), props), 265, 400);
        QVERIFY(outline && pages);
        auto find = [](QObject *root, const QString &name) {
            return QmlTestHelper::findItemByText(root, name, true);
        };
        auto click = [](QQuickItem *button) { return button && QMetaObject::invokeMethod(button, "click"); };
        for (auto *root : {outline.root.get(), pages.root.get()}) {
            QTRY_VERIFY(find(root, QStringLiteral("New Page")));
            auto *add = find(root, QStringLiteral("New Page"));
            QVERIFY(add->mapToScene(QPointF()).y() > 300);
            QVERIFY(click(add));
        }
        QCOMPARE(doc.cellModel()->currentPage(), 2);
        doc.addMarkdownCell();
        doc.cellModel()->updateTitle(1, QStringLiteral("End"));
        QTRY_VERIFY(find(outline.root.get(), QStringLiteral("1. End")));
        QVERIFY(!find(pages.root.get(), QStringLiteral("1. End")));
        QTRY_VERIFY(find(pages.root.get(), QStringLiteral("Page 2")));
        QVERIFY(click(find(pages.root.get(), QStringLiteral("Page 2"))));
        QCOMPARE(doc.cellModel()->currentPage(), 1);
        QVERIFY(click(QmlTestHelper::findItemByAccessibleName(outline.root.get(), QStringLiteral("Collapse Page 1"))));
        QTRY_VERIFY(!find(outline.root.get(), QStringLiteral("1. Limits")));
        QCOMPARE(doc.cellModel()->currentPage(), 1);
        QVERIFY(click(QmlTestHelper::findItemByAccessibleName(outline.root.get(), QStringLiteral("Expand Page 1"))));
        QTRY_VERIFY(find(outline.root.get(), QStringLiteral("1. Limits")));
        QSignalSpy selected(outline.root.get(), SIGNAL(selectCell(int)));
        QVERIFY(click(find(outline.root.get(), QStringLiteral("1. End"))));
        QCOMPARE(doc.cellModel()->currentPage(), 2);
        QCOMPARE(selected.size(), 1);
        QCOMPARE(selected.first().first().toInt(), 1);
        doc.renamePage(2, QStringLiteral("Conclusion"));
        QTRY_VERIFY(find(pages.root.get(), QStringLiteral("Conclusion")));
        QTRY_VERIFY(find(outline.root.get(), QStringLiteral("Conclusion")));
    }

    void testPageMenus()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        const auto id = doc.addMathCell();
        doc.addPage();
        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings);
        auto host = QmlTestHelper::hostInWindow(QmlTestHelper::createFromFile(engine, QStringLiteral("OutlineView.qml"),
                                                {{QStringLiteral("document"), QVariant::fromValue(&doc)}}), 450, 500);
        QVERIFY(host);
        auto *content = host.window->contentItem();
        auto button = [content](const QString &text) {
            return QmlTestHelper::findItemByText(content, text, true);
        };
        auto named = [content](const QString &name) {
            return QmlTestHelper::findItemByAccessibleName(content, name);
        };
        auto click = [](QQuickItem *item) { return item && QMetaObject::invokeMethod(item, "click"); };
        QTRY_VERIFY(named(QStringLiteral("Options for Page 2")));
        QVERIFY(click(named(QStringLiteral("Options for Page 2"))));
        QTRY_VERIFY(button(QStringLiteral("Rename Page…")));
        QVERIFY(click(button(QStringLiteral("Rename Page…"))));
        QTRY_VERIFY(named(QStringLiteral("Page name")));
        auto *field = named(QStringLiteral("Page name"));
        field->setProperty("text", QStringLiteral("Page 1"));
        QTRY_VERIFY(button(QStringLiteral("A page with this name already exists.")));
        QmlTestHelper::sendKey(field, Qt::Key_Return);
        QCOMPARE(doc.cellModel()->pageTitles().at(1), QStringLiteral("Page 2"));
        field->setProperty("text", QStringLiteral("Analysis"));
        QmlTestHelper::sendKey(field, Qt::Key_Return);
        QTRY_COMPARE(doc.cellModel()->pageTitles().at(1), QStringLiteral("Analysis"));

        QTRY_VERIFY(!button(QStringLiteral("Cancel")));
        QVERIFY(click(named(QStringLiteral("Move cell to another page"))));
        auto destination = [content]() -> QQuickItem * {
            QList<QQuickItem *> items;
            QmlTestHelper::collectVisualItems(content, items);
            for (auto *item : items) {
                if (item->isVisible() && item->inherits("QQuickMenuItem")
                    && item->property("text").toString() == QStringLiteral("Analysis")) return item;
            }
            return nullptr;
        };
        QTRY_VERIFY(destination());
        QVERIFY(click(destination()));
        QTRY_COMPARE(doc.cellModel()->pageSize(1), 1);
        QTRY_VERIFY(!destination());

        QTRY_VERIFY(named(QStringLiteral("Options for Analysis")));
        QVERIFY(click(named(QStringLiteral("Options for Analysis"))));
        QTRY_VERIFY(button(QStringLiteral("Move Page Up")));
        QVERIFY(click(button(QStringLiteral("Move Page Up"))));
        QTRY_COMPARE(doc.cellModel()->currentPage(), 0);
        QCOMPARE(doc.cellModel()->pageTitles().first(), QStringLiteral("Analysis"));

        for (const auto &action : {QStringLiteral("Cancel"), QStringLiteral("Delete")}) {
            QTRY_VERIFY(!button(QStringLiteral("Move Page Up")));
            QTRY_VERIFY(named(QStringLiteral("Options for Analysis")));
            QVERIFY(click(named(QStringLiteral("Options for Analysis"))));
            QTRY_VERIFY(button(QStringLiteral("Delete Page…")));
            QVERIFY(click(button(QStringLiteral("Delete Page…"))));
            QTRY_VERIFY(button(action));
            QVERIFY(click(button(action)));
            QTRY_VERIFY2(!button(action), qPrintable(action));
            QCOMPARE(doc.cellModel()->rowCount(), action == QStringLiteral("Cancel") ? 1 : 0);
        }
        QCOMPARE(doc.cellModel()->pageTitles().size(), 1);
        doc.undo();
        QCOMPARE(doc.cellModel()->cellAt(0)->id, id);
        QCOMPARE(doc.cellModel()->pageTitles().first(), QStringLiteral("Analysis"));
    }

    void testSymbolsViewEmptyState()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        NotebookDocument *doc = workspace.createNotebook();
        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings, &workspace);
        auto viewObject = QmlTestHelper::createFromFile(engine, QStringLiteral("SymbolsView.qml"),
                                                        {{QStringLiteral("document"), QVariant::fromValue(doc)}});
        QVERIFY(viewObject);
        auto host = QmlTestHelper::hostInWindow(std::move(viewObject), 400, 700);
        QVERIFY(host);
        auto &view = host.root;

        int zeroCounters = 0;
        for (QQuickItem *item : view->findChildren<QQuickItem *>()) {
            if (item->isVisible() && item->property("text").toString() == QStringLiteral("0")) {
                ++zeroCounters;
            }
        }
        QVERIFY2(zeroCounters >= 2,
                 qPrintable(QStringLiteral("Expected visible 0 counters for both sections, saw %1").arg(zeroCounters)));
        QVERIFY(QmlTestHelper::findItemByText(view.get(),
                                              QStringLiteral("No variables defined in this Maxima session yet. Try x : 42."),
                                              true));
        QVERIFY(QmlTestHelper::findItemByText(view.get(),
                                              QStringLiteral("No user functions defined yet. Try f(x) := x^2 + 1."),
                                              true));
    }

    void testSymbolsViewLiveMaxima()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("maxima")).isEmpty()) {
            QSKIP("maxima binary not found in PATH");
        }

        AppSettings settings;
        settings.setMaximaPath(QString());
        WorkspaceManager workspace(&settings);
        NotebookDocument *doc = workspace.createNotebook();
        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings, &workspace);
        auto viewObject = QmlTestHelper::createFromFile(engine, QStringLiteral("SymbolsView.qml"),
                                                        {{QStringLiteral("document"), QVariant::fromValue(doc)}});
        QVERIFY(viewObject);
        auto host = QmlTestHelper::hostInWindow(std::move(viewObject), 400, 700);
        QVERIFY(host);
        auto &view = host.root;

        doc->cellModel()->updateInput(0, QStringLiteral("x : 42"));
        doc->evaluateCell(0);
        QTRY_VERIFY_WITH_TIMEOUT(!doc->variables().isEmpty(), 20000);
        doc->cellModel()->updateInput(0, QStringLiteral("f(t) := t^2"));
        doc->evaluateCell(0);
        QTRY_VERIFY_WITH_TIMEOUT(!doc->functions().isEmpty(), 20000);

        QQuickItem *xLabel = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((xLabel = QmlTestHelper::findItemByText(view.get(), QStringLiteral("x"), true)) != nullptr, 5000);
        QQuickItem *clickable = xLabel;
        while (clickable && clickable->metaObject()->indexOfMethod("click()") < 0) {
            clickable = clickable->parentItem();
        }
        QVERIFY2(clickable, "Could not find the clickable ItemDelegate enclosing the variable label");

        QSignalSpy insertSpy(view.get(), SIGNAL(insertSymbol(QString)));
        QVERIFY(QMetaObject::invokeMethod(clickable, "click"));
        QCOMPARE(insertSpy.count(), 1);
        QCOMPARE(insertSpy.first().at(0).toString(), QStringLiteral("x"));

        QQuickItem *inspect = QmlTestHelper::findItemByAccessibleName(view.get(), QStringLiteral("Inspect in Reference panel"));
        QVERIFY(inspect);
        QVERIFY(QMetaObject::invokeMethod(inspect, "click"));
        QCOMPARE(workspace.referenceQuery(), QStringLiteral("x"));
        QCOMPARE(workspace.referenceExact(), true);

        // Stop the live session deterministically so teardown never destroys a running QProcess.
        settings.setMaximaPath(QStringLiteral("/nonexistent/smax-ui-test-maxima"));
        doc->restartMaxima();
        QTRY_VERIFY(!doc->maximaRunning());
        settings.setMaximaPath(QString());
        doc->syncToolPaths();
    }

    void testReferenceView()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        MaximaReference ref;
        NotebookDocument *doc = workspace.createNotebook();
        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings, &workspace, &ref);
        auto viewObject = QmlTestHelper::createFromFile(engine, QStringLiteral("ReferenceView.qml"),
                                                  {{QStringLiteral("document"), QVariant::fromValue(doc)}});
        QVERIFY(viewObject);
        auto host = QmlTestHelper::hostInWindow(std::move(viewObject), 500, 800);
        QVERIFY(host);
        auto &view = host.root;
        QTRY_VERIFY(view->property("searchResults").toList().size() > 0);

        QQuickItem *search = findByPlaceholder(view.get(), QStringLiteral("Search Maxima reference (e.g. integrate, solve)…"));
        QVERIFY(search);
        search->setProperty("text", QStringLiteral("integrate"));
        QTRY_VERIFY(!view->property("searchResults").toList().isEmpty());
        QCOMPARE(view->property("searchResults").toList().first().toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("integrate"));

        QQuickItem *matrices = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((matrices = QmlTestHelper::findItemByText(view.get(), QStringLiteral("Matrices"))) != nullptr, 3000);
        QVERIFY(QMetaObject::invokeMethod(matrices, "click"));
        QTRY_COMPARE(view->property("selectedCategory").toString(), QStringLiteral("Matrices"));

        QMetaObject::invokeMethod(view.get(), "openTopic", Q_ARG(QVariant, QVariant(QStringLiteral("integrate"))));
        QTRY_COMPARE(view->property("selectedTopic").toString(), QStringLiteral("integrate"));
        const QVariantMap entry = view->property("detailEntry").toMap();
        QVERIFY(!entry.isEmpty());
        QCOMPARE(entry.value(QStringLiteral("name")).toString(), QStringLiteral("integrate"));
        QVERIFY(!entry.value(QStringLiteral("signatures")).toStringList().isEmpty());
        QVERIFY(!entry.value(QStringLiteral("summary")).toString().isEmpty());
        QVERIFY(!entry.value(QStringLiteral("examples")).toStringList().isEmpty());

        settings.setCompletionInsertMode(QStringLiteral("name"));
        QCOMPARE(invokeArg(view.get(), "insertTextForEntry", entry).toString(), QStringLiteral("integrate"));
        settings.setCompletionInsertMode(QStringLiteral("parens"));
        QCOMPARE(invokeArg(view.get(), "insertTextForEntry", entry).toString(), QStringLiteral("integrate()"));
        settings.setCompletionInsertMode(QStringLiteral("params"));
        const QString paramsText = invokeArg(view.get(), "insertTextForEntry", entry).toString();
        QVERIFY(paramsText.startsWith(QStringLiteral("integrate(")));
        QVERIFY(paramsText.endsWith(QLatin1Char(')')));
        settings.setCompletionInsertMode(QStringLiteral("parens"));

        QCOMPARE(invokeArg(view.get(), "kindLabel", QStringLiteral("function")).toString(), QStringLiteral("Function"));
        QCOMPARE(invokeArg(view.get(), "kindLabel", QStringLiteral("constant")).toString(), QStringLiteral("Constant"));
        QCOMPARE(invokeArg(view.get(), "kindLabel", QStringLiteral("variable")).toString(), QStringLiteral("Variable"));
        QCOMPARE(invokeArg(view.get(), "kindLabel", QStringLiteral("keyword")).toString(), QStringLiteral("Keyword"));
        QCOMPARE(invokeArg(view.get(), "kindLabel", QStringLiteral("other")).toString(), QStringLiteral("Symbol"));

        QSignalSpy snippetSpy(view.get(), SIGNAL(insertSnippet(QString)));
        QQuickItem *insert = QmlTestHelper::findItemByText(view.get(), QStringLiteral("Insert"));
        QVERIFY(insert);
        QVERIFY(QMetaObject::invokeMethod(insert, "click"));
        QCOMPARE(snippetSpy.count(), 1);

        QQuickItem *back = QmlTestHelper::findItemByAccessibleName(view.get(), QStringLiteral("Back to reference list"));
        QVERIFY(back);
        QVERIFY(QMetaObject::invokeMethod(back, "click"));
        QTRY_COMPARE(view->property("selectedTopic").toString(), QString());

        workspace.openReference(QStringLiteral("solve"), true);
        QTRY_COMPARE(view->property("selectedTopic").toString(), QStringLiteral("solve"));

        workspace.openReference(QStringLiteral("diff"), false);
        QTRY_COMPARE(search->property("text").toString(), QStringLiteral("diff"));
        QTRY_COMPARE(view->property("selectedTopic").toString(), QString());

    }

    void testInspectorView()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        NotebookDocument *doc = workspace.createNotebook();
        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings, &workspace);
        auto viewObject = QmlTestHelper::createFromFile(engine, QStringLiteral("InspectorView.qml"),
                                                  {{QStringLiteral("document"), QVariant::fromValue(doc)}});
        QVERIFY(viewObject);
        auto host = QmlTestHelper::hostInWindow(std::move(viewObject), 500, 800);
        QVERIFY(host);
        auto &view = host.root;

        QCOMPARE(view->property("targetRow").toInt(), -1);
        QVERIFY(!view->property("targetCell").isValid() || view->property("targetCell").isNull());

        const QString plotId = doc->addPlotCell();
        const int plotRow = doc->cellModel()->indexOfId(plotId);
        view->setProperty("cellId", plotId);
        workspace.setInspectorCellId(plotId);
        QTRY_COMPARE(view->property("targetRow").toInt(), plotRow);
        QTRY_VERIFY(view->property("isPlotCell").toBool());
        QVERIFY(view->property("isPlotInspectable").toBool());
        QVERIFY(!view->property("isImageCell").toBool());

        QCOMPARE(invokeArg(view.get(), "plotStyleDisplayName", QStringLiteral("breeze")).toString(),
                 QStringLiteral("System Theme"));
        QCOMPARE(invokeArg(view.get(), "plotStyleDisplayName", QStringLiteral("breeze_light")).toString(),
                 QStringLiteral("Light"));
        QCOMPARE(invokeArg(view.get(), "plotStyleDisplayName", QStringLiteral("breeze_dark")).toString(),
                 QStringLiteral("Dark"));
        QCOMPARE(invokeArg(view.get(), "plotStyleDisplayName", QStringLiteral("gnuplot")).toString(),
                 QStringLiteral("Classic Gnuplot"));
        QCOMPARE(invokeArg(view.get(), "formatRangeNumber", 1.234567).toString(), QStringLiteral("1.2346"));
        QCOMPARE(invokeArg(view.get(), "formatRangeNumber", QVariant()).toString(), QStringLiteral("0"));
        QCOMPARE(invokeArg(view.get(), "formatRangeNumber", qQNaN()).toString(), QStringLiteral("0"));
        QCOMPARE(invokeArg(view.get(), "formatByteSize", 512).toString(), QStringLiteral("512 B"));
        QCOMPARE(invokeArg(view.get(), "formatByteSize", 2048).toString(), QStringLiteral("2.0 KB"));
        QCOMPARE(invokeArg(view.get(), "formatByteSize", 2 * 1024 * 1024).toString(), QStringLiteral("2.0 MB"));

        QVariant relevant;
        QMetaObject::invokeMethod(view.get(), "hasInspectorRelevantRole", Q_RETURN_ARG(QVariant, relevant),
                                  Q_ARG(QVariant, QVariantList{int(CellModel::PlotTitleRole)}));
        QVERIFY(relevant.toBool());
        QMetaObject::invokeMethod(view.get(), "hasInspectorRelevantRole", Q_RETURN_ARG(QVariant, relevant),
                                  Q_ARG(QVariant, QVariantList{int(CellModel::InputRole)}));
        QVERIFY(!relevant.toBool());
        QMetaObject::invokeMethod(view.get(), "hasTargetSelectionRole", Q_RETURN_ARG(QVariant, relevant),
                                  Q_ARG(QVariant, QVariantList{int(CellModel::TypeRole)}));
        QVERIFY(relevant.toBool());
        QMetaObject::invokeMethod(view.get(), "hasTargetSelectionRole", Q_RETURN_ARG(QVariant, relevant),
                                  Q_ARG(QVariant, QVariantList{int(CellModel::InputRole)}));
        QVERIFY(!relevant.toBool());

        const QString originalTitle = doc->cellModel()->cellAt(plotRow)->plot.title;
        QQuickItem *titleField = findFieldWithText(view.get(), originalTitle);
        QVERIFY(titleField);
        titleField->setProperty("text", QStringLiteral("My Plot"));
        QMetaObject::invokeMethod(view.get(), "applyAndRender", Q_ARG(QVariant, QVariant(false)));
        QTRY_COMPARE(doc->cellModel()->cellAt(plotRow)->plot.title, QStringLiteral("My Plot"));

        const QString imageId = doc->addImageCell();
        view->setProperty("cellId", imageId);
        workspace.setInspectorCellId(imageId);
        QTRY_VERIFY(view->property("isImageCell").toBool());
        QVERIFY(!view->property("isPlotInspectable").toBool());
        QCOMPARE(invoke0(view.get(), "imageDefaultSuffix").toString(), QStringLiteral("png"));
        QCOMPARE(invokeArg(view.get(), "imageFormatLabel", QStringLiteral("image/png")).toString(), QStringLiteral("PNG"));

    }
};

QTEST_MAIN(TestQmlDockViews)
#include "tst_qml_dockviews.moc"
