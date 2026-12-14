#include "QmlTestHelper.h"

#include <QClipboard>
#include <QDir>
#include <QGuiApplication>
#include <QQmlExpression>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

class TestQmlApp : public QObject
{
    Q_OBJECT

private:
    static QQuickItem *findFieldByPlaceholder(QObject *root, const QString &placeholder)
    {
        for (QQuickItem *item : root->findChildren<QQuickItem *>()) {
            if (item->property("placeholderText").toString() == placeholder) {
                return item;
            }
        }
        return nullptr;
    }

    static QQuickItem *findCheckBox(QObject *root, const QString &text, bool checked)
    {
        for (QQuickItem *item : root->findChildren<QQuickItem *>()) {
            if (item->property("text").toString() == text && item->property("checked").isValid()) {
                item->setProperty("checked", checked);
                return item;
            }
        }
        return nullptr;
    }

    static QVariant invokeWithBool(QObject *obj, const char *method, bool value = false)
    {
        QVariant result;
        QMetaObject::invokeMethod(obj, method, Q_RETURN_ARG(QVariant, result), Q_ARG(QVariant, QVariant(value)));
        return result;
    }

    static QVariant invoke0(QObject *obj, const char *method)
    {
        QVariant result;
        QMetaObject::invokeMethod(obj, method, Q_RETURN_ARG(QVariant, result));
        return result;
    }

    static QObject *findObjectWithProperty(QObject *root, const QString &property, const QString &value)
    {
        for (QObject *obj : root->findChildren<QObject *>()) {
            if (obj->property(property.toLatin1().constData()).toString() == value) {
                return obj;
            }
        }
        return nullptr;
    }

    static QChar extractMnemonic(const QString &label)
    {
        for (int i = 0; i < label.size(); ++i) {
            if (label.at(i) != QLatin1Char('&')) {
                continue;
            }
            if (i + 1 < label.size() && label.at(i + 1) == QLatin1Char('&')) {
                ++i; // Escaped literal ampersand: not a mnemonic.
                continue;
            }
            if (i + 1 < label.size()) {
                return label.at(i + 1).toLower();
            }
        }
        return QChar();
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QmlTestHelper::registerTypes();
    }

