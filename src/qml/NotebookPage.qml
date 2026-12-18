import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import dk.insanitysmp.smaxplus 1.0

Kirigami.ScrollablePage {
    id: page

    property NotebookDocument document: null
    property string activeCellId: ""
    property Item activeEditorItem: null
    property string pendingFocusCellId: ""
    property int pendingImageRow: -1
    property bool pendingImageLinkMode: false
    property string pendingImageSuffix: "png"
    property bool sliderPanelRequested: false

    function openImageDialog() {
        sharedOpenImageDialogLoader.active = true
        if (sharedOpenImageDialogLoader.item) {
            sharedOpenImageDialogLoader.item.open()
        }
    }

    function openLinkSaveDialog() {
        sharedLinkSaveDialogLoader.active = true
        if (sharedLinkSaveDialogLoader.item) {
            sharedLinkSaveDialogLoader.item.open()
        }
    }

    function openExportImageDialog() {
        sharedExportImageDialogLoader.active = true
        if (sharedExportImageDialogLoader.item) {
            sharedExportImageDialogLoader.item.open()
        }
    }

    Loader {
        id: sharedOpenImageDialogLoader
        active: false
        sourceComponent: FileDialog {
            id: sharedOpenImageDialog
            title: page.pendingImageLinkMode ? i18n("Link Image File") : i18n("Choose Image")
            fileMode: FileDialog.OpenFile
            nameFilters: [
                i18n("Images (*.png *.jpg *.jpeg *.svg *.webp *.gif *.bmp)"),
                i18n("PNG (*.png)"),
                i18n("JPEG (*.jpg *.jpeg)"),
                i18n("SVG (*.svg)"),
                i18n("WebP (*.webp)"),
                i18n("GIF (*.gif)"),
                i18n("BMP (*.bmp)"),
                i18n("All files (*)")
            ]
            onAccepted: {
                if (page.document && page.pendingImageRow >= 0) {
                    page.document.setImageFromUrl(page.pendingImageRow, selectedFile, !page.pendingImageLinkMode)
                }
            }
        }
    }

    Loader {
        id: sharedLinkSaveDialogLoader
        active: false
        sourceComponent: FileDialog {
            id: sharedLinkSaveDialog
            title: i18n("Save and Link Image")
            fileMode: FileDialog.SaveFile
            defaultSuffix: page.pendingImageSuffix
            nameFilters: [
                i18n("Image (*.%1)", defaultSuffix),
                i18n("All files (*)")
            ]
            onAccepted: {
                if (page.document && page.pendingImageRow >= 0) {
                    page.document.convertImageToLinkedUrl(page.pendingImageRow, selectedFile)
                }
            }
        }
    }

    Loader {
        id: sharedExportImageDialogLoader
        active: false
        sourceComponent: FileDialog {
            id: sharedExportImageDialog
            title: i18n("Save Image As")
            fileMode: FileDialog.SaveFile
            defaultSuffix: page.pendingImageSuffix
            nameFilters: [
                i18n("Image (*.%1)", defaultSuffix),
                i18n("All files (*)")
            ]
            onAccepted: {
                if (page.pendingImageRow >= 0) {
                    Workspace.exportCellImageUrl(page.pendingImageRow, selectedFile)
                }
            }
        }
    }

    onDocumentChanged: {
        activeCellId = ""
        activeEditorItem = null
        pendingFocusCellId = ""
    }

    onActiveCellIdChanged: {
        activeEditorItem = null
        if (pendingFocusCellId !== activeCellId) {
            pendingFocusCellId = ""
        }
    }

    Connections {
        target: page.document ? page.document.cells : null
        function onRowsRemoved() { page.clearMissingActiveCell() }
        function onModelReset() { page.clearMissingActiveCell() }
    }

    Connections {
        target: page.document
        function onActivePageChanged() {
            page.activeCellId = ""
            page.activeEditorItem = null
            page.pendingFocusCellId = ""
        }
    }

    function clearMissingActiveCell() {
        if (document && activeCellId.length > 0 && document.cells.rowOfId(activeCellId) < 0) {
            activeCellId = ""
        }
    }

    signal requestSave()
    signal requestOpen()
    signal requestExport(string format, bool currentPageOnly)
    signal requestExportPlot(int row, string format)
    signal requestOpenSettings()
    signal requestOpenNotebookConfig()
    signal requestToggleInspector()

    title: document
           ? (document.pageCount > 1
              ? i18nc("Notebook title — Active page title", "%1 — %2", document.title, document.activePageTitle)
              : document.title)
           : i18n("Notebook")
    padding: Kirigami.Units.largeSpacing
    // Outer width independent of the ScrollablePage vertical scrollbar, used by
    // plot previews so scrollbar visibility cannot trigger a height oscillation loop.
    readonly property real stableCardWidth: Math.min(Math.max(0, page.width - page.padding * 2), Kirigami.Units.gridUnit * 58)

    function insertCellOfType(cellType, appendToEnd) {
        if (!document) return ""
        const model = document.cells
        const activeRow = model.rowOfId(activeCellId)
        const insertRow = !appendToEnd && activeRow >= 0 ? activeRow + 1 : model.count
        let newId = ""
        if (cellType === "math") {
            newId = document.addMathCell(insertRow)
        } else if (cellType === "plot") {
            newId = document.addPlotCell(insertRow)
            Workspace.setInspectorCellId(newId)
        } else if (cellType === "markdown") {
            newId = document.addMarkdownCell(insertRow)
        } else if (cellType === "latex") {
            newId = document.addLatexCell(insertRow)
        } else if (cellType === "lua") {
            newId = document.addLuaCell(insertRow)
            Workspace.setInspectorCellId(newId)
        } else if (cellType === "image") {
            newId = document.addImageCell(insertRow)
            Workspace.setInspectorCellId(newId)
        }
        if (newId.length === 0) return ""

        activeCellId = newId
        pendingFocusCellId = newId
        Qt.callLater(function() {
            if (page.pendingFocusCellId !== newId || !page.document) return
            const row = page.document.cells.rowOfId(newId)
            if (row >= 0) {
                cellListView.positionViewAtIndex(row, ListView.Contain)
                const delegateItem = cellListView.itemAtIndex(row)
                if (delegateItem && page.pendingFocusCellId === newId) {
                    page.pendingFocusCellId = ""
                    delegateItem.focusCellEditor()
                }
            }
        })
        return newId
    }

    function insertMathCell(appendToEnd) {
        return insertCellOfType("math", Boolean(appendToEnd))
    }

    function insertPlotCell(appendToEnd) {
        return insertCellOfType("plot", Boolean(appendToEnd))
    }

    function insertMarkdownCell(appendToEnd) {
        return insertCellOfType("markdown", Boolean(appendToEnd))
    }

    function insertLatexCell(appendToEnd) {
        return insertCellOfType("latex", Boolean(appendToEnd))
    }

    function insertLuaCell(appendToEnd) {
        return insertCellOfType("lua", Boolean(appendToEnd))
    }

    function insertImageCell(appendToEnd) {
        return insertCellOfType("image", Boolean(appendToEnd))
    }

    function insertIntoActiveCell(snippet) {
        if (activeEditorItem && activeEditorItem.visible && activeEditorItem.insert) {
            activeEditorItem.insert(activeEditorItem.cursorPosition, snippet)
            activeEditorItem.forceActiveFocus()
            return
        }
        if (!document) return
        const model = document.cells
        const activeRow = model.rowOfId(activeCellId)
        if (activeRow >= 0) {
            const cell = model.getCellMap(activeRow)
            if (cell.cellType === 0 && !cell.cellCollapsed) {
                model.updateInput(activeRow, (cell.cellInput || "") + snippet)
                return
            }
        }
        document.beginUndoMacro(i18n("Insert Math Cell"))
        const newId = document.addMathCell()
        model.updateInput(model.rowOfId(newId), snippet)
        document.endUndoMacro()
        activeCellId = newId
    }

    function scrollToCell(row) {
        if (document && row >= 0 && row < cellListView.count) {
            cellListView.positionViewAtIndex(row, ListView.Contain)
            activeCellId = document.cells.getCellMap(row).cellId
        }
    }

    function selectPageAndScrollToCell(pageId, row) {
        if (!document) return
        if (document.activePageId !== pageId) {
            document.setActivePageById(pageId)
            Qt.callLater(function() { page.scrollToCell(row) })
        } else {
            page.scrollToCell(row)
        }
    }

    function jumpToCellById(targetId) {
        if (!document || !targetId) return
        const pid = document.pageIdOfCell(targetId)
        if (!pid) return
        const r = document.rowOfCellInPage(pid, targetId)
        if (r >= 0) {
            page.selectPageAndScrollToCell(pid, r)
        }
    }

    actions: [
        Kirigami.Action {
            text: page.document && page.document.undoText.length > 0
                  ? i18n("Undo %1", page.document.undoText)
                  : i18n("Undo")
            icon.name: "edit-undo"
            displayHint: Kirigami.DisplayHint.IconOnly
            enabled: page.document !== null && page.document.canUndo
            tooltip: page.document && page.document.undoText.length > 0
                     ? i18n("Undo %1 (Ctrl+Z)", page.document.undoText)
                     : i18n("Undo (Ctrl+Z)")
            onTriggered: page.document.undo()
        },
        Kirigami.Action {
            text: page.document && page.document.redoText.length > 0
                  ? i18n("Redo %1", page.document.redoText)
                  : i18n("Redo")
            icon.name: "edit-redo"
            displayHint: Kirigami.DisplayHint.IconOnly
            enabled: page.document !== null && page.document.canRedo
            tooltip: page.document && page.document.redoText.length > 0
                     ? i18n("Redo %1 (Ctrl+Shift+Z)", page.document.redoText)
                     : i18n("Redo (Ctrl+Shift+Z)")
            onTriggered: page.document.redo()
        },
        Kirigami.Action {
            text: i18n("Evaluate All")
            icon.name: "media-playback-start"
            enabled: page.document !== null
            tooltip: i18n("Evaluate all Math, Lua, and Plot cells (Ctrl+Shift+Enter)")
            onTriggered: page.document.evaluateAll()
        },
        Kirigami.Action {
            text: i18n("Interrupt")
            icon.name: "media-playback-stop"
            enabled: page.document !== null && page.document.anyBusy
            tooltip: i18n("Interrupt running evaluation (Esc)")
            onTriggered: page.document.interruptEvaluation()
        },
        Kirigami.Action {
            text: i18n("Restart Kernel")
            icon.name: "view-refresh"
            enabled: page.document !== null
            tooltip: i18n("Restart Maxima session and clear symbols")
            onTriggered: page.document.restartMaxima()
        },
        Kirigami.Action {
            text: i18n("+ Math")
            icon.name: "accessories-calculator"
            enabled: page.document !== null
            tooltip: i18n("Insert Math cell (Ctrl+Shift+M)")
            onTriggered: page.insertMathCell(false)
        },
        Kirigami.Action {
            text: i18n("+ Plot")
            icon.name: "office-chart-line"
            enabled: page.document !== null
            tooltip: i18n("Insert Gnuplot cell (Ctrl+Shift+G)")
            onTriggered: page.insertPlotCell(false)
        },
        Kirigami.Action {
            text: i18n("+ Slider")
            icon.name: "configure"
            enabled: page.document !== null
            tooltip: i18n("Add a variable slider")
            onTriggered: page.addSlider()
        },
        Kirigami.Action {
            text: i18n("+ Note")
            icon.name: "document-edit"
            enabled: page.document !== null
            tooltip: i18n("Insert Markdown note (Ctrl+Shift+N)")
            onTriggered: page.insertMarkdownCell(false)
        },
        Kirigami.Action {
            text: i18n("+ LaTeX")
            icon.name: "dblatex-symbolic"
            enabled: page.document !== null
            tooltip: i18n("Insert LaTeX cell (Ctrl+Shift+L)")
            onTriggered: page.insertLatexCell(false)
        },
        Kirigami.Action {
            text: i18n("+ Lua")
            icon.name: "code-context"
            enabled: page.document !== null
            tooltip: i18n("Insert Lua cell (Ctrl+Shift+U)")
            onTriggered: page.insertLuaCell(false)
        },
        Kirigami.Action {
            text: i18n("+ Image")
            icon.name: "insert-image"
            enabled: page.document !== null
            tooltip: i18n("Insert Image cell (Ctrl+Shift+I)")
            onTriggered: page.insertImageCell(false)
        },
        Kirigami.Action {
            text: i18n("Export")
            icon.name: "document-export"
            enabled: page.document !== null
            Kirigami.Action {
                text: i18n("Export as PDF…")
                icon.name: "application-pdf"
                onTriggered: page.requestExport("pdf", false)
            }
            Kirigami.Action {
                text: i18n("Export as LaTeX (.tex)…")
                icon.name: "text-x-tex"
                onTriggered: page.requestExport("tex", false)
            }
            Kirigami.Action {
                text: i18n("Export as Markdown (.md)…")
                icon.name: "text-markdown"
                onTriggered: page.requestExport("md", false)
            }
            Kirigami.Action {
                text: i18n("Export as Maxima Script (.mac)…")
                icon.name: "text-x-script"
                onTriggered: page.requestExport("mac", false)
            }
            Kirigami.Action {
                text: i18n("Export Current Page")
                icon.name: "document-multiple"
                Kirigami.Action {
                    text: i18n("PDF…")
                    icon.name: "application-pdf"
                    onTriggered: page.requestExport("pdf", true)
                }
                Kirigami.Action {
                    text: i18n("LaTeX (.tex)…")
                    icon.name: "text-x-tex"
                    onTriggered: page.requestExport("tex", true)
                }
                Kirigami.Action {
                    text: i18n("Markdown (.md)…")
                    icon.name: "text-markdown"
                    onTriggered: page.requestExport("md", true)
                }
                Kirigami.Action {
                    text: i18n("Maxima Script (.mac)…")
                    icon.name: "text-x-script"
                    onTriggered: page.requestExport("mac", true)
                }
            }
        },
        Kirigami.Action {
            text: i18n("Clear Outputs")
            icon.name: "edit-clear-all"
            displayHint: Kirigami.DisplayHint.AlwaysHide
            enabled: page.document !== null
            onTriggered: page.document.clearOutputs()
        }
    ]

    function addSlider() {
        page.sliderPanelRequested = true
        sliderPanelLoader.active = true
        if (sliderPanelLoader.item) {
            sliderPanelLoader.item.editSlider(null)
        }
    }

    header: ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        Loader {
            id: sliderPanelLoader
            Layout.fillWidth: true
            Layout.margins: Kirigami.Units.smallSpacing
            active: page.document !== null && (page.document.sliders.length > 0 || page.sliderPanelRequested)
            visible: item !== null && item.sliders.length > 0
            sourceComponent: SliderPanel {
                id: sliderPanel
                document: page.document
            }
        }

        ToolInstallMessage {
            Layout.fillWidth: true
            Layout.margins: Kirigami.Units.smallSpacing
            onOpenSettings: page.requestOpenSettings()
        }

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            Layout.margins: Kirigami.Units.smallSpacing
            visible: Workspace.notificationText.length > 0
            showCloseButton: true
            type: {
                if (Workspace.notificationType === 1) return Kirigami.MessageType.Positive
                if (Workspace.notificationType === 2) return Kirigami.MessageType.Warning
                if (Workspace.notificationType === 3) return Kirigami.MessageType.Error
                return Kirigami.MessageType.Information
            }
            text: Workspace.notificationText
            onVisibleChanged: if (!visible) Workspace.clearNotification()
        }

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            Layout.margins: Kirigami.Units.smallSpacing
            visible: page.document !== null && page.document.lastError.length > 0
            showCloseButton: true
            type: Kirigami.MessageType.Error
            text: page.document ? page.document.lastError : ""
            onVisibleChanged: if (!visible && page.document) page.document.clearLastError()
        }
    }

    ListView {
        id: cellListView
        model: page.document ? page.document.cells : null
        spacing: Kirigami.Units.largeSpacing
        reuseItems: false

        Kirigami.PlaceholderMessage {
            anchors.centerIn: parent
            width: parent.width - Kirigami.Units.largeSpacing * 4
            visible: cellListView.count === 0
            icon.name: "accessories-calculator"
            text: page.document && page.document.pageCount > 1 ? i18n("Empty Page") : i18n("Empty Notebook")
            explanation: i18n("Add a Math cell to compute with Maxima, a Lua cell to script shared symbols, a Plot cell to graph with Gnuplot, a Markdown note, a LaTeX cell, or an Image cell.")
            helpfulAction: Kirigami.Action {
                text: i18n("Add Math Cell")
                icon.name: "list-add"
                onTriggered: page.insertMathCell(true)
            }
        }

        delegate: Item {
            id: cellWrapper
            required property int index
            required property string cellId
            required property int cellType
            required property string cellInput
            required property int executionCount
            required property bool cellBusy
            required property string outputLatex
            required property string outputLinear
            required property string output2D
            required property string errorMessage
            required property string outputViewMode
            required property string capturedPlotScript
            required property string capturedPlotGeneratedScript
            required property string capturedPlotSvgPath
            required property string capturedPlotError
            required property int capturedPlotRevision
            required property string plotMode
            required property string plotExpressions
            required property string plotTitle
            required property string plotXLabel
            required property string plotYLabel
            required property string plotZLabel
            required property real plotXMin
            required property real plotXMax
            required property real plotYMin
            required property real plotYMax
            required property real plotTMin
            required property real plotTMax
            required property string plotXMinExpr
            required property string plotXMaxExpr
            required property string plotYMinExpr
            required property string plotYMaxExpr
            required property string plotTMinExpr
            required property string plotTMaxExpr
            required property bool plotAutoX
            required property bool plotAutoY
            required property bool plotShowGrid
            required property bool plotShowLegend
            required property int plotSamples
            required property real plotViewRotX
            required property real plotViewRotZ
            required property int plotWidth
            required property int plotHeight
            required property string plotStyle
            required property string plotRawScript
            required property string plotSvgPath
            required property string plotGeneratedScript
            required property string plotError
            required property bool plotBusy
            required property bool outdated
            required property int plotRevision
            required property bool plotCollapsed
            required property string boundMathCellId
            required property bool boundAutoUpdate
            required property string boundPlotScript
            required property string linkedPlotCellId
            required property bool cellEditing
            required property string latexSvgPath
            required property string latexError
            required property bool latexBusy
            required property int latexRevision
            required property bool latexFallback
            required property bool imageEmbedded
            required property string imageMimeType
            required property string imageFilePath
            required property string imageCaption
            required property int imageWidthPercent
            required property string imageAlignment
            required property string imagePreviewPath
            required property string imageError
            required property int imageRevision
            required property int imageNaturalWidth
            required property int imageNaturalHeight
            required property real imageByteSize
            required property bool imageHasContent
            required property bool cellCollapsed
            required property string cellSummary
            required property string cellTitle
            required property string luaOutput
            required property bool luaHasValue
            required property var luaDiagnostics

            function focusCellEditor() {
                if (cellLoader.item && cellLoader.item.focusPrimaryEditor) {
                    cellLoader.item.focusPrimaryEditor()
                }
            }

            width: cellListView.width
            implicitHeight: cellLoader.implicitHeight

            Loader {
                id: cellLoader
                anchors.horizontalCenter: parent.horizontalCenter
                width: Math.min(parent.width, Kirigami.Units.gridUnit * 58)
                sourceComponent: cellWrapper.cellType === 0
                    ? mathCellComponent
                    : (cellWrapper.cellType === 1
                       ? plotCellComponent
                       : (cellWrapper.cellType === 3
                          ? latexCellComponent
                          : (cellWrapper.cellType === 4
                             ? imageCellComponent
                             : (cellWrapper.cellType === 5 ? luaCellComponent : markdownCellComponent))))
                onLoaded: {
                    if (page.pendingFocusCellId.length > 0 && cellWrapper.cellId === page.pendingFocusCellId) {
                        page.pendingFocusCellId = ""
                        cellWrapper.focusCellEditor()
                    }
                }
            }

            Component {
                id: mathCellComponent
                MathCellCard {
                    outdated: cellWrapper.outdated
                    document: page.document
                    cellRow: cellWrapper.index
                    cellId: cellWrapper.cellId
                    cellInput: cellWrapper.cellInput
                    executionCount: cellWrapper.executionCount
                    cellBusy: cellWrapper.cellBusy
                    outputLatex: cellWrapper.outputLatex
                    outputLinear: cellWrapper.outputLinear
                    output2D: cellWrapper.output2D
                    errorMessage: cellWrapper.errorMessage
                    outputViewMode: cellWrapper.outputViewMode
                    capturedPlotScript: cellWrapper.capturedPlotScript
                    capturedPlotSvgPath: cellWrapper.capturedPlotSvgPath
                    capturedPlotError: cellWrapper.capturedPlotError
                    capturedPlotRevision: cellWrapper.capturedPlotRevision
                    linkedPlotCellId: cellWrapper.linkedPlotCellId
                    plotWidth: cellWrapper.plotWidth
                    plotHeight: cellWrapper.plotHeight
                    plotStyle: cellWrapper.plotStyle
                    plotCollapsed: cellWrapper.plotCollapsed
                    cellCollapsed: cellWrapper.cellCollapsed
                    cellSummary: cellWrapper.cellSummary
                    cellTitle: cellWrapper.cellTitle
                    stableCardWidth: page.stableCardWidth
                    isActive: page.activeCellId === cellWrapper.cellId
                    onFocusedEditorChanged: (editorItem) => {
                        if (!cellCollapsed) {
                            page.activeCellId = cellWrapper.cellId
                            page.activeEditorItem = editorItem
                        }
                    }
                    onCellCollapsedChanged: {
                        if (cellCollapsed && isActive) {
                            page.activeEditorItem = null
                        }
                    }
                    onRequestExportPlot: (row, fmt) => page.requestExportPlot(row, fmt)
                    onJumpToCell: (targetId) => page.jumpToCellById(targetId)
                }
            }

            Component {
                id: plotCellComponent
                PlotCellCard {
                    outdated: cellWrapper.outdated
                    document: page.document
                    cellRow: cellWrapper.index
                    cellId: cellWrapper.cellId
                    plotMode: cellWrapper.plotMode
                    plotExpressions: cellWrapper.plotExpressions
                    plotTitle: cellWrapper.plotTitle
                    plotXLabel: cellWrapper.plotXLabel
                    plotYLabel: cellWrapper.plotYLabel
                    plotZLabel: cellWrapper.plotZLabel
                    plotXMin: cellWrapper.plotXMin
                    plotXMax: cellWrapper.plotXMax
                    plotYMin: cellWrapper.plotYMin
                    plotYMax: cellWrapper.plotYMax
                    plotTMin: cellWrapper.plotTMin
                    plotTMax: cellWrapper.plotTMax
                    plotXMinExpr: cellWrapper.plotXMinExpr
                    plotXMaxExpr: cellWrapper.plotXMaxExpr
                    plotYMinExpr: cellWrapper.plotYMinExpr
                    plotYMaxExpr: cellWrapper.plotYMaxExpr
                    plotTMinExpr: cellWrapper.plotTMinExpr
                    plotTMaxExpr: cellWrapper.plotTMaxExpr
                    plotAutoX: cellWrapper.plotAutoX
                    plotAutoY: cellWrapper.plotAutoY
                    plotShowGrid: cellWrapper.plotShowGrid
                    plotShowLegend: cellWrapper.plotShowLegend
                    plotSamples: cellWrapper.plotSamples
                    plotViewRotX: cellWrapper.plotViewRotX
                    plotViewRotZ: cellWrapper.plotViewRotZ
                    plotWidth: cellWrapper.plotWidth
                    plotHeight: cellWrapper.plotHeight
                    plotStyle: cellWrapper.plotStyle
                    plotRawScript: cellWrapper.plotRawScript
                    plotSvgPath: cellWrapper.plotSvgPath
                    plotGeneratedScript: cellWrapper.plotGeneratedScript
                    plotError: cellWrapper.plotError
                    plotBusy: cellWrapper.plotBusy
                    plotRevision: cellWrapper.plotRevision
                    plotCollapsed: cellWrapper.plotCollapsed
                    cellCollapsed: cellWrapper.cellCollapsed
                    cellSummary: cellWrapper.cellSummary
                    cellTitle: cellWrapper.cellTitle
                    boundMathCellId: cellWrapper.boundMathCellId
                    boundAutoUpdate: cellWrapper.boundAutoUpdate
                    boundPlotScript: cellWrapper.boundPlotScript
                    stableCardWidth: page.stableCardWidth
                    isActive: page.activeCellId === cellWrapper.cellId
                    onActivated: {
                        page.activeCellId = cellWrapper.cellId
                        Workspace.setInspectorCellId(cellWrapper.cellId)
                    }
                    onRequestExportPlot: (row, fmt) => page.requestExportPlot(row, fmt)
                    onJumpToCell: (targetId) => page.jumpToCellById(targetId)
                }
            }

            Component {
                id: markdownCellComponent
                MarkdownCellCard {
                    document: page.document
                    cellId: cellWrapper.cellId
                    cellRow: cellWrapper.index
                    cellInput: cellWrapper.cellInput
                    cellEditing: cellWrapper.cellEditing
                    cellCollapsed: cellWrapper.cellCollapsed
                    cellSummary: cellWrapper.cellSummary
                    cellTitle: cellWrapper.cellTitle
                    isActive: page.activeCellId === cellWrapper.cellId
                    onActivated: page.activeCellId = cellWrapper.cellId
                }
            }

            Component {
                id: latexCellComponent
                LatexCellCard {
                    document: page.document
                    cellId: cellWrapper.cellId
                    cellRow: cellWrapper.index
                    cellInput: cellWrapper.cellInput
                    cellEditing: cellWrapper.cellEditing
                    cellCollapsed: cellWrapper.cellCollapsed
                    cellSummary: cellWrapper.cellSummary
                    cellTitle: cellWrapper.cellTitle
                    latexSvgPath: cellWrapper.latexSvgPath
                    latexError: cellWrapper.latexError
                    latexBusy: cellWrapper.latexBusy
                    latexRevision: cellWrapper.latexRevision
                    latexFallback: cellWrapper.latexFallback
                    isActive: page.activeCellId === cellWrapper.cellId
                    onActivated: page.activeCellId = cellWrapper.cellId
                    onRequestOpenNotebookConfig: page.requestOpenNotebookConfig()
                }
            }

            Component {
                id: luaCellComponent
                LuaCellCard {
                    document: page.document
                    cellId: cellWrapper.cellId
                    cellRow: cellWrapper.index
                    cellInput: cellWrapper.cellInput
                    executionCount: cellWrapper.executionCount
                    cellBusy: cellWrapper.cellBusy
                    luaOutput: cellWrapper.luaOutput
                    luaHasValue: cellWrapper.luaHasValue
                    luaDiagnostics: cellWrapper.luaDiagnostics
                    errorMessage: cellWrapper.errorMessage
                    cellCollapsed: cellWrapper.cellCollapsed
                    cellSummary: cellWrapper.cellSummary
                    cellTitle: cellWrapper.cellTitle
                    isActive: page.activeCellId === cellWrapper.cellId
                    onFocusedEditorChanged: (editorItem) => {
                        if (!cellCollapsed) {
                            page.activeCellId = cellWrapper.cellId
                            page.activeEditorItem = editorItem
                        }
                    }
                    onCellCollapsedChanged: {
                        if (cellCollapsed && isActive) {
                            page.activeEditorItem = null
                        }
                    }
                    onActivated: {
                        page.activeCellId = cellWrapper.cellId
                        Workspace.setInspectorCellId(cellWrapper.cellId)
                    }
                }
            }

            Component {
                id: imageCellComponent
                ImageCellCard {
                    document: page.document
                    cellRow: cellWrapper.index
                    cellId: cellWrapper.cellId
                    imageEmbedded: cellWrapper.imageEmbedded
                    imageMimeType: cellWrapper.imageMimeType
                    imageFilePath: cellWrapper.imageFilePath
                    imageCaption: cellWrapper.imageCaption
                    imageWidthPercent: cellWrapper.imageWidthPercent
                    imageAlignment: cellWrapper.imageAlignment
                    imagePreviewPath: cellWrapper.imagePreviewPath
                    imageError: cellWrapper.imageError
                    imageRevision: cellWrapper.imageRevision
                    imageNaturalWidth: cellWrapper.imageNaturalWidth
                    imageNaturalHeight: cellWrapper.imageNaturalHeight
                    imageByteSize: cellWrapper.imageByteSize
                    imageHasContent: cellWrapper.imageHasContent
                    cellCollapsed: cellWrapper.cellCollapsed
                    cellSummary: cellWrapper.cellSummary
                    cellTitle: cellWrapper.cellTitle
                    stableCardWidth: page.stableCardWidth
                    isActive: page.activeCellId === cellWrapper.cellId
                    onActivated: {
                        page.activeCellId = cellWrapper.cellId
                        Workspace.setInspectorCellId(cellWrapper.cellId)
                    }
                    onRequestOpenImage: (row, linkOnly) => {
                        page.pendingImageRow = row
                        page.pendingImageLinkMode = linkOnly
                        page.openImageDialog()
                    }
                    onRequestLinkSave: (row, suffix) => {
                        page.pendingImageRow = row
                        page.pendingImageSuffix = suffix
                        page.openLinkSaveDialog()
                    }
                    onRequestExportImage: (row, suffix) => {
                        page.pendingImageRow = row
                        page.pendingImageSuffix = suffix
                        page.openExportImageDialog()
                    }
                }
            }
        }

        footer: Item {
            width: cellListView.width
            implicitHeight: footerRow.implicitHeight + Kirigami.Units.largeSpacing * 2

            Flow {
                id: footerRow
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.leftMargin: Kirigami.Units.largeSpacing
                anchors.rightMargin: Kirigami.Units.largeSpacing
                anchors.top: parent.top
                anchors.topMargin: Kirigami.Units.largeSpacing
                spacing: Kirigami.Units.mediumSpacing

                onPositioningComplete: {
                    const rows = []
                    for (let i = 0; i < children.length; ++i) {
                        const child = children[i]
                        if (!child.visible || child.width <= 0) {
                            continue
                        }
                        let row = null
                        for (let r = 0; r < rows.length; ++r) {
                            if (Math.abs(rows[r].y - child.y) < 1) {
                                row = rows[r]
                                break
                            }
                        }
                        if (!row) {
                            row = { y: child.y, minX: child.x, maxX: child.x + child.width, items: [] }
                            rows.push(row)
                        } else {
                            row.minX = Math.min(row.minX, child.x)
                            row.maxX = Math.max(row.maxX, child.x + child.width)
                        }
                        row.items.push(child)
                    }
                    for (let r = 0; r < rows.length; ++r) {
                        const row = rows[r]
                        const rowWidth = row.maxX - row.minX
                        const offset = Math.round((footerRow.width - rowWidth) / 2) - row.minX
                        if (offset !== 0) {
                            for (let i = 0; i < row.items.length; ++i) {
                                row.items[i].x += offset
                            }
                        }
                    }
                }

                Controls.Button {
                    width: Math.min(implicitWidth, footerRow.width)
                    text: i18n("Add Math Cell")
                    icon.name: "accessories-calculator"
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.text: i18n("Add Math cell (Ctrl+Shift+M)")
                    onClicked: page.insertMathCell(true)
                }
                Controls.Button {
                    width: Math.min(implicitWidth, footerRow.width)
                    text: i18n("Add Gnuplot Cell")
                    icon.name: "office-chart-line"
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.text: i18n("Add Gnuplot cell (Ctrl+Shift+G)")
                    onClicked: page.insertPlotCell(true)
                }
                Controls.Button {
                    width: Math.min(implicitWidth, footerRow.width)
                    text: i18n("Add Markdown Note")
                    icon.name: "document-edit"
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.text: i18n("Add Markdown note (Ctrl+Shift+N)")
                    onClicked: page.insertMarkdownCell(true)
                }
                Controls.Button {
                    width: Math.min(implicitWidth, footerRow.width)
                    text: i18n("Add LaTeX Cell")
                    icon.name: "dblatex-symbolic"
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.text: i18n("Add LaTeX cell (Ctrl+Shift+L)")
                    onClicked: page.insertLatexCell(true)
                }
                Controls.Button {
                    width: Math.min(implicitWidth, footerRow.width)
                    text: i18n("Add Lua Cell")
                    icon.name: "code-context"
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.text: i18n("Add Lua cell (Ctrl+Shift+U)")
                    onClicked: page.insertLuaCell(true)
                }
                Controls.Button {
                    width: Math.min(implicitWidth, footerRow.width)
                    text: i18n("Add Image Cell")
                    icon.name: "insert-image"
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.text: i18n("Add Image cell (Ctrl+Shift+I)")
                    onClicked: page.insertImageCell(true)
                }
                Controls.Button {
                    width: Math.min(implicitWidth, footerRow.width)
                    text: i18n("Add Slider")
                    icon.name: "configure"
                    onClicked: page.addSlider()
                }
            }
        }
    }
}
