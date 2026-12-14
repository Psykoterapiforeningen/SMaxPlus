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
        QList<QQuickItem *> items;
        if (auto *rootItem = qobject_cast<QQuickItem *>(root)) {
            QmlTestHelper::collectVisualItems(rootItem, items);
        }
        for (QQuickItem *item : root->findChildren<QQuickItem *>()) {
            if (!items.contains(item)) {
                items.append(item);
            }
        }
        for (QQuickItem *item : items) {
            if (item->property("text").toString() == text
                && QString::fromLatin1(item->metaObject()->className()).contains(QStringLiteral("TextField"))) {
                return item;
            }
        }
        return nullptr;
    }

    static QQuickItem *findCellDelegate(QObject *root, const QString &cellId)
    {
        for (QObject *obj : root->findChildren<QObject *>()) {
            if (!obj->inherits("QQuickListView")) {
                continue;
            }
            auto *list = qobject_cast<QQuickItem *>(obj);
            auto *content = list ? list->property("contentItem").value<QQuickItem *>() : nullptr;
            QList<QQuickItem *> items;
            QmlTestHelper::collectVisualItems(content, items);
            for (QQuickItem *item : items) {
                if (item->property("cellId").toString() == cellId) {
                    return item;
                }
            }
        }
        return nullptr;
    }

    static QObject *findMenu(QObject *root, const QString &title)
    {
        for (QObject *obj : root->findChildren<QObject *>()) {
            if (obj->inherits("QQuickMenu") && obj->property("title").toString() == title) {
                return obj;
            }
        }
        return nullptr;
    }

    static QObject *findCellMenu(QObject *delegate)
    {
        for (QObject *obj : delegate->findChildren<QObject *>()) {
            if (!obj->inherits("QQuickMenu") || !obj->property("title").toString().isEmpty()) {
                continue;
            }
            if (findMenu(obj, QStringLiteral("Move to Page"))) {
                return obj;
            }
        }
        return nullptr;
    }

    static QQuickItem *findVisibleCheckBoxByText(QObject *root, const QString &text)
    {
        for (QQuickItem *item : root->findChildren<QQuickItem *>()) {
            if (item->property("text").toString() == text && item->property("checked").isValid()
                && item->isVisible()
                && QString::fromLatin1(item->metaObject()->className()).contains(QStringLiteral("CheckBox"))) {
                return item;
            }
        }
        return nullptr;
    }

    static void rightClick(QQuickWindow *window, QQuickItem *item)
    {
        const QPointF center = item->mapToScene(QPointF(item->width() / 2, item->height() / 2));
        QTest::mouseClick(window, Qt::RightButton, Qt::NoModifier, center.toPoint());
        QTest::qWait(50);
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
        props.insert(QStringLiteral("viewIds"), QVariantList{QStringLiteral("palette"), QStringLiteral("outline"),
                                                             QStringLiteral("pages"), QStringLiteral("inspector"),
                                                             QStringLiteral("symbols"), QStringLiteral("reference")});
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
        QCOMPARE(invokeArg(panel.get(), "viewIcon", QStringLiteral("pages")).toString(),
                 QStringLiteral("document-multiple"));
        QCOMPARE(invokeArg(panel.get(), "viewIcon", QStringLiteral("custom")).toString(),
                 QStringLiteral("view-list-details"));
        QCOMPARE(panel->property("oppositeSide").toString(), QStringLiteral("right"));
        panel->setProperty("panelSide", QStringLiteral("right"));
        QCOMPARE(panel->property("oppositeSide").toString(), QStringLiteral("left"));

        QObject *loader = findLoader(panel.get());
        QVERIFY(loader);
        for (const QString &viewId : {QStringLiteral("palette"), QStringLiteral("outline"),
                                      QStringLiteral("pages"), QStringLiteral("inspector"),
                                      QStringLiteral("symbols"), QStringLiteral("reference")}) {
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

        // A page header is always present, even for a notebook with no cells.
        QCOMPARE(view->property("count").toInt(), 1);
        QVERIFY(QmlTestHelper::findItemByText(view.get(), QStringLiteral("Page 1")));

        // Escape cancels an inline rename; reopening it shows the current title
        // rather than the abandoned text.
        QVERIFY(QMetaObject::invokeMethod(view.get(), "beginRename", Q_ARG(QVariant, QVariant(doc.activePageId()))));
        QTRY_COMPARE(view->property("renamingPageId").toString(), doc.activePageId());
        QQuickItem *renameField = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((renameField = findFieldWithText(view.get(), QStringLiteral("Page 1"))) != nullptr, 3000);
        QTRY_VERIFY(renameField->hasActiveFocus());
        renameField->setProperty("text", QStringLiteral("Abandoned"));
        QmlTestHelper::sendKey(renameField, Qt::Key_Escape);
        QTRY_COMPARE(view->property("renamingPageId").toString(), QString());
        QCOMPARE(doc.pageAt(0)->title, QStringLiteral("Page 1"));
        QVERIFY(QMetaObject::invokeMethod(view.get(), "beginRename", Q_ARG(QVariant, QVariant(doc.activePageId()))));
        QTRY_COMPARE(view->property("renamingPageId").toString(), doc.activePageId());
        QQuickItem *reopenedField = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((reopenedField = findFieldWithText(view.get(), QStringLiteral("Page 1"))) != nullptr, 3000);
        QCOMPARE(reopenedField->property("text").toString(), QStringLiteral("Page 1"));
        QMetaObject::invokeMethod(view.get(), "cancelRename");

        const QString mathId = doc.addMathCell();
        doc.cellModel()->updateInput(doc.cellModel()->indexOfId(mathId), QStringLiteral("integrate(x^2, x)"));
        doc.addPlotCell();
        doc.addMarkdownCell();
        doc.addLatexCell();
        doc.addImageCell();
        QCOMPARE(view->property("count").toInt(), 6);
        QVERIFY(!QmlTestHelper::findItemByText(view.get(), QStringLiteral("No Cells"), true));

        // Collapse and expand the page header.
        QQuickItem *collapse = QmlTestHelper::findItemByAccessibleName(view.get(), QStringLiteral("Collapse page Page 1"));
        QVERIFY(collapse);
        QVERIFY(QMetaObject::invokeMethod(collapse, "click"));
        QCOMPARE(view->property("count").toInt(), 1);
        QQuickItem *expand = QmlTestHelper::findItemByAccessibleName(view.get(), QStringLiteral("Expand page Page 1"));
        QVERIFY(expand);
        QVERIFY(QMetaObject::invokeMethod(expand, "click"));
        QCOMPARE(view->property("count").toInt(), 6);

        QSignalSpy selectSpy(view.get(), SIGNAL(selectCell(int)));
        QSignalSpy pageSelectSpy(view.get(), SIGNAL(selectPageCell(QString, int)));
        QQuickItem *third = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((third = QmlTestHelper::findItemByText(view.get(), QStringLiteral("3. Section Notes"))) != nullptr, 3000);
        QQuickItem *thirdClickable = third;
        while (thirdClickable && thirdClickable->metaObject()->indexOfMethod("click()") < 0) {
            thirdClickable = thirdClickable->parentItem();
        }
        QVERIFY(thirdClickable);
        QVERIFY(QMetaObject::invokeMethod(thirdClickable, "click"));
        QCOMPARE(selectSpy.count(), 1);
        QCOMPARE(selectSpy.first().at(0).toInt(), 2);
        QCOMPARE(pageSelectSpy.count(), 1);
        QCOMPARE(pageSelectSpy.first().at(0).toString(), doc.activePageId());
        QCOMPARE(pageSelectSpy.first().at(1).toInt(), 2);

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

        // A cell on another page emits selectPageCell with that page id.
        const QString secondPageId = doc.addPage();
        doc.cellModel()->updateInput(0, QStringLiteral("second page math"));
        doc.setActivePageIndex(0);
        QCOMPARE(view->property("count").toInt(), 8);
        QQuickItem *secondCell = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((secondCell = QmlTestHelper::findItemByText(view.get(), QStringLiteral("1. second page math"))) != nullptr, 3000);
        QQuickItem *secondClickable = secondCell;
        while (secondClickable && secondClickable->metaObject()->indexOfMethod("click()") < 0) {
            secondClickable = secondClickable->parentItem();
        }
        QVERIFY(secondClickable);
        QVERIFY(QMetaObject::invokeMethod(secondClickable, "click"));
        QCOMPARE(selectSpy.count(), 1);
        QCOMPARE(pageSelectSpy.count(), 2);
        QCOMPARE(pageSelectSpy.last().at(0).toString(), secondPageId);
        QCOMPARE(pageSelectSpy.last().at(1).toInt(), 0);

        // The bottom action adds a page.
        QQuickItem *newPage = QmlTestHelper::findItemByText(view.get(), QStringLiteral("New Page"));
        QVERIFY(newPage);
        QVERIFY(QMetaObject::invokeMethod(newPage, "click"));
        QCOMPARE(doc.pageCount(), 3);

        // Lua cells appear in the outline with their script summary.
        doc.setActivePageIndex(0);
        const QString luaId = doc.addLuaCell();
        doc.cellModel()->updateInput(doc.cellModel()->indexOfId(luaId), QStringLiteral("lua = 1"));
        QTRY_VERIFY_WITH_TIMEOUT(QmlTestHelper::findItemByText(
                                     view.get(), QStringLiteral("6. lua = 1")) != nullptr, 3000);
    }

    void testOutlineMoveToPageMenuForInactivePage()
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

        const QString firstPageId = doc.activePageId();
        const QString firstCellId = doc.addMathCell();
        doc.cellModel()->updateInput(0, QStringLiteral("first page math"));

        QQuickItem *firstDelegate = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((firstDelegate = findCellDelegate(view.get(), firstCellId)) != nullptr, 3000);
        QObject *onePageMenu = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((onePageMenu = findCellMenu(firstDelegate)) != nullptr, 3000);
        rightClick(host.window.get(), firstDelegate);
        QVERIFY2(!onePageMenu->property("visible").toBool(),
                 "The cell context menu must stay closed for a single-page notebook");

        const QString secondPageId = doc.addPage();
        QCOMPARE(doc.pageAt(1)->id, secondPageId);
        const QString secondCellId = doc.addMathCell();
        doc.cellModel()->updateInput(0, QStringLiteral("second page math"));
        doc.setActivePageIndex(0);
        QCOMPARE(doc.activePageId(), firstPageId);

        QQuickItem *secondDelegate = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((secondDelegate = findCellDelegate(view.get(), secondCellId)) != nullptr, 3000);
        QObject *cellMenu = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((cellMenu = findCellMenu(secondDelegate)) != nullptr, 3000);
        rightClick(host.window.get(), secondDelegate);
        QTRY_VERIFY(cellMenu->property("visible").toBool());

        QObject *moveMenu = findMenu(cellMenu, QStringLiteral("Move to Page"));
        QVERIFY(moveMenu);
        QVERIFY(QMetaObject::invokeMethod(moveMenu, "open"));
        QTRY_VERIFY(moveMenu->property("visible").toBool());

        auto *moveContent = moveMenu->property("contentItem").value<QQuickItem *>();
        QVERIFY(moveContent);
        QQuickItem *page1Item = QmlTestHelper::findItemByText(moveContent, QStringLiteral("Page 1"));
        QQuickItem *page2Item = QmlTestHelper::findItemByText(moveContent, QStringLiteral("Page 2"));
        QVERIFY(page1Item);
        QVERIFY(page2Item);
        QTRY_COMPARE(page1Item->property("visible").toBool(), true);
        QCOMPARE(page2Item->property("visible").toBool(), false);

        QVERIFY(QMetaObject::invokeMethod(page1Item, "triggered"));
        QTRY_COMPARE(doc.findCellById(secondCellId).pageId, firstPageId);
        QCOMPARE(doc.activePageId(), firstPageId);
    }

    void testPagesView()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings);
        auto viewObject = QmlTestHelper::createFromFile(engine, QStringLiteral("PagesView.qml"),
                                                  {{QStringLiteral("document"), QVariant::fromValue(&doc)}});
        QVERIFY(viewObject);
        auto host = QmlTestHelper::hostInWindow(std::move(viewObject), 400, 700);
        QVERIFY(host);
        auto &view = host.root;

        QCOMPARE(doc.pageCount(), 1);
        QQuickItem *firstPage = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((firstPage = QmlTestHelper::findItemByText(view.get(), QStringLiteral("Page 1"))) != nullptr, 3000);

        // The bottom button adds a page and switches to it.
        QQuickItem *newPage = QmlTestHelper::findItemByText(view.get(), QStringLiteral("New Page"));
        QVERIFY(newPage);
        QVERIFY(QMetaObject::invokeMethod(newPage, "click"));
        QCOMPARE(doc.pageCount(), 2);
        QCOMPARE(doc.activePageIndex(), 1);
        QTRY_VERIFY(QmlTestHelper::findItemByText(view.get(), QStringLiteral("Page 2")));

        // Clicking a page row activates it.
        QQuickItem *clickable = firstPage;
        while (clickable && clickable->metaObject()->indexOfMethod("click()") < 0) {
            clickable = clickable->parentItem();
        }
        QVERIFY(clickable);
        QVERIFY(QMetaObject::invokeMethod(clickable, "click"));
        QCOMPARE(doc.activePageIndex(), 0);

        // Inline rename through the helper functions used by the delegate.
        QVERIFY(QMetaObject::invokeMethod(view.get(), "beginRename", Q_ARG(QVariant, QVariant(doc.activePageId()))));
        QTRY_COMPARE(view->property("renamingPageId").toString(), doc.activePageId());
        QQuickItem *field = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((field = findFieldWithText(view.get(), QStringLiteral("Page 1"))) != nullptr, 3000);
        QTRY_VERIFY(field->hasActiveFocus());
        QCOMPARE(field->property("selectedText").toString(), QStringLiteral("Page 1"));
        field->setProperty("text", QStringLiteral("Intro"));
        QMetaObject::invokeMethod(field, "accepted");
        QTRY_COMPARE(doc.pageAt(0)->title, QStringLiteral("Intro"));
        QMetaObject::invokeMethod(view.get(), "cancelRename");

        // Escape cancels an inline rename; reopening it shows the current title
        // rather than the abandoned text.
        QVERIFY(QMetaObject::invokeMethod(view.get(), "beginRename", Q_ARG(QVariant, QVariant(doc.activePageId()))));
        QTRY_COMPARE(view->property("renamingPageId").toString(), doc.activePageId());
        QQuickItem *cancelField = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((cancelField = findFieldWithText(view.get(), QStringLiteral("Intro"))) != nullptr, 3000);
        QTRY_VERIFY(cancelField->hasActiveFocus());
        cancelField->setProperty("text", QStringLiteral("Abandoned"));
        QmlTestHelper::sendKey(cancelField, Qt::Key_Escape);
        QTRY_COMPARE(view->property("renamingPageId").toString(), QString());
        QCOMPARE(doc.pageAt(0)->title, QStringLiteral("Intro"));
        QVERIFY(QMetaObject::invokeMethod(view.get(), "beginRename", Q_ARG(QVariant, QVariant(doc.activePageId()))));
        QTRY_COMPARE(view->property("renamingPageId").toString(), doc.activePageId());
        QQuickItem *reopenedPageField = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((reopenedPageField = findFieldWithText(view.get(), QStringLiteral("Intro"))) != nullptr, 3000);
        QCOMPARE(reopenedPageField->property("text").toString(), QStringLiteral("Intro"));
        QMetaObject::invokeMethod(view.get(), "cancelRename");

        // The delete guard rejects removing the final page.
        QVERIFY(invokeArg(view.get(), "canDeletePage", 0).toBool());
        QVERIFY(doc.removePage(1));
        QCOMPARE(doc.pageCount(), 1);
        QVERIFY(!invokeArg(view.get(), "canDeletePage", 0).toBool());

        // Reordering through the document keeps the list in sync.
        doc.addPage(QStringLiteral("Second"));
        const QString secondId = doc.activePageId();
        QVERIFY(doc.movePage(1, 0));
        QCOMPARE(doc.pageAt(0)->id, secondId);
        QTRY_VERIFY(QmlTestHelper::findItemByText(view.get(), QStringLiteral("Second")));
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
        QVERIFY2(zeroCounters >= 3,
                 qPrintable(QStringLiteral("Expected visible 0 counters for all three sections, saw %1").arg(zeroCounters)));
        QVERIFY(QmlTestHelper::findItemByText(view.get(),
                                              QStringLiteral("No variables defined in this Maxima session yet. Try x : 42."),
                                              true));
        QVERIFY(QmlTestHelper::findItemByText(view.get(),
                                              QStringLiteral("No user functions defined yet. Try f(x) := x^2 + 1."),
                                              true));
        QVERIFY(QmlTestHelper::findItemByText(view.get(),
                                              QStringLiteral("No shared symbols yet. Assign a global in a Lua cell or evaluate a Math assignment."),
                                              true));
    }

    void testSymbolsViewSharedSymbols()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        NotebookDocument *doc = workspace.createNotebook();
        const QString luaId = doc->addLuaCell();
        const int luaRow = doc->cellModel()->indexOfId(luaId);
        doc->cellModel()->updateInput(luaRow, QStringLiteral(
            "a = 1\nsmax.set(\"label\", \"hi\")\nfunction twice(x)\n  return x * 2\nend"));
        QSignalSpy evalSpy(doc, &NotebookDocument::cellEvaluationFinished);
        doc->evaluateCell(luaRow);
        QTRY_VERIFY_WITH_TIMEOUT(evalSpy.count() >= 1, 15000);

        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings, &workspace);
        auto viewObject = QmlTestHelper::createFromFile(engine, QStringLiteral("SymbolsView.qml"),
                                                        {{QStringLiteral("document"), QVariant::fromValue(doc)}});
        QVERIFY(viewObject);
        auto host = QmlTestHelper::hostInWindow(std::move(viewObject), 400, 700);
        QVERIFY(host);
        auto &view = host.root;

        QVERIFY(QmlTestHelper::findItemByText(view.get(), QStringLiteral("Shared Symbols"), true));
        QQuickItem *aLabel = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((aLabel = QmlTestHelper::findItemByText(view.get(), QStringLiteral("a"), true)) != nullptr, 3000);
        QVERIFY(QmlTestHelper::findItemByText(view.get(), QStringLiteral("= 1"), true));
        QVERIFY(QmlTestHelper::findItemByText(view.get(), QStringLiteral("lua"), true));

        QQuickItem *fnValueLabel = QmlTestHelper::findItemByText(
            view.get(), QStringLiteral("= function(x) return x * 2 end"), true);
        QVERIFY(fnValueLabel);
        QCOMPARE(fnValueLabel->property("maximumLineCount").toInt(), 1);

        QQuickItem *clickable = aLabel;
        while (clickable && clickable->metaObject()->indexOfMethod("click()") < 0) {
            clickable = clickable->parentItem();
        }
        QVERIFY(clickable);
        QSignalSpy insertSpy(view.get(), SIGNAL(insertSymbol(QString)));
        QVERIFY(QMetaObject::invokeMethod(clickable, "click"));
        QCOMPARE(insertSpy.count(), 1);
        QCOMPARE(insertSpy.first().at(0).toString(), QStringLiteral("${a}"));

        // Published Lua functions insert a ${...} placeholder that can be called.
        QQuickItem *functionLabel = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((functionLabel = QmlTestHelper::findItemByText(
                                      view.get(), QStringLiteral("twice"), true)) != nullptr, 3000);
        QQuickItem *functionClickable = functionLabel;
        while (functionClickable && functionClickable->metaObject()->indexOfMethod("click()") < 0) {
            functionClickable = functionClickable->parentItem();
        }
        QVERIFY(functionClickable);
        QVERIFY(QMetaObject::invokeMethod(functionClickable, "click"));
        QCOMPARE(insertSpy.count(), 2);
        QCOMPARE(insertSpy.last().at(0).toString(), QStringLiteral("${twice}"));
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

    void testInspectorViewLuaDoesNotStackUnrelatedPlot()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        NotebookDocument *doc = workspace.createNotebook();
        const QString plotId = doc->addPlotCell();
        const QString luaId = doc->addLuaCell();
        const int luaRow = doc->cellModel()->indexOfId(luaId);
        doc->cellModel()->updateInput(luaRow, QStringLiteral("a = 1"));
        QSignalSpy evalSpy(doc, &NotebookDocument::cellEvaluationFinished);
        doc->evaluateCell(luaRow);
        QTRY_VERIFY_WITH_TIMEOUT(evalSpy.count() >= 1, 15000);

        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings, &workspace);
        auto viewObject = QmlTestHelper::createFromFile(engine, QStringLiteral("InspectorView.qml"),
                                                        {{QStringLiteral("document"), QVariant::fromValue(doc)},
                                                         {QStringLiteral("cellId"), luaId}});
        QVERIFY(viewObject);
        auto host = QmlTestHelper::hostInWindow(std::move(viewObject), 500, 800);
        QVERIFY(host);
        auto &view = host.root;
        workspace.setInspectorCellId(luaId);

        QTRY_VERIFY_WITH_TIMEOUT(view->property("showOwnedSymbols").toBool(), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(view->property("isSymbolOnlyCell").toBool(), 3000);
        QVERIFY(QmlTestHelper::findItemByText(view.get(), QStringLiteral("Owned Symbols"), true));
        QVERIFY(QmlTestHelper::findItemByText(view.get(), QStringLiteral("a"), true));
        QVERIFY(!QmlTestHelper::findItemByText(view.get(), QStringLiteral("Copy SVG"), true));

        // Selecting the Plot cell hides the symbol-only section and shows the
        // real Plot Inspector.
        view->setProperty("cellId", plotId);
        workspace.setInspectorCellId(plotId);
        QTRY_VERIFY_WITH_TIMEOUT(view->property("isPlotInspectable").toBool(), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(!view->property("showOwnedSymbols").toBool(), 3000);
        QTRY_VERIFY(QmlTestHelper::findItemByText(view.get(), QStringLiteral("Copy SVG"), true) != nullptr);
        QVERIFY(!QmlTestHelper::findItemByText(view.get(), QStringLiteral("Owned Symbols"), true));
    }

    void testInspectorViewLuaOwnedSymbols()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        NotebookDocument *doc = workspace.createNotebook();
        const QString luaId = doc->addLuaCell();
        const int luaRow = doc->cellModel()->indexOfId(luaId);
        doc->cellModel()->updateInput(luaRow, QStringLiteral(
            "a = 1\nsmax.set(\"label\", \"hi\")\nfunction twice(x)\n  return x * 2\nend"));
        QSignalSpy evalSpy(doc, &NotebookDocument::cellEvaluationFinished);
        doc->evaluateCell(luaRow);
        QTRY_VERIFY_WITH_TIMEOUT(evalSpy.count() >= 1, 15000);

        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings, &workspace);
        auto viewObject = QmlTestHelper::createFromFile(engine, QStringLiteral("InspectorView.qml"),
                                                        {{QStringLiteral("document"), QVariant::fromValue(doc)},
                                                         {QStringLiteral("cellId"), luaId}});
        QVERIFY(viewObject);
        auto host = QmlTestHelper::hostInWindow(std::move(viewObject), 500, 800);
        QVERIFY(host);
        auto &view = host.root;
        workspace.setInspectorCellId(luaId);

        QTRY_VERIFY_WITH_TIMEOUT(view->property("showOwnedSymbols").toBool(), 3000);
        QCOMPARE(view->property("targetRow").toInt(), -1);
        QCOMPARE(view->property("directRow").toInt(), luaRow);
        QVERIFY(QmlTestHelper::findItemByText(view.get(), QStringLiteral("Owned Symbols"), true));
        QVERIFY(QmlTestHelper::findItemByText(view.get(), QStringLiteral("Lua Cell"), true));
        QVERIFY(QmlTestHelper::findItemByText(view.get(), QStringLiteral("a"), true));
        QVERIFY(QmlTestHelper::findItemByText(view.get(), QStringLiteral("= 1"), true));
        QVERIFY(QmlTestHelper::findItemByText(view.get(), QStringLiteral("label"), true));
        QVERIFY(QmlTestHelper::findItemByText(view.get(), QStringLiteral("= hi"), true));
        QQuickItem *fnValueLabel = QmlTestHelper::findItemByText(
            view.get(), QStringLiteral("= function(x) return x * 2 end"), true);
        QVERIFY(fnValueLabel);
        QCOMPARE(fnValueLabel->property("maximumLineCount").toInt(), 1);
        QVERIFY(!QmlTestHelper::findItemByText(view.get(), QStringLiteral("No Cell Selected"), true));
    }

    // Issue #140: in a narrow Inspector panel the Auto-update checkbox must stay
    // clear of the collapsible "Plot Configuration" header and inside the panel.
    void testInspectorNarrowHeaderKeepsAutoUpdateClear()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        NotebookDocument *doc = workspace.createNotebook();
        const QString plotId = doc->addPlotCell();
        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings, &workspace);
        auto viewObject = QmlTestHelper::createFromFile(engine, QStringLiteral("InspectorView.qml"),
                                                        {{QStringLiteral("document"), QVariant::fromValue(doc)},
                                                         {QStringLiteral("cellId"), plotId}});
        QVERIFY(viewObject);
        auto host = QmlTestHelper::hostInWindow(std::move(viewObject), 400, 800);
        QVERIFY(host);
        auto &view = host.root;
        auto *viewItem = host.rootItem();
        QVERIFY(viewItem);
        workspace.setInspectorCellId(plotId);
        QTRY_VERIFY(view->property("isPlotCell").toBool());

        struct Measurement {
            int width;
            double viewWidth;
            QRectF headerRect;
            QRectF autoRect;
        };
        QList<Measurement> measurements;

        for (const int width : {160, 200, 260, 320, 400}) {
            viewItem->setWidth(width);
            host.window->resize(width, 800);
            QCoreApplication::processEvents();

            QQuickItem *heading = nullptr;
            QQuickItem *autoUpdate = nullptr;
            QTRY_VERIFY((heading = QmlTestHelper::findItemByText(view.get(), QStringLiteral("Plot Configuration"), true)) != nullptr);
            QTRY_VERIFY((autoUpdate = findVisibleCheckBoxByText(view.get(), QStringLiteral("Auto-update"))) != nullptr);

            // A Text item without an elide mode paints past its own width, so the
            // painted extent decides whether the header runs into the checkbox.
            const double painted = heading->property("paintedWidth").toDouble();
            const QRectF headingRect = heading->mapRectToItem(viewItem, QRectF(0, 0, heading->width(), heading->height()));
            const QRectF autoRect = autoUpdate->mapRectToItem(viewItem, QRectF(0, 0, autoUpdate->width(), autoUpdate->height()));
            measurements.append({width, viewItem->width(),
                                 QRectF(headingRect.left(), headingRect.top(), qMax(headingRect.width(), painted), headingRect.height()),
                                 autoRect});
        }

        for (const Measurement &m : measurements) {
            QVERIFY2(!m.headerRect.intersects(m.autoRect),
                     qPrintable(QStringLiteral("Header intersects Auto-update at width %1: %2 vs %3")
                                    .arg(m.width).arg(QDebug::toString(m.headerRect), QDebug::toString(m.autoRect))));
            QVERIFY2(m.headerRect.right() <= m.viewWidth + 0.5,
                     qPrintable(QStringLiteral("Header overflows the panel at width %1: %2 (panel %3)")
                                    .arg(m.width).arg(QDebug::toString(m.headerRect)).arg(m.viewWidth)));
            QVERIFY2(m.autoRect.right() <= m.viewWidth + 0.5,
                     qPrintable(QStringLiteral("Auto-update overflows the panel at width %1: %2 (panel %3)")
                                    .arg(m.width).arg(QDebug::toString(m.autoRect)).arg(m.viewWidth)));
        }
    }
};

QTEST_MAIN(TestQmlDockViews)
#include "tst_qml_dockviews.moc"