    void testAddSliderToNotebook()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        MaximaReference ref;
        auto *doc = workspace.createNotebook();
        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings, &workspace, &ref);
        auto host = QmlTestHelper::hostInWindow(QmlTestHelper::createFromFile(
            engine, QStringLiteral("NotebookPage.qml"), {{QStringLiteral("document"), QVariant::fromValue(doc)}}));
        QVERIFY(host);
        QVERIFY(QMetaObject::invokeMethod(host.root.get(), "addSlider"));
        auto *overlay = host.window->contentItem();
        QQuickItem *name = nullptr;
        QTRY_VERIFY((name = findFieldByPlaceholder(host.root.get(), QStringLiteral("e.g. a"))));
        QTRY_VERIFY(name->isVisible());
        auto *add = QmlTestHelper::findItemByText(overlay, QStringLiteral("Add"), true);
        QVERIFY(add);
        name->setProperty("text", QStringLiteral("1a"));
        QVERIFY(QMetaObject::invokeMethod(add, "clicked"));
        QVERIFY(doc->sliders().isEmpty());
        name->setProperty("text", QStringLiteral("a"));
        QVERIFY(QMetaObject::invokeMethod(add, "clicked"));
        QCOMPARE(doc->sliders().size(), 1);
        QQuickItem *slider = nullptr;
        QTRY_VERIFY((slider = QmlTestHelper::findItemByAccessibleName(overlay, QStringLiteral("a"))));
        QTRY_VERIFY(slider->isVisible() && slider->width() > 0);
        QTRY_VERIFY(!name->isVisible());
        slider->forceActiveFocus();
        QTest::keyClick(host.window.get(), Qt::Key_Right);
        QCOMPARE(doc->sliderSettings().items.first().value, 1.1);
        auto *remove = QmlTestHelper::findItemByAccessibleName(overlay, QStringLiteral("Remove slider a"));
        QVERIFY(remove);
        QVERIFY(QMetaObject::invokeMethod(remove, "clicked"));
        QVERIFY(doc->sliders().isEmpty());
    }

    void testPlotHover()
    {
        const auto gnuplot = QStandardPaths::findExecutable(QStringLiteral("gnuplot"));
        if (gnuplot.isEmpty()) QSKIP("Gnuplot unavailable");
        AppSettings settings;
        settings.setGnuplotPath(gnuplot);
        WorkspaceManager workspace(&settings);
        auto *doc = workspace.createNotebook();
        const auto id = doc->addPlotCell();
        const int row = doc->cellModel()->indexOfId(id);
        doc->cellModel()->updatePlotField(row, QStringLiteral("expressions"), QStringLiteral("sin(x), cos(x)"));
        doc->renderPlotCell(row);
        QTRY_VERIFY_WITH_TIMEOUT(!doc->plotMarkers(id).isEmpty(), 10000);

        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings, &workspace);
        auto host = QmlTestHelper::hostInWindow(QmlTestHelper::createFromFile(
            engine, QStringLiteral("InspectorView.qml"), {{QStringLiteral("document"), QVariant::fromValue(doc)}}));
        QVERIFY(host);
        auto *trace = host.root->findChild<QQuickItem *>(QStringLiteral("plotTrace"));
        QVERIFY(trace);
        QTRY_VERIFY(trace->isVisible() && trace->width() > 0);
        const auto marker = doc->plotMarkers(id).first().toMap();
        const QPointF point(trace->width() * marker.value(QStringLiteral("u")).toDouble(),
                            trace->height() * marker.value(QStringLiteral("v")).toDouble());
        QTest::mouseMove(host.window.get(), trace->mapToScene(point).toPoint());
        QTRY_COMPARE(trace->property("point").toMap().value(QStringLiteral("kind")), marker.value(QStringLiteral("kind")));
        QTest::mouseMove(host.window.get(), QPoint(1, 1));
        QTRY_VERIFY(trace->property("point").toMap().isEmpty());
    }

    void testSliderPlayback()
    {
        AppSettings settings;
        NotebookDocument first(&settings);
        NotebookDocument second(&settings);
        const auto name = QStringLiteral("a");
        QVERIFY(first.configureSlider(name, 0, 10, 0.5, 1, 10));
        QVERIFY(second.configureSlider(name, 0, 10, 1, 4, 10));
        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings);
        auto host = QmlTestHelper::hostInWindow(QmlTestHelper::createFromFile(
            engine, QStringLiteral("SliderPanel.qml"), {{QStringLiteral("document"), QVariant::fromValue(&first)}}), 380, 180);
        QVERIFY(host);
        auto *play = QmlTestHelper::findItemByAccessibleName(host.root.get(), QStringLiteral("Play a"));
        QVERIFY(play);
        QVERIFY(QMetaObject::invokeMethod(play, "clicked"));
        QTRY_VERIFY(first.sliderSettings().items.first().value > 1);
        QVERIFY(QMetaObject::invokeMethod(play, "clicked"));
        const double paused = first.sliderSettings().items.first().value;
        QTest::qWait(220);
        QCOMPARE(first.sliderSettings().items.first().value, paused);
        QVERIFY(QMetaObject::invokeMethod(play, "clicked"));
        host.root->setProperty("document", QVariant::fromValue(&second));
        QTest::qWait(220);
        QCOMPARE(first.sliderSettings().items.first().value, paused);
        QCOMPARE(second.sliderSettings().items.first().value, 4.0);
    }

    void testNotebookConfigDialog()
    {
        AppSettings settings;
        NotebookDocument doc(&settings);
        doc.setTitle(QStringLiteral("Physics"));
        doc.setLatexPreamble(QStringLiteral("\\usepackage{siunitx}"));
        doc.setExportMath2dAsLatex(false);
        doc.setExportPdfCellFrames(true);
        doc.setExportTexNumberedHeadings(false);

        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings);
        auto dialog = QmlTestHelper::createFromFile(engine, QStringLiteral("NotebookConfigDialog.qml"),
                                                    {{QStringLiteral("document"), QVariant::fromValue(&doc)}});
        QVERIFY(dialog);
        QMetaObject::invokeMethod(dialog.get(), "open");
        QMetaObject::invokeMethod(dialog.get(), "aboutToShow");
        QCoreApplication::processEvents();

        QQuickItem *titleField = findFieldByPlaceholder(dialog.get(), QStringLiteral("Untitled Notebook"));
        QVERIFY(titleField);
        QTRY_COMPARE(titleField->property("text").toString(), QStringLiteral("Physics"));
        QQuickItem *preamble = nullptr;
        for (QQuickItem *item : dialog->findChildren<QQuickItem *>()) {
            if (item->property("placeholderText").toString().startsWith(QStringLiteral("% Example:"))) {
                preamble = item;
                break;
            }
        }
        QVERIFY(preamble);
        QCOMPARE(preamble->property("text").toString(), QStringLiteral("\\usepackage{siunitx}"));

        titleField->setProperty("text", QStringLiteral("Calculus"));
        preamble->setProperty("text", QStringLiteral("\\newcommand{\\R}{\\mathbb{R}}"));
        QVERIFY(findCheckBox(dialog.get(), QStringLiteral("Export 2D Math results as LaTeX instead of graphics"), true));
        QVERIFY(findCheckBox(dialog.get(), QStringLiteral("Include notebook cell frames and execution badges in PDF"), false));
        QVERIFY(findCheckBox(dialog.get(), QStringLiteral("Use numbered section headings when converting notes to TeX"), true));
        QMetaObject::invokeMethod(dialog.get(), "accept");
        QTRY_COMPARE(doc.title(), QStringLiteral("Calculus"));
        QCOMPARE(doc.latexPreamble(), QStringLiteral("\\newcommand{\\R}{\\mathbb{R}}"));
        QCOMPARE(doc.exportMath2dAsLatex(), true);
        QCOMPARE(doc.exportPdfCellFrames(), false);
        QCOMPARE(doc.exportTexNumberedHeadings(), true);

        QMetaObject::invokeMethod(dialog.get(), "open");
        QMetaObject::invokeMethod(dialog.get(), "aboutToShow");
        QCoreApplication::processEvents();
        titleField->setProperty("text", QStringLiteral("   "));
        QMetaObject::invokeMethod(dialog.get(), "accept");
        QCoreApplication::processEvents();
        QCOMPARE(doc.title(), QStringLiteral("Calculus"));

        QMetaObject::invokeMethod(dialog.get(), "open");
        QMetaObject::invokeMethod(dialog.get(), "aboutToShow");
        QCoreApplication::processEvents();
        titleField->setProperty("text", QStringLiteral("Discarded"));
        QMetaObject::invokeMethod(dialog.get(), "reject");
        QCoreApplication::processEvents();
        QCOMPARE(doc.title(), QStringLiteral("Calculus"));
    }

    void testSettingsDialog()
    {
        AppSettings settings;
        settings.resetToDefaults();
        WorkspaceManager workspace(&settings);
        workspace.newNotebook();
        McpServer mcp(&workspace, &settings);

        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings, &workspace, nullptr, &mcp);
        auto dialog = QmlTestHelper::createFromFile(engine, QStringLiteral("SettingsDialog.qml"));
        QVERIFY(dialog);
        QVERIFY(dialog->findChild<QObject *>(QStringLiteral("toolInstallMessage")));
        QMetaObject::invokeMethod(dialog.get(), "open");
        QCoreApplication::processEvents();

        settings.setUiStyle(QStringLiteral("fusion"));
        settings.setActiveUiStyle(QStringLiteral("breeze"));
        const QString hint = QStringLiteral("Restart SMaxPlus to apply the new interface style.");
        QQuickItem *hintItem = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((hintItem = QmlTestHelper::findItemByText(dialog.get(), hint)) != nullptr, 3000);
        QCOMPARE(hintItem->property("text").toString(), hint);
        settings.setUiStyle(QStringLiteral("breeze"));
        QTRY_VERIFY(QmlTestHelper::findItemByText(dialog.get(), hint) == nullptr);

        QQuickItem *copyButton = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((copyButton = QmlTestHelper::findItemByText(dialog.get(), QStringLiteral("Copy Client Config"))) != nullptr, 3000);
        QVERIFY(copyButton);
        QVERIFY(QMetaObject::invokeMethod(copyButton, "click"));
        QCOMPARE(QGuiApplication::clipboard()->text(), mcp.clientConfigSnippet());

        // The Lua tool rows are bound to the settings, not merely present: a path
        // set on AppSettings has to reach the field that edits it.
        QVERIFY(QmlTestHelper::findItemByText(
            dialog.get(), QStringLiteral("Use lua-language-server for extra checks")));
        // Formatting warnings are hidden by default, and the checkbox reflects and
        // drives the AppSettings toggle.
        const QString formattingText =
            QStringLiteral("Hide formatting and style warnings in Lua cells");
        QQuickItem *formattingBox = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(
            (formattingBox = QmlTestHelper::findItemByText(dialog.get(), formattingText)) != nullptr, 3000);
        QVERIFY(formattingBox->property("checked").toBool());
        settings.setLuaHideFormattingWarnings(false);
        QTRY_VERIFY(!formattingBox->property("checked").toBool());
        settings.setLuaHideFormattingWarnings(true);
        QTRY_VERIFY(formattingBox->property("checked").toBool());
        // Settings has its own install action because the notebook banner only covers
        // Maxima and Gnuplot.
        QVERIFY(QmlTestHelper::findItemByText(dialog.get(), QStringLiteral("Install Missing Tools")));
        // The folder a download goes into is named, so a manual install can be
        // placed by hand as well.
        QVERIFY(QmlTestHelper::findItemByText(dialog.get(), ToolInstaller::managedDirectory()));
        const QString luacheckPath = QStringLiteral("/opt/lua/bin/luacheck");
        settings.setLuacheckPath(luacheckPath);
        QQuickItem *luacheckField = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(
            (luacheckField = QmlTestHelper::findItemByText(dialog.get(), luacheckPath)) != nullptr, 3000);
        // The placeholder stays on auto-detect because that path does not exist, which
        // is exactly what the availability icon reports.
        QCOMPARE(luacheckField->property("text").toString(), luacheckPath);
        QCOMPARE(luacheckField->property("placeholderText").toString(),
                 QStringLiteral("Auto-detect (luacheck)"));
        settings.setLuacheckPath(QString());
        QTRY_VERIFY(QmlTestHelper::findItemByText(dialog.get(), luacheckPath) == nullptr);

        QObject *resetAction = findObjectWithProperty(dialog.get(), QStringLiteral("text"), QStringLiteral("Reset Defaults"));
        QVERIFY(resetAction);
        settings.setNumericPrecision(40);
        QMetaObject::invokeMethod(resetAction, "trigger");
        QTRY_COMPARE(settings.numericPrecision(), 16);
    }

    void testSettingsDialogLuaCellFilesAndProgress()
    {
        AppSettings settings;
        settings.resetToDefaults();
        settings.setLuaCellExternalEditorCommand(QStringLiteral("code --wait %f"));
        WorkspaceManager workspace(&settings);
        workspace.newNotebook();
        McpServer mcp(&workspace, &settings);

        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings, &workspace, nullptr, &mcp);
        auto installer = QmlTestHelper::createFromQml(engine, QStringLiteral(R"(
            import QtQuick
            QtObject {
                property bool supported: false
                property bool busy: false
                property string error: "bad <eof>"
                property var progress: [
                    { name: "Luacheck", state: "failed", detail: "bad <eof> & <b>", percent: 0, version: "1.2.0" }
                ]
                property bool awaitingConfirmation: true
                property string activity: "Ready to download Luacheck."
                property string managedDirectory: "/tmp/smaxplus tools"
                property int cancellations: 0
                function installMissing() {}
                function confirmDownloads() {}
                function cancel() { cancellations += 1; awaitingConfirmation = false; busy = false }
            }
        )"));
        QVERIFY(installer);
        engine.rootContext()->setContextProperty(QStringLiteral("ToolInstaller"), installer.get());
        auto dialog = QmlTestHelper::createFromFile(engine, QStringLiteral("SettingsDialog.qml"));
        QVERIFY(dialog);
        QMetaObject::invokeMethod(dialog.get(), "open");
        QCoreApplication::processEvents();

        // Lua cell-file controls and their bindings.
        QVERIFY(QmlTestHelper::findItemByText(dialog.get(), settings.resolvedLuaCellFilesDirectory()));
        QVERIFY(QmlTestHelper::findItemByText(dialog.get(), QStringLiteral("Change…")));
        QVERIFY(QmlTestHelper::findItemByText(dialog.get(), QStringLiteral("Clear now")));
        QQuickItem *editorField = findFieldByPlaceholder(dialog.get(), QStringLiteral("System default, e.g. code %f"));
        QVERIFY(editorField);
        QCOMPARE(editorField->property("text").toString(), QStringLiteral("code --wait %f"));

        // Download progress, activity, and error labels expose plain text.
        QQuickItem *progressBox =
            QmlTestHelper::findItemByObjectName(dialog.get(), QStringLiteral("toolInstallProgress"));
        QVERIFY(progressBox);
        QList<QQuickItem *> progressItems;
        QmlTestHelper::collectVisualItems(progressBox, progressItems);
        QQuickItem *detailLabel = nullptr;
        for (QQuickItem *item : progressItems) {
            if (item->property("text").toString() == QStringLiteral("bad <eof> & <b>")) {
                detailLabel = item;
            }
        }
        QVERIFY2(detailLabel, "The progress row detail must be rendered literally");
        QTRY_VERIFY_WITH_TIMEOUT(
            QmlTestHelper::findItemByText(dialog.get(), QStringLiteral("Ready to download Luacheck.")), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(
            QmlTestHelper::findItemByText(dialog.get(), QStringLiteral("bad <eof>")), 3000);
        QVERIFY(QmlTestHelper::findItemByText(dialog.get(), QStringLiteral("Download and Install")));
        QVERIFY(QmlTestHelper::findItemByText(dialog.get(), QStringLiteral("Not Now")));
        QQuickItem *cancelButton =
            dialog->findChild<QQuickItem *>(QStringLiteral("cancelInstallButton"));
        QVERIFY(cancelButton);
        QCOMPARE(cancelButton->property("text").toString(), QStringLiteral("Cancel"));

        // While a download or install runs, the dialog exposes a Cancel button.
        installer->setProperty("awaitingConfirmation", false);
        installer->setProperty("busy", true);
        QVERIFY(QMetaObject::invokeMethod(cancelButton, "click"));
        QCOMPARE(installer->property("cancellations").toInt(), 1);

        QQuickItem *clearButton = QmlTestHelper::findItemByText(dialog.get(), QStringLiteral("Clear now"));
        QVERIFY(QMetaObject::invokeMethod(clearButton, "click"));
        QTRY_VERIFY(QmlTestHelper::findItemByText(
            dialog.get(), QStringLiteral("Leftover Lua cell directories removed: 0")));
    }

    void testToolInstallMessage()
    {
        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, nullptr);
        auto settings = QmlTestHelper::createFromQml(engine, QStringLiteral(R"(
            import QtQuick
            QtObject {
                property bool maximaAvailable: false
                property bool gnuplotAvailable: false
                property string maximaPath: ""
                property string gnuplotPath: ""
            }
        )"));
        auto installer = QmlTestHelper::createFromQml(engine, QStringLiteral(R"(
            import QtQuick
            QtObject {
                property bool supported: true
                property bool busy: false
                property string error: ""
                property var progress: []
                property bool awaitingConfirmation: false
                property string activity: ""
                property string managedDirectory: "/tmp/smaxplus tools"
                property int confirmations: 0
                property int cancellations: 0
                function installMissing() { busy = true }
                function confirmDownloads() { confirmations += 1; awaitingConfirmation = false; busy = true }
                function cancel() { cancellations += 1; awaitingConfirmation = false; busy = false }
            }
        )"));
        QVERIFY(settings && installer);
        engine.rootContext()->setContextProperty(QStringLiteral("AppSettings"), settings.get());
        engine.rootContext()->setContextProperty(QStringLiteral("ToolInstaller"), installer.get());
        auto host = QmlTestHelper::hostInWindow(
            QmlTestHelper::createFromFile(engine, QStringLiteral("ToolInstallMessage.qml")));
        QVERIFY(host);
        QQuickItem *message = host.rootItem();
        QVERIFY(message->isVisible());
        auto *action = message->findChild<QObject *>(QStringLiteral("installToolsAction"));
        QVERIFY(action);
        QCOMPARE(action->property("text").toString(), QStringLiteral("Install Maxima and Gnuplot"));
        QVERIFY(!installer->property("busy").toBool());
        QVERIFY(QMetaObject::invokeMethod(action, "trigger"));
        QVERIFY(installer->property("busy").toBool());
        QVERIFY(!action->property("enabled").toBool());
        settings->setProperty("maximaAvailable", true);
        installer->setProperty("busy", false);
        installer->setProperty("error", QStringLiteral("Could not install"));
        QVERIFY(message->property("text").toString().contains(QStringLiteral("Could not install")));
        QVERIFY(action->property("enabled").toBool());
        QCOMPARE(action->property("text").toString(), QStringLiteral("Install Gnuplot"));
        installer->setProperty("error", QString());
        settings->setProperty("gnuplotAvailable", true);
        QTRY_VERIFY(!message->isVisible());
        settings->setProperty("maximaAvailable", false);
        QTRY_VERIFY(message->isVisible());
        QCOMPARE(action->property("text").toString(), QStringLiteral("Install Maxima"));
        settings->setProperty("maximaPath", QStringLiteral("obsolete"));
        settings->setProperty("gnuplotPath", QStringLiteral("custom-gnuplot"));
        QCOMPARE(action->property("text").toString(), QStringLiteral("Use Auto-Detection"));
        QVERIFY(QMetaObject::invokeMethod(action, "trigger"));
        QVERIFY(settings->property("maximaPath").toString().isEmpty());
        QCOMPARE(settings->property("gnuplotPath").toString(), QStringLiteral("custom-gnuplot"));
        QVERIFY(!installer->property("busy").toBool());
        installer->setProperty("supported", false);
        QVERIFY(!action->property("visible").toBool());
        QVERIFY(message->isVisible());
        auto *getMaxima = message->findChild<QObject *>(QStringLiteral("getMaximaAction"));
        auto *getGnuplot = message->findChild<QObject *>(QStringLiteral("getGnuplotAction"));
        QVERIFY(getMaxima && getGnuplot);
        QVERIFY(getMaxima->property("visible").toBool());
        QVERIFY(!getGnuplot->property("visible").toBool());
        settings->setProperty("gnuplotAvailable", false);
        settings->setProperty("gnuplotPath", QString());
        QVERIFY(getGnuplot->property("visible").toBool());
        settings->setProperty("maximaAvailable", true);
        QVERIFY(!getMaxima->property("visible").toBool());
        QVERIFY(message->property("showCloseButton").toBool());
        // Dismissing an optional plot warning must not hide a later Maxima error.
        QQmlExpression dismiss(engine.rootContext(), message, QStringLiteral("visible = false"));
        dismiss.evaluate();
        QVERIFY(!dismiss.hasError());
        QTRY_VERIFY(!message->isVisible());
        settings->setProperty("maximaAvailable", false);
        QTRY_VERIFY(message->isVisible());

        // A tool the package manager cannot install is offered as a download, and
        // the banner says so before anything is fetched.
        settings->setProperty("maximaAvailable", true);
        settings->setProperty("gnuplotAvailable", true);
        settings->setProperty("gnuplotPath", QString());
        QTRY_VERIFY(!message->isVisible());
        installer->setProperty("awaitingConfirmation", true);
        installer->setProperty("activity", QStringLiteral("Ready to download Luacheck."));
        QTRY_VERIFY(message->isVisible());
        QVERIFY(message->property("text").toString().contains(QStringLiteral("Ready to download Luacheck.")));
        QVERIFY(message->property("text").toString().contains(QStringLiteral("Nothing is downloaded")));
        auto *downloadAction = message->findChild<QObject *>(QStringLiteral("downloadToolsAction"));
        auto *declineAction = message->findChild<QObject *>(QStringLiteral("declineDownloadAction"));
        QVERIFY(downloadAction && declineAction);
        QVERIFY(downloadAction->property("visible").toBool());
        QVERIFY(declineAction->property("visible").toBool());
        // The install action is not the one that starts a download.
        QVERIFY(!action->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(downloadAction, "trigger"));
        QCOMPARE(installer->property("confirmations").toInt(), 1);
        QVERIFY(installer->property("busy").toBool());
        // While it runs, the banner reports the step instead of a generic sentence.
        installer->setProperty("activity", QStringLiteral("Downloading Luacheck…"));
        QCOMPARE(message->property("text").toString(), QStringLiteral("Downloading Luacheck…"));
        auto *cancelInstallAction = message->findChild<QObject *>(QStringLiteral("cancelInstallAction"));
        QVERIFY(cancelInstallAction);
        QVERIFY(cancelInstallAction->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(cancelInstallAction, "trigger"));
        QCOMPARE(installer->property("cancellations").toInt(), 1);
        QVERIFY(!cancelInstallAction->property("visible").toBool());

        installer->setProperty("busy", false);
        installer->setProperty("awaitingConfirmation", true);
        QVERIFY(declineAction->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(declineAction, "trigger"));
        QCOMPARE(installer->property("cancellations").toInt(), 2);

        // The engine banner in Settings must not turn into a Lua download offer,
        // and no install action may appear while the engines are installed.
        QVERIFY(action->property("visible").toBool() == false);
        message->setProperty("allowDownloadConsent", false);
        installer->setProperty("awaitingConfirmation", true);
        QTRY_VERIFY(!message->isVisible());
        QVERIFY(!downloadAction->property("visible").toBool());
        QVERIFY(!declineAction->property("visible").toBool());

        // Even when the engine install action is visible, a pending download
        // confirmation must not let it start another install.
        message->setProperty("allowDownloadConsent", true);
        settings->setProperty("maximaAvailable", false);
        settings->setProperty("maximaPath", QString());
        installer->setProperty("supported", true);
        installer->setProperty("busy", false);
        installer->setProperty("awaitingConfirmation", true);
        QTRY_VERIFY(action->property("visible").toBool());
        QVERIFY(!action->property("enabled").toBool());
        installer->setProperty("awaitingConfirmation", false);
        QTRY_VERIFY(action->property("enabled").toBool());
    }




    void testGuidePage()
    {
        AppSettings settings;
        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings);
        const QString qml = QStringLiteral(R"(
            import QtQuick
            import org.kde.kirigami as Kirigami
            import "%1"

            Kirigami.ApplicationWindow {
                id: win
                width: 1000
                height: 700
                pageStack.initialPage: Item { objectName: "home" }
                Component {
                    id: guideComponent
                    GuidePage { objectName: "guide"; initialTab: 1 }
                }
                Component.onCompleted: pageStack.layers.push(guideComponent)
            }
        )").arg(QStringLiteral(SMAXPLUS_QML_URL));
        auto window = QmlTestHelper::createFromQml(engine, qml);
        QVERIFY(window);
        auto *quickWindow = qobject_cast<QQuickWindow *>(window.get());
        QVERIFY(quickWindow);
        quickWindow->show();
        QCoreApplication::processEvents();

        QObject *guide = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((guide = quickWindow->findChild<QObject *>(QStringLiteral("guide"))) != nullptr, 3000);
        QCOMPARE(guide->property("initialTab").toInt(), 1);
        QQuickItem *tryButton = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((tryButton = QmlTestHelper::findItemByText(guide, QStringLiteral("Try in Notebook"))) != nullptr, 3000);
        QSignalSpy exampleSpy(guide, SIGNAL(tryExample(QString)));
        QVERIFY(QMetaObject::invokeMethod(tryButton, "click"));
        QCOMPARE(exampleSpy.count(), 1);
        QVERIFY(!exampleSpy.first().at(0).toString().isEmpty());

        // Push again and exercise the Gnuplot presets.
        QMetaObject::invokeMethod(quickWindow, "close");
        auto window2 = QmlTestHelper::createFromQml(engine, qml);
        auto *quickWindow2 = qobject_cast<QQuickWindow *>(window2.get());
        QVERIFY(quickWindow2);
        quickWindow2->show();
        QCoreApplication::processEvents();
        QObject *guide2 = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((guide2 = quickWindow2->findChild<QObject *>(QStringLiteral("guide"))) != nullptr, 3000);
        guide2->setProperty("initialTab", 2);
        QCoreApplication::processEvents();
        QQuickItem *addPlot = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((addPlot = QmlTestHelper::findItemByText(guide2, QStringLiteral("Add Plot Cell"))) != nullptr, 3000);
        QSignalSpy plotSpy(guide2, SIGNAL(tryPlotExample(QString, QString, QString)));
        QVERIFY(QMetaObject::invokeMethod(addPlot, "click"));
        QCOMPARE(plotSpy.count(), 1);
        QVERIFY(!plotSpy.first().at(0).toString().isEmpty());
        QVERIFY(!plotSpy.first().at(1).toString().isEmpty());
        QVERIFY(!plotSpy.first().at(2).toString().isEmpty());

        // The Lua Tools tab has to render its own content, not just appear in the
        // tab bar.
        QQuickItem *luacheckDocs = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(
            (luacheckDocs = QmlTestHelper::findItemByText(guide2, QStringLiteral("luacheck"))) != nullptr,
            3000);
        QVERIFY(!luacheckDocs->isVisible());
        guide2->setProperty("initialTab", 3);
        QTRY_VERIFY(luacheckDocs->isVisible());
        quickWindow2->close();
    }

    void testNotebookPage()
    {
        AppSettings settings;
        WorkspaceManager workspace(&settings);
        MaximaReference ref;
        NotebookDocument *doc = workspace.createNotebook();
        QVERIFY(doc);
        doc->cellModel()->setCells({});

        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings, &workspace, &ref);
        auto pageObject = QmlTestHelper::createFromFile(engine, QStringLiteral("NotebookPage.qml"),
                                                  {{QStringLiteral("document"), QVariant::fromValue(doc)}});
        QVERIFY(pageObject);
        pageObject->setProperty("document", QVariant::fromValue(doc));
        auto host = QmlTestHelper::hostInWindow(std::move(pageObject), 900, 800);
        QVERIFY(host);
        auto &page = host.root;
        QVERIFY(page->findChild<QObject *>(QStringLiteral("toolInstallMessage")));

        QQuickItem *placeholder = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((placeholder = QmlTestHelper::findItemByText(page.get(), QStringLiteral("Empty Notebook"))) != nullptr, 3000);
        QTRY_VERIFY(placeholder->isVisible());

        QVariant mathId = invokeWithBool(page.get(), "insertMathCell");
        QVariant plotId = invokeWithBool(page.get(), "insertPlotCell");
        QVariant mdId = invokeWithBool(page.get(), "insertMarkdownCell");
        QVariant latexId = invokeWithBool(page.get(), "insertLatexCell");
        QVariant imageId = invokeWithBool(page.get(), "insertImageCell");
        QCOMPARE(doc->cellModel()->rowCount(), 5);
        QCOMPARE(doc->cellModel()->cellAt(0)->id, mathId.toString());
        QCOMPARE(doc->cellModel()->cellAt(1)->id, plotId.toString());
        QCOMPARE(doc->cellModel()->cellAt(2)->id, mdId.toString());
        QCOMPARE(doc->cellModel()->cellAt(3)->id, latexId.toString());
        QCOMPARE(doc->cellModel()->cellAt(4)->id, imageId.toString());
        QCOMPARE(page->property("activeCellId").toString(), imageId.toString());
        QCOMPARE(workspace.inspectorCellId(), imageId.toString());

        // Empty Image cells keep imageHasContent as a real bool (false), not the
        // truthy string "false", and therefore show the empty drop zone.
        QMetaObject::invokeMethod(page.get(), "scrollToCell", Q_ARG(QVariant, QVariant(4)));
        QQuickItem *imageHeader = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((imageHeader = QmlTestHelper::findItemByText(
                                      page.get(), QStringLiteral("Image"), true)) != nullptr, 3000);
        QQuickItem *imageCard = imageHeader;
        while (imageCard && imageCard->metaObject()->indexOfProperty("imageHasContent") < 0) {
            imageCard = imageCard->parentItem();
        }
        QVERIFY(imageCard);
        QCOMPARE(imageCard->property("imageHasContent").toBool(), false);
        QQuickItem *emptyImageHint = QmlTestHelper::findItemByText(
            page.get(), QStringLiteral("Drop an image here, choose a file, or paste from clipboard (Ctrl+V)"));
        QVERIFY(emptyImageHint);
        QTRY_VERIFY(emptyImageHint->isVisible());

        // Collapsing an active Lua cell clears the page's active editor item.
        QVariant luaId = invokeWithBool(page.get(), "insertLuaCell");
        const int luaRow = doc->cellModel()->rowOfId(luaId.toString());
        QVERIFY(luaRow >= 0);
        QMetaObject::invokeMethod(page.get(), "scrollToCell", Q_ARG(QVariant, QVariant(luaRow)));
        QQuickItem *luaEditor = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((luaEditor = QmlTestHelper::findItemByAccessibleName(
                                      page.get(), QStringLiteral("Lua cell input"))) != nullptr, 3000);
        QQuickItem *luaCard = luaEditor;
        while (luaCard && luaCard->metaObject()->indexOfMethod("focusPrimaryEditor()") < 0) {
            luaCard = luaCard->parentItem();
        }
        QVERIFY(luaCard);
        // The delegate must supply the luaDiagnostics role: without it the Lua
        // card cannot be instantiated at all.
        QVERIFY(luaCard->metaObject()->indexOfProperty("luaDiagnostics") >= 0);
        QMetaObject::invokeMethod(luaCard, "focusPrimaryEditor");
        QTRY_VERIFY(page->property("activeEditorItem").value<QObject *>() != nullptr);
        doc->cellModel()->setCollapsed(luaRow, true);
        QTRY_VERIFY(page->property("activeEditorItem").value<QObject *>() == nullptr);
        doc->cellModel()->setCollapsed(luaRow, false);

        // insertIntoActiveCell appends to an expanded Math cell
        page->setProperty("activeCellId", mathId.toString());
        QMetaObject::invokeMethod(page.get(), "insertIntoActiveCell", Q_ARG(QVariant, QVariant(QStringLiteral("sin(x)"))));
        QCOMPARE(doc->cellModel()->cellAt(0)->input, QStringLiteral("sin(x)"));

        // Collapsed Math cell creates a new Math cell inside one undo macro
        doc->cellModel()->setCollapsed(0, true);
        const int before = doc->cellModel()->rowCount();
        QMetaObject::invokeMethod(page.get(), "insertIntoActiveCell", Q_ARG(QVariant, QVariant(QStringLiteral("cos(x)"))));
        QCOMPARE(doc->cellModel()->rowCount(), before + 1);
        QCOMPARE(doc->cellModel()->cellAt(before)->input, QStringLiteral("cos(x)"));
        doc->undo();
        QCOMPARE(doc->cellModel()->rowCount(), before);
        doc->cellModel()->setCollapsed(0, false);

        // Markdown active cell also creates a new Math cell
        page->setProperty("activeCellId", mdId.toString());
        QMetaObject::invokeMethod(page.get(), "insertIntoActiveCell", Q_ARG(QVariant, QVariant(QStringLiteral("tan(x)"))));
        QCOMPARE(doc->cellModel()->rowCount(), before + 1);
        doc->undo();
        QCOMPARE(doc->cellModel()->rowCount(), before);

        QMetaObject::invokeMethod(page.get(), "scrollToCell", Q_ARG(QVariant, QVariant(0)));
        QCOMPARE(page->property("activeCellId").toString(), mathId.toString());

        // Multi-page notebooks append the active page title.
        const QString firstPageId = doc->pageAt(0)->id;
        doc->addPage();
        QTRY_COMPARE(page->property("title").toString(),
                     QStringLiteral("%1 — Page 2").arg(doc->title()));
        QCOMPARE(doc->pageCount(), 2);
        QCOMPARE(doc->activePageIndex(), 1);
        QMetaObject::invokeMethod(page.get(), "selectPageAndScrollToCell",
                                  Q_ARG(QVariant, QVariant(firstPageId)),
                                  Q_ARG(QVariant, QVariant(2)));
        QTRY_COMPARE(doc->activePageIndex(), 0);
        QTRY_COMPARE(page->property("activeCellId").toString(), mdId.toString());
        doc->removePage(1);
        QTRY_COMPARE(page->property("title").toString(), doc->title());

        page->setProperty("activeCellId", mathId.toString());
        doc->removeCell(0);
        QMetaObject::invokeMethod(page.get(), "clearMissingActiveCell");
        QCOMPARE(page->property("activeCellId").toString(), QString());

        // Error banner visibility
        doc->clearLastError();
        QVERIFY(!doc->exportImageCell(doc->cellModel()->rowOfId(imageId.toString()),
                                      QDir::temp().filePath(QStringLiteral("none.png"))));
        QVERIFY(!doc->lastError().isEmpty());
        QQuickItem *banner = QmlTestHelper::findItemByText(page.get(), doc->lastError(), true);
        QVERIFY(banner);
        QTRY_VERIFY(banner->isVisible());
        doc->clearLastError();
        QTRY_VERIFY(!banner->isVisible());

    }

    void testRecoveryPrompt()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        {
            WorkspaceManager first(nullptr);
            first.startRecovery(directory.path());
            first.createNotebook()->setTitle(QStringLiteral("Algebra draft"));
            first.autosave();
        }
        AppSettings settings;
        settings.resetToDefaults();
        WorkspaceManager workspace(&settings);
        workspace.startRecovery(directory.path());
        QCOMPARE(workspace.recoveryEntries().size(), 1);
        workspace.createNotebook();
        MaximaReference ref;
        McpServer mcp(&workspace, &settings);
        KAboutData about(QStringLiteral("smaxplus"), QStringLiteral("SMaxPlus"), QStringLiteral("1.0"));
        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings, &workspace, &ref, &mcp, &about);
        auto root = QmlTestHelper::createFromFile(engine, QStringLiteral("Main.qml"));
        auto *window = qobject_cast<QQuickWindow *>(root.get());
        QVERIFY(window);
        window->show();
        auto *dialog = window->findChild<QObject *>(QStringLiteral("recoveryDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        auto *content = window->contentItem();
        QTRY_VERIFY(QmlTestHelper::findItemByText(content, QStringLiteral("Algebra draft"), true));
        auto *recover = QmlTestHelper::findItemByText(content, QStringLiteral("Recover"), true);
        QVERIFY(recover);
        QVERIFY(QMetaObject::invokeMethod(recover, "click"));
        QTRY_VERIFY(workspace.recoveryEntries().isEmpty());
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(workspace.currentDocument()->title(), QStringLiteral("Algebra draft"));
        QVERIFY(workspace.currentDocument()->isDirty());
        QVERIFY(workspace.currentDocument()->filePath().isEmpty());
        window->setProperty("allowWindowClose", true);
        window->close();
        QVERIFY(QDir(directory.path()).entryList({QStringLiteral("*.smax")}, QDir::Files).isEmpty());
    }

    void testMainWindowIntegration()
    {
        AppSettings settings;
        settings.resetToDefaults();
        settings.resetPanelLayout();
        WorkspaceManager workspace(&settings);
        MaximaReference ref;
        McpServer mcp(&workspace, &settings);
        KAboutData about(QStringLiteral("smaxplus"), QStringLiteral("SMaxPlus"), QStringLiteral("1.0"));
        NotebookDocument *doc = workspace.createNotebook();
        QVERIFY(doc);

        QQmlEngine engine;
        QmlTestHelper::setupContext(engine, &settings, &workspace, &ref, &mcp, &about);
        auto windowObject = QmlTestHelper::createFromFile(engine, QStringLiteral("Main.qml"));
        QVERIFY(windowObject);
        auto *window = qobject_cast<QQuickWindow *>(windowObject.get());
        QVERIFY(window);
        window->show();
        QCoreApplication::processEvents();
        QTRY_VERIFY(window->contentItem() && !window->contentItem()->childItems().isEmpty());

        const QString title = window->property("title").toString();
        QVERIFY(title.contains(doc->title()));
        doc->setDirty(true);
        QTRY_VERIFY(window->property("title").toString().startsWith(QStringLiteral("• ")));
        doc->setDirty(false);

        QVariant shown;
        QMetaObject::invokeMethod(windowObject.get(), "isViewCurrentlyShown", Q_RETURN_ARG(QVariant, shown),
                                  Q_ARG(QVariant, QVariant(QStringLiteral("palette"))));
        QVERIFY(shown.toBool());
        QMetaObject::invokeMethod(windowObject.get(), "isViewCurrentlyShown", Q_RETURN_ARG(QVariant, shown),
                                  Q_ARG(QVariant, QVariant(QStringLiteral("pages"))));
        QVERIFY(shown.toBool());
        settings.toggleView(QStringLiteral("pages"));
        QMetaObject::invokeMethod(windowObject.get(), "isViewCurrentlyShown", Q_RETURN_ARG(QVariant, shown),
                                  Q_ARG(QVariant, QVariant(QStringLiteral("pages"))));
        QVERIFY(!shown.toBool());
        settings.showAndFocusView(QStringLiteral("pages"));
        QTRY_VERIFY(windowObject->property("leftPanelShown").toBool());
        QMetaObject::invokeMethod(windowObject.get(), "isViewCurrentlyShown", Q_RETURN_ARG(QVariant, shown),
                                  Q_ARG(QVariant, QVariant(QStringLiteral("pages"))));
        QVERIFY(shown.toBool());
        QMetaObject::invokeMethod(windowObject.get(), "isViewCurrentlyShown", Q_RETURN_ARG(QVariant, shown),
                                  Q_ARG(QVariant, QVariant(QStringLiteral("reference"))));
        QVERIFY(!shown.toBool());
        settings.showAndFocusView(QStringLiteral("reference"));
        QTRY_VERIFY(windowObject->property("rightPanelShown").toBool());
        QMetaObject::invokeMethod(windowObject.get(), "isViewCurrentlyShown", Q_RETURN_ARG(QVariant, shown),
                                  Q_ARG(QVariant, QVariant(QStringLiteral("reference"))));
        QVERIFY(shown.toBool());

        // Point the tool paths at nonexistent binaries so example evaluation fails
        // deterministically instead of spawning background processes that outlive the
        // test window.
        settings.setMaximaPath(QStringLiteral("/nonexistent/smax-ui-test-maxima"));
        settings.setGnuplotPath(QStringLiteral("/nonexistent/smax-ui-test-gnuplot"));
        doc->syncToolPaths();

        const int cellsBefore = doc->cellModel()->rowCount();
        QMetaObject::invokeMethod(windowObject.get(), "runExampleInNotebook",
                                  Q_ARG(QVariant, QVariant(QStringLiteral("2+2"))));
        QCOMPARE(doc->cellModel()->rowCount(), cellsBefore + 1);
        QCOMPARE(doc->cellModel()->cellAt(doc->cellModel()->rowCount() - 1)->input, QStringLiteral("2+2"));
        QTRY_VERIFY(!doc->maximaBusy());
        QVERIFY(doc->canUndo());
        QVERIFY(doc->undoText().contains(QStringLiteral("Insert Example")));
        doc->undo();
        QCOMPARE(doc->cellModel()->rowCount(), cellsBefore);
        doc->redo();
        QCOMPARE(doc->cellModel()->rowCount(), cellsBefore + 1);
        QCOMPARE(doc->cellModel()->cellAt(doc->cellModel()->rowCount() - 1)->input, QStringLiteral("2+2"));

        QMetaObject::invokeMethod(windowObject.get(), "runPlotExampleInNotebook",
                                  Q_ARG(QVariant, QVariant(QStringLiteral("plot2d"))),
                                  Q_ARG(QVariant, QVariant(QStringLiteral("Sine"))),
                                  Q_ARG(QVariant, QVariant(QStringLiteral("sin(x)"))));
        const int plotRow = doc->cellModel()->rowCount() - 1;
        QCOMPARE(static_cast<int>(doc->cellModel()->cellAt(plotRow)->type), static_cast<int>(CellType::Plot));
        const QString plotId = doc->cellModel()->cellAt(plotRow)->id;
        QCOMPARE(workspace.inspectorCellId(), plotId);
        QVERIFY(doc->canUndo());
        QVERIFY(doc->undoText().contains(QStringLiteral("Insert Plot Example")));
        QTRY_VERIFY(!doc->cellModel()->cellAt(plotRow)->plotBusy);
        doc->undo();
        QCOMPARE(doc->cellModel()->rowCount(), cellsBefore + 1);
        doc->redo();
        QCOMPARE(doc->cellModel()->rowCount(), cellsBefore + 2);
        QCOMPARE(doc->cellModel()->cellAt(doc->cellModel()->rowCount() - 1)->plot.title, QStringLiteral("Sine"));

        settings.setMaximaPath(QString());
        settings.setGnuplotPath(QString());
        doc->syncToolPaths();

        workspace.openCellInInspector(plotId);
        QMetaObject::invokeMethod(windowObject.get(), "isViewCurrentlyShown", Q_RETURN_ARG(QVariant, shown),
                                  Q_ARG(QVariant, QVariant(QStringLiteral("inspector"))));
        QVERIFY(shown.toBool());

        workspace.openReference(QStringLiteral("sin"), true);
        QMetaObject::invokeMethod(windowObject.get(), "isViewCurrentlyShown", Q_RETURN_ARG(QVariant, shown),
                                  Q_ARG(QVariant, QVariant(QStringLiteral("reference"))));
        QVERIFY(shown.toBool());

        // Menu mnemonic audit: top-level menu bar titles plus every menu's direct
        // actions and nested submenu titles.
        QObject *menuBar = nullptr;
        for (QObject *obj : window->findChildren<QObject *>()) {
            if (obj->inherits("QQuickMenuBar")) {
                menuBar = obj;
                break;
            }
        }
        QVERIFY(menuBar);

        const auto checkLabel = [](QHash<QChar, QString> &mnemonics, const QString &label, const QString &context) {
            const QChar mnemonic = extractMnemonic(label);
            if (mnemonic.isNull()) {
                return;
            }
            QVERIFY2(!mnemonics.contains(mnemonic),
                     qPrintable(QStringLiteral("Duplicate mnemonic '%1' in %2: %3 / %4")
                                    .arg(mnemonic, context, mnemonics.value(mnemonic), label)));
            mnemonics.insert(mnemonic, label);
        };

        int topMenuCount = 0;
        int menuCount = 0;
        QHash<QChar, QString> topMnemonics;
        const auto objects = window->findChildren<QObject *>();
        for (QObject *obj : objects) {
            if (!obj->inherits("QQuickMenu")) {
                continue;
            }
            ++menuCount;
            QHash<QChar, QString> mnemonics;
            for (QObject *child : obj->children()) {
                if (child->inherits("QQuickMenu")) {
                    checkLabel(mnemonics, child->property("title").toString(), QStringLiteral("menu"));
                } else if (child->inherits("QQuickAction")) {
                    checkLabel(mnemonics, child->property("text").toString(), QStringLiteral("menu"));
                }
            }

            if (obj->parent() == menuBar) {
                ++topMenuCount;
                const QString title = obj->property("title").toString();
                QVERIFY2(!extractMnemonic(title).isNull(),
                         qPrintable(QStringLiteral("Top-level menu has no mnemonic: %1").arg(title)));
                checkLabel(topMnemonics, title, QStringLiteral("menu bar"));
            }
        }
        QVERIFY2(topMenuCount >= 7, qPrintable(QStringLiteral("Expected at least 7 top-level menus, saw %1").arg(topMenuCount)));
        QVERIFY(menuCount >= topMenuCount);

        // Clean tab close of one of two tabs.
        NotebookDocument *spare = workspace.createNotebook();
        QVERIFY(spare);
        doc->setDirty(false);
        QMetaObject::invokeMethod(windowObject.get(), "requestCloseNotebook", Q_ARG(QVariant, QVariant(0)));
        QTRY_COMPARE(workspace.documents().size(), 1);
        QCOMPARE(workspace.documents().first(), spare);

        // Dirty tab close: cancel keeps the tab, discard closes it.
        NotebookDocument *dirtyDoc = workspace.createNotebook();
        QVERIFY(dirtyDoc);
        dirtyDoc->setDirty(true);
        const int dirtyIndex = workspace.indexOfDocument(dirtyDoc);
        QMetaObject::invokeMethod(windowObject.get(), "requestCloseNotebook", Q_ARG(QVariant, QVariant(dirtyIndex)));
        QTRY_COMPARE(windowObject->property("pendingCloseMode").toString(), QStringLiteral("tab"));
        QMetaObject::invokeMethod(windowObject.get(), "handleUnsavedPromptCancel");
        QCOMPARE(windowObject->property("pendingCloseMode").toString(), QString());
        QCOMPARE(workspace.documents().size(), 2);

        QMetaObject::invokeMethod(windowObject.get(), "requestCloseNotebook", Q_ARG(QVariant, QVariant(dirtyIndex)));
        QTRY_COMPARE(windowObject->property("pendingCloseMode").toString(), QStringLiteral("tab"));
        QMetaObject::invokeMethod(windowObject.get(), "handleUnsavedPromptDiscard");
        QTRY_COMPARE(workspace.documents().size(), 1);
        QCOMPARE(windowObject->property("pendingCloseMode").toString(), QString());

        windowObject->setProperty("allowWindowClose", true);
        window->close();
        QCoreApplication::processEvents();
    }
};

QTEST_MAIN(TestQmlApp)
#include "tst_qml_app.moc"
