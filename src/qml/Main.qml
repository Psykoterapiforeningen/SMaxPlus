import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import dk.insanitysmp.smaxplus 1.0

Kirigami.ApplicationWindow {
    id: root

    title: {
        const doc = Workspace.currentDocument
        if (!doc) return i18n("SMaxPlus")
        return (doc.dirty ? "• " : "") + doc.title + " — " + i18n("SMaxPlus")
    }

    width: Kirigami.Units.gridUnit * 80
    height: Kirigami.Units.gridUnit * 48
    minimumWidth: Kirigami.Units.gridUnit * 36
    minimumHeight: Kirigami.Units.gridUnit * 24

    property string pendingExportFormat: "md"
    property bool pendingExportCurrentPageOnly: false
    property int pendingPlotExportRow: -1
    property string pendingPlotExportFormat: "svg"
    property string draggingViewId: ""
    property string draggingSourceSide: ""
    property bool allowWindowClose: false
    property string pendingCloseMode: "" // "", "tab", "quit"
    property var pendingCloseQueue: []
    property var pendingPromptDoc: null
    property var saveDialogTargetDoc: null
    property url lastSaveFolder: ""

    readonly property bool leftPanelShown: AppSettings.leftPanelVisible && AppSettings.visibleLeftPanelViews.length > 0
    readonly property bool rightPanelShown: AppSettings.rightPanelVisible && AppSettings.visibleRightPanelViews.length > 0
    readonly property bool windowShortcutsEnabled: root.pageStack.layers.depth === 1
                                                   && !(recoveryDialogLoader.item && recoveryDialogLoader.item.visible)
                                                   && !(settingsDialogLoader.item && settingsDialogLoader.item.opened)
                                                   && !(notebookConfigDialogLoader.item && notebookConfigDialogLoader.item.opened)
                                                   && !(openDialogLoader.item && openDialogLoader.item.visible)
                                                   && !(saveDialogLoader.item && saveDialogLoader.item.visible)
                                                   && !(exportDialogLoader.item && exportDialogLoader.item.visible)
                                                   && !(exportPlotDialogLoader.item && exportPlotDialogLoader.item.visible)
    readonly property bool notebookShortcutsEnabled: Workspace.currentDocument !== null
                                                     && windowShortcutsEnabled

    function isViewCurrentlyShown(viewId) {
        // Touch reactive properties so QML re-evaluates on every layout change
        const _l = AppSettings.visibleLeftPanelViews
        const _r = AppSettings.visibleRightPanelViews
        const _lv = AppSettings.leftPanelVisible
        const _rv = AppSettings.rightPanelVisible
        if (_lv && _l.indexOf(viewId) !== -1) return true
        if (_rv && _r.indexOf(viewId) !== -1) return true
        return false
    }

    function syncThemeToBackend() {
        Workspace.updateBreezeTheme(
            Kirigami.Theme.backgroundColor,
            Kirigami.Theme.textColor,
            Kirigami.Theme.disabledTextColor,
            Kirigami.Theme.highlightColor
        )
    }

    Component.onCompleted: {
        syncThemeToBackend()
        if (Workspace.recoveryEntries.length > 0)
            Qt.callLater(root.openRecoveryDialog)
    }

    Connections {
        target: Kirigami.Theme
        function onBackgroundColorChanged() { root.syncThemeToBackend() }
        function onTextColorChanged() { root.syncThemeToBackend() }
        function onHighlightColorChanged() { root.syncThemeToBackend() }
    }

    Connections {
        target: AppSettings
        function onColorSchemeChanged() { Qt.callLater(root.syncThemeToBackend) }
    }

    Connections {
        target: Workspace
        function onInspectorRequested() {
            AppSettings.showAndFocusView("inspector")
        }
        function onReferenceRequested() {
            AppSettings.showAndFocusView("reference")
        }
    }

    function requestInsertSnippet(snippet) {
        if (notebookPage) {
            notebookPage.insertIntoActiveCell(snippet)
        }
    }

    function requestScrollToCell(row) {
        if (notebookPage) {
            notebookPage.scrollToCell(row)
        }
    }

    function requestScrollToPageCell(pageId, row) {
        if (notebookPage) {
            notebookPage.selectPageAndScrollToCell(pageId, row)
        }
    }

    function openHelpPage(component, properties) {
        if (root.pageStack.layers.depth > 1) {
            root.pageStack.layers.pop(null)
        }
        root.pageStack.layers.push(component, properties)
    }

    function openGuide(tabIndex) {
        openHelpPage(guidePageComponent, { initialTab: tabIndex })
    }

    function runExampleInNotebook(expr) {
        const doc = Workspace.currentDocument
        if (!doc) return
        doc.beginUndoMacro(i18n("Insert Example"))
        doc.addMathCell()
        const row = doc.cells.count - 1
        doc.cells.updateInput(row, expr)
        doc.endUndoMacro()
        doc.evaluateCell(row)
        root.requestScrollToCell(row)
    }

    function runPlotExampleInNotebook(mode, title, expr) {
        const doc = Workspace.currentDocument
        if (!doc) return
        doc.beginUndoMacro(i18n("Insert Plot Example"))
        const id = doc.addPlotCell()
        const row = doc.cells.count - 1
        doc.cells.updatePlotField(row, "mode", mode)
        doc.cells.updatePlotField(row, "title", title)
        doc.cells.updatePlotField(row, "expressions", expr)
        doc.endUndoMacro()
        Workspace.setInspectorCellId(id)
        doc.renderPlotCell(row)
        root.requestScrollToCell(row)
    }

    onClosing: (close) => {
        if (root.allowWindowClose) {
            Workspace.finishRecovery()
            close.accepted = true
            return
        }
        if (root.pendingCloseMode !== "") {
            close.accepted = false
            return
        }
        const dirty = Workspace.dirtyDocuments()
        if (dirty.length === 0) {
            Workspace.finishRecovery()
            close.accepted = true
            return
        }
        close.accepted = false
        root.pendingCloseMode = "quit"
        root.pendingCloseQueue = dirty
        root.promptNextQuitDocument()
    }

    function resetPendingClose() {
        pendingCloseMode = ""
        pendingCloseQueue = []
        pendingPromptDoc = null
    }

    function openRecoveryDialog() {
        recoveryDialogLoader.active = true
        if (recoveryDialogLoader.item) {
            recoveryDialogLoader.item.open()
        }
    }

    function openSettingsDialog() {
        settingsDialogLoader.active = true
        if (settingsDialogLoader.item) {
            settingsDialogLoader.item.open()
        }
    }

    function openNotebookConfigDialog() {
        notebookConfigDialogLoader.active = true
        if (notebookConfigDialogLoader.item) {
            notebookConfigDialogLoader.item.open()
        }
    }

    function openTrustLatexDialog(doc) {
        trustLatexDialogLoader.active = true
        if (trustLatexDialogLoader.item) {
            trustLatexDialogLoader.item.document = doc
            trustLatexDialogLoader.item.open()
        }
    }

    function openUnsavedChangesDialog() {
        unsavedChangesDialogLoader.active = true
        if (unsavedChangesDialogLoader.item) {
            unsavedChangesDialogLoader.item.open()
        }
    }

    function openFileDialog() {
        openDialogLoader.active = true
        if (openDialogLoader.item) {
            openDialogLoader.item.open()
        }
    }

    function openSaveDialogFor(doc) {
        saveDialogTargetDoc = doc
        saveDialogLoader.active = true
        if (saveDialogLoader.item) {
            if (doc) {
                const folder = root.lastSaveFolder.toString().length > 0
                               ? root.lastSaveFolder
                               : saveDialogLoader.item.currentFolder
                saveDialogLoader.item.selectedFile = doc.suggestedSaveUrl(folder)
            }
            saveDialogLoader.item.open()
        }
    }

    function requestCloseNotebook(index) {
        if (pendingCloseMode !== "") return
        const doc = Workspace.documentAt(index)
        if (!doc) return
        if (!doc.dirty) {
            Workspace.closeDocument(doc)
            return
        }
        Workspace.activateDocument(doc)
        pendingCloseMode = "tab"
        pendingCloseQueue = []
        pendingPromptDoc = doc
        openUnsavedChangesDialog()
    }

    function promptNextQuitDocument() {
        while (pendingCloseQueue.length > 0) {
            const nextDoc = pendingCloseQueue[0]
            pendingCloseQueue = pendingCloseQueue.slice(1)
            if (nextDoc && Workspace.containsDocument(nextDoc) && nextDoc.dirty) {
                pendingPromptDoc = nextDoc
                Workspace.activateDocument(nextDoc)
                openUnsavedChangesDialog()
                return
            }
        }
        resetPendingClose()
        allowWindowClose = true
        Qt.callLater(root.close)
    }

    function handleUnsavedPromptSave() {
        const doc = pendingPromptDoc
        if (!doc) {
            resetPendingClose()
            return
        }
        if (doc.filePath.length > 0) {
            const ok = Workspace.saveDocument(doc)
            if (pendingCloseMode === "tab") {
                if (ok) {
                    Workspace.closeDocument(doc)
                }
                resetPendingClose()
            } else if (pendingCloseMode === "quit") {
                if (ok) {
                    Qt.callLater(root.promptNextQuitDocument)
                } else {
                    resetPendingClose()
                }
            }
        } else {
            openSaveDialogFor(doc)
        }
    }

    function handleUnsavedPromptDiscard() {
        const doc = pendingPromptDoc
        if (pendingCloseMode === "tab") {
            if (doc) {
                Workspace.closeDocument(doc)
            }
            resetPendingClose()
        } else if (pendingCloseMode === "quit") {
            Qt.callLater(root.promptNextQuitDocument)
        } else {
            resetPendingClose()
        }
    }

    function handleUnsavedPromptCancel() {
        resetPendingClose()
    }

    function triggerSave() {
        const doc = Workspace.currentDocument
        if (!doc) return
        if (doc.filePath.length > 0) {
            Workspace.saveDocument(doc)
        } else {
            openSaveDialogFor(doc)
        }
    }

    function triggerExport(fmt, currentPageOnly) {
        pendingExportFormat = fmt
        pendingExportCurrentPageOnly = currentPageOnly === true
        exportDialogLoader.active = true
        const dlg = exportDialogLoader.item
        if (!dlg) return
        if (fmt === "md") {
            dlg.nameFilters = [i18n("Markdown files (*.md)")]
            dlg.defaultSuffix = "md"
        } else if (fmt === "tex") {
            dlg.nameFilters = [i18n("LaTeX files (*.tex)")]
            dlg.defaultSuffix = "tex"
        } else if (fmt === "mac") {
            dlg.nameFilters = [i18n("Maxima scripts (*.mac)")]
            dlg.defaultSuffix = "mac"
        } else if (fmt === "pdf") {
            dlg.nameFilters = [i18n("PDF documents (*.pdf)")]
            dlg.defaultSuffix = "pdf"
        }
        dlg.open()
    }

    function triggerExportPlot(row, fmt) {
        pendingPlotExportRow = row
        pendingPlotExportFormat = fmt
        exportPlotDialogLoader.active = true
        const dlg = exportPlotDialogLoader.item
        if (!dlg) return
        if (fmt === "png") {
            dlg.nameFilters = [i18n("PNG image (*.png)")]
            dlg.defaultSuffix = "png"
        } else {
            dlg.nameFilters = [i18n("SVG vector image (*.svg)")]
            dlg.defaultSuffix = "svg"
        }
        dlg.open()
    }

    // Top header: Row 1 = MenuBar, Row 2 = Notebook Tabs.
    // Kept inside ApplicationWindow.header (instead of menuBar:) so Kirigami reserves
    // exact vertical space and never overlaps the main SplitView/UI.
    header: ColumnLayout {
        spacing: 0

        // Row 1: Slim standard Breeze MenuBar
        Controls.ToolBar {
            id: menuHeaderBar
            Layout.fillWidth: true
            implicitHeight: Math.max(28, appMenuBar.implicitHeight)
            padding: 0
            topPadding: 0
            bottomPadding: 0
            leftPadding: Kirigami.Units.smallSpacing
            rightPadding: Kirigami.Units.smallSpacing

            contentItem: RowLayout {
                id: menuBarRow
                spacing: 0

                Controls.MenuBar {
                    id: appMenuBar
                    Layout.alignment: Qt.AlignVCenter
                    topPadding: 0
                    bottomPadding: 0
                    background: null

                    Controls.Menu {
                        title: i18n("&File")

                        Controls.Action {
                            text: i18n("&New Notebook")
                            icon.name: "document-new"
                            shortcut: "Ctrl+N"
                            enabled: root.windowShortcutsEnabled
                            onTriggered: Workspace.newNotebook()
                        }
                        Controls.Action {
                            text: i18n("&Open Notebook…")
                            icon.name: "document-open"
                            shortcut: "Ctrl+O"
                            enabled: root.windowShortcutsEnabled
                            onTriggered: root.openFileDialog()
                        }
                        Controls.Action {
                            text: i18n("Recover Notebooks…")
                            icon.name: "document-revert"
                            enabled: root.windowShortcutsEnabled && Workspace.recoveryEntries.length > 0
                            onTriggered: root.openRecoveryDialog()
                        }
                        Controls.MenuSeparator {}
                        Controls.Action {
                            text: i18n("&Save")
                            icon.name: "document-save"
                            shortcut: "Ctrl+S"
                            enabled: root.notebookShortcutsEnabled
                            onTriggered: root.triggerSave()
                        }
                        Controls.Action {
                            text: i18n("Save &As…")
                            icon.name: "document-save-as"
                            shortcut: "Ctrl+Shift+S"
                            enabled: root.notebookShortcutsEnabled
                            onTriggered: root.openSaveDialogFor(Workspace.currentDocument)
                        }
                        Controls.Menu {
                            title: i18n("&Export")
                            icon.name: "document-export"
                            enabled: Workspace.currentDocument !== null

                            Controls.Action {
                                text: i18n("PDF Document (.pdf)…")
                                icon.name: "application-pdf"
                                onTriggered: root.triggerExport("pdf", false)
                            }
                            Controls.Action {
                                text: i18n("LaTeX (.tex)…")
                                icon.name: "text-x-tex"
                                onTriggered: root.triggerExport("tex", false)
                            }
                            Controls.Action {
                                text: i18n("Markdown (.md)…")
                                icon.name: "text-markdown"
                                onTriggered: root.triggerExport("md", false)
                            }
                            Controls.Action {
                                text: i18n("Maxima Script (.mac)…")
                                icon.name: "text-x-script"
                                onTriggered: root.triggerExport("mac", false)
                            }
                            Controls.MenuSeparator {}
                            Controls.Menu {
                                title: i18n("Export Current &Page")
                                icon.name: "document-multiple"
                                Controls.Action {
                                    text: i18n("PDF Document (.pdf)…")
                                    icon.name: "application-pdf"
                                    onTriggered: root.triggerExport("pdf", true)
                                }
                                Controls.Action {
                                    text: i18n("LaTeX (.tex)…")
                                    icon.name: "text-x-tex"
                                    onTriggered: root.triggerExport("tex", true)
                                }
                                Controls.Action {
                                    text: i18n("Markdown (.md)…")
                                    icon.name: "text-markdown"
                                    onTriggered: root.triggerExport("md", true)
                                }
                                Controls.Action {
                                    text: i18n("Maxima Script (.mac)…")
                                    icon.name: "text-x-script"
                                    onTriggered: root.triggerExport("mac", true)
                                }
                            }
                        }
                        Controls.MenuSeparator {}
                        Controls.Action {
                            text: i18n("&Close Notebook")
                            icon.name: "tab-close"
                            shortcut: "Ctrl+W"
                            enabled: root.notebookShortcutsEnabled && root.pendingCloseMode === ""
                            onTriggered: root.requestCloseNotebook(Workspace.currentIndex)
                        }
                        Controls.Action {
                            text: i18n("&Quit")
                            icon.name: "application-exit"
                            shortcut: "Ctrl+Q"
                            onTriggered: root.close()
                        }
                    }

                    Controls.Menu {
                        title: i18n("&Edit")

                        Controls.Action {
                            text: Workspace.currentDocument && Workspace.currentDocument.undoText.length > 0
                                  ? i18n("&Undo %1", Workspace.currentDocument.undoText)
                                  : i18n("&Undo")
                            icon.name: "edit-undo"
                            shortcut: "Ctrl+Z"
                            enabled: root.notebookShortcutsEnabled
                                     && Workspace.currentDocument.canUndo
                            onTriggered: Workspace.currentDocument.undo()
                        }
                        Controls.Action {
                            text: Workspace.currentDocument && Workspace.currentDocument.redoText.length > 0
                                  ? i18n("&Redo %1", Workspace.currentDocument.redoText)
                                  : i18n("&Redo")
                            icon.name: "edit-redo"
                            shortcut: "Ctrl+Shift+Z"
                            enabled: root.notebookShortcutsEnabled
                                     && Workspace.currentDocument.canRedo
                            onTriggered: Workspace.currentDocument.redo()
                        }
                    }

                    Controls.Menu {
                        title: i18n("&Notebook")

                        Controls.Action {
                            text: i18n("&Notebook Settings…")
                            icon.name: "configure"
                            shortcut: "Ctrl+Shift+,"
                            enabled: root.notebookShortcutsEnabled
                            onTriggered: root.openNotebookConfigDialog()
                        }
                        Controls.Action {
                            text: i18n("Trust Notebook LaTeX…")
                            enabled: Workspace.currentDocument !== null && !Workspace.currentDocument.externalLatexAllowed
                            onTriggered: {
                                root.openTrustLatexDialog(Workspace.currentDocument)
                            }
                        }
                        Controls.Action {
                            text: i18n("Re-render &LaTeX Cells")
                            icon.name: "view-refresh"
                            enabled: root.notebookShortcutsEnabled
                            onTriggered: Workspace.currentDocument.renderAllLatexCells()
                        }
                        Controls.MenuSeparator {}
                        Controls.Action {
                            text: i18n("New &Page")
                            icon.name: "list-add"
                            shortcut: "Ctrl+Shift+T"
                            enabled: root.notebookShortcutsEnabled
                            onTriggered: Workspace.currentDocument.addPage()
                        }
                        Controls.Action {
                            text: i18n("&Duplicate Current Page")
                            icon.name: "edit-copy"
                            enabled: root.notebookShortcutsEnabled
                            onTriggered: Workspace.currentDocument.duplicatePage(Workspace.currentDocument.activePageIndex)
                        }
                        Controls.Action {
                            text: i18n("D&elete Current Page")
                            icon.name: "edit-delete"
                            enabled: root.notebookShortcutsEnabled && Workspace.currentDocument.pageCount > 1
                            onTriggered: Workspace.currentDocument.removePage(Workspace.currentDocument.activePageIndex)
                        }
                        Controls.MenuSeparator {}
                        Controls.Action {
                            text: i18n("Pre&vious Page")
                            icon.name: "go-previous-view-page"
                            shortcut: "Ctrl+Alt+PgUp"
                            enabled: root.notebookShortcutsEnabled && Workspace.currentDocument.activePageIndex > 0
                            onTriggered: Workspace.currentDocument.selectPreviousPage()
                        }
                        Controls.Action {
                            text: i18n("Ne&xt Page")
                            icon.name: "go-next-view-page"
                            shortcut: "Ctrl+Alt+PgDown"
                            enabled: root.notebookShortcutsEnabled
                                     && Workspace.currentDocument.activePageIndex + 1 < Workspace.currentDocument.pageCount
                            onTriggered: Workspace.currentDocument.selectNextPage()
                        }
                    }

                    Controls.Menu {
                        title: i18n("&Cell")

                        Controls.Action {
                            text: i18n("&Evaluate All")
                            icon.name: "media-playback-start"
                            shortcut: "Ctrl+Shift+Return"
                            enabled: root.notebookShortcutsEnabled
                            onTriggered: Workspace.currentDocument.evaluateAll()
                        }
                        Controls.Action {
                            text: i18n("Evaluate &Page")
                            icon.name: "media-playback-start"
                            shortcut: "Ctrl+Alt+Return"
                            enabled: root.notebookShortcutsEnabled
                            onTriggered: Workspace.currentDocument.evaluatePage()
                        }
                        Controls.MenuSeparator {}
                        Controls.Action {
                            text: i18n("Insert &Math Cell")
                            icon.name: "accessories-calculator"
                            shortcut: "Ctrl+Shift+M"
                            enabled: root.notebookShortcutsEnabled
                            onTriggered: if (notebookPage) notebookPage.insertMathCell(false)
                        }
                        Controls.Action {
                            text: i18n("Insert &Gnuplot Cell")
                            icon.name: "office-chart-line"
                            shortcut: "Ctrl+Shift+G"
                            enabled: root.notebookShortcutsEnabled
                            onTriggered: if (notebookPage) notebookPage.insertPlotCell(false)
                        }
                        Controls.Action {
                            text: i18n("Add &Slider…")
                            icon.name: "configure"
                            enabled: root.notebookShortcutsEnabled
                            onTriggered: if (notebookPage) notebookPage.addSlider()
                        }
                        Controls.Action {
                            text: i18n("Insert Markdown &Note")
                            icon.name: "document-edit"
                            shortcut: "Ctrl+Shift+N"
                            enabled: root.notebookShortcutsEnabled
                            onTriggered: if (notebookPage) notebookPage.insertMarkdownCell(false)
                        }
                        Controls.Action {
                            text: i18n("Insert &LaTeX Cell")
                            icon.name: "dblatex-symbolic"
                            shortcut: "Ctrl+Shift+L"
                            enabled: root.notebookShortcutsEnabled
                            onTriggered: if (notebookPage) notebookPage.insertLatexCell(false)
                        }
                        Controls.Action {
                            text: i18n("Insert &Image Cell")
                            icon.name: "insert-image"
                            shortcut: "Ctrl+Shift+I"
                            enabled: root.notebookShortcutsEnabled
                            onTriggered: if (notebookPage) notebookPage.insertImageCell(false)
                        }
                        Controls.Action {
                            text: i18n("Insert L&ua Cell")
                            icon.name: "code-context"
                            shortcut: "Ctrl+Shift+U"
                            enabled: root.notebookShortcutsEnabled
                            onTriggered: if (notebookPage) notebookPage.insertLuaCell(false)
                        }
                        Controls.MenuSeparator {}
                        Controls.Action {
                            text: i18n("&Clear Outputs")
                            icon.name: "edit-clear-all"
                            enabled: root.notebookShortcutsEnabled
                            onTriggered: Workspace.currentDocument.clearOutputs()
                        }
                    }

                    Controls.Menu {
                        title: i18n("&Maxima")

                        Controls.Action {
                            text: i18n("&Interrupt Evaluation")
                            icon.name: "media-playback-stop"
                            shortcut: "Esc"
                            enabled: root.notebookShortcutsEnabled && Workspace.currentDocument.anyBusy
                            onTriggered: Workspace.currentDocument.interruptEvaluation()
                        }
                        Controls.Action {
                            text: i18n("&Restart Maxima Kernel")
                            icon.name: "view-refresh"
                            enabled: root.notebookShortcutsEnabled
                            onTriggered: Workspace.currentDocument.restartMaxima()
                        }
                    }

                    Controls.Menu {
                        title: i18n("&View")

                        Controls.Action {
                            text: i18n("Show &Left Panel")
                            icon.name: "sidebar-expand-left"
                            checkable: true
                            checked: root.leftPanelShown
                            enabled: AppSettings.leftPanelViews.length > 0
                            onTriggered: AppSettings.leftPanelVisible = !root.leftPanelShown
                        }
                        Controls.Action {
                            text: i18n("Show &Right Panel")
                            icon.name: "sidebar-expand-right"
                            checkable: true
                            checked: root.rightPanelShown
                            enabled: AppSettings.rightPanelViews.length > 0
                            onTriggered: AppSettings.rightPanelVisible = !root.rightPanelShown
                        }
                        Controls.MenuSeparator {}
                        Controls.Action {
                            text: i18n("Math &Palette")
                            icon.name: "accessories-calculator"
                            checkable: true
                            checked: root.isViewCurrentlyShown("palette")
                            onTriggered: AppSettings.toggleView("palette")
                        }
                        Controls.Action {
                            text: i18n("Document &Outline")
                            icon.name: "view-list-tree"
                            checkable: true
                            checked: root.isViewCurrentlyShown("outline")
                            onTriggered: AppSettings.toggleView("outline")
                        }
                        Controls.Action {
                            text: i18n("Notebook Pa&ges")
                            icon.name: "document-multiple"
                            checkable: true
                            checked: root.isViewCurrentlyShown("pages")
                            onTriggered: AppSettings.toggleView("pages")
                        }
                        Controls.Action {
                            text: i18n("&Inspector")
                            icon.name: "document-properties"
                            checkable: true
                            checked: root.isViewCurrentlyShown("inspector")
                            onTriggered: AppSettings.toggleView("inspector")
                        }
                        Controls.Action {
                            text: i18n("Variables && &Symbols")
                            icon.name: "code-variable"
                            checkable: true
                            checked: root.isViewCurrentlyShown("symbols")
                            onTriggered: AppSettings.toggleView("symbols")
                        }
                        Controls.Action {
                            text: i18n("Maxima Re&ference")
                            icon.name: "help-contents"
                            checkable: true
                            checked: root.isViewCurrentlyShown("reference")
                            onTriggered: AppSettings.toggleView("reference")
                        }
                        Controls.MenuSeparator {}
                        Controls.Menu {
                            title: i18n("&Move View to Panel")
                            icon.name: "transform-move"

                            Controls.Action {
                                text: i18n("Math Palette → Left Panel")
                                onTriggered: AppSettings.moveViewToPanel("palette", "left")
                            }
                            Controls.Action {
                                text: i18n("Math Palette → Right Panel")
                                onTriggered: AppSettings.moveViewToPanel("palette", "right")
                            }
                            Controls.MenuSeparator {}
                            Controls.Action {
                                text: i18n("Outline → Left Panel")
                                onTriggered: AppSettings.moveViewToPanel("outline", "left")
                            }
                            Controls.Action {
                                text: i18n("Outline → Right Panel")
                                onTriggered: AppSettings.moveViewToPanel("outline", "right")
                            }
                            Controls.MenuSeparator {}
                            Controls.Action {
                                text: i18n("Pages → Left Panel")
                                onTriggered: AppSettings.moveViewToPanel("pages", "left")
                            }
                            Controls.Action {
                                text: i18n("Pages → Right Panel")
                                onTriggered: AppSettings.moveViewToPanel("pages", "right")
                            }
                            Controls.MenuSeparator {}
                            Controls.Action {
                                text: i18n("Inspector → Left Panel")
                                onTriggered: AppSettings.moveViewToPanel("inspector", "left")
                            }
                            Controls.Action {
                                text: i18n("Inspector → Right Panel")
                                onTriggered: AppSettings.moveViewToPanel("inspector", "right")
                            }
                            Controls.MenuSeparator {}
                            Controls.Action {
                                text: i18n("Symbols → Left Panel")
                                onTriggered: AppSettings.moveViewToPanel("symbols", "left")
                            }
                            Controls.Action {
                                text: i18n("Symbols → Right Panel")
                                onTriggered: AppSettings.moveViewToPanel("symbols", "right")
                            }
                            Controls.MenuSeparator {}
                            Controls.Action {
                                text: i18n("Reference → Left Panel")
                                onTriggered: AppSettings.moveViewToPanel("reference", "left")
                            }
                            Controls.Action {
                                text: i18n("Reference → Right Panel")
                                onTriggered: AppSettings.moveViewToPanel("reference", "right")
                            }
                        }
                        Controls.Action {
                            text: i18n("Reset Panel La&yout")
                            icon.name: "view-restore"
                            onTriggered: AppSettings.resetPanelLayout()
                        }
                    }

                    // Help menu (Guides, Official Documentation, Settings & About)
                    Controls.Menu {
                        title: i18n("&Help")

                        Controls.Action {
                            text: i18n("Maxima &Reference Panel")
                            icon.name: "help-contents"
                            onTriggered: Workspace.openReference("", true)
                        }
                        Controls.MenuSeparator {}
                        Controls.Action {
                            text: i18n("&SMaxPlus Guide")
                            icon.name: "help-contents"
                            onTriggered: root.openGuide(0)
                        }
                        Controls.Action {
                            text: i18n("&Maxima Guide")
                            icon.name: "accessories-calculator"
                            onTriggered: root.openGuide(1)
                        }
                        Controls.Action {
                            text: i18n("&Gnuplot Guide")
                            icon.name: "office-chart-line"
                            onTriggered: root.openGuide(2)
                        }
                        Controls.Action {
                            text: i18n("&Lua Tools Guide")
                            icon.name: "text-x-script"
                            onTriggered: root.openGuide(3)
                        }
                        Controls.MenuSeparator {}
                        Controls.Menu {
                            title: i18n("Official &Documentation")
                            icon.name: "globe"

                            Controls.Action {
                                text: i18n("Maxima Official Documentation")
                                icon.name: "globe"
                                onTriggered: Qt.openUrlExternally("https://maxima.sourceforge.io/documentation.html")
                            }
                            Controls.Action {
                                text: i18n("Maxima Reference Manual")
                                icon.name: "globe"
                                onTriggered: Qt.openUrlExternally("https://maxima.sourceforge.io/docs/manual/maxima_toc.html")
                            }
                            Controls.Action {
                                text: i18n("Gnuplot Official Documentation")
                                icon.name: "globe"
                                onTriggered: Qt.openUrlExternally("http://www.gnuplot.info/documentation.html")
                            }
                        }
                        Controls.MenuSeparator {}
                        Controls.Action {
                            text: i18n("&Configure SMaxPlus…")
                            icon.name: "configure"
                            shortcut: "Ctrl+,"
                            enabled: !(settingsDialogLoader.item && settingsDialogLoader.item.opened)
                                     && !(notebookConfigDialogLoader.item && notebookConfigDialogLoader.item.opened)
                            onTriggered: root.openSettingsDialog()
                        }
                        Controls.Action {
                            text: i18n("&About SMaxPlus")
                            icon.name: "help-about"
                            onTriggered: root.openHelpPage(aboutPageComponent, {})
                        }
                    }
                }

                Item {
                    Layout.fillWidth: true
                }
            }
        }

        Kirigami.Separator { Layout.fillWidth: true }

        // Row 2: Document tab bar (clean non-overlapping Breeze tabs)
        Controls.ToolBar {
            id: tabToolBar
            Layout.fillWidth: true
            topPadding: 2
            bottomPadding: 0
            leftPadding: Kirigami.Units.smallSpacing
            rightPadding: Kirigami.Units.smallSpacing

            contentItem: RowLayout {
                id: tabRow
                spacing: Kirigami.Units.smallSpacing

                Controls.TabBar {
                    id: notebookTabBar
                    Layout.fillWidth: true
                    currentIndex: Workspace.currentIndex
                    clip: true

                    Repeater {
                        model: Workspace.documents
                        delegate: Controls.TabButton {
                            id: tabBtn
                            required property var modelData
                            required property int index

                            readonly property string tabTitle: (modelData.dirty ? "• " : "") + modelData.title

                            width: Math.min(Kirigami.Units.gridUnit * 18, Math.max(tabContentRow.implicitWidth + Kirigami.Units.largeSpacing * 2, Kirigami.Units.gridUnit * 8))
                            leftPadding: Kirigami.Units.mediumSpacing
                            rightPadding: Kirigami.Units.smallSpacing
                            topPadding: Kirigami.Units.smallSpacing
                            bottomPadding: Kirigami.Units.smallSpacing
                            Accessible.name: modelData.dirty
                                             ? i18n("%1 (unsaved changes)", modelData.title)
                                             : modelData.title
                            Controls.ToolTip.visible: hovered || activeFocus
                            Controls.ToolTip.text: Accessible.name
                            onClicked: Workspace.currentIndex = index

                            contentItem: RowLayout {
                                id: tabContentRow
                                spacing: Kirigami.Units.smallSpacing

                                Kirigami.Icon {
                                    source: "accessories-calculator"
                                    implicitWidth: Kirigami.Units.iconSizes.small
                                    implicitHeight: Kirigami.Units.iconSizes.small
                                    Layout.alignment: Qt.AlignVCenter
                                }

                                Controls.Label {
                                    Layout.fillWidth: true
                                    Layout.alignment: Qt.AlignVCenter
                                    text: tabBtn.tabTitle
                                    elide: Text.ElideRight
                                    horizontalAlignment: Text.AlignLeft
                                    color: Kirigami.Theme.textColor
                                }

                                Controls.ToolButton {
                                    implicitWidth: 20
                                    implicitHeight: 20
                                    padding: 0
                                    Layout.alignment: Qt.AlignVCenter
                                    icon.name: "window-close-symbolic"
                                    icon.width: 12
                                    icon.height: 12
                                    display: Controls.AbstractButton.IconOnly
                                    flat: true
                                    opacity: hovered ? 1.0 : 0.65
                                    Accessible.name: i18n("Close notebook %1", tabBtn.modelData.title)
                                    Controls.ToolTip.visible: hovered || activeFocus
                                    Controls.ToolTip.text: Accessible.name
                                    onClicked: root.requestCloseNotebook(tabBtn.index)
                                }
                            }
                        }
                    }
                }

                Controls.ToolButton {
                    id: newNotebookBtn
                    icon.name: "tab-new"
                    display: Controls.AbstractButton.IconOnly
                    Accessible.name: Controls.ToolTip.text
                    Controls.ToolTip.visible: hovered || activeFocus
                    Controls.ToolTip.text: i18n("New Notebook (Ctrl+N)")
                    onClicked: Workspace.newNotebook()
                }

                Controls.ToolButton {
                    id: notebookSettingsBtn
                    icon.name: "configure"
                    display: Controls.AbstractButton.IconOnly
                    enabled: Workspace.currentDocument !== null
                    Accessible.name: Controls.ToolTip.text
                    Controls.ToolTip.visible: hovered || activeFocus
                    Controls.ToolTip.text: i18n("Notebook Settings (Ctrl+Shift+,)")
                    onClicked: root.openNotebookConfigDialog()
                }

                Kirigami.Separator {
                    Layout.fillHeight: true
                    Layout.topMargin: Kirigami.Units.smallSpacing
                    Layout.bottomMargin: Kirigami.Units.smallSpacing
                }

                RowLayout {
                    id: statusIndicatorsRow
                    readonly property int edgeSpacing: Math.max(0, Math.round((newNotebookBtn.implicitWidth - Kirigami.Units.iconSizes.smallMedium) / 2))
                    visible: mcpStatusIndicator.visible || maximaStatusIndicator.visible
                    spacing: Kirigami.Units.smallSpacing + edgeSpacing
                    Layout.leftMargin: edgeSpacing
                    Layout.rightMargin: edgeSpacing
                    Layout.alignment: Qt.AlignVCenter

                    Controls.ToolButton {
                        id: mcpStatusIndicator
                        visible: AppSettings.mcpEnabled
                        implicitWidth: newNotebookBtn.implicitWidth
                        implicitHeight: newNotebookBtn.implicitHeight
                        Layout.alignment: Qt.AlignVCenter
                        text: i18n("MCP: %1", McpServer.statusText)
                        Accessible.name: text
                        display: Controls.AbstractButton.IconOnly
                        focusPolicy: Qt.StrongFocus
                        flat: true
                        onClicked: root.openSettingsDialog()

                        contentItem: Item {
                            Rectangle {
                                anchors.centerIn: parent
                                width: Kirigami.Units.iconSizes.smallMedium
                                height: width
                                radius: width / 2
                                color: {
                                    if (McpServer.clientConnected) return Kirigami.Theme.positiveTextColor
                                    if (McpServer.listening) return Kirigami.Theme.highlightColor
                                    return Kirigami.Theme.negativeTextColor
                                }

                                Kirigami.Icon {
                                    anchors.centerIn: parent
                                    width: Math.round(parent.width * 0.65)
                                    height: width
                                    source: "network-connect-symbolic"
                                    isMask: true
                                    color: Kirigami.Theme.backgroundColor
                                }
                            }
                        }

                        Controls.ToolTip.visible: hovered || activeFocus
                        Controls.ToolTip.text: i18n("%1 (open settings)", text)
                    }

                    Item {
                        id: maximaStatusIndicator
                        visible: Workspace.currentDocument !== null
                        implicitWidth: Kirigami.Units.iconSizes.smallMedium
                        implicitHeight: newNotebookBtn.implicitHeight
                        Layout.alignment: Qt.AlignVCenter
                        Accessible.name: Workspace.currentDocument ? i18n("Maxima: %1", Workspace.currentDocument.sessionStatus) : ""

                        Rectangle {
                            anchors.centerIn: parent
                            width: Kirigami.Units.iconSizes.smallMedium
                            height: Kirigami.Units.iconSizes.smallMedium
                            radius: width / 2
                            color: {
                                if (!AppSettings.maximaAvailable) return Kirigami.Theme.negativeTextColor
                                if (!Workspace.currentDocument) return Kirigami.Theme.disabledTextColor
                                const st = Workspace.currentDocument.sessionStatus
                                if (st === "Maxima crashed" || st === "Failed to start Maxima" || st === "Maxima not found") {
                                    return Kirigami.Theme.negativeTextColor
                                }
                                if (Workspace.currentDocument.maximaBusy) return Kirigami.Theme.neutralTextColor
                                if (Workspace.currentDocument.maximaRunning) return Kirigami.Theme.positiveTextColor
                                return Kirigami.Theme.disabledTextColor
                            }

                            Kirigami.Icon {
                                anchors.centerIn: parent
                                width: Math.round(parent.width * 0.65)
                                height: width
                                source: "black_sum-symbolic"
                                isMask: true
                                color: Kirigami.Theme.backgroundColor
                            }
                        }

                        MouseArea {
                            id: maximaStatusHover
                            anchors.fill: parent
                            hoverEnabled: true
                            acceptedButtons: Qt.NoButton
                        }

                        Controls.ToolTip.visible: maximaStatusHover.containsMouse
                        Controls.ToolTip.text: Workspace.currentDocument ? i18n("Maxima: %1", Workspace.currentDocument.sessionStatus) : ""
                    }
                }
            }
        }
    }

    // Main Workspace: Resizable, hideable Left & Right DockPanels + Center NotebookPage
    pageStack.initialPage: Kirigami.Page {
        id: workspaceHost
        padding: 0
        topPadding: 0
        bottomPadding: 0
        leftPadding: 0
        rightPadding: 0
        globalToolBarStyle: Kirigami.ApplicationHeaderStyle.None

        Controls.SplitView {
            id: mainSplitView
            anchors.fill: parent
            orientation: Qt.Horizontal

            handle: Rectangle {
                implicitWidth: 5
                implicitHeight: 5
                readonly property bool handlePressed: Controls.SplitHandle.pressed
                onHandlePressedChanged: {
                    if (!handlePressed) {
                        if (leftDockPanel.visible && leftDockPanel.width >= 180) {
                            AppSettings.leftPanelWidth = Math.round(leftDockPanel.width)
                        }
                        if (rightDockPanel.visible && rightDockPanel.width >= 200) {
                            AppSettings.rightPanelWidth = Math.round(rightDockPanel.width)
                        }
                    }
                }
                color: handlePressed
                       ? Kirigami.Theme.highlightColor
                       : (Controls.SplitHandle.hovered
                          ? Qt.rgba(Kirigami.Theme.highlightColor.r, Kirigami.Theme.highlightColor.g, Kirigami.Theme.highlightColor.b, 0.35)
                          : "transparent")

                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    width: 1
                    color: Kirigami.Theme.disabledTextColor
                    opacity: 0.25
                }
            }

            // Left Dock Panel (same capabilities & Breeze chrome as Right Dock Panel)
            DockPanel {
                id: leftDockPanel
                panelSide: "left"
                visible: root.leftPanelShown
                viewIds: AppSettings.visibleLeftPanelViews
                activeViewId: AppSettings.activeLeftView
                document: Workspace.currentDocument
                inspectorCellId: Workspace.inspectorCellId
                dragLayer: dragOverlay

                Controls.SplitView.preferredWidth: AppSettings.leftPanelWidth
                Controls.SplitView.minimumWidth: Kirigami.Units.gridUnit * 12
                Controls.SplitView.maximumWidth: Math.max(Kirigami.Units.gridUnit * 18, workspaceHost.width * 0.45)

                onViewActivated: (viewId) => AppSettings.activeLeftView = viewId
                onMoveViewRequested: (viewId, targetSide, targetIndex) => AppSettings.moveViewToPanel(viewId, targetSide, targetIndex)
                onHideViewRequested: (viewId) => AppSettings.toggleView(viewId)
                onHidePanelRequested: AppSettings.leftPanelVisible = false
                onTabDragStarted: (viewId, src) => {
                    root.draggingViewId = viewId
                    root.draggingSourceSide = src
                }
                onTabDragEnded: {
                    root.draggingViewId = ""
                    root.draggingSourceSide = ""
                }
                onInsertSnippet: (snippet) => root.requestInsertSnippet(snippet)
                onTryExample: (expr) => root.runExampleInNotebook(expr)
                onSelectCell: (row) => root.requestScrollToCell(row)
                onSelectPageCell: (pageId, row) => root.requestScrollToPageCell(pageId, row)
                onRequestExportPlot: (row, fmt) => root.triggerExportPlot(row, fmt)
            }

            // Center Notebook Page
            NotebookPage {
                id: notebookPage
                Controls.SplitView.fillWidth: true
                Controls.SplitView.minimumWidth: Kirigami.Units.gridUnit * 20

                document: Workspace.currentDocument
                onRequestSave: root.triggerSave()
                onRequestOpen: root.openFileDialog()
                onRequestExport: (fmt, currentPageOnly) => root.triggerExport(fmt, currentPageOnly)
                onRequestExportPlot: (row, fmt) => root.triggerExportPlot(row, fmt)
                onRequestOpenSettings: root.openSettingsDialog()
                onRequestOpenNotebookConfig: root.openNotebookConfigDialog()
                onRequestToggleInspector: AppSettings.toggleView("inspector")
            }

            // Right Dock Panel (identical dockable/resizable/hideable panel to Left)
            DockPanel {
                id: rightDockPanel
                panelSide: "right"
                visible: root.rightPanelShown
                viewIds: AppSettings.visibleRightPanelViews
                activeViewId: AppSettings.activeRightView
                document: Workspace.currentDocument
                inspectorCellId: Workspace.inspectorCellId
                dragLayer: dragOverlay

                Controls.SplitView.preferredWidth: AppSettings.rightPanelWidth
                Controls.SplitView.minimumWidth: Kirigami.Units.gridUnit * 13
                Controls.SplitView.maximumWidth: Math.max(Kirigami.Units.gridUnit * 20, workspaceHost.width * 0.48)

                onViewActivated: (viewId) => AppSettings.activeRightView = viewId
                onMoveViewRequested: (viewId, targetSide, targetIndex) => AppSettings.moveViewToPanel(viewId, targetSide, targetIndex)
                onHideViewRequested: (viewId) => AppSettings.toggleView(viewId)
                onHidePanelRequested: AppSettings.rightPanelVisible = false
                onTabDragStarted: (viewId, src) => {
                    root.draggingViewId = viewId
                    root.draggingSourceSide = src
                }
                onTabDragEnded: {
                    root.draggingViewId = ""
                    root.draggingSourceSide = ""
                }
                onInsertSnippet: (snippet) => root.requestInsertSnippet(snippet)
                onTryExample: (expr) => root.runExampleInNotebook(expr)
                onSelectCell: (row) => root.requestScrollToCell(row)
                onSelectPageCell: (pageId, row) => root.requestScrollToPageCell(pageId, row)
                onRequestExportPlot: (row, fmt) => root.triggerExportPlot(row, fmt)
            }
        }

        // Edge Drop Zone on Left when Left Panel is hidden and user drags a tab from Right
        DropArea {
            id: leftEdgeDropZone
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            width: Kirigami.Units.gridUnit * 5
            keys: ["smax-dock-tab"]
            enabled: !root.leftPanelShown && root.draggingSourceSide === "right"
            visible: enabled
            z: 20

            onDropped: (drop) => {
                if (drop.source && drop.source.viewId) {
                    AppSettings.moveViewToPanel(drop.source.viewId, "left")
                    drop.accept(Qt.MoveAction)
                }
            }

            Rectangle {
                anchors.fill: parent
                anchors.margins: Kirigami.Units.smallSpacing
                radius: Kirigami.Units.cornerRadius
                color: Qt.rgba(Kirigami.Theme.highlightColor.r,
                               Kirigami.Theme.highlightColor.g,
                               Kirigami.Theme.highlightColor.b,
                               leftEdgeDropZone.containsDrag ? 0.28 : 0.12)
                border.width: 2
                border.color: Kirigami.Theme.highlightColor
                Controls.Label {
                    anchors.centerIn: parent
                    text: i18n("Dock\nLeft")
                    horizontalAlignment: Text.AlignHCenter
                    font.bold: true
                    color: Kirigami.Theme.highlightColor
                }
            }
        }

        // Edge Drop Zone on Right when Right Panel is hidden and user drags a tab from Left
        DropArea {
            id: rightEdgeDropZone
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            width: Kirigami.Units.gridUnit * 5
            keys: ["smax-dock-tab"]
            enabled: !root.rightPanelShown && root.draggingSourceSide === "left"
            visible: enabled
            z: 20

            onDropped: (drop) => {
                if (drop.source && drop.source.viewId) {
                    AppSettings.moveViewToPanel(drop.source.viewId, "right")
                    drop.accept(Qt.MoveAction)
                }
            }

            Rectangle {
                anchors.fill: parent
                anchors.margins: Kirigami.Units.smallSpacing
                radius: Kirigami.Units.cornerRadius
                color: Qt.rgba(Kirigami.Theme.highlightColor.r,
                               Kirigami.Theme.highlightColor.g,
                               Kirigami.Theme.highlightColor.b,
                               rightEdgeDropZone.containsDrag ? 0.28 : 0.12)
                border.width: 2
                border.color: Kirigami.Theme.highlightColor
                Controls.Label {
                    anchors.centerIn: parent
                    text: i18n("Dock\nRight")
                    horizontalAlignment: Text.AlignHCenter
                    font.bold: true
                    color: Kirigami.Theme.highlightColor
                }
            }
        }

        // Floating drag layer above SplitView
        Item {
            id: dragOverlay
            anchors.fill: parent
            z: 50
        }
    }

    // Settings Dialog (KDE HIG FormLayout)
    Loader {
        id: trustLatexDialogLoader
        active: false
        sourceComponent: Controls.Dialog {
            id: trustLatexDialog
            property NotebookDocument document
            modal: true
            anchors.centerIn: parent
            title: i18n("Trust Notebook LaTeX?")
            standardButtons: Controls.Dialog.Yes | Controls.Dialog.Cancel
            onAccepted: {
                if (document)
                    document.trustExternalLatex()
                document = null
            }
            onRejected: document = null

            Controls.Label {
                width: Math.min(root.width - Kirigami.Units.gridUnit * 4, Kirigami.Units.gridUnit * 23)
                wrapMode: Text.WordWrap
                text: i18n("External LaTeX can read local files. Trust this notebook only if you know its source. This choice applies until you close the notebook.")
            }
        }
    }

    Loader {
        id: recoveryDialogLoader
        active: Workspace.recoveryEntries.length > 0
        sourceComponent: RecoveryDialog {
            id: recoveryDialog
        }
    }

    Loader {
        id: settingsDialogLoader
        active: false
        sourceComponent: SettingsDialog {
            id: settingsDialog
        }
    }

    // Guides & Documentation Page
    Loader {
        id: notebookConfigDialogLoader
        active: false
        sourceComponent: NotebookConfigDialog {
            id: notebookConfigDialog
            document: Workspace.currentDocument
            onClosed: notebookConfigDialogLoader.active = false
        }
    }

    Component {
        id: guidePageComponent
        GuidePage {
            onTryExample: (expr) => root.runExampleInNotebook(expr)
            onTryPlotExample: (mode, title, expr) => root.runPlotExampleInNotebook(mode, title, expr)
        }
    }

    // About Page (KDE HIG AboutPage)
    Component {
        id: aboutPageComponent
        Kirigami.AboutPage {
            aboutData: AboutData
        }
    }

    // Unsaved Changes Prompt
    Loader {
        id: unsavedChangesDialogLoader
        active: false
        sourceComponent: Kirigami.PromptDialog {
            id: unsavedChangesDialog
            title: i18n("Unsaved Changes")
            subtitle: root.pendingPromptDoc
                      ? i18n("Save changes to \"%1\" before closing?", root.pendingPromptDoc.title)
                      : ""
            dialogType: Kirigami.PromptDialog.Warning
            standardButtons: Kirigami.Dialog.Save | Kirigami.Dialog.Discard | Kirigami.Dialog.Cancel
            modal: true
            closePolicy: Controls.Popup.CloseOnEscape

            onAccepted: root.handleUnsavedPromptSave()
            onDiscarded: {
                unsavedChangesDialog.close()
                root.handleUnsavedPromptDiscard()
            }
            onRejected: root.handleUnsavedPromptCancel()
        }
    }

    // File Dialogs
    Loader {
        id: openDialogLoader
        active: false
        sourceComponent: FileDialog {
            id: openDialog
            title: i18n("Open SMaxPlus Notebook")
            fileMode: FileDialog.OpenFile
            nameFilters: [i18n("SMaxPlus Notebooks (*.smax)"), i18n("All files (*)")]
            onAccepted: Workspace.openNotebookUrl(selectedFile)
        }
    }

    Loader {
        id: saveDialogLoader
        active: false
        sourceComponent: FileDialog {
            id: saveDialog
            title: i18n("Save SMaxPlus Notebook")
            fileMode: FileDialog.SaveFile
            defaultSuffix: "smax"
            nameFilters: [i18n("SMaxPlus Notebooks (*.smax)")]
            onCurrentFolderChanged: root.lastSaveFolder = currentFolder
            onAccepted: {
                root.lastSaveFolder = currentFolder
                const target = root.saveDialogTargetDoc || Workspace.currentDocument
                root.saveDialogTargetDoc = null
                const ok = target ? Workspace.saveDocumentAs(target, selectedFile) : false
                if (root.pendingCloseMode === "tab") {
                    if (ok && target) {
                        Workspace.closeDocument(target)
                    }
                    root.resetPendingClose()
                } else if (root.pendingCloseMode === "quit") {
                    if (ok) {
                        Qt.callLater(root.promptNextQuitDocument)
                    } else {
                        root.resetPendingClose()
                    }
                }
            }
            onRejected: {
                root.saveDialogTargetDoc = null
                if (root.pendingCloseMode !== "") {
                    root.resetPendingClose()
                }
            }
        }
    }

    Loader {
        id: exportDialogLoader
        active: false
        sourceComponent: FileDialog {
            id: exportDialog
            title: i18n("Export Notebook")
            fileMode: FileDialog.SaveFile
            onAccepted: Workspace.exportCurrentNotebook(selectedFile, root.pendingExportFormat,
                                                         root.pendingExportCurrentPageOnly)
        }
    }

    Loader {
        id: exportPlotDialogLoader
        active: false
        sourceComponent: FileDialog {
            id: exportPlotDialog
            title: i18n("Export Plot Image")
            fileMode: FileDialog.SaveFile
            onAccepted: Workspace.exportCellPlotUrl(root.pendingPlotExportRow, selectedFile, root.pendingPlotExportFormat)
        }
    }
}
